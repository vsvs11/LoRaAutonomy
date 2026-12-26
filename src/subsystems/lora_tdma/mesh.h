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
#include <stddef.h>
#include "subsystems/lora_tdma/lora_packet.h"

#define MESH_MAX_PEERS 16

typedef enum {
    MESH_STATE_LISTEN    = 0,  /* Passive channel discovery */
    MESH_STATE_SYNCED    = 1,  /* Synchronized slave in an active cluster */
    MESH_STATE_MASTER    = 2,  /* Cluster timing master (Slot 0) */
    MESH_STATE_SUSPENDED = 3   /* RF suspended by ECO power arbiter */
} mesh_state_t;

typedef struct {
    bool     active;
    uint8_t  node_id;
    uint8_t  slot_idx;
    int16_t  rssi;
    float    snr;
    uint16_t voltage_mv;
    uint8_t  soc_percent;
    uint8_t  eco_mode;
    int16_t  temp_deci_c;
    int32_t  lat_scaled;
    int32_t  lon_scaled;
    uint8_t  sats_used;
    uint8_t  hops;
    uint16_t flags;
    uint32_t rx_count;
    uint32_t last_seen_ms;
} mesh_peer_t;

typedef struct {
    mesh_state_t state;
    uint8_t      node_id;
    uint8_t      master_id;
    uint8_t      my_slot;
    uint8_t      max_slots;
    uint8_t      cluster_size;
    uint16_t     slot_bitmap;
    uint32_t     current_slot;
    bool         rf_suspended;
} mesh_status_t;

void        mesh_init(void);
uint8_t     mesh_calc_crc8(const packet_handle_t *pkt);
const char *mesh_state_str(mesh_state_t st);

void        mesh_set_node_id(uint8_t new_id);
void        mesh_set_suspended(bool suspended);
bool        mesh_on_rx_frame(const uint8_t *raw, int len, int rssi, float snr, uint32_t *out_resync_slot);
bool        mesh_on_slot_tick(uint32_t current_slot, uint8_t *out_tx_buf, size_t max_len, int *out_tx_len);

int         mesh_queue_text_msg(uint8_t dest_id, const char *text);
int         mesh_queue_cmd(uint8_t dest_id, const char *cmd_str);
int         mesh_queue_cmd_resp(uint8_t dest_id, const char *resp_str);
bool        mesh_take_pending_cmd(uint8_t *out_sender, char *out_cmd, size_t max_len);
void        mesh_get_status(mesh_status_t *out);
int         mesh_get_peers(mesh_peer_t *out, int max_peers);
