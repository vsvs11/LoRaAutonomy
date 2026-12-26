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

#include "subsystems/lora_xfer/lora_xfer.h"
#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/tdma.h"
#include "drivers/sx127x.h"
#include "dingrid/dg_frame.h"

#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define XFER_MAGIC_PING   0xE1U
#define XFER_MAGIC_PONG   0xE2U
#define XFER_MAGIC_TEXT   0xE3U
#define XFER_MAGIC_BENCH  0xE4U
#define XFER_MAGIC_ACK    0xEAU

typedef struct {
    uint32_t freq_khz;
    int      bw;
    int      sf;
    int      pwr_dbm;
    int      chunk_bytes;
    int      max_retries;
} xfer_cfg_t;

typedef struct {
    bool     valid;
    char     op[12];
    uint32_t bytes;
    uint32_t chunks;
    uint32_t retries;
    uint32_t crc_err;
    uint32_t elapsed_ms;
    float    rate_bps;
    float    avg_rssi;
    float    avg_snr;
    uint32_t crc32;
    bool     ok;
} xfer_stats_t;

static xfer_cfg_t s_cfg = {
    .freq_khz    = 433800U,
    .bw          = 500,
    .sf          = 7,
    .pwr_dbm     = 10,
    .chunk_bytes = 190,
    .max_retries = 8,
};

static xfer_stats_t s_last = {0};

static uint32_t xfer_crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return crc;
}

typedef struct {
    uint8_t f0, f1, f2, mc1, mc2, pre;
    int     pwr;
} rf_saved_t;

static void xfer_rf_enter(rf_saved_t *sv) {
    sv->f0  = (uint8_t)lora_reg_read(0x06);
    sv->f1  = (uint8_t)lora_reg_read(0x07);
    sv->f2  = (uint8_t)lora_reg_read(0x08);
    sv->mc1 = (uint8_t)lora_reg_read(0x1D);
    sv->mc2 = (uint8_t)lora_reg_read(0x1E);
    sv->pre = (uint8_t)lora_reg_read(0x21);
    sv->pwr = lora_get_tx_power();

    uint32_t frf = (uint32_t)(((uint64_t)s_cfg.freq_khz * 1000ULL << 19) / 32000000ULL);
    uint8_t mc1 = (s_cfg.bw == 500) ? 0x92U : ((s_cfg.bw == 250) ? 0x82U : 0x72U);
    uint8_t mc2 = (uint8_t)(((s_cfg.sf & 0x0F) << 4) | 0x04U); /* CRC ON */

    esp_log_level_set("*", ESP_LOG_NONE);
    tdma_set_rf_suspend(true);
    lora_sleep();
    lora_reg_write(0x06, (uint8_t)((frf >> 16) & 0xFFU));
    lora_reg_write(0x07, (uint8_t)((frf >> 8) & 0xFFU));
    lora_reg_write(0x08, (uint8_t)(frf & 0xFFU));
    lora_idle();
    lora_reg_write(0x1D, mc1);
    lora_reg_write(0x1E, mc2);
    lora_reg_write(0x21, 0x06U);
    lora_set_tx_power(s_cfg.pwr_dbm);
}

static void xfer_rf_exit(const rf_saved_t *sv) {
    lora_sleep();
    lora_reg_write(0x06, sv->f0);
    lora_reg_write(0x07, sv->f1);
    lora_reg_write(0x08, sv->f2);
    lora_idle();
    lora_reg_write(0x1D, sv->mc1);
    lora_reg_write(0x1E, sv->mc2);
    lora_reg_write(0x21, sv->pre);
    lora_set_tx_power(sv->pwr);
    tdma_set_rf_suspend(false);
    esp_log_level_set("*", ESP_LOG_INFO);
}

static uint8_t xfer_my_id(void) {
    mesh_status_t ms = {0};
    mesh_get_status(&ms);
    return ms.node_id;
}

static void xfer_print_status(void) {
    printf("\r\n--- LORA XFER CONSOLE UTILITY ---\r\n");
    printf("Config : freq=%lu.%03lu MHz | BW=%d kHz | SF%d | PWR=%d dBm | chunk=%d B | retries=%d\r\n",
           (unsigned long)(s_cfg.freq_khz / 1000U),
           (unsigned long)(s_cfg.freq_khz % 1000U),
           s_cfg.bw, s_cfg.sf, s_cfg.pwr_dbm, s_cfg.chunk_bytes, s_cfg.max_retries);
    if (s_last.valid) {
        printf("Last   : %s | %s | %lu B (%lu ch) | %.1f B/s (%.2f kbit/s) | ret=%lu crc_err=%lu | %lu ms\r\n",
               s_last.op, s_last.ok ? "OK" : "FAIL",
               (unsigned long)s_last.bytes, (unsigned long)s_last.chunks,
               s_last.rate_bps, s_last.rate_bps * 8.0f / 1000.0f,
               (unsigned long)s_last.retries, (unsigned long)s_last.crc_err,
               (unsigned long)s_last.elapsed_ms);
        printf("Signal : avg_RSSI=%.1f dBm | avg_SNR=%+.1f dB | CRC32=0x%08lX\r\n",
               s_last.avg_rssi, s_last.avg_snr, (unsigned long)s_last.crc32);
    } else {
        printf("Last   : (no transfers yet)\r\n");
    }
    printf("Usage  :\r\n");
    printf("  xfer status\r\n");
    printf("  xfer cfg [freq_khz] [bw=125|250|500] [sf=7..12] [pwr=2..17] [chunk=16..200] [retries=1..15]\r\n");
    printf("  xfer ping <dst_id> [count=5]\r\n");
    printf("  xfer pong <src_id> [timeout_s=30]\r\n");
    printf("  xfer text <dst_id> <message...>\r\n");
    printf("  xfer listen [timeout_s=30]\r\n");
    printf("  xfer bench tx <dst_id> [bytes=3800]\r\n");
    printf("  xfer bench rx <prev_id> [bytes=3800]\r\n");
}

static void xfer_run_ping(uint8_t dst_id, int count) {
    if (count < 1) count = 1;
    if (count > 50) count = 50;
    uint8_t my_id = xfer_my_id();
    rf_saved_t sv;
    xfer_rf_enter(&sv);

    int ok_cnt = 0;
    float rssi_sum = 0.0f, snr_sum = 0.0f;
    int64_t rtt_min = 999999, rtt_max = 0, rtt_sum = 0;
    uint8_t pkt[8] = { XFER_MAGIC_PING, 0, my_id, dst_id, 0, 0, 0, 0 };
    uint8_t rx[16];

    printf("XFER_PING dst=%u count=%d freq=%lu.%03luMHz BW%d/SF%d\n",
           dst_id, count, (unsigned long)(s_cfg.freq_khz / 1000U),
           (unsigned long)(s_cfg.freq_khz % 1000U), s_cfg.bw, s_cfg.sf);
    fflush(stdout);

    for (int i = 0; i < count; i++) {
        pkt[1] = (uint8_t)i;
        int64_t t0 = esp_timer_get_time();
        lora_send_packet(pkt, 4);
        lora_start_rx_continuous();

        bool got = false;
        int64_t deadline = t0 + 1000000LL;
        while (esp_timer_get_time() < deadline) {
            int rl = lora_receive_packet(rx, sizeof(rx));
            if (rl == 4 && rx[0] == XFER_MAGIC_PONG &&
                rx[1] == (uint8_t)i && rx[2] == dst_id && rx[3] == my_id) {
                int64_t rtt = (esp_timer_get_time() - t0) / 1000LL;
                int rssi = lora_packet_rssi();
                float snr = lora_packet_snr();
                ok_cnt++;
                rssi_sum += (float)rssi;
                snr_sum += snr;
                rtt_sum += rtt;
                if (rtt < rtt_min) rtt_min = rtt;
                if (rtt > rtt_max) rtt_max = rtt;
                printf("  seq=%d rtt=%lld ms rssi=%d dBm snr=%+.1f dB\n",
                       i, (long long)rtt, rssi, snr);
                fflush(stdout);
                got = true;
                break;
            }
            vTaskDelay(1);
        }
        if (!got) {
            printf("  seq=%d TIMEOUT\n", i);
            fflush(stdout);
        }
        vTaskDelay(pdMS_TO_TICKS(150));
    }

    int loss = (count - ok_cnt) * 100 / count;
    if (ok_cnt > 0) {
        printf("XFER_PING_DONE ok=%d/%d loss=%d%% rtt=%lld/%lld/%lld ms avg_rssi=%.1f avg_snr=%+.1f\n",
               ok_cnt, count, loss, (long long)rtt_min, (long long)(rtt_sum / ok_cnt),
               (long long)rtt_max, rssi_sum / ok_cnt, snr_sum / ok_cnt);
    } else {
        printf("XFER_PING_DONE ok=0/%d loss=100%%\n", count);
    }
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_text(uint8_t dst_id, const char *msg) {
    uint8_t my_id = xfer_my_id();
    size_t mlen = strlen(msg);
    if (mlen == 0) {
        printf("Empty message.\r\n");
        return;
    }
    if (mlen > 180U) mlen = 180U;

    uint8_t pkt[192];
    pkt[0] = XFER_MAGIC_TEXT;
    pkt[1] = my_id;
    pkt[2] = dst_id;
    pkt[3] = (uint8_t)mlen;
    memcpy(pkt + 6, msg, mlen);
    uint16_t ccrc = dg_crc16_ccitt(pkt + 6, mlen);
    pkt[4] = (uint8_t)(ccrc & 0xFFU);
    pkt[5] = (uint8_t)((ccrc >> 8) & 0xFFU);

    rf_saved_t sv;
    xfer_rf_enter(&sv);
    int64_t t0 = esp_timer_get_time();
    bool ack_ok = false;
    int tries = 0, rssi = 0;
    float snr = 0.0f;
    uint8_t rx[16];

    for (tries = 0; tries < s_cfg.max_retries; tries++) {
        lora_send_packet(pkt, (int)(6 + mlen));
        lora_start_rx_continuous();
        int64_t wait_end = esp_timer_get_time() + 650000LL;
        while (esp_timer_get_time() < wait_end) {
            int rl = lora_receive_packet(rx, sizeof(rx));
            if (rl == 4 && rx[0] == XFER_MAGIC_ACK && rx[1] == dst_id && rx[2] == my_id && rx[3] == 0U) {
                rssi = lora_packet_rssi();
                snr = lora_packet_snr();
                ack_ok = true;
                break;
            }
            vTaskDelay(1);
        }
        if (ack_ok) break;
    }

    int ms = (int)((esp_timer_get_time() - t0) / 1000LL);
    printf("XFER_TEXT %s dst=%u len=%u tries=%d rssi=%d snr=%+.1f ms=%d\n",
           ack_ok ? "OK" : "FAIL", dst_id, (unsigned)mlen, tries, rssi, snr, ms);
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_listen(uint8_t filter_src, int timeout_s) {
    if (timeout_s < 1) timeout_s = 1;
    if (timeout_s > 600) timeout_s = 600;
    uint8_t my_id = xfer_my_id();
    rf_saved_t sv;
    xfer_rf_enter(&sv);
    lora_start_rx_continuous();

    printf("XFER_LISTEN id=%u src=%u timeout=%ds freq=%lu.%03luMHz BW%d/SF%d\n",
           my_id, filter_src, timeout_s, (unsigned long)(s_cfg.freq_khz / 1000U),
           (unsigned long)(s_cfg.freq_khz % 1000U), s_cfg.bw, s_cfg.sf);
    fflush(stdout);

    uint8_t rx[255];
    uint8_t ack[4];
    int64_t end_us = esp_timer_get_time() + (int64_t)timeout_s * 1000000LL;
    unsigned pings = 0, texts = 0, crc_err = 0;

    while (esp_timer_get_time() < end_us) {
        int rl = lora_receive_packet(rx, sizeof(rx));
        if (rl < 0) { crc_err++; continue; }
        if (rl == 0) { vTaskDelay(1); continue; }

        if (rl == 4 && rx[0] == XFER_MAGIC_PING && rx[3] == my_id &&
            (filter_src == 0 || rx[2] == filter_src)) {
            ack[0] = XFER_MAGIC_PONG;
            ack[1] = rx[1];
            ack[2] = my_id;
            ack[3] = rx[2];
            esp_rom_delay_us(2000);
            lora_send_packet(ack, 4);
            lora_start_rx_continuous();
            pings++;
            printf("  PONG -> node %u seq=%u rssi=%d snr=%+.1f\n",
                   rx[2], rx[1], lora_packet_rssi(), lora_packet_snr());
            fflush(stdout);
        } else if (rl >= 6 && rx[0] == XFER_MAGIC_TEXT && rx[2] == my_id &&
                   (filter_src == 0 || rx[1] == filter_src)) {
            uint8_t mlen = rx[3];
            if (rl == 6 + (int)mlen) {
                uint16_t rx_c = (uint16_t)rx[4] | ((uint16_t)rx[5] << 8);
                uint16_t ca_c = dg_crc16_ccitt(rx + 6, mlen);
                if (rx_c == ca_c) {
                    ack[0] = XFER_MAGIC_ACK;
                    ack[1] = my_id;
                    ack[2] = rx[1];
                    ack[3] = 0U;
                    esp_rom_delay_us(2000);
                    lora_send_packet(ack, 4);
                    lora_start_rx_continuous();
                    rx[6 + mlen] = '\0';
                    texts++;
                    printf("  TEXT from %u (rssi=%d snr=%+.1f): %s\n",
                           rx[1], lora_packet_rssi(), lora_packet_snr(), (char *)(rx + 6));
                    fflush(stdout);
                } else {
                    crc_err++;
                }
            }
        }
    }
    printf("XFER_LISTEN_DONE pings=%u texts=%u crc_err=%u\n", pings, texts, crc_err);
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_bench_tx(uint8_t dst_id, uint32_t total_bytes) {
    if (total_bytes < 16U) total_bytes = 16U;
    uint8_t my_id = xfer_my_id();
    uint32_t csz = (uint32_t)s_cfg.chunk_bytes;
    uint32_t total_chunks = (total_bytes + csz - 1U) / csz;

    rf_saved_t sv;
    xfer_rf_enter(&sv);
    printf("XFER_BENCH_TX_READY id=%u dst=%u bytes=%lu chunks=%lu freq=%lu.%03luMHz BW%d/SF%d pwr=%d\n",
           my_id, dst_id, (unsigned long)total_bytes, (unsigned long)total_chunks,
           (unsigned long)(s_cfg.freq_khz / 1000U), (unsigned long)(s_cfg.freq_khz % 1000U),
           s_cfg.bw, s_cfg.sf, s_cfg.pwr_dbm);
    fflush(stdout);

    uint8_t pkt[220];
    uint8_t ack[16];
    uint32_t crc = 0xFFFFFFFFUL;
    uint32_t ok_cnt = 0, retries_sum = 0;
    float rssi_sum = 0.0f, snr_sum = 0.0f;
    int64_t t_start = esp_timer_get_time();

    for (uint32_t seq = 0; seq < total_chunks; seq++) {
        uint32_t rem = total_bytes - seq * csz;
        int clen = (rem > csz) ? (int)csz : (int)rem;
        pkt[0] = XFER_MAGIC_BENCH;
        pkt[1] = (uint8_t)(seq & 0xFFU);
        pkt[2] = (uint8_t)((seq >> 8) & 0xFFU);
        pkt[3] = (uint8_t)clen;
        pkt[4] = my_id;
        pkt[5] = dst_id;
        for (int i = 0; i < clen; i++) {
            pkt[6 + i] = (uint8_t)((seq * 37U + (uint32_t)i * 13U + 0x5AU) & 0xFFU);
        }
        crc = xfer_crc32_update(crc, pkt + 6, (size_t)clen);

        bool ack_ok = false;
        int tries = 0;
        for (tries = 0; tries < s_cfg.max_retries; tries++) {
            lora_send_packet(pkt, 6 + clen);
            lora_start_rx_continuous();
            int64_t wait_end = esp_timer_get_time() + 450000LL;
            while (esp_timer_get_time() < wait_end) {
                int rl = lora_receive_packet(ack, sizeof(ack));
                if (rl == 5 && ack[0] == XFER_MAGIC_ACK &&
                    ack[1] == pkt[1] && ack[2] == pkt[2] &&
                    ack[3] == dst_id && ack[4] == my_id) {
                    rssi_sum += (float)lora_packet_rssi();
                    snr_sum += lora_packet_snr();
                    ack_ok = true;
                    break;
                }
                vTaskDelay(1);
            }
            if (ack_ok) break;
            retries_sum++;
        }
        if (ack_ok) ok_cnt++;
        else break;
    }

    uint32_t ms = (uint32_t)((esp_timer_get_time() - t_start) / 1000LL);
    float rate = (ms > 0) ? ((float)total_bytes * 1000.0f / (float)ms) : 0.0f;
    bool all_ok = (ok_cnt == total_chunks);

    s_last.valid      = true;
    snprintf(s_last.op, sizeof(s_last.op), "bench_tx");
    s_last.bytes      = ok_cnt * csz > total_bytes ? total_bytes : ok_cnt * csz;
    s_last.chunks     = ok_cnt;
    s_last.retries    = retries_sum;
    s_last.crc_err    = 0;
    s_last.elapsed_ms = ms;
    s_last.rate_bps   = rate;
    s_last.avg_rssi   = ok_cnt ? (rssi_sum / (float)ok_cnt) : 0.0f;
    s_last.avg_snr    = ok_cnt ? (snr_sum / (float)ok_cnt) : 0.0f;
    s_last.crc32      = ~crc;
    s_last.ok         = all_ok;

    printf("XFER_BENCH_TX_DONE ok=%s chunks=%lu/%lu bytes=%lu rate=%.1f B/s (%.2f kbit/s) ret=%lu rssi=%.1f snr=%+.1f crc32=0x%08lX ms=%lu\n",
           all_ok ? "1" : "0", (unsigned long)ok_cnt, (unsigned long)total_chunks,
           (unsigned long)total_bytes, rate, rate * 8.0f / 1000.0f,
           (unsigned long)retries_sum, s_last.avg_rssi, s_last.avg_snr,
           (unsigned long)(~crc), (unsigned long)ms);
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_bench_rx(uint8_t prev_id, uint32_t total_bytes) {
    if (total_bytes < 16U) total_bytes = 16U;
    uint8_t my_id = xfer_my_id();
    uint32_t csz = (uint32_t)s_cfg.chunk_bytes;
    uint32_t total_chunks = (total_bytes + csz - 1U) / csz;

    rf_saved_t sv;
    xfer_rf_enter(&sv);
    lora_start_rx_continuous();
    printf("XFER_BENCH_RX_READY id=%u prev=%u bytes=%lu chunks=%lu freq=%lu.%03luMHz BW%d/SF%d\n",
           my_id, prev_id, (unsigned long)total_bytes, (unsigned long)total_chunks,
           (unsigned long)(s_cfg.freq_khz / 1000U), (unsigned long)(s_cfg.freq_khz % 1000U),
           s_cfg.bw, s_cfg.sf);
    fflush(stdout);

    uint8_t pkt[255];
    uint8_t ack[5] = { XFER_MAGIC_ACK, 0, 0, my_id, prev_id };
    uint32_t exp_seq = 0, rx_bytes = 0, crc_err = 0, dup_cnt = 0;
    uint32_t crc = 0xFFFFFFFFUL;
    float rssi_sum = 0.0f, snr_sum = 0.0f;
    int64_t t_start = esp_timer_get_time();
    int64_t last_rx = t_start;

    while (exp_seq < total_chunks) {
        if ((esp_timer_get_time() - last_rx) > 30000000LL) break;
        int rl = lora_receive_packet(pkt, sizeof(pkt));
        if (rl < 0) { crc_err++; last_rx = esp_timer_get_time(); continue; }
        if (rl == 0) { vTaskDelay(1); continue; }
        if (rl < 6 || pkt[0] != XFER_MAGIC_BENCH) continue;
        if (pkt[4] != prev_id || pkt[5] != my_id) continue;
        uint32_t seq = (uint32_t)pkt[1] | ((uint32_t)pkt[2] << 8);
        int clen = pkt[3];
        if (rl != 6 + clen || clen <= 0) continue;
        last_rx = esp_timer_get_time();

        ack[1] = pkt[1];
        ack[2] = pkt[2];
        esp_rom_delay_us(2000);
        lora_send_packet(ack, 5);
        lora_start_rx_continuous();

        if (seq == exp_seq) {
            if (exp_seq == 0) t_start = esp_timer_get_time();
            crc = xfer_crc32_update(crc, pkt + 6, (size_t)clen);
            rssi_sum += (float)lora_packet_rssi();
            snr_sum += lora_packet_snr();
            rx_bytes += (uint32_t)clen;
            exp_seq++;
        } else if (seq < exp_seq) {
            dup_cnt++;
        }
    }

    uint32_t ms = (uint32_t)((esp_timer_get_time() - t_start) / 1000LL);
    float rate = (ms > 0) ? ((float)rx_bytes * 1000.0f / (float)ms) : 0.0f;
    bool all_ok = (exp_seq == total_chunks && rx_bytes == total_bytes);

    s_last.valid      = true;
    snprintf(s_last.op, sizeof(s_last.op), "bench_rx");
    s_last.bytes      = rx_bytes;
    s_last.chunks     = exp_seq;
    s_last.retries    = dup_cnt;
    s_last.crc_err    = crc_err;
    s_last.elapsed_ms = ms;
    s_last.rate_bps   = rate;
    s_last.avg_rssi   = exp_seq ? (rssi_sum / (float)exp_seq) : 0.0f;
    s_last.avg_snr    = exp_seq ? (snr_sum / (float)exp_seq) : 0.0f;
    s_last.crc32      = ~crc;
    s_last.ok         = all_ok;

    printf("XFER_BENCH_RX_DONE ok=%s chunks=%lu/%lu bytes=%lu rate=%.1f B/s (%.2f kbit/s) dup=%lu crc_err=%lu rssi=%.1f snr=%+.1f crc32=0x%08lX ms=%lu\n",
           all_ok ? "1" : "0", (unsigned long)exp_seq, (unsigned long)total_chunks,
           (unsigned long)rx_bytes, rate, rate * 8.0f / 1000.0f,
           (unsigned long)dup_cnt, (unsigned long)crc_err,
           s_last.avg_rssi, s_last.avg_snr, (unsigned long)(~crc), (unsigned long)ms);
    fflush(stdout);
    xfer_rf_exit(&sv);
}

void lora_xfer_handle_cli(char *args) {
    if (!args || strcmp(args, "status") == 0) {
        xfer_print_status();
        return;
    }

    char sub[16] = {0};
    char *rest = NULL;
    char *sp = strchr(args, ' ');
    if (sp) {
        size_t n = (size_t)(sp - args);
        if (n >= sizeof(sub)) n = sizeof(sub) - 1;
        memcpy(sub, args, n);
        rest = sp + 1;
        while (*rest == ' ') rest++;
    } else {
        strncpy(sub, args, sizeof(sub) - 1);
    }

    if (strcmp(sub, "cfg") == 0) {
        if (rest) {
            unsigned long fk = s_cfg.freq_khz;
            int bw = s_cfg.bw, sf = s_cfg.sf, pwr = s_cfg.pwr_dbm;
            int ch = s_cfg.chunk_bytes, ret = s_cfg.max_retries;
            sscanf(rest, "%lu %d %d %d %d %d", &fk, &bw, &sf, &pwr, &ch, &ret);
            if (fk >= 410000UL && fk <= 525000UL) s_cfg.freq_khz = (uint32_t)fk;
            if (bw == 125 || bw == 250 || bw == 500) s_cfg.bw = bw;
            if (sf >= 7 && sf <= 12) s_cfg.sf = sf;
            if (pwr >= 2 && pwr <= 17) s_cfg.pwr_dbm = pwr;
            if (ch >= 16 && ch <= 200) s_cfg.chunk_bytes = ch;
            if (ret >= 1 && ret <= 15) s_cfg.max_retries = ret;
        }
        xfer_print_status();
        return;
    }

    if (!lora_is_initialized()) {
        printf("SX127x not initialized.\r\n");
        return;
    }

    if (strcmp(sub, "ping") == 0 && rest) {
        unsigned dst = 0;
        int cnt = 5;
        if (sscanf(rest, "%u %d", &dst, &cnt) >= 1) {
            xfer_run_ping((uint8_t)dst, cnt);
            return;
        }
    } else if (strcmp(sub, "pong") == 0) {
        unsigned src = 0;
        int tmo = 30;
        if (rest) sscanf(rest, "%u %d", &src, &tmo);
        xfer_run_listen((uint8_t)src, tmo);
        return;
    } else if (strcmp(sub, "listen") == 0) {
        int tmo = 30;
        if (rest) sscanf(rest, "%d", &tmo);
        xfer_run_listen(0, tmo);
        return;
    } else if (strcmp(sub, "text") == 0 && rest) {
        unsigned dst = 0;
        int off = 0;
        if (sscanf(rest, "%u %n", &dst, &off) >= 1 && off > 0 && rest[off] != '\0') {
            xfer_run_text((uint8_t)dst, rest + off);
            return;
        }
    } else if (strcmp(sub, "bench") == 0 && rest) {
        char mode[8] = {0};
        unsigned id = 0, bytes = 3800;
        if (sscanf(rest, "%7s %u %u", mode, &id, &bytes) >= 2) {
            if (strcmp(mode, "tx") == 0) {
                xfer_run_bench_tx((uint8_t)id, bytes);
                return;
            } else if (strcmp(mode, "rx") == 0) {
                xfer_run_bench_rx((uint8_t)id, bytes);
                return;
            }
        }
    }

    xfer_print_status();
}
