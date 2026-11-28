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

#include "subsystems/core/diag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/portmacro.h"
#include "esp_system.h"
#include "esp_timer.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static portMUX_TYPE    s_diag_lock = portMUX_INITIALIZER_UNLOCKED;
static diag_event_t    s_events[DIAG_EVENT_MAX];
static int             s_evt_head  = 0;
static int             s_evt_count = 0;
static diag_counters_t s_cnt       = {0};

void diag_init(void) {
    portENTER_CRITICAL(&s_diag_lock);
    memset(s_events, 0, sizeof(s_events));
    memset(&s_cnt, 0, sizeof(s_cnt));
    s_evt_head  = 0;
    s_evt_count = 0;
    portEXIT_CRITICAL(&s_diag_lock);

    diag_event_push("boot", "Reset reason: %s", diag_reset_reason_str());
}

const char *diag_reset_reason_str(void) {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:   return "POWERON";
        case ESP_RST_EXT:       return "EXT_PIN";
        case ESP_RST_SW:        return "SW_RESET";
        case ESP_RST_PANIC:     return "PANIC";
        case ESP_RST_INT_WDT:   return "INT_WDT";
        case ESP_RST_TASK_WDT:  return "TASK_WDT";
        case ESP_RST_WDT:       return "OTHER_WDT";
        case ESP_RST_DEEPSLEEP: return "DEEPSLEEP";
        case ESP_RST_BROWNOUT:  return "BROWNOUT";
        case ESP_RST_SDIO:      return "SDIO";
        default:                return "UNKNOWN";
    }
}

void diag_event_push(const char *tag, const char *fmt, ...) {
    diag_event_t ev;
    ev.uptime_ms = (uint32_t)(esp_timer_get_time() / 1000LL);
    strncpy(ev.tag, tag ? tag : "sys", sizeof(ev.tag) - 1);
    ev.tag[sizeof(ev.tag) - 1] = '\0';

    va_list args;
    va_start(args, fmt);
    vsnprintf(ev.msg, sizeof(ev.msg), fmt ? fmt : "", args);
    va_end(args);

    portENTER_CRITICAL(&s_diag_lock);
    s_events[s_evt_head] = ev;
    s_evt_head = (s_evt_head + 1) % DIAG_EVENT_MAX;
    if (s_evt_count < DIAG_EVENT_MAX) {
        s_evt_count++;
    }
    portEXIT_CRITICAL(&s_diag_lock);
}

int diag_get_events(diag_event_t *out, int max_events) {
    if (out == NULL || max_events <= 0) return 0;

    portENTER_CRITICAL(&s_diag_lock);
    int to_copy = (s_evt_count < max_events) ? s_evt_count : max_events;
    int start = (s_evt_head - to_copy + DIAG_EVENT_MAX) % DIAG_EVENT_MAX;
    for (int i = 0; i < to_copy; i++) {
        out[i] = s_events[(start + i) % DIAG_EVENT_MAX];
    }
    portEXIT_CRITICAL(&s_diag_lock);
    return to_copy;
}

void diag_inc_counter(diag_counter_id_t id) {
    portENTER_CRITICAL(&s_diag_lock);
    switch (id) {
        case DIAG_CNT_I2C_ERR:        s_cnt.i2c_errors++; break;
        case DIAG_CNT_SX_TX_OK:       s_cnt.sx_tx_ok++; break;
        case DIAG_CNT_SX_TX_ERR:      s_cnt.sx_tx_err++; break;
        case DIAG_CNT_SX_RX_OK:       s_cnt.sx_rx_ok++; break;
        case DIAG_CNT_SX_CRC_HW:      s_cnt.sx_crc_hw_err++; break;
        case DIAG_CNT_SX_CRC_SW:      s_cnt.sx_crc_sw_err++; break;
        case DIAG_CNT_MESH_COLLISION: s_cnt.mesh_collisions++; break;
        case DIAG_CNT_MESH_MERGE:     s_cnt.mesh_merges++; break;
        case DIAG_CNT_MESH_RELAY:     s_cnt.mesh_relays++; break;
        case DIAG_CNT_GNSS_LEASE:     s_cnt.gnss_leases++; break;
        case DIAG_CNT_ECO_TRANSITION: s_cnt.eco_transitions++; break;
        case DIAG_CNT_WDT_TIMEOUT:    s_cnt.wdt_timeouts++; break;
        default: break;
    }
    portEXIT_CRITICAL(&s_diag_lock);
}

void diag_get_counters(diag_counters_t *out) {
    if (out == NULL) return;
    portENTER_CRITICAL(&s_diag_lock);
    *out = s_cnt;
    portEXIT_CRITICAL(&s_diag_lock);
}
