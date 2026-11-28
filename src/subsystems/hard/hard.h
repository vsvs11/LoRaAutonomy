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

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "drivers/ds3231.h"

#define HARD_FAULT_I2C      (1U << 0)
#define HARD_FAULT_RTC      (1U << 1)
#define HARD_FAULT_GPS      (1U << 2)
#define HARD_FAULT_TEMP     (1U << 3)
#define HARD_FAULT_RTC_OSF  (1U << 4)

typedef struct {
    bool          rtc_online;
    bool          gps_powered;
    bool          gps_fix_valid;
    bool          pps_locked;
    bool          ds18b20_online;

    int32_t       lat_scaled;       /* Decimal degrees * 1e6 */
    int32_t       lon_scaled;       /* Decimal degrees * 1e6 */
    int32_t       alt_cm;
    uint8_t       sats_used;
    float         pps_drift_ppm;

    uint64_t      unix_time_sec;    /* UTC epoch from GNSS or DS3231 fallback */
    ds3231_time_t rtc_time;

    int16_t       ext_temp_deci_c;  /* DS18B20 temperature in 0.1 C (-9990 if absent) */
    int16_t       rtc_temp_deci_c;  /* DS3231 die temperature in 0.1 C */

    uint8_t       fault_mask;       /* Bitmask of HARD_FAULT_* flags */
} hard_telemetry_t;

void    hard_early_clamp_rails(void);
int     hard_set_gps_power(bool enable);
bool    hard_get_gps_power(void);
bool    hard_get_telemetry(hard_telemetry_t *out);
int     hard_set_rtc_time(const ds3231_time_t *t);
int64_t hard_get_last_rtc_sync_ms(void);
void    hard_task(void *pvParameters);
