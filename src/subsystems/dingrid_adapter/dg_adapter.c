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
 * Thin adapter bridging LoRaAutonomy firmware <-> standalone DinGrid C99 library.
 */
#include "subsystems/dingrid_adapter/dg_adapter.h"
#include "subsystems/eco/eco.h"
#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/lora_tasks.h"
#include "subsystems/lora_tdma/tdma.h"
#include "drivers/sx127x.h"
#include "config.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static dg_ctx_t          s_dg_ctx;
static bool              s_dg_inited  = false;
static bool              s_dg_enabled = true;
static uint8_t           s_dg_mode    = DG_DEFAULT_MODE;
static SemaphoreHandle_t s_dg_mutex   = NULL;

static const char *mode_str(uint8_t mode) {
    switch (mode) {
        case DG_MODE_OFF:         return "OFF";
        case DG_MODE_SHADOW:      return "SHADOW";
        case DG_MODE_ADAPT_PWR:   return "ADAPT_PWR";
        case DG_MODE_ACTIVE_FULL: return "ACTIVE_FULL";
        default:                  return "UNKNOWN";
    }
}

static dg_schedule_out_t s_last_sched;
static uint32_t          s_rx_ok_sf   = 0;
static uint32_t          s_rx_err_sf  = 0;

static void ensure_mutex(void) {
    if (s_dg_mutex == NULL) {
        s_dg_mutex = xSemaphoreCreateMutex();
    }
}

void dg_adapter_init(uint8_t node_id) {
    ensure_mutex();
    if (s_dg_mutex == NULL) return;
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    dg_init(&s_dg_ctx, node_id);
    s_dg_inited = true;
    s_rx_ok_sf  = 0;
    s_rx_err_sf = 0;
    xSemaphoreGive(s_dg_mutex);
}

void dg_adapter_set_enabled(bool enable) {
    s_dg_enabled = enable;
}

bool dg_adapter_is_enabled(void) {
    return s_dg_enabled;
}

void dg_adapter_reset_weights(void) {
    ensure_mutex();
    if (!s_dg_inited || s_dg_mutex == NULL) return;
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    dg_reset_to_base(&s_dg_ctx);
    xSemaphoreGive(s_dg_mutex);
}

void dg_adapter_on_rx(uint8_t peer_id, int rssi_dbm, float snr_db, bool crc_ok) {
    if (!s_dg_inited || !s_dg_enabled || s_dg_mutex == NULL) return;
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    dg_ingest_channel_sample(&s_dg_ctx, s_dg_ctx.active_ch, (float)rssi_dbm, snr_db, crc_ok);
    if (crc_ok) {
        s_rx_ok_sf++;
        if (peer_id != 0) {
            float phase_us = (float)(now_ms % 3600U) * 1000.0f;
            static float s_ref_phase_us = -1.0f;
            if (s_ref_phase_us < 0.0f) s_ref_phase_us = phase_us;
            float err_us = phase_us - s_ref_phase_us;
            if (err_us > 1800000.0f) err_us -= 3600000.0f;
            if (err_us < -1800000.0f) err_us += 3600000.0f;
            dg_ingest_peer_timing(&s_dg_ctx, peer_id, err_us, now_ms);
        }
    } else {
        s_rx_err_sf++;
    }
    xSemaphoreGive(s_dg_mutex);
}

void dg_adapter_on_superframe(uint32_t superframe_idx,
                              uint8_t node_id,
                              uint8_t cluster_size,
                              uint16_t slot_bitmap,
                              uint8_t current_slot,
                              uint8_t crc_err_delta,
                              uint8_t collision_delta) {
    if (!s_dg_inited || !s_dg_enabled || s_dg_mutex == NULL) return;

    eco_telemetry_t eco = {0};
    eco_get_telemetry(&eco);
    uint8_t q_depth = (uint8_t)lora_tx_queue_count();
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);

    dg_telemetry_in_t in = {
        .now_ms          = now_ms,
        .superframe_idx  = superframe_idx,
        .node_id         = node_id,
        .cluster_size    = cluster_size,
        .eco_mode        = (uint8_t)eco.mode,
        .queue_depth     = q_depth,
        .top_priority    = (q_depth > 0) ? 2U : 0U,
        .soc_percent     = (uint8_t)eco.soc_percent,
        .slot_bitmap     = slot_bitmap,
        .current_slot    = current_slot,
        .current_ch      = s_dg_ctx.active_ch,
        .crc_err_delta   = crc_err_delta,
        .collision_delta = collision_delta
    };

    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    if (s_dg_ctx.stats.schedules_computed > 0U) {
        uint32_t tot = s_rx_ok_sf + s_rx_err_sf;
        float pdr = (tot > 0U) ? ((float)s_rx_ok_sf / (float)tot) : 1.0f;
        float norm_e = (float)(s_last_sched.tx_power_dbm - DG_TX_PWR_MIN_DBM) /
                       (float)(DG_TX_PWR_MAX_DBM - DG_TX_PWR_MIN_DBM);
        float norm_c = (collision_delta > 0U) ? 1.0f : 0.0f;
        dg_online_update(&s_dg_ctx, pdr, norm_e, norm_c, NULL);
    }
    s_rx_ok_sf  = 0;
    s_rx_err_sf = 0;

    dg_compute_schedule(&s_dg_ctx, &in, &s_last_sched);
    dg_schedule_out_t applied = s_last_sched;
    uint8_t cur_mode = s_dg_mode;
    xSemaphoreGive(s_dg_mutex);

    /* Apply active D-FTDMA schedule according to standardized operating mode */
    if (cur_mode >= DG_MODE_ADAPT_PWR && lora_is_initialized()) {
        if (lora_get_tx_power() != applied.tx_power_dbm) {
            tdma_set_tx_power(applied.tx_power_dbm);
        }
        if (lora_get_sf() != applied.sf) {
            tdma_set_sf(applied.sf);
        }
    }
    if (cur_mode == DG_MODE_ACTIVE_FULL && lora_is_initialized()) {
        if (lora_get_freq_hz() != applied.freq_hz) {
            lora_set_freq_hz(applied.freq_hz);
            lora_start_rx_continuous();
        }
    }
}

void dg_adapter_get_stats(dg_stats_t *out) {
    if (!out || !s_dg_inited || s_dg_mutex == NULL) return;
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    dg_get_stats(&s_dg_ctx, out);
    xSemaphoreGive(s_dg_mutex);
}

void dg_adapter_print_status(void) {
    if (!s_dg_inited) {
        mesh_status_t ms;
        mesh_get_status(&ms);
        dg_adapter_init(ms.node_id);
    }
    dg_stats_t st;
    dg_adapter_get_stats(&st);
    printf("\r\n--- DINGRID v%u.%u.%u (weights v%u, CRC32=0x%08lX) ---\r\n",
           DG_API_VERSION_MAJOR, DG_API_VERSION_MINOR, DG_API_VERSION_PATCH,
           DG_WEIGHTS_VERSION, (unsigned long)DG_WEIGHTS_CRC32);
    printf("Mode    : %s | Enabled=%s | CH=%u (%lu Hz) | Slot=%u | SF=%u | Pwr=%d dBm | Guard=%lu us\r\n",
           mode_str(s_dg_mode), s_dg_enabled ? "YES" : "NO",
           st.active_ch, (unsigned long)s_last_sched.freq_hz,
           st.active_slot, s_last_sched.sf, s_last_sched.tx_power_dbm,
           (unsigned long)st.last_guard_us);
    printf("Stats   : sched=%lu | upd=%lu | rb=%lu | sw=%lu | ema_r=%+.3f | drift=%.2f ppm | logs=%u\r\n",
           (unsigned long)st.schedules_computed,
           (unsigned long)st.online_updates,
           (unsigned long)st.rollbacks,
           (unsigned long)st.channel_switches,
           st.ema_reward, st.max_abs_drift_ppm, st.log_count);
}

void dg_adapter_print_logs(int limit) {
    if (!s_dg_inited || s_dg_mutex == NULL) {
        printf("DinGrid not initialized.\r\n");
        return;
    }
    if (limit <= 0 || limit > (int)DG_LOG_RING_SIZE) limit = 16;
    dg_bin_log_t buf[DG_LOG_RING_SIZE];
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    uint16_t n = dg_export_logs(&s_dg_ctx, buf, (uint16_t)limit);
    xSemaphoreGive(s_dg_mutex);
    uint8_t crc = dg_log_crc8(buf, (uint16_t)(n * sizeof(dg_bin_log_t)));
    printf("\r\n--- DINGRID BIN LOG (%u records, 20 B each, CRC8=0x%02X) ---\r\n", n, crc);
    printf("TS_MS      CH SF PWR NOISE SNR  Q SOC CRC COL DRIFT  GUARD_MS\r\n");
    for (uint16_t i = 0; i < n; i++) {
        printf("%-10lu %2u %2u %3d %4d %4.1f %u %3u %3u %3u %+5.1f  %.1f\r\n",
               (unsigned long)buf[i].ts_ms, buf[i].channel_idx, buf[i].sf,
               buf[i].tx_power_dbm, buf[i].rssi_dbm, buf[i].snr_q2 * 0.25f,
               buf[i].queue_depth, buf[i].soc_percent, buf[i].crc_err,
               buf[i].collisions, buf[i].drift_ppm_q10 * 0.1f,
               buf[i].guard_ms_q10 * 0.1f);
    }
}

void dg_adapter_print_hex(int limit) {
    if (!s_dg_inited || s_dg_mutex == NULL) {
        printf("DinGrid not initialized.\r\n");
        return;
    }
    if (limit <= 0 || limit > (int)DG_LOG_RING_SIZE) limit = 16;
    dg_bin_log_t buf[DG_LOG_RING_SIZE];
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    uint16_t n = dg_export_logs(&s_dg_ctx, buf, (uint16_t)limit);
    xSemaphoreGive(s_dg_mutex);
    uint16_t bytes = (uint16_t)(n * sizeof(dg_bin_log_t));
    uint8_t crc = dg_log_crc8(buf, bytes);
    printf("DGHEX n=%u bytes=%u crc8=0x%02X\r\n", n, bytes, crc);
    for (uint16_t i = 0; i < n; i++) {
        const uint8_t *p = (const uint8_t *)&buf[i];
        printf("%02u:", i);
        for (size_t b = 0; b < sizeof(dg_bin_log_t); b++) {
            printf(" %02X", p[b]);
        }
        printf("\r\n");
    }
}

void dg_adapter_print_channels(void) {
    if (!s_dg_inited || s_dg_mutex == NULL) return;
    printf("\r\nCH FREQ_HZ    NOISE  SNR   ERR    PBUSY HEALTH RX_OK/ERR\r\n");
    printf("--------------------------------------------------------\r\n");
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    for (uint8_t c = 0; c < DG_MAX_CHANNELS; c++) {
        const dg_channel_est_t *ch = &s_dg_ctx.channels[c];
        printf("%u%c %-10lu %6.1f %5.1f %6.3f %5.2f %6.3f %lu/%lu\r\n",
               c, (c == s_dg_ctx.active_ch) ? '*' : ' ',
               (unsigned long)ch->freq_hz, ch->ewma_noise_dbm, ch->ewma_snr_db,
               ch->ewma_err_rate, ch->p_busy, ch->health_score,
               (unsigned long)ch->rx_ok, (unsigned long)ch->rx_err);
    }
    xSemaphoreGive(s_dg_mutex);
}

void dg_adapter_print_kalman(void) {
    if (!s_dg_inited || s_dg_mutex == NULL) return;
    uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    int found = 0;
    printf("\r\nPEER OFFSET_US   DRIFT_PPM P00      P11     SAMPLES AGE_MS\r\n");
    printf("----------------------------------------------------------\r\n");
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    for (int i = 0; i < (int)DG_MAX_PEERS; i++) {
        const dg_kalman_peer_t *p = &s_dg_ctx.peers[i];
        if (!p->active) continue;
        printf("%-4u %+10.1f  %+9.2f %-8.1f %-7.2f %-7u %lu\r\n",
               p->node_id, p->x_offset_us, p->x_drift_ppm,
               p->p00, p->p11, p->samples, (unsigned long)(now_ms - p->last_update_ms));
        found++;
    }
    xSemaphoreGive(s_dg_mutex);
    if (!found) printf("(no peers tracked yet)\r\n");
}

void dg_adapter_print_weights(void) {
    if (!s_dg_inited || s_dg_mutex == NULL) return;
    static const char *names[DG_NUM_OUTPUTS] = {"pwr", "sf ", "chw", "grd"};
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    printf("\r\n--- DINGRID POLICY WEIGHTS [4x6 + B] ---\r\n");
    for (uint32_t o = 0; o < DG_NUM_OUTPUTS; o++) {
        printf("o%lu(%s):", (unsigned long)o, names[o]);
        for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
            printf(" %+6.3f", s_dg_ctx.policy.w[o][f]);
        }
        printf(" | b=%+6.3f | y=%+5.2f\r\n",
               s_dg_ctx.policy.b[o], s_dg_ctx.policy.last_outputs[o]);
    }
    printf("last_f :");
    for (uint32_t f = 0; f < DG_NUM_FEATURES; f++) {
        printf(" %6.3f", s_dg_ctx.policy.last_features[f]);
    }
    printf("\r\n");
    xSemaphoreGive(s_dg_mutex);
}

void dg_adapter_handle_cli(char *args) {
    if (args == NULL || strcmp(args, "status") == 0) {
        dg_adapter_print_status();
    } else if (strncmp(args, "logs", 4) == 0) {
        dg_adapter_print_logs((args[4] == ' ') ? atoi(args + 5) : 16);
    } else if (strncmp(args, "hex", 3) == 0) {
        dg_adapter_print_hex((args[3] == ' ') ? atoi(args + 4) : 16);
    } else if (strcmp(args, "ch") == 0) {
        dg_adapter_print_channels();
    } else if (strcmp(args, "kf") == 0) {
        dg_adapter_print_kalman();
    } else if (strcmp(args, "weights") == 0 || strcmp(args, "w") == 0) {
        dg_adapter_print_weights();
    } else if (strcmp(args, "step") == 0) {
        mesh_status_t ms;
        mesh_get_status(&ms);
        dg_adapter_on_superframe(ms.current_slot / TDMA_MAX_SLOTS,
                                 ms.node_id, ms.cluster_size,
                                 ms.slot_bitmap, ms.my_slot, 0U, 0U);
        dg_adapter_print_status();
    } else if (strcmp(args, "reset") == 0) {
        dg_adapter_reset_weights();
        printf("DinGrid weights reset to Pi 5 baseline.\r\n");
    } else if (strcmp(args, "on") == 0) {
        dg_adapter_set_enabled(true);
        printf("DinGrid adapter ENABLED (mode=%s).\r\n", mode_str(s_dg_mode));
    } else if (strcmp(args, "off") == 0) {
        dg_adapter_set_enabled(false);
        s_dg_mode = DG_MODE_OFF;
        printf("DinGrid adapter DISABLED (mode=OFF).\r\n");
    } else if (strncmp(args, "mode ", 5) == 0) {
        const char *m = args + 5;
        if (strcmp(m, "off") == 0)         { s_dg_mode = DG_MODE_OFF;         s_dg_enabled = false; }
        else if (strcmp(m, "shadow") == 0) { s_dg_mode = DG_MODE_SHADOW;      s_dg_enabled = true; }
        else if (strcmp(m, "pwr") == 0)    { s_dg_mode = DG_MODE_ADAPT_PWR;   s_dg_enabled = true; }
        else if (strcmp(m, "full") == 0)   { s_dg_mode = DG_MODE_ACTIVE_FULL; s_dg_enabled = true; }
        else {
            printf("Usage: dg mode <off|shadow|pwr|full>\r\n");
            return;
        }
        printf("DinGrid mode -> %s\r\n", mode_str(s_dg_mode));
    } else if (strncmp(args, "set w ", 6) == 0) {
        unsigned o = 0, f = 0;
        float val = 0.0f;
        if (sscanf(args + 6, "%u %u %f", &o, &f, &val) == 3 &&
            o < DG_NUM_OUTPUTS && f < DG_NUM_FEATURES) {
            if (val < DG_W_MIN) val = DG_W_MIN;
            if (val > DG_W_MAX) val = DG_W_MAX;
            xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
            s_dg_ctx.policy.w[o][f] = val;
            xSemaphoreGive(s_dg_mutex);
            printf("Set w[%u][%u] = %+.4f\r\n", o, f, val);
        } else {
            printf("Usage: dingrid set w <0..3> <0..5> <val>\r\n");
        }
    } else if (strncmp(args, "set b ", 6) == 0) {
        unsigned o = 0;
        float val = 0.0f;
        if (sscanf(args + 6, "%u %f", &o, &val) == 2 && o < DG_NUM_OUTPUTS) {
            if (val < DG_W_MIN) val = DG_W_MIN;
            if (val > DG_W_MAX) val = DG_W_MAX;
            xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
            s_dg_ctx.policy.b[o] = val;
            xSemaphoreGive(s_dg_mutex);
            printf("Set b[%u] = %+.4f\r\n", o, val);
        } else {
            printf("Usage: dingrid set b <0..3> <val>\r\n");
        }
    } else if (strncmp(args, "set ch ", 7) == 0) {
        unsigned c = 0;
        unsigned long hz = 0;
        if (sscanf(args + 7, "%u %lu", &c, &hz) == 2 &&
            c < DG_MAX_CHANNELS && hz >= 410000000UL && hz <= 525000000UL) {
            xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
            s_dg_ctx.channels[c].freq_hz = (uint32_t)hz;
            xSemaphoreGive(s_dg_mutex);
            printf("Set CH%u freq = %lu Hz\r\n", c, hz);
        } else {
            printf("Usage: dingrid set ch <0..3> <freq_hz>\r\n");
        }
    } else {
        printf("Usage: dingrid [status|logs [N]|hex [N]|ch|kf|weights|step|on|off|reset|\r\n"
               "                set w <o> <f> <val>|set b <o> <val>|set ch <c> <hz>]\r\n");
    }
}
