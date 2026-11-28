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

typedef enum {
    SUBSYS_CORE = 0,
    SUBSYS_TDMA = 1,
    SUBSYS_ECO  = 2,
    SUBSYS_HARD = 3
} subsys_id_t;

#define SUBSYS_MASK_CORE    (1UL << SUBSYS_CORE)
#define SUBSYS_MASK_TDMA    (1UL << SUBSYS_TDMA)
#define SUBSYS_MASK_ECO     (1UL << SUBSYS_ECO)
#define SUBSYS_MASK_HARD    (1UL << SUBSYS_HARD)
#define SUBSYS_MASK_ALL     (SUBSYS_MASK_CORE | SUBSYS_MASK_TDMA | SUBSYS_MASK_ECO | SUBSYS_MASK_HARD)

typedef enum {
    ECO_MODE_NORMAL     = 0,  /* Full operation with smart power-rail arbitration */
    ECO_MODE_POWER_SAVE = 1,  /* Power-saving: GNSS leases blocked, time held by DS3231 */
    ECO_MODE_CRITICAL   = 2   /* Critical battery: RF suspended, GNSS off, BQ hibernate */
} eco_mode_t;

typedef enum {
    ECO_OVERRIDE_AUTO       = 0,
    ECO_OVERRIDE_NORMAL     = 1,
    ECO_OVERRIDE_POWER_SAVE = 2,
    ECO_OVERRIDE_CRITICAL   = 3
} eco_override_t;

typedef enum {
    ECO_RAIL_RF_ACTIVE = 0,   /* Normal RF TDMA operation, GNSS rail OFF */
    ECO_RAIL_GNSS_SYNC = 1,   /* GNSS active on IO33, RF suspended to protect 3.3V LDO */
    ECO_RAIL_LOW_POWER = 2    /* Both high-draw rails OFF (critical battery) */
} eco_rail_state_t;
