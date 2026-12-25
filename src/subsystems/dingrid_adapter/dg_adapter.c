/*
 * Thin adapter bridging LoRaAutonomy firmware <-> standalone DinGrid C99 library.
 */
#include "subsystems/dingrid_adapter/dg_adapter.h"
#include "subsystems/eco/eco.h"
#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/lora_tasks.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <stdio.h>

static dg_ctx_t          s_dg_ctx;
static bool              s_dg_inited  = false;
static bool              s_dg_enabled = true;
static SemaphoreHandle_t s_dg_mutex   = NULL;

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
            /* Track relative arrival phase modulo 3600 ms superframe for Kalman drift */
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
    /* Update online policy with previous superframe link outcome */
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
    xSemaphoreGive(s_dg_mutex);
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
    printf("Enabled : %s | CH=%u (%lu Hz) | Slot=%u | SF=%u | Pwr=%d dBm | Guard=%lu us\r\n",
           s_dg_enabled ? "YES" : "NO",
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

void dg_adapter_print_logs(void) {
    if (!s_dg_inited || s_dg_mutex == NULL) {
        printf("DinGrid not initialized.\r\n");
        return;
    }
    dg_bin_log_t buf[16];
    xSemaphoreTake(s_dg_mutex, portMAX_DELAY);
    uint16_t n = dg_export_logs(&s_dg_ctx, buf, 16);
    xSemaphoreGive(s_dg_mutex);
    uint8_t crc = dg_log_crc8(buf, (uint16_t)(n * sizeof(dg_bin_log_t)));
    printf("\r\n--- DINGRID BIN LOG (%u records, 20 B each, CRC8=0x%02X) ---\r\n", n, crc);
    printf("TS_MS      CH SF PWR RSSI SNR  Q SOC CRC COL DRIFT  GUARD_MS\r\n");
    for (uint16_t i = 0; i < n; i++) {
        printf("%-10lu %2u %2u %3d %4d %4.1f %u %3u %3u %3u %+5.1f  %.1f\r\n",
               (unsigned long)buf[i].ts_ms, buf[i].channel_idx, buf[i].sf,
               buf[i].tx_power_dbm, buf[i].rssi_dbm, buf[i].snr_q2 * 0.25f,
               buf[i].queue_depth, buf[i].soc_percent, buf[i].crc_err,
               buf[i].collisions, buf[i].drift_ppm_q10 * 0.1f,
               buf[i].guard_ms_q10 * 0.1f);
    }
}
