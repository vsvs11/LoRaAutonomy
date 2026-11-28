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
#include <stddef.h>

#define DIAG_EVENT_MAX          24
#define DIAG_EVENT_MSG_LEN      64
#define DIAG_EVENT_TAG_LEN      12

typedef struct {
    uint32_t uptime_ms;
    char     tag[DIAG_EVENT_TAG_LEN];
    char     msg[DIAG_EVENT_MSG_LEN];
} diag_event_t;

typedef struct {
    uint32_t i2c_errors;
    uint32_t sx_tx_ok;
    uint32_t sx_tx_err;
    uint32_t sx_rx_ok;
    uint32_t sx_crc_hw_err;
    uint32_t sx_crc_sw_err;
    uint32_t mesh_collisions;
    uint32_t mesh_merges;
    uint32_t mesh_relays;
    uint32_t gnss_leases;
    uint32_t eco_transitions;
    uint32_t wdt_timeouts;
} diag_counters_t;

typedef enum {
    DIAG_CNT_I2C_ERR = 0,
    DIAG_CNT_SX_TX_OK,
    DIAG_CNT_SX_TX_ERR,
    DIAG_CNT_SX_RX_OK,
    DIAG_CNT_SX_CRC_HW,
    DIAG_CNT_SX_CRC_SW,
    DIAG_CNT_MESH_COLLISION,
    DIAG_CNT_MESH_MERGE,
    DIAG_CNT_MESH_RELAY,
    DIAG_CNT_GNSS_LEASE,
    DIAG_CNT_ECO_TRANSITION,
    DIAG_CNT_WDT_TIMEOUT
} diag_counter_id_t;

void        diag_init(void);
const char *diag_reset_reason_str(void);
void        diag_event_push(const char *tag, const char *fmt, ...);
int         diag_get_events(diag_event_t *out, int max_events);
void        diag_inc_counter(diag_counter_id_t id);
void        diag_get_counters(diag_counters_t *out);
