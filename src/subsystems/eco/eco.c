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

#include "subsystems/eco/eco.h"
#include "subsystems/core/watchdog.h"
#include "subsystems/core/diag.h"
#include "subsystems/hard/hard.h"
#include "subsystems/lora_tdma/tdma.h"
#include "config.h"
#include "drivers/i2c_bus.h"
#include "drivers/bq27441_g1.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "subsys_eco";

static SemaphoreHandle_t s_eco_mutex         = NULL;
static SemaphoreHandle_t s_bq_mutex          = NULL;
static bq27441_dev_t     s_bq_dev;
static eco_telemetry_t   s_telem             = {0};
static eco_override_t    s_override          = ECO_OVERRIDE_AUTO;

/* Power-rail arbiter state */
static bool              s_gnss_lease_active = false;
static bool              s_gnss_sync_req     = false;
static bool              s_gnss_manual_hold  = false;
static int64_t           s_lease_start_ms    = 0;
static int64_t           s_last_periodic_ms  = 0;

static void ensure_mutexes(void) {
    if (s_eco_mutex == NULL) s_eco_mutex = xSemaphoreCreateMutex();
    if (s_bq_mutex  == NULL) s_bq_mutex  = xSemaphoreCreateMutex();
}

static int bq_hal_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len, void *ctx) {
    (void)ctx;
    return i2c_bus_write(addr, reg, data, len);
}

static int bq_hal_i2c_read(uint8_t addr, uint8_t reg, uint8_t *data, size_t len, void *ctx) {
    (void)ctx;
    return i2c_bus_read(addr, reg, data, len);
}

static void bq_hal_delay_ms(uint32_t ms, void *ctx) {
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static void bq_hal_lock(void *ctx) {
    (void)ctx;
    if (s_bq_mutex != NULL) xSemaphoreTake(s_bq_mutex, portMAX_DELAY);
}

static void bq_hal_unlock(void *ctx) {
    (void)ctx;
    if (s_bq_mutex != NULL) xSemaphoreGive(s_bq_mutex);
}

const char *eco_mode_str(eco_mode_t mode) {
    switch (mode) {
        case ECO_MODE_NORMAL:     return "NORMAL";
        case ECO_MODE_POWER_SAVE: return "POWER_SAVE";
        case ECO_MODE_CRITICAL:   return "CRITICAL";
        default:                  return "UNKNOWN";
    }
}

const char *eco_rail_str(eco_rail_state_t rail) {
    switch (rail) {
        case ECO_RAIL_RF_ACTIVE: return "RF_ACTIVE";
        case ECO_RAIL_GNSS_SYNC: return "GNSS_SYNC";
        case ECO_RAIL_LOW_POWER: return "LOW_POWER";
        default:                 return "UNKNOWN";
    }
}

static eco_mode_t evaluate_mode_auto(eco_mode_t current, uint16_t soc, uint16_t mv) {
    if (soc <= ECO_CRIT_ENTER_SOC || mv <= ECO_CRIT_ENTER_MV) {
        return ECO_MODE_CRITICAL;
    }

    switch (current) {
        case ECO_MODE_CRITICAL:
            if (soc >= ECO_CRIT_EXIT_SOC && mv >= ECO_CRIT_EXIT_MV) {
                return ECO_MODE_POWER_SAVE;
            }
            return ECO_MODE_CRITICAL;

        case ECO_MODE_POWER_SAVE:
            if (soc >= ECO_SAVE_EXIT_SOC && mv >= ECO_SAVE_EXIT_MV) {
                return ECO_MODE_NORMAL;
            }
            return ECO_MODE_POWER_SAVE;

        case ECO_MODE_NORMAL:
        default:
            if (soc <= ECO_SAVE_ENTER_SOC || mv <= ECO_SAVE_ENTER_MV) {
                return ECO_MODE_POWER_SAVE;
            }
            return ECO_MODE_NORMAL;
    }
}

/*
 * Mutual-exclusion rail arbiter: guarantees GNSS and LoRa TX never spike
 * simultaneously on the v1.0.0 3.3V LDO, eliminating brownout reboots.
 */
static void run_rail_arbiter(eco_mode_t mode, int64_t now_ms) {
    /* 1. Critical mode: shut down both high-current rails cleanly */
    if (mode == ECO_MODE_CRITICAL) {
        if (s_gnss_lease_active) {
            hard_set_gps_power(false);
            s_gnss_lease_active = false;
            s_gnss_sync_req = false;
            s_gnss_manual_hold = false;
        }
        if (!tdma_is_rf_suspended()) {
            tdma_set_rf_suspend(true);
        }
        if (s_telem.bq_online) {
            bq27441_set_hibernate(&s_bq_dev, true);
        }
        xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
        s_telem.rail_state        = ECO_RAIL_LOW_POWER;
        s_telem.gnss_lease_active = false;
        xSemaphoreGive(s_eco_mutex);
        return;
    }

    /* 2. Power-save mode: block GNSS leases, keep LoRa RF alive */
    if (mode == ECO_MODE_POWER_SAVE) {
        if (s_gnss_lease_active) {
            hard_set_gps_power(false);
            vTaskDelay(pdMS_TO_TICKS(ECO_RAIL_SETTLE_MS));
            s_gnss_lease_active = false;
            s_gnss_sync_req = false;
            s_gnss_manual_hold = false;
        }
        if (tdma_is_rf_suspended()) {
            tdma_set_rf_suspend(false);
        }
        xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
        s_telem.rail_state        = ECO_RAIL_RF_ACTIVE;
        s_telem.gnss_lease_active = false;
        xSemaphoreGive(s_eco_mutex);
        return;
    }

    /* 3. Normal mode: arbitrate periodic/requested GNSS sync leases vs RF */
    if (s_gnss_lease_active) {
        bool timed_out = ((now_ms - s_lease_start_ms) >= ((int64_t)ECO_GNSS_LEASE_MAX_SEC * 1000LL));
        bool synced    = (hard_get_last_rtc_sync_ms() > s_lease_start_ms);

        if (!s_gnss_manual_hold && (synced || timed_out)) {
            hard_set_gps_power(false);
            vTaskDelay(pdMS_TO_TICKS(ECO_RAIL_SETTLE_MS));
            s_gnss_lease_active = false;
            s_gnss_sync_req     = false;
            s_last_periodic_ms  = now_ms;

            if (tdma_is_rf_suspended()) {
                tdma_set_rf_suspend(false);
            }
            diag_event_push("eco", "GNSS lease ended (%s); RF resumed",
                            synced ? "RTC synced" : "timeout");
            ESP_LOGI(TAG, "GNSS lease released (%s); RF resumed",
                     synced ? "RTC synced" : "timeout");
        }
    } else {
        bool periodic_due = ((now_ms - s_last_periodic_ms) >= ((int64_t)ECO_GNSS_SYNC_INTERVAL_SEC * 1000LL));

        if (s_gnss_manual_hold || s_gnss_sync_req || periodic_due) {
#if (ECO_GNSS_RF_COEXIST_ALLOW == 0)
            /* Suspend RF cleanly and let 3.3V LDO settle before enabling IO33 MOSFET */
            if (!tdma_is_rf_suspended()) {
                tdma_set_rf_suspend(true);
                vTaskDelay(pdMS_TO_TICKS(ECO_RAIL_SETTLE_MS));
            }
#endif
            hard_set_gps_power(true);
            s_gnss_lease_active = true;
            s_lease_start_ms    = now_ms;
            s_gnss_sync_req     = false;
            diag_inc_counter(DIAG_CNT_GNSS_LEASE);
            diag_event_push("eco", "GNSS lease granted (max %ds)", ECO_GNSS_LEASE_MAX_SEC);
            ESP_LOGI(TAG, "GNSS lease granted (RF %s)",
                     (ECO_GNSS_RF_COEXIST_ALLOW == 0) ? "suspended" : "coexist");
        } else {
            if (tdma_is_rf_suspended()) {
                tdma_set_rf_suspend(false);
            }
        }
    }

    xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
    s_telem.gnss_lease_active = s_gnss_lease_active;
    s_telem.rail_state = s_gnss_lease_active ? ECO_RAIL_GNSS_SYNC : ECO_RAIL_RF_ACTIVE;
    xSemaphoreGive(s_eco_mutex);
}

bool eco_get_telemetry(eco_telemetry_t *out) {
    if (out == NULL) return false;
    ensure_mutexes();
    if (s_eco_mutex == NULL) return false;

    xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
    *out = s_telem;
    xSemaphoreGive(s_eco_mutex);
    return true;
}

eco_mode_t eco_get_mode(void) {
    ensure_mutexes();
    if (s_eco_mutex == NULL) return ECO_MODE_NORMAL;
    xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
    eco_mode_t m = s_telem.mode;
    xSemaphoreGive(s_eco_mutex);
    return m;
}

void eco_set_override(eco_override_t ov) {
    ensure_mutexes();
    if (s_eco_mutex == NULL) return;
    xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
    s_override = ov;
    xSemaphoreGive(s_eco_mutex);
    diag_event_push("eco", "Override set to %d", (int)ov);
}

eco_override_t eco_get_override(void) {
    ensure_mutexes();
    if (s_eco_mutex == NULL) return ECO_OVERRIDE_AUTO;
    xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
    eco_override_t ov = s_override;
    xSemaphoreGive(s_eco_mutex);
    return ov;
}

void eco_request_gnss_sync(void) {
    s_gnss_sync_req = true;
}

void eco_set_manual_gnss(bool enable) {
    s_gnss_manual_hold = enable;
    if (!enable && s_gnss_lease_active) {
        s_lease_start_ms = 0; /* Expire active lease on next arbiter cycle */
    }
}

void eco_task(void *pvParameters) {
    (void)pvParameters;

    ensure_mutexes();
    watchdog_register(WDT_BIT_ECO);

    memset(&s_telem, 0, sizeof(s_telem));
    s_telem.mode       = ECO_MODE_NORMAL;
    s_telem.rail_state = ECO_RAIL_RF_ACTIVE;
    s_last_periodic_ms = esp_timer_get_time() / 1000LL;

    i2c_bus_init();

    const bq27441_hal_t hal = {
        .i2c_write = bq_hal_i2c_write,
        .i2c_read  = bq_hal_i2c_read,
        .delay_ms  = bq_hal_delay_ms,
        .lock      = bq_hal_lock,
        .unlock    = bq_hal_unlock,
        .user_ctx  = NULL
    };

    const bq27441_battery_cfg_t bat_cfg = {
        .design_capacity_mah  = ECO_BAT_CAP_MAH,
        .design_energy_mwh    = ECO_BAT_ENERGY_MWH,
        .terminate_voltage_mv = ECO_BAT_TERM_MV,
        .taper_current_ma     = ECO_BAT_TAPER_MA
    };

    bq27441_status_t st = bq27441_init(&s_bq_dev, &hal, &bat_cfg, false);
    if (st == BQ27441_OK) {
        s_telem.bq_online = true;
        ESP_LOGI(TAG, "BQ27441-G1 online (%u mAh profile)", ECO_BAT_CAP_MAH);
    } else {
        s_telem.bq_online = false;
        ESP_LOGW(TAG, "BQ27441-G1 not found (err=%d); bench fallback active", (int)st);
    }

    uint32_t log_div = 0;

    for (;;) {
        watchdog_report(WDT_BIT_ECO);
        int64_t now_ms = esp_timer_get_time() / 1000LL;

        eco_mode_t prev_mode;
        eco_mode_t next_mode;
        eco_override_t ov = eco_get_override();

        xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
        prev_mode = s_telem.mode;
        xSemaphoreGive(s_eco_mutex);

        next_mode = prev_mode;

        if (s_telem.bq_online) {
            bq27441_telemetry_t raw = {0};
            if (bq27441_read_telemetry(&s_bq_dev, &raw) == BQ27441_OK) {
                xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
                s_telem.voltage_mv        = raw.voltage_mv;
                s_telem.current_avg_ma    = raw.current_avg_ma;
                s_telem.power_avg_mw      = raw.power_avg_mw;
                s_telem.soc_percent       = raw.soc_percent;
                s_telem.rem_capacity_mah  = raw.rem_capacity_mah;
                s_telem.full_capacity_mah = raw.full_capacity_mah;
                s_telem.temp_bat_deci_c   = raw.temp_battery_deci_c;
                s_telem.soh_percent       = raw.soh_percent;
                s_telem.bq_flags          = raw.flags;
                xSemaphoreGive(s_eco_mutex);

                next_mode = evaluate_mode_auto(prev_mode, raw.soc_percent, raw.voltage_mv);

                if ((log_div++ % 15) == 0) {
                    ESP_LOGI(TAG, "BAT: %u mV | %d mA | SoC=%u%% | Mode=%s | Rail=%s",
                             raw.voltage_mv, raw.current_avg_ma, raw.soc_percent,
                             eco_mode_str(next_mode), eco_rail_str(s_telem.rail_state));
                }
            }
        } else {
            next_mode = ECO_MODE_NORMAL;
        }

        /* Apply CLI policy override if active */
        if (ov == ECO_OVERRIDE_NORMAL)     next_mode = ECO_MODE_NORMAL;
        else if (ov == ECO_OVERRIDE_POWER_SAVE) next_mode = ECO_MODE_POWER_SAVE;
        else if (ov == ECO_OVERRIDE_CRITICAL)   next_mode = ECO_MODE_CRITICAL;

        if (next_mode != prev_mode) {
            diag_inc_counter(DIAG_CNT_ECO_TRANSITION);
            diag_event_push("eco", "Mode %s -> %s", eco_mode_str(prev_mode), eco_mode_str(next_mode));
            ESP_LOGW(TAG, "Power mode transition: %s -> %s",
                     eco_mode_str(prev_mode), eco_mode_str(next_mode));

            if (prev_mode == ECO_MODE_CRITICAL && s_telem.bq_online) {
                bq27441_set_hibernate(&s_bq_dev, false);
            }
            xSemaphoreTake(s_eco_mutex, portMAX_DELAY);
            s_telem.mode = next_mode;
            xSemaphoreGive(s_eco_mutex);
        }

        run_rail_arbiter(next_mode, now_ms);
        vTaskDelay(pdMS_TO_TICKS(ECO_POLL_PERIOD_MS));
    }
}
