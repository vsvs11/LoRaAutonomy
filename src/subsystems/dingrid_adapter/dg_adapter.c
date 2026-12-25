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
    if (crc_ok && peer_id != 0) {
        /* Timing offset hook ready for DIO0/1PPS timestamp capture */
        dg_ingest_peer_timing(&s_dg_ctx, peer_id, 0.0f, now_ms);
    }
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
    printf("Enabled : %s | CH=%u | Slot=%u | Guard=%lu us\r\n",
           s_dg_enabled ? "YES" : "NO",
           st.active_ch, st.active_slot, (unsigned long)st.last_guard_us);
    printf("Stats   : sched=%lu | upd=%lu | rb=%lu | sw=%lu | ema_r=%+.3f | drift=%.2f ppm | logs=%u\r\n",
           (unsigned long)st.schedules_computed,
           (unsigned long)st.online_updates,
           (unsigned long)st.rollbacks,
           (unsigned long)st.channel_switches,
           st.ema_reward, st.max_abs_drift_ppm, st.log_count);
}
