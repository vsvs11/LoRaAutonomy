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
#include "esp_system.h"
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
#define XFER_MAGIC_BIT    0xE5U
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

static int popcount8(uint8_t v) {
    int c = 0;
    while (v) { c += (int)(v & 1U); v >>= 1; }
    return c;
}

static uint8_t prbs_byte(uint32_t seq, int idx) {
    uint32_t x = seq * 0x9E3779B1UL + (uint32_t)idx * 0x85EBCA77UL + 0x5A5AU;
    x ^= (x >> 13);
    x *= 0xC2B2AE35UL;
    return (uint8_t)((x >> 16) & 0xFFU);
}

typedef struct {
    uint8_t f0, f1, f2, mc1, mc2, pre;
    int     pwr;
} rf_saved_t;

static void xfer_rf_set_freq_khz(uint32_t freq_khz) {
    uint32_t frf = (uint32_t)(((uint64_t)freq_khz * 1000ULL << 19) / 32000000ULL);
    lora_sleep();
    lora_reg_write(0x06, (uint8_t)((frf >> 16) & 0xFFU));
    lora_reg_write(0x07, (uint8_t)((frf >> 8) & 0xFFU));
    lora_reg_write(0x08, (uint8_t)(frf & 0xFFU));
}

static void xfer_rf_enter(rf_saved_t *sv) {
    sv->f0  = (uint8_t)lora_reg_read(0x06);
    sv->f1  = (uint8_t)lora_reg_read(0x07);
    sv->f2  = (uint8_t)lora_reg_read(0x08);
    sv->mc1 = (uint8_t)lora_reg_read(0x1D);
    sv->mc2 = (uint8_t)lora_reg_read(0x1E);
    sv->pre = (uint8_t)lora_reg_read(0x21);
    sv->pwr = lora_get_tx_power();

    uint8_t mc1 = (s_cfg.bw == 500) ? 0x92U : ((s_cfg.bw == 250) ? 0x82U : 0x72U);
    uint8_t mc2 = (uint8_t)(((s_cfg.sf & 0x0F) << 4) | 0x04U);

    esp_log_level_set("*", ESP_LOG_NONE);
    tdma_set_rf_suspend(true);
    xfer_rf_set_freq_khz(s_cfg.freq_khz);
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

static void xfer_dump_regs(const char *tag) {
    uint8_t op   = (uint8_t)lora_reg_read(0x01);
    uint8_t f0   = (uint8_t)lora_reg_read(0x06);
    uint8_t f1   = (uint8_t)lora_reg_read(0x07);
    uint8_t f2   = (uint8_t)lora_reg_read(0x08);
    uint8_t pa   = (uint8_t)lora_reg_read(0x09);
    uint8_t ocp  = (uint8_t)lora_reg_read(0x0B);
    uint8_t lna  = (uint8_t)lora_reg_read(0x0C);
    uint8_t fptr = (uint8_t)lora_reg_read(0x0D);
    uint8_t ftx  = (uint8_t)lora_reg_read(0x0E);
    uint8_t frx  = (uint8_t)lora_reg_read(0x0F);
    uint8_t fcur = (uint8_t)lora_reg_read(0x10);
    uint8_t irq  = (uint8_t)lora_reg_read(0x12);
    uint8_t nby  = (uint8_t)lora_reg_read(0x13);
    uint8_t mst  = (uint8_t)lora_reg_read(0x18);
    int8_t  snr  = (int8_t)lora_reg_read(0x19);
    uint8_t prss = (uint8_t)lora_reg_read(0x1A);
    uint8_t rss  = (uint8_t)lora_reg_read(0x1B);
    uint8_t mc1  = (uint8_t)lora_reg_read(0x1D);
    uint8_t mc2  = (uint8_t)lora_reg_read(0x1E);
    uint8_t pre  = (uint8_t)lora_reg_read(0x21);
    uint8_t mc3  = (uint8_t)lora_reg_read(0x26);
    uint8_t sw   = (uint8_t)lora_reg_read(0x39);
    uint8_t ver  = (uint8_t)lora_reg_read(0x42);

    uint32_t frf = ((uint32_t)f0 << 16) | ((uint32_t)f1 << 8) | f2;
    uint32_t f_hz = (uint32_t)(((uint64_t)frf * 32000000ULL) >> 19);
    static const char *modes[8] = {"SLEEP","STDBY","FSTX","TX","FSRX","RXCONT","RXSNG","CAD"};
    const char *mstr = modes[op & 0x07U];
    int bw_idx = (mc1 >> 4) & 0x0F;
    const int bw_tab[10] = {7, 10, 15, 20, 31, 41, 62, 125, 250, 500};
    int bw_khz = (bw_idx < 10) ? bw_tab[bw_idx] : -1;

    printf("--- SX127x REGS [%s] (ver=0x%02X) ---\r\n", tag ? tag : "NOW", ver);
    printf("  OpMode=0x%02X (LoRa=%d %s) | Freq=%lu Hz (0x%06lX) | SW=0x%02X\r\n",
           op, (op >> 7) & 1, mstr, (unsigned long)f_hz, (unsigned long)frf, sw);
    printf("  MC1=0x%02X (BW=%d CR=4/%d IH=%d) | MC2=0x%02X (SF%d CRC=%d) | MC3=0x%02X | Pre=%u\r\n",
           mc1, bw_khz, ((mc1 >> 1) & 7) + 4, mc1 & 1, mc2, (mc2 >> 4) & 0xF, (mc2 >> 2) & 1, mc3, pre);
    printf("  PA=0x%02X OCP=0x%02X LNA=0x%02X | FIFO ptr=0x%02X tx=0x%02X rx=0x%02X cur=0x%02X nbytes=%u\r\n",
           pa, ocp, lna, fptr, ftx, frx, fcur, nby);
    printf("  IRQ=0x%02X [TO=%d RXD=%d CRC=%d VHDR=%d TXD=%d CAD=%d] | ModemStat=0x%02X\r\n",
           irq, (irq>>7)&1, (irq>>6)&1, (irq>>5)&1, (irq>>4)&1, (irq>>3)&1, (irq>>2)&1, mst);
    printf("  PktRSSI=%d dBm | InstRSSI=%d dBm | PktSNR=%.2f dB\r\n",
           (int)prss - 164, (int)rss - 164, snr * 0.25f);
    fflush(stdout);
}

static int xfer_sample_noise_dbm(uint32_t freq_khz, int samples) {
    xfer_rf_set_freq_khz(freq_khz);
    lora_start_rx_continuous();
    esp_rom_delay_us(1500);
    int sum = 0;
    for (int i = 0; i < samples; i++) {
        sum += (int)lora_reg_read(0x1B) - 164;
        esp_rom_delay_us(800);
    }
    return sum / (samples > 0 ? samples : 1);
}

static void xfer_run_scan(uint32_t start_khz, uint32_t end_khz, uint32_t step_khz) {
    if (start_khz < 410000U) start_khz = 410000U;
    if (end_khz > 525000U) end_khz = 525000U;
    if (step_khz < 25U) step_khz = 25U;
    if (end_khz <= start_khz) end_khz = start_khz + 1000U;

    rf_saved_t sv;
    xfer_rf_enter(&sv);
    printf("XFER_SCAN %lu..%lu kHz step=%lu kHz (BW%d)\r\n",
           (unsigned long)start_khz, (unsigned long)end_khz, (unsigned long)step_khz, s_cfg.bw);
    int best_dbm = 0;
    uint32_t best_khz = start_khz;
    for (uint32_t f = start_khz; f <= end_khz; f += step_khz) {
        int dbm = xfer_sample_noise_dbm(f, 12);
        if (f == start_khz || dbm < best_dbm) {
            best_dbm = dbm;
            best_khz = f;
        }
        int bar = (dbm + 140) / 2;
        if (bar < 0) bar = 0;
        if (bar > 32) bar = 32;
        char bars[34];
        memset(bars, '#', (size_t)bar);
        bars[bar] = '\0';
        printf("  %lu.%03lu MHz: %4d dBm |%s\r\n",
               (unsigned long)(f / 1000U), (unsigned long)(f % 1000U), dbm, bars);
        vTaskDelay(1);
    }
    printf("XFER_SCAN_BEST: %lu.%03lu MHz (%d dBm)\r\n",
           (unsigned long)(best_khz / 1000U), (unsigned long)(best_khz % 1000U), best_dbm);
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_diag(void) {
    mesh_status_t ms = {0};
    mesh_get_status(&ms);
    printf("\r\n=== LORA XFER FULL DIAGNOSTICS ===\r\n");
    printf("NodeID=%u | Master=%u | Slot=%u/%u | Cluster=%u | Heap=%lu B (min %lu B)\r\n",
           ms.node_id, ms.master_id, ms.my_slot, ms.max_slots, ms.cluster_size,
           (unsigned long)esp_get_free_heap_size(),
           (unsigned long)esp_get_minimum_free_heap_size());
    printf("XferCfg: freq=%lu.%03lu MHz | BW=%d kHz | SF%d | PWR=%d dBm | chunk=%d B | ret=%d\r\n",
           (unsigned long)(s_cfg.freq_khz / 1000U), (unsigned long)(s_cfg.freq_khz % 1000U),
           s_cfg.bw, s_cfg.sf, s_cfg.pwr_dbm, s_cfg.chunk_bytes, s_cfg.max_retries);

    /* Quick SPI read/write loopback check on SyncWord (0x39) while suspended */
    rf_saved_t sv;
    xfer_rf_enter(&sv);
    uint8_t orig_sw = (uint8_t)lora_reg_read(0x39);
    lora_reg_write(0x39, 0xA5U);
    uint8_t rd1 = (uint8_t)lora_reg_read(0x39);
    lora_reg_write(0x39, orig_sw);
    uint8_t rd2 = (uint8_t)lora_reg_read(0x39);
    printf("SPI Check: SyncWord write 0xA5 -> read 0x%02X | restore 0x%02X -> read 0x%02X [%s]\r\n",
           rd1, orig_sw, rd2, (rd1 == 0xA5U && rd2 == orig_sw) ? "OK" : "FAIL");

    const uint32_t freqs[4] = { 433000U, 433125U, 433800U, 434500U };
    printf("Channel Noise Floor (16 samples/ch):\r\n");
    for (int i = 0; i < 4; i++) {
        int dbm = xfer_sample_noise_dbm(freqs[i], 16);
        printf("  %lu.%03lu MHz -> %4d dBm\r\n",
               (unsigned long)(freqs[i] / 1000U), (unsigned long)(freqs[i] % 1000U), dbm);
    }
    xfer_dump_regs("DIAG");
    xfer_rf_exit(&sv);
}

static void xfer_run_bit_tx(uint8_t dst_id, int pkts, int plen) {
    if (pkts < 1) pkts = 1;
    if (pkts > 200) pkts = 200;
    if (plen < 8) plen = 8;
    if (plen > 200) plen = 200;
    uint8_t my_id = xfer_my_id();

    rf_saved_t sv;
    xfer_rf_enter(&sv);
    printf("XFER_BIT_TX_READY id=%u dst=%u pkts=%d len=%d freq=%lu.%03luMHz BW%d/SF%d pwr=%d\n",
           my_id, dst_id, pkts, plen, (unsigned long)(s_cfg.freq_khz / 1000U),
           (unsigned long)(s_cfg.freq_khz % 1000U), s_cfg.bw, s_cfg.sf, s_cfg.pwr_dbm);
    fflush(stdout);

    uint8_t pkt[220];
    int ok = 0, miss = 0;
    float rssi_sum = 0.0f, snr_sum = 0.0f;
    uint8_t ack[16];
    int64_t t0 = esp_timer_get_time();

    for (int seq = 0; seq < pkts; seq++) {
        pkt[0] = XFER_MAGIC_BIT;
        pkt[1] = (uint8_t)(seq & 0xFFU);
        pkt[2] = (uint8_t)plen;
        pkt[3] = my_id;
        pkt[4] = dst_id;
        for (int i = 0; i < plen; i++) {
            pkt[5 + i] = prbs_byte((uint32_t)seq, i);
        }
        lora_send_packet(pkt, 5 + plen);
        lora_start_rx_continuous();

        bool got_ack = false;
        int64_t deadline = esp_timer_get_time() + 260000LL;
        while (esp_timer_get_time() < deadline) {
            int rl = lora_receive_packet(ack, sizeof(ack));
            if (rl == 4 && ack[0] == XFER_MAGIC_ACK && ack[1] == (uint8_t)seq && ack[2] == dst_id && ack[3] == my_id) {
                rssi_sum += (float)lora_packet_rssi();
                snr_sum += lora_packet_snr();
                got_ack = true;
                break;
            }
            vTaskDelay(1);
        }
        if (got_ack) ok++;
        else miss++;
        if ((seq % 5) == 0 || !got_ack) {
            printf("  [bit %02d/%02d] ack=%s\n", seq + 1, pkts, got_ack ? "OK" : "MISS");
            fflush(stdout);
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    int ms = (int)((esp_timer_get_time() - t0) / 1000LL);
    printf("XFER_BIT_TX_DONE ok=%d/%d miss=%d avg_rssi=%.1f avg_snr=%+.1f ms=%d\n",
           ok, pkts, miss, ok ? (rssi_sum / ok) : 0.0f, ok ? (snr_sum / ok) : 0.0f, ms);
    if (miss > pkts / 2) xfer_dump_regs("BIT_TX_FAIL");
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_bit_rx(uint8_t prev_id, int pkts, int plen) {
    if (pkts < 1) pkts = 1;
    if (pkts > 200) pkts = 200;
    if (plen < 8) plen = 8;
    if (plen > 200) plen = 200;
    uint8_t my_id = xfer_my_id();

    rf_saved_t sv;
    xfer_rf_enter(&sv);
    lora_start_rx_continuous();
    printf("XFER_BIT_RX_READY id=%u prev=%u pkts=%d len=%d freq=%lu.%03luMHz BW%d/SF%d\n",
           my_id, prev_id, pkts, plen, (unsigned long)(s_cfg.freq_khz / 1000U),
           (unsigned long)(s_cfg.freq_khz % 1000U), s_cfg.bw, s_cfg.sf);
    fflush(stdout);

    uint8_t rx[255];
    uint8_t ack[4] = { XFER_MAGIC_ACK, 0, my_id, prev_id };
    int ok_pkts = 0, bad_bits = 0, bad_bytes = 0, total_bits = 0, crc_err = 0;
    int rssi_min = 0, rssi_max = -200, rssi_sum = 0;
    float snr_min = 99.0f, snr_max = -99.0f, snr_sum = 0.0f;
    int64_t last_rx = esp_timer_get_time();

    while (ok_pkts + crc_err < pkts) {
        if ((esp_timer_get_time() - last_rx) > 20000000LL) break;
        int rl = lora_receive_packet(rx, sizeof(rx));
        if (rl < 0) {
            crc_err++;
            last_rx = esp_timer_get_time();
            continue;
        }
        if (rl == 0) { vTaskDelay(1); continue; }
        if (rl < 5 || rx[0] != XFER_MAGIC_BIT || rx[3] != prev_id || rx[4] != my_id) continue;
        uint8_t seq = rx[1];
        int p_len = rx[2];
        if (rl != 5 + p_len) continue;
        last_rx = esp_timer_get_time();

        int rssi = lora_packet_rssi();
        float snr = lora_packet_snr();
        if (ok_pkts == 0 || rssi < rssi_min) rssi_min = rssi;
        if (rssi > rssi_max) rssi_max = rssi;
        if (snr < snr_min) snr_min = snr;
        if (snr > snr_max) snr_max = snr;
        rssi_sum += rssi;
        snr_sum += snr;

        int pkt_bad = 0;
        for (int i = 0; i < p_len; i++) {
            uint8_t diff = (uint8_t)(rx[5 + i] ^ prbs_byte((uint32_t)seq, i));
            total_bits += 8;
            if (diff) {
                bad_bytes++;
                bad_bits += popcount8(diff);
                pkt_bad++;
            }
        }
        ok_pkts++;
        ack[1] = seq;
        esp_rom_delay_us(2000);
        lora_send_packet(ack, 4);
        lora_start_rx_continuous();
        if (pkt_bad) {
            printf("  [bit seq=%u] MISMATCH bad_bytes=%d rssi=%d snr=%+.1f\n", seq, pkt_bad, rssi, snr);
            fflush(stdout);
        }
    }

    float ber = (total_bits > 0) ? ((float)bad_bits / (float)total_bits) : 0.0f;
    printf("XFER_BIT_RX_DONE ok=%d/%d crc_err=%d bad_bytes=%d bad_bits=%d/%d (BER=%.2e) RSSI=%d/%d/%d SNR=%.1f/%.1f/%.1f\n",
           ok_pkts, pkts, crc_err, bad_bytes, bad_bits, total_bits, ber,
           ok_pkts ? rssi_min : 0, ok_pkts ? (rssi_sum / ok_pkts) : 0, ok_pkts ? rssi_max : 0,
           ok_pkts ? snr_min : 0.0f, ok_pkts ? (snr_sum / ok_pkts) : 0.0f, ok_pkts ? snr_max : 0.0f);
    if (ok_pkts < pkts) xfer_dump_regs("BIT_RX_INCOMPLETE");
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_print_status(void) {
    printf("\r\n--- LORA XFER CONSOLE & DIAGNOSTICS ---\r\n");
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
    printf("  xfer status | regs | diag\r\n");
    printf("  xfer scan [start_khz=432500] [end_khz=435500] [step_khz=100]\r\n");
    printf("  xfer cfg [freq_khz] [bw=125|250|500] [sf=7..12] [pwr=2..17] [chunk=16..200] [retries=1..15]\r\n");
    printf("  xfer ping <dst_id> [count=5] | xfer pong <src_id> [timeout_s=30]\r\n");
    printf("  xfer text <dst_id> <message...> | xfer listen [timeout_s=30]\r\n");
    printf("  xfer bit <tx|rx> <peer_id> [pkts=20] [len=64]\r\n");
    printf("  xfer bench <tx|rx> <peer_id> [bytes=3800]\r\n");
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
    uint8_t pkt[4] = { XFER_MAGIC_PING, 0, my_id, dst_id };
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
        xfer_dump_regs("PING_FAIL");
    }
    fflush(stdout);
    xfer_rf_exit(&sv);
}

static void xfer_run_text(uint8_t dst_id, const char *msg) {
    uint8_t my_id = xfer_my_id();
    size_t mlen = strlen(msg);
    if (mlen == 0) { printf("Empty message.\r\n"); return; }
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
            ack[0] = XFER_MAGIC_PONG; ack[1] = rx[1]; ack[2] = my_id; ack[3] = rx[2];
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
                    ack[0] = XFER_MAGIC_ACK; ack[1] = my_id; ack[2] = rx[1]; ack[3] = 0U;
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
            pkt[6 + i] = prbs_byte(seq, i);
        }
        crc = xfer_crc32_update(crc, pkt + 6, (size_t)clen);

        bool ack_ok = false;
        for (int tries = 0; tries < s_cfg.max_retries; tries++) {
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

    s_last.valid = true;
    snprintf(s_last.op, sizeof(s_last.op), "bench_tx");
    s_last.bytes = ok_cnt * csz > total_bytes ? total_bytes : ok_cnt * csz;
    s_last.chunks = ok_cnt;
    s_last.retries = retries_sum;
    s_last.crc_err = 0;
    s_last.elapsed_ms = ms;
    s_last.rate_bps = rate;
    s_last.avg_rssi = ok_cnt ? (rssi_sum / (float)ok_cnt) : 0.0f;
    s_last.avg_snr = ok_cnt ? (snr_sum / (float)ok_cnt) : 0.0f;
    s_last.crc32 = ~crc;
    s_last.ok = all_ok;

    printf("XFER_BENCH_TX_DONE ok=%s chunks=%lu/%lu bytes=%lu rate=%.1f B/s (%.2f kbit/s) ret=%lu rssi=%.1f snr=%+.1f crc32=0x%08lX ms=%lu\n",
           all_ok ? "1" : "0", (unsigned long)ok_cnt, (unsigned long)total_chunks,
           (unsigned long)total_bytes, rate, rate * 8.0f / 1000.0f,
           (unsigned long)retries_sum, s_last.avg_rssi, s_last.avg_snr,
           (unsigned long)(~crc), (unsigned long)ms);
    if (!all_ok) xfer_dump_regs("BENCH_TX_FAIL");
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

        ack[1] = pkt[1]; ack[2] = pkt[2];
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

    s_last.valid = true;
    snprintf(s_last.op, sizeof(s_last.op), "bench_rx");
    s_last.bytes = rx_bytes;
    s_last.chunks = exp_seq;
    s_last.retries = dup_cnt;
    s_last.crc_err = crc_err;
    s_last.elapsed_ms = ms;
    s_last.rate_bps = rate;
    s_last.avg_rssi = exp_seq ? (rssi_sum / (float)exp_seq) : 0.0f;
    s_last.avg_snr = exp_seq ? (snr_sum / (float)exp_seq) : 0.0f;
    s_last.crc32 = ~crc;
    s_last.ok = all_ok;

    printf("XFER_BENCH_RX_DONE ok=%s chunks=%lu/%lu bytes=%lu rate=%.1f B/s (%.2f kbit/s) dup=%lu crc_err=%lu rssi=%.1f snr=%+.1f crc32=0x%08lX ms=%lu\n",
           all_ok ? "1" : "0", (unsigned long)exp_seq, (unsigned long)total_chunks,
           (unsigned long)rx_bytes, rate, rate * 8.0f / 1000.0f,
           (unsigned long)dup_cnt, (unsigned long)crc_err,
           s_last.avg_rssi, s_last.avg_snr, (unsigned long)(~crc), (unsigned long)ms);
    if (!all_ok) xfer_dump_regs("BENCH_RX_FAIL");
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

    if (strcmp(sub, "regs") == 0) {
        xfer_dump_regs("LIVE");
        return;
    } else if (strcmp(sub, "diag") == 0) {
        xfer_run_diag();
        return;
    } else if (strcmp(sub, "scan") == 0) {
        unsigned long a = 432500UL, b = 435500UL, st = 100UL;
        if (rest) sscanf(rest, "%lu %lu %lu", &a, &b, &st);
        xfer_run_scan((uint32_t)a, (uint32_t)b, (uint32_t)st);
        return;
    } else if (strcmp(sub, "ping") == 0 && rest) {
        unsigned dst = 0; int cnt = 5;
        if (sscanf(rest, "%u %d", &dst, &cnt) >= 1) {
            xfer_run_ping((uint8_t)dst, cnt);
            return;
        }
    } else if (strcmp(sub, "pong") == 0) {
        unsigned src = 0; int tmo = 30;
        if (rest) sscanf(rest, "%u %d", &src, &tmo);
        xfer_run_listen((uint8_t)src, tmo);
        return;
    } else if (strcmp(sub, "listen") == 0) {
        int tmo = 30;
        if (rest) sscanf(rest, "%d", &tmo);
        xfer_run_listen(0, tmo);
        return;
    } else if (strcmp(sub, "text") == 0 && rest) {
        unsigned dst = 0; int off = 0;
        if (sscanf(rest, "%u %n", &dst, &off) >= 1 && off > 0 && rest[off] != '\0') {
            xfer_run_text((uint8_t)dst, rest + off);
            return;
        }
    } else if (strcmp(sub, "bit") == 0 && rest) {
        char mode[8] = {0};
        unsigned id = 0; int pkts = 20, plen = 64;
        if (sscanf(rest, "%7s %u %d %d", mode, &id, &pkts, &plen) >= 2) {
            if (strcmp(mode, "tx") == 0) { xfer_run_bit_tx((uint8_t)id, pkts, plen); return; }
            if (strcmp(mode, "rx") == 0) { xfer_run_bit_rx((uint8_t)id, pkts, plen); return; }
        }
    } else if (strcmp(sub, "bench") == 0 && rest) {
        char mode[8] = {0};
        unsigned id = 0, bytes = 3800;
        if (sscanf(rest, "%7s %u %u", mode, &id, &bytes) >= 2) {
            if (strcmp(mode, "tx") == 0) { xfer_run_bench_tx((uint8_t)id, bytes); return; }
            if (strcmp(mode, "rx") == 0) { xfer_run_bench_rx((uint8_t)id, bytes); return; }
        }
    }

    xfer_print_status();
}
