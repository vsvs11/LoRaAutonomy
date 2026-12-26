/*
 * Copyright 2026 vsvs11
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

/*
 * LoRaAutonomy — Over-the-Air Firmware Update over 433 MHz LoRa (LoRaOTA)
 *
 * Wire protocol (over SX127x LoRa FIFO, 433 MHz):
 *   DATA frame (max 208 B):
 *     [0xD5][seq_lo][seq_hi][pay_len][flags][crc16_lo][crc16_hi][data...]
 *     flags bit0 = LAST_CHUNK
 *   ACK frame (4 B):
 *     [0xDA][seq_lo][seq_hi][status]   (status: 0=OK, 1=CRC_ERR, 2=FLASH_ERR)
 *
 * Receiver writes straight into inactive ESP-IDF OTA partition (ota_0/ota_1),
 * validates full firmware with IEEE 802.3 CRC-32 + esp_ota_end(), switches boot
 * partition via esp_ota_set_boot_partition(), and reboots automatically.
 */
#include "subsystems/lora_ota/lora_ota.h"
#include "subsystems/lora_tdma/tdma.h"
#include "drivers/sx127x.h"
#include "config.h"

#include "dingrid/dg_frame.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "lora_ota";

#define OTA_MAGIC_DATA      0xD5U
#define OTA_MAGIC_ACK       0xDAU
#define OTA_HDR_LEN         7U
#define OTA_CHUNK_MAX       192U
#define OTA_FLAG_LAST       0x01U

static uint32_t ota_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return crc;
}

void lora_ota_confirm_running(void) {
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!running) return;
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(running, &st) == ESP_OK &&
        st == ESP_OTA_IMG_PENDING_VERIFY) {
        if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
            ESP_LOGI(TAG, "OTA image on '%s' confirmed valid (rollback cancelled).", running->label);
        }
    }
}

static void ota_print_status(void) {
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *nxt = esp_ota_get_next_update_partition(NULL);
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    const char *st_str = "UNKNOWN";
    if (run && esp_ota_get_state_partition(run, &st) == ESP_OK) {
        switch (st) {
            case ESP_OTA_IMG_NEW:            st_str = "NEW"; break;
            case ESP_OTA_IMG_PENDING_VERIFY: st_str = "PENDING_VERIFY"; break;
            case ESP_OTA_IMG_VALID:          st_str = "VALID"; break;
            case ESP_OTA_IMG_INVALID:        st_str = "INVALID"; break;
            case ESP_OTA_IMG_ABORTED:        st_str = "ABORTED"; break;
            default:                         st_str = "UNDEFINED"; break;
        }
    }
    printf("\r\n--- LoRaOTA STATUS ---\r\n");
    printf("Running : %s @ 0x%06lX (%lu KB) | State=%s\r\n",
           run ? run->label : "NONE",
           run ? (unsigned long)run->address : 0UL,
           run ? (unsigned long)(run->size / 1024U) : 0UL,
           st_str);
    printf("Next    : %s @ 0x%06lX (%lu KB)\r\n",
           nxt ? nxt->label : "NONE",
           nxt ? (unsigned long)nxt->address : 0UL,
           nxt ? (unsigned long)(nxt->size / 1024U) : 0UL);
    printf("Usage   : ota status | ota confirm | ota <tx|rx> <bytes> [pwr=10] [bw=500|250|125] [crc32_hex]\r\n");
}

static void ota_run_tx(unsigned total_bytes, int pwr, int bw) {
    uint8_t mc1 = (bw == 500) ? 0x92U : ((bw == 250) ? 0x82U : 0x72U);
    unsigned total_chunks = (total_bytes + OTA_CHUNK_MAX - 1U) / OTA_CHUNK_MAX;

    uint8_t saved_mc1 = (uint8_t)lora_reg_read(0x1D);
    uint8_t saved_mc2 = (uint8_t)lora_reg_read(0x1E);
    uint8_t saved_pre = (uint8_t)lora_reg_read(0x21);
    int saved_pwr = lora_get_tx_power();
    esp_log_level_set("*", ESP_LOG_NONE);

    tdma_set_rf_suspend(true);
    lora_idle();
    lora_reg_write(0x1D, mc1);
    lora_reg_write(0x1E, 0x74);
    lora_reg_write(0x21, 0x06);
    lora_set_tx_power(pwr);

    uart_flush_input(CLI_UART_PORT);
    printf("OTA_TX_READY chunks=%u bytes=%u pwr=%d bw=%d\n", total_chunks, total_bytes, pwr, bw);
    fflush(stdout);

    int64_t t_start = esp_timer_get_time();
    unsigned ok_cnt = 0, fail_cnt = 0, retries_sum = 0;
    uint32_t crc32 = 0xFFFFFFFFUL;
    uint8_t pkt[OTA_HDR_LEN + OTA_CHUNK_MAX];
    uint8_t ack[16];

    for (unsigned seq = 0; seq < total_chunks; seq++) {
        unsigned rem = total_bytes - seq * OTA_CHUNK_MAX;
        int clen = (rem > OTA_CHUNK_MAX) ? (int)OTA_CHUNK_MAX : (int)rem;
        int got = 0;
        while (got < clen) {
            int r = uart_read_bytes(CLI_UART_PORT, pkt + OTA_HDR_LEN + got,
                                    clen - got, pdMS_TO_TICKS(10000));
            if (r <= 0) break;
            got += r;
        }
        if (got != clen) {
            printf("OTA_TX_ERR uart_timeout seq=%u got=%d/%d\n", seq, got, clen);
            fail_cnt++;
            break;
        }

        uint16_t ccrc = dg_crc16_ccitt(pkt + OTA_HDR_LEN, (size_t)clen);
        crc32 = ota_crc32_update(crc32, pkt + OTA_HDR_LEN, (size_t)clen);

        pkt[0] = OTA_MAGIC_DATA;
        pkt[1] = (uint8_t)(seq & 0xFFU);
        pkt[2] = (uint8_t)((seq >> 8) & 0xFFU);
        pkt[3] = (uint8_t)clen;
        pkt[4] = (seq == total_chunks - 1U) ? OTA_FLAG_LAST : 0x00U;
        pkt[5] = (uint8_t)(ccrc & 0xFFU);
        pkt[6] = (uint8_t)((ccrc >> 8) & 0xFFU);

        int ack_ok = 0, tries = 0, ack_rssi = 0;
        for (tries = 0; tries < 10; tries++) {
            lora_send_packet(pkt, (int)OTA_HDR_LEN + clen);
            lora_start_rx_continuous();
            int64_t wait_end = esp_timer_get_time() + 280000LL;
            while (esp_timer_get_time() < wait_end) {
                int rl = lora_receive_packet(ack, sizeof(ack));
                if (rl == 4 && ack[0] == OTA_MAGIC_ACK &&
                    ack[1] == pkt[1] && ack[2] == pkt[2] && ack[3] == 0U) {
                    ack_rssi = lora_packet_rssi();
                    ack_ok = 1;
                    break;
                }
                vTaskDelay(1);
            }
            if (ack_ok) break;
            retries_sum++;
        }

        if (ack_ok) ok_cnt++;
        else { fail_cnt++; }

        if ((seq % 20U) == 0U || seq == total_chunks - 1U || tries > 0 || !ack_ok) {
            printf("OTX %u/%u ret=%d rssi=%d ok=%d\n", seq, total_chunks - 1U, tries, ack_rssi, ack_ok);
            fflush(stdout);
        }
        if (!ack_ok) break;
    }

    int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
    printf("OTA_TX_DONE ok=%u fail=%u retries=%u crc32=0x%08lX ms=%d\n",
           ok_cnt, fail_cnt, retries_sum, (unsigned long)(~crc32), tot_ms);
    fflush(stdout);

    lora_idle();
    lora_reg_write(0x1D, saved_mc1);
    lora_reg_write(0x1E, saved_mc2);
    lora_reg_write(0x21, saved_pre);
    lora_set_tx_power(saved_pwr);
    tdma_set_rf_suspend(false);
    esp_log_level_set("*", ESP_LOG_INFO);
}

static void ota_run_rx(unsigned total_bytes, int pwr, int bw, bool check_crc32, uint32_t expected_crc32) {
    const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
    if (!update_part) {
        printf("OTA_RX_ERR no_ota_partition (flash dual-OTA partition table first)\r\n");
        return;
    }
    if (total_bytes > update_part->size) {
        printf("OTA_RX_ERR image_too_large (%u > %lu)\r\n",
               total_bytes, (unsigned long)update_part->size);
        return;
    }

    esp_ota_handle_t ota_hdl = 0;
    esp_err_t err = esp_ota_begin(update_part, OTA_SIZE_UNKNOWN, &ota_hdl);
    if (err != ESP_OK) {
        printf("OTA_RX_ERR esp_ota_begin failed: 0x%x\r\n", err);
        return;
    }

    uint8_t mc1 = (bw == 500) ? 0x92U : ((bw == 250) ? 0x82U : 0x72U);
    unsigned total_chunks = (total_bytes + OTA_CHUNK_MAX - 1U) / OTA_CHUNK_MAX;

    uint8_t saved_mc1 = (uint8_t)lora_reg_read(0x1D);
    uint8_t saved_mc2 = (uint8_t)lora_reg_read(0x1E);
    uint8_t saved_pre = (uint8_t)lora_reg_read(0x21);
    int saved_pwr = lora_get_tx_power();
    esp_log_level_set("*", ESP_LOG_NONE);

    tdma_set_rf_suspend(true);
    lora_idle();
    lora_reg_write(0x1D, mc1);
    lora_reg_write(0x1E, 0x74);
    lora_reg_write(0x21, 0x06);
    lora_set_tx_power(pwr);
    lora_start_rx_continuous();

    printf("OTA_RX_READY part=%s chunks=%u bytes=%u pwr=%d bw=%d\n",
           update_part->label, total_chunks, total_bytes, pwr, bw);
    fflush(stdout);

    uint8_t pkt[255];
    uint8_t ack[4] = { OTA_MAGIC_ACK, 0, 0, 0 };
    unsigned expected_seq = 0, rx_bytes = 0, crc_err = 0, dup_cnt = 0;
    uint32_t running_crc = 0xFFFFFFFFUL;
    bool flash_ok = true;
    int64_t t_start = esp_timer_get_time();
    int64_t last_rx = t_start;

    while (expected_seq < total_chunks) {
        if ((esp_timer_get_time() - last_rx) > 30000000LL) break;
        int rl = lora_receive_packet(pkt, sizeof(pkt));
        if (rl < 0) {
            crc_err++;
            last_rx = esp_timer_get_time();
            continue;
        }
        if (rl == 0) {
            vTaskDelay(1);
            continue;
        }
        if (rl < (int)OTA_HDR_LEN || pkt[0] != OTA_MAGIC_DATA) continue;

        unsigned seq = (unsigned)pkt[1] | ((unsigned)pkt[2] << 8);
        int clen = pkt[3];
        if (rl != (int)OTA_HDR_LEN + clen || clen <= 0 || clen > (int)OTA_CHUNK_MAX) continue;

        uint16_t rx_ccrc = (uint16_t)pkt[5] | ((uint16_t)pkt[6] << 8);
        uint16_t calc_ccrc = dg_crc16_ccitt(pkt + OTA_HDR_LEN, (size_t)clen);
        last_rx = esp_timer_get_time();

        ack[1] = pkt[1];
        ack[2] = pkt[2];
        if (rx_ccrc != calc_ccrc) {
            crc_err++;
            ack[3] = 1U;
            esp_rom_delay_us(2000);
            lora_send_packet(ack, 4);
            lora_start_rx_continuous();
            continue;
        }

        if (seq == expected_seq) {
            err = esp_ota_write(ota_hdl, pkt + OTA_HDR_LEN, (size_t)clen);
            if (err != ESP_OK) {
                flash_ok = false;
                ack[3] = 2U;
                esp_rom_delay_us(2000);
                lora_send_packet(ack, 4);
                break;
            }
            running_crc = ota_crc32_update(running_crc, pkt + OTA_HDR_LEN, (size_t)clen);
            rx_bytes += (unsigned)clen;
            expected_seq++;
            ack[3] = 0U;
            esp_rom_delay_us(2000);
            lora_send_packet(ack, 4);
            lora_start_rx_continuous();
            if ((expected_seq % 50U) == 0U || expected_seq == total_chunks) {
                printf("ORX %u/%u bytes=%u crc_err=%u\n", expected_seq, total_chunks, rx_bytes, crc_err);
                fflush(stdout);
            }
        } else if (seq < expected_seq) {
            dup_cnt++;
            ack[3] = 0U;
            esp_rom_delay_us(2000);
            lora_send_packet(ack, 4);
            lora_start_rx_continuous();
        }
    }

    int tot_ms = (int)((esp_timer_get_time() - t_start) / 1000LL);
    uint32_t final_crc = ~running_crc;
    bool complete = flash_ok && (expected_seq == total_chunks) && (rx_bytes == total_bytes);
    bool crc_match = (!check_crc32) || (final_crc == expected_crc32);

    if (complete && crc_match) {
        if (esp_ota_end(ota_hdl) == ESP_OK && esp_ota_set_boot_partition(update_part) == ESP_OK) {
            printf("OTA_RX_OK part=%s bytes=%u crc32=0x%08lX crc_err=%u dup=%u ms=%d — rebooting!\n",
                   update_part->label, rx_bytes, (unsigned long)final_crc, crc_err, dup_cnt, tot_ms);
            fflush(stdout);
            vTaskDelay(pdMS_TO_TICKS(300));
            esp_restart();
        } else {
            printf("OTA_RX_ERR esp_ota_end/set_boot failed\n");
        }
    } else {
        esp_ota_abort(ota_hdl);
        printf("OTA_RX_ABORT bytes=%u/%u chunks=%u/%u crc32=0x%08lX match=%d crc_err=%u dup=%u ms=%d\n",
               rx_bytes, total_bytes, expected_seq, total_chunks,
               (unsigned long)final_crc, crc_match ? 1 : 0, crc_err, dup_cnt, tot_ms);
    }
    fflush(stdout);

    lora_idle();
    lora_reg_write(0x1D, saved_mc1);
    lora_reg_write(0x1E, saved_mc2);
    lora_reg_write(0x21, saved_pre);
    lora_set_tx_power(saved_pwr);
    tdma_set_rf_suspend(false);
    esp_log_level_set("*", ESP_LOG_INFO);
}

void lora_ota_handle_cli(char *args) {
    if (!args || strcmp(args, "status") == 0) {
        ota_print_status();
        return;
    }
    if (strcmp(args, "confirm") == 0) {
        lora_ota_confirm_running();
        ota_print_status();
        return;
    }
    if (!lora_is_initialized()) {
        printf("SX127x not initialized.\r\n");
        return;
    }

    char mode[8] = {0};
    unsigned total_bytes = 0;
    int pwr = 10, bw = 500;
    unsigned long exp_crc = 0;
    int n = sscanf(args, "%7s %u %d %d %lx", mode, &total_bytes, &pwr, &bw, &exp_crc);
    if (n < 2 || total_bytes == 0U || (strcmp(mode, "tx") != 0 && strcmp(mode, "rx") != 0)) {
        ota_print_status();
        return;
    }
    if (pwr < 2) pwr = 2;
    if (pwr > 17) pwr = 17;

    if (strcmp(mode, "tx") == 0) {
        ota_run_tx(total_bytes, pwr, bw);
    } else {
        ota_run_rx(total_bytes, pwr, bw, (n >= 5), (uint32_t)exp_crc);
    }
}
