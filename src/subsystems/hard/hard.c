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

#include "subsystems/hard/hard.h"
#include "subsystems/core/watchdog.h"
#include "subsystems/core/diag.h"
#include "config.h"
#include "drivers/i2c_bus.h"
#include "drivers/ds3231.h"
#include "drivers/atgm336h.h"
#include "drivers/ds18b20.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "subsys_hard";

static SemaphoreHandle_t s_hard_mutex       = NULL;
static hard_telemetry_t  s_telem            = {0};
static bool              s_gps_powered      = false;
static int64_t           s_last_rtc_sync_ms = 0;

static void ensure_mutex(void) {
    if (s_hard_mutex == NULL) {
        s_hard_mutex = xSemaphoreCreateMutex();
    }
}

static uint64_t rtc_to_unix_approx(const ds3231_time_t *t) {
    if (t->year < 2020 || t->month < 1 || t->month > 12 || t->date < 1 || t->date > 31) {
        return 0;
    }
    static const uint16_t mdays[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
    uint32_t y = t->year;
    uint32_t days = (y - 1970) * 365 + ((y - 1969) / 4) - ((y - 1901) / 100) + ((y - 1601) / 400);
    days += mdays[t->month - 1];
    if ((((y % 4 == 0) && (y % 100 != 0)) || (y % 400 == 0)) && t->month > 2) {
        days++;
    }
    days += (t->date - 1);
    return (uint64_t)days * 86400ULL + (uint64_t)t->hours * 3600ULL +
           (uint64_t)t->minutes * 60ULL + (uint64_t)t->seconds;
}

/* Clamp high-current peripheral MOSFET gates OFF before bus initialization */
void hard_early_clamp_rails(void) {
    /* Temporary skip while isolating which rail clamp triggers BOD */
    return;
#if 0
    uint64_t mask = 0;
#if defined(ATGM_PWR_MOSFET_NUM) && (ATGM_PWR_MOSFET_NUM >= 0)
    mask |= (1ULL << ATGM_PWR_MOSFET_NUM);
#endif
#if defined(SX_PWR_MOSFET_NUM) && (SX_PWR_MOSFET_NUM >= 0)
    mask |= (1ULL << SX_PWR_MOSFET_NUM);
#endif
#if defined(SD_PWR_MOSFET_NUM) && (SD_PWR_MOSFET_NUM >= 0)
    mask |= (1ULL << SD_PWR_MOSFET_NUM);
#endif
    if (mask != 0) {
        gpio_config_t conf = {
            .pin_bit_mask = mask,
            .mode         = GPIO_MODE_OUTPUT,
            .pull_up_en   = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type    = GPIO_INTR_DISABLE
        };
        gpio_config(&conf);
#if defined(ATGM_PWR_MOSFET_NUM) && (ATGM_PWR_MOSFET_NUM >= 0)
        gpio_set_level(ATGM_PWR_MOSFET_NUM, 1);
#endif
#if defined(SX_PWR_MOSFET_NUM) && (SX_PWR_MOSFET_NUM >= 0)
        gpio_set_level(SX_PWR_MOSFET_NUM, 1);
#endif
#if defined(SD_PWR_MOSFET_NUM) && (SD_PWR_MOSFET_NUM >= 0)
        gpio_set_level(SD_PWR_MOSFET_NUM, 1);
#endif
    }
#endif
}

int hard_set_gps_power(bool enable) {
    ensure_mutex();
    if (s_hard_mutex == NULL) return -1;

    xSemaphoreTake(s_hard_mutex, portMAX_DELAY);
    if (enable == s_gps_powered) {
        xSemaphoreGive(s_hard_mutex);
        return 0;
    }

    if (enable) {
#if defined(ATGM_PWR_MOSFET_NUM) && (ATGM_PWR_MOSFET_NUM >= 0)
        gpio_set_level(ATGM_PWR_MOSFET_NUM, ATGM_PWR_ACTIVE_LEVEL);
        vTaskDelay(pdMS_TO_TICKS(150));
#endif
        atgm_config_t gps_cfg = {
            .baud_rate      = 9600,
            .nav_mode       = ATGM_MODE_GPS_GLONASS,
            .update_rate_hz = 1,
            .pps_gpio       = ATGM_PPS_NUM,
            .pps_led_gpio   = -1
        };
        if (atgm_init(&gps_cfg) == 1) {
            s_gps_powered = true;
            s_telem.gps_powered = true;
            s_telem.fault_mask &= (uint8_t)(~HARD_FAULT_GPS);
            diag_event_push("hard", "GNSS rail ON (IO%d)", ATGM_PWR_MOSFET_NUM);
            ESP_LOGI(TAG, "ATGM336H powered ON (MOSFET IO%d)", ATGM_PWR_MOSFET_NUM);
        } else {
#if defined(ATGM_PWR_MOSFET_NUM) && (ATGM_PWR_MOSFET_NUM >= 0)
            gpio_set_level(ATGM_PWR_MOSFET_NUM, !ATGM_PWR_ACTIVE_LEVEL);
#endif
            s_telem.fault_mask |= HARD_FAULT_GPS;
            ESP_LOGE(TAG, "ATGM336H initialization failed; rail clamped OFF");
        }
    } else {
        atgm_close();
#if defined(ATGM_PWR_MOSFET_NUM) && (ATGM_PWR_MOSFET_NUM >= 0)
        gpio_set_level(ATGM_PWR_MOSFET_NUM, !ATGM_PWR_ACTIVE_LEVEL);
#endif
        s_gps_powered = false;
        s_telem.gps_powered   = false;
        s_telem.gps_fix_valid = false;
        s_telem.pps_locked    = false;
        diag_event_push("hard", "GNSS rail OFF");
        ESP_LOGI(TAG, "ATGM336H powered OFF");
    }

    xSemaphoreGive(s_hard_mutex);
    return 0;
}

bool hard_get_gps_power(void) {
    ensure_mutex();
    if (s_hard_mutex == NULL) return false;
    xSemaphoreTake(s_hard_mutex, portMAX_DELAY);
    bool st = s_gps_powered;
    xSemaphoreGive(s_hard_mutex);
    return st;
}

bool hard_get_telemetry(hard_telemetry_t *out) {
    if (out == NULL) return false;
    ensure_mutex();
    if (s_hard_mutex == NULL) return false;

    xSemaphoreTake(s_hard_mutex, portMAX_DELAY);
    *out = s_telem;
    xSemaphoreGive(s_hard_mutex);
    return true;
}

int hard_set_rtc_time(const ds3231_time_t *t) {
    if (t == NULL) return -1;
    ensure_mutex();
    if (s_hard_mutex == NULL) return -1;

    if (ds3231_set_time(t) != 1) {
        return -1;
    }

    xSemaphoreTake(s_hard_mutex, portMAX_DELAY);
    s_telem.rtc_time = *t;
    s_telem.unix_time_sec = rtc_to_unix_approx(t);
    s_telem.fault_mask &= (uint8_t)(~HARD_FAULT_RTC_OSF);
    s_last_rtc_sync_ms = esp_timer_get_time() / 1000LL;
    xSemaphoreGive(s_hard_mutex);

    diag_event_push("hard", "RTC set %04u-%02u-%02u %02u:%02u:%02u",
                    t->year, t->month, t->date, t->hours, t->minutes, t->seconds);
    return 0;
}

int64_t hard_get_last_rtc_sync_ms(void) {
    ensure_mutex();
    if (s_hard_mutex == NULL) return 0;
    xSemaphoreTake(s_hard_mutex, portMAX_DELAY);
    int64_t ts = s_last_rtc_sync_ms;
    xSemaphoreGive(s_hard_mutex);
    return ts;
}

void hard_task(void *pvParameters) {
    (void)pvParameters;

    ensure_mutex();
    watchdog_register(WDT_BIT_HARD);

    memset(&s_telem, 0, sizeof(s_telem));
    s_telem.ext_temp_deci_c = -9990;

    if (i2c_bus_init() != 0) {
        s_telem.fault_mask |= HARD_FAULT_I2C;
        ESP_LOGE(TAG, "I2C bus initialization failed");
    }

    ds3231_config_t rtc_cfg = {
        .enable_32khz = false,
        .enable_sqw   = false,
        .sqw_rate     = 0
    };
    if (ds3231_init(&rtc_cfg) == 1) {
        s_telem.rtc_online = true;
        if (ds3231_lost_power()) {
            s_telem.fault_mask |= HARD_FAULT_RTC_OSF;
            ESP_LOGW(TAG, "DS3231 OSF set; use 'gps sync' or 'rtc set' to calibrate");
        }
        ESP_LOGI(TAG, "DS3231 online, die temp=%.2f C", ds3231_temperature());
    } else {
        s_telem.fault_mask |= HARD_FAULT_RTC;
        ESP_LOGW(TAG, "DS3231 not responding on I2C0");
    }

#if (DS18B20_PIN >= 0)
    ds18b20_init();
    s_telem.ds18b20_online = ds18b20_reset();
    if (!s_telem.ds18b20_online) {
        s_telem.fault_mask |= HARD_FAULT_TEMP;
        ESP_LOGW(TAG, "DS18B20 not detected on GPIO %d", DS18B20_PIN);
    }
#else
    s_telem.ds18b20_online = false;
#endif

    /* Keep GNSS rail OFF at boot; ECO power arbiter schedules GNSS sync leases */
    hard_early_clamp_rails();
#if defined(ECO_GNSS_BOOT_ENABLE) && (ECO_GNSS_BOOT_ENABLE == 1)
    hard_set_gps_power(true);
#endif

    uint32_t tick = 0;

    for (;;) {
        watchdog_report(WDT_BIT_HARD);

        ds3231_time_t now_rtc = {0};
        bool rtc_ok = (s_telem.rtc_online && ds3231_get_time(&now_rtc) == 1);
        float rtc_t = s_telem.rtc_online ? ds3231_temperature() : 0.0f;

        atgm_data_t nav = {0};
        atgm_pps_t  pps = {0};
        bool gps_fix = false;
        bool pps_ok  = false;

        if (hard_get_gps_power()) {
            gps_fix = atgm_get_data(&nav);
            pps_ok  = atgm_get_pps(&pps);

            int64_t now_ms = esp_timer_get_time() / 1000LL;
            if (s_telem.rtc_online && gps_fix && nav.unix_epoch > 0 &&
                (s_last_rtc_sync_ms == 0 ||
                 (now_ms - s_last_rtc_sync_ms) > ((int64_t)HARD_RTC_RESYNC_SEC * 1000LL))) {
                ds3231_time_t sync_t = {
                    .seconds = nav.utc.second,
                    .minutes = nav.utc.minute,
                    .hours   = nav.utc.hour,
                    .day     = 1,
                    .date    = nav.utc.day,
                    .month   = nav.utc.month,
                    .year    = nav.utc.year
                };
                if (hard_set_rtc_time(&sync_t) == 0) {
                    ESP_LOGI(TAG, "DS3231 synced to GNSS UTC %04u-%02u-%02u %02u:%02u:%02u",
                             sync_t.year, sync_t.month, sync_t.date,
                             sync_t.hours, sync_t.minutes, sync_t.seconds);
                }
            }
        }

        float ext_t = -999.0f;
        bool update_ext_t = false;
        if (s_telem.ds18b20_online && (tick % 5 == 0)) {
            ext_t = ds18b20_read_temp();
            update_ext_t = true;
        }

        xSemaphoreTake(s_hard_mutex, portMAX_DELAY);
        if (rtc_ok) {
            s_telem.rtc_time        = now_rtc;
            s_telem.rtc_temp_deci_c = (int16_t)(rtc_t * 10.0f);
            if (!ds3231_lost_power()) {
                s_telem.fault_mask &= (uint8_t)(~HARD_FAULT_RTC_OSF);
            }
        }

        s_telem.gps_fix_valid = gps_fix;
        s_telem.pps_locked    = pps_ok;
        s_telem.pps_drift_ppm = pps.drift_ppm;
        if (gps_fix) {
            s_telem.lat_scaled    = nav.lat_scaled;
            s_telem.lon_scaled    = nav.lon_scaled;
            s_telem.alt_cm        = nav.alt_cm;
            s_telem.sats_used     = nav.sats_used;
            s_telem.unix_time_sec = nav.unix_epoch;
        } else if (rtc_ok) {
            s_telem.unix_time_sec = rtc_to_unix_approx(&now_rtc);
        }

        if (update_ext_t) {
            if (ext_t > -100.0f) {
                s_telem.ext_temp_deci_c = (int16_t)(ext_t * 10.0f);
                s_telem.fault_mask &= (uint8_t)(~HARD_FAULT_TEMP);
            } else {
                s_telem.fault_mask |= HARD_FAULT_TEMP;
            }
        }
        xSemaphoreGive(s_hard_mutex);

        tick++;
        vTaskDelay(pdMS_TO_TICKS(HARD_POLL_PERIOD_MS));
    }
}
