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
#include "subsystems.h"

typedef struct {
    bool             bq_online;
    eco_mode_t       mode;
    eco_rail_state_t rail_state;
    bool             gnss_lease_active;
    uint16_t         voltage_mv;
    int16_t          current_avg_ma;
    int16_t          power_avg_mw;
    uint16_t         soc_percent;
    uint16_t         rem_capacity_mah;
    uint16_t         full_capacity_mah;
    int16_t          temp_bat_deci_c;
    uint8_t          soh_percent;
    uint16_t         bq_flags;
} eco_telemetry_t;

bool           eco_get_telemetry(eco_telemetry_t *out);
eco_mode_t     eco_get_mode(void);
void           eco_set_override(eco_override_t ov);
eco_override_t eco_get_override(void);
void           eco_request_gnss_sync(void);
void           eco_set_manual_gnss(bool enable);
const char    *eco_mode_str(eco_mode_t mode);
const char    *eco_rail_str(eco_rail_state_t rail);
void           eco_task(void *pvParameters);
