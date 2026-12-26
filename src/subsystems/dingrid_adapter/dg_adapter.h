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
 * Keeps DinGrid 100% hardware- and OS-independent.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "dingrid/dingrid.h"

void dg_adapter_init(uint8_t node_id);
void dg_adapter_set_enabled(bool enable);
bool dg_adapter_is_enabled(void);
void dg_adapter_reset_weights(void);
void dg_adapter_on_rx(uint8_t peer_id, int rssi_dbm, float snr_db, bool crc_ok);
void dg_adapter_on_superframe(uint32_t superframe_idx,
                              uint8_t node_id,
                              uint8_t cluster_size,
                              uint16_t slot_bitmap,
                              uint8_t current_slot,
                              uint8_t crc_err_delta,
                              uint8_t collision_delta);
void dg_adapter_get_stats(dg_stats_t *out);
void dg_adapter_print_status(void);
void dg_adapter_print_logs(int limit);
void dg_adapter_print_hex(int limit);
void dg_adapter_print_channels(void);
void dg_adapter_print_kalman(void);
void dg_adapter_print_weights(void);
void dg_adapter_handle_cli(char *args);
