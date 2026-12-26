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

#include "subsystems/lora_tdma/mesh.h"
#include "subsystems/lora_tdma/lora_tasks.h"
#include "subsystems/dingrid_adapter/dg_adapter.h"
#include "subsystems/core/diag.h"
#include "subsystems/eco/eco.h"
#include "subsystems/hard/hard.h"
#include "config.h"

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "mesh";

typedef struct {
    uint8_t sender;
    uint8_t seq;
} dedup_entry_t;

static SemaphoreHandle_t s_mesh_mutex        = NULL;
static mesh_state_t      s_state             = MESH_STATE_LISTEN;
static mesh_state_t      s_prev_state        = MESH_STATE_LISTEN;

#define RCMD_QUEUE_DEPTH 4
typedef struct {
    bool    valid;
    uint8_t sender_id;
    char    cmd[LORA_MAX_MSG_LEN + 1];
} pending_cmd_t;
static pending_cmd_t s_rcmd_q[RCMD_QUEUE_DEPTH];
static uint8_t       s_rcmd_head = 0;
static uint8_t       s_rcmd_tail = 0;
static uint8_t           s_node_id           = 1;
static uint8_t           s_master_id         = 0;
static uint8_t           s_my_slot           = 0;
static uint16_t          s_slot_bitmap       = 0;
static uint32_t          s_current_slot      = 0;
static uint8_t           s_tx_seq            = 0;
static uint32_t          s_listen_deadline_ms= 0;
static uint32_t          s_master_seen_ms    = 0;
static bool              s_rf_suspended      = false;

static mesh_peer_t       s_peers[MESH_MAX_PEERS];
static dedup_entry_t     s_dedup[TDMA_DEDUP_SIZE];
static int               s_dedup_head        = 0;

static uint32_t now_ms_u32(void) {
    return (uint32_t)(esp_timer_get_time() / 1000LL);
}

static uint8_t derive_node_id_from_mac(void) {
#if defined(TDMA_NODE_ID_OVERRIDE) && (TDMA_NODE_ID_OVERRIDE >= 1) && (TDMA_NODE_ID_OVERRIDE <= 254)
    return (uint8_t)TDMA_NODE_ID_OVERRIDE;
#else
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    /* FNV-1a mix of 6-byte factory MAC into range 1..254 */
    uint32_t hash = 2166136261UL;
    for (int i = 0; i < 6; i++) {
        hash ^= mac[i];
        hash *= 16777619UL;
    }
    uint8_t id = (uint8_t)((hash % 254U) + 1U);
    return id;
#endif
}

uint8_t mesh_calc_crc8(const packet_handle_t *pkt) {
    uint8_t crc = 0x00;
    const uint8_t *raw = (const uint8_t *)pkt;
    size_t total = sizeof(packet_handle_t) + pkt->payload_len;
    size_t crc_offset = offsetof(packet_handle_t, crc);

    for (size_t i = 0; i < total; i++) {
        if (i == crc_offset) continue;
        crc ^= raw[i];
        for (uint8_t b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x07) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

const char *mesh_state_str(mesh_state_t st) {
    switch (st) {
        case MESH_STATE_LISTEN:    return "LISTEN";
        case MESH_STATE_SYNCED:    return "SYNCED";
        case MESH_STATE_MASTER:    return "MASTER";
        case MESH_STATE_SUSPENDED: return "SUSPENDED";
        default:                   return "UNKNOWN";
    }
}

static bool dedup_check_and_add(uint8_t sender, uint8_t seq) {
    for (int i = 0; i < TDMA_DEDUP_SIZE; i++) {
        if (s_dedup[i].sender == sender && s_dedup[i].seq == seq) {
            return true; /* Duplicate */
        }
    }
    s_dedup[s_dedup_head].sender = sender;
    s_dedup[s_dedup_head].seq    = seq;
    s_dedup_head = (s_dedup_head + 1) % TDMA_DEDUP_SIZE;
    return false;
}

static uint8_t count_active_peers_locked(void) {
    uint8_t c = 0;
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (s_peers[i].active) c++;
    }
    return c;
}

static uint16_t rebuild_bitmap_locked(void) {
    uint16_t bm = 0;
    if (s_state == MESH_STATE_MASTER || s_state == MESH_STATE_SYNCED) {
        if (s_my_slot < TDMA_MAX_SLOTS) bm |= (uint16_t)(1U << s_my_slot);
    }
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (s_peers[i].active && s_peers[i].slot_idx < TDMA_MAX_SLOTS) {
            bm |= (uint16_t)(1U << s_peers[i].slot_idx);
        }
    }
    return bm;
}

/* Pick an unoccupied slave slot (1..TDMA_MAX_SLOTS-1) hashed by node_id to avoid join collisions */
static uint8_t pick_free_slot_locked(uint16_t occupied_bm, uint8_t salt) {
    uint8_t slave_slots = (TDMA_MAX_SLOTS > 1) ? (uint8_t)(TDMA_MAX_SLOTS - 1) : 1;
    uint8_t start = (uint8_t)((s_node_id + salt) % slave_slots);
    for (uint8_t i = 0; i < slave_slots; i++) {
        uint8_t cand = (uint8_t)(1U + ((start + i) % slave_slots));
        if ((occupied_bm & (1U << cand)) == 0) {
            return cand;
        }
    }
    return (uint8_t)(1U + (s_node_id % slave_slots));
}

static void prune_expired_peers_locked(uint32_t now_ms) {
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (s_peers[i].active && (now_ms - s_peers[i].last_seen_ms) > TDMA_PEER_TIMEOUT_MS) {
            ESP_LOGI(TAG, "Peer %u expired (slot %u freed)", s_peers[i].node_id, s_peers[i].slot_idx);
            s_peers[i].active = false;
        }
    }
    s_slot_bitmap = rebuild_bitmap_locked();
}

static void upsert_peer_locked(const packet_handle_t *in, int rssi, float snr, uint32_t now_ms) {
    if (in->id_sender == 0 || in->id_sender == s_node_id) return;

    int idx = -1;
    int free_idx = -1;
    for (int i = 0; i < MESH_MAX_PEERS; i++) {
        if (s_peers[i].active && s_peers[i].node_id == in->id_sender) {
            idx = i;
            break;
        }
        if (!s_peers[i].active && free_idx < 0) {
            free_idx = i;
        }
    }
    if (idx < 0) {
        if (free_idx < 0) {
            /* Evict oldest peer */
            uint32_t oldest_ts = 0xFFFFFFFFUL;
            for (int i = 0; i < MESH_MAX_PEERS; i++) {
                if (s_peers[i].last_seen_ms < oldest_ts) {
                    oldest_ts = s_peers[i].last_seen_ms;
                    free_idx = i;
                }
            }
        }
        idx = free_idx;
        memset(&s_peers[idx], 0, sizeof(mesh_peer_t));
        s_peers[idx].active  = true;
        s_peers[idx].node_id = in->id_sender;
        diag_event_push("mesh", "Discovered peer %u (slot %u)", in->id_sender, in->slot_idx);
    }

    s_peers[idx].slot_idx     = in->slot_idx;
    s_peers[idx].rssi         = (int16_t)rssi;
    s_peers[idx].snr          = snr;
    s_peers[idx].flags        = in->flags;
    s_peers[idx].hops         = (in->id_relay == in->id_sender) ? 1 : 2;
    s_peers[idx].last_seen_ms = now_ms;
    s_peers[idx].rx_count++;

    if (in->type_paket == PKT_TYPE_TELEMETRY && in->payload_len == sizeof(telemetry_payload_t)) {
        telemetry_payload_t pl;
        memcpy(&pl, in->payload, sizeof(pl));
        s_peers[idx].voltage_mv  = pl.voltage_mv;
        s_peers[idx].soc_percent = pl.soc_percent;
        s_peers[idx].eco_mode    = pl.eco_mode;
        s_peers[idx].lat_scaled  = pl.lat_scaled;
        s_peers[idx].lon_scaled  = pl.lon_scaled;
        s_peers[idx].temp_deci_c = pl.temp_deci_c;
        s_peers[idx].sats_used   = pl.sats_used;
    }
}

static void reset_to_listen_locked(void) {
    uint32_t sf_ms = (uint32_t)((TDMA_SLOT_US * TDMA_MAX_SLOTS) / 1000ULL);
    uint32_t jitter_ms = (uint32_t)(s_node_id % TDMA_MAX_SLOTS) * (uint32_t)(TDMA_SLOT_US / 1000ULL);
    s_state              = MESH_STATE_LISTEN;
    s_master_id          = 0;
    s_my_slot            = 0;
    s_listen_deadline_ms = now_ms_u32() + (sf_ms * TDMA_LISTEN_SUPERFRAMES) + jitter_ms;
}

void mesh_init(void) {
    if (s_mesh_mutex == NULL) {
        s_mesh_mutex = xSemaphoreCreateMutex();
    }
    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    memset(s_peers, 0, sizeof(s_peers));
    memset(s_dedup, 0, sizeof(s_dedup));
    s_node_id      = derive_node_id_from_mac();
    s_dedup_head   = 0;
    s_tx_seq       = 0;
    s_rf_suspended = false;
    reset_to_listen_locked();
    xSemaphoreGive(s_mesh_mutex);

    diag_event_push("mesh", "Init NodeID=%u (%d slots, LISTEN)", s_node_id, TDMA_MAX_SLOTS);
    dg_adapter_init(s_node_id);
    ESP_LOGI(TAG, "D-TDMA initialized: NodeID=%u (0x%02X), MaxSlots=%d, listening...",
             s_node_id, s_node_id, TDMA_MAX_SLOTS);
}

void mesh_set_node_id(uint8_t new_id) {
    if (new_id == 0 || new_id == 0xFF || s_mesh_mutex == NULL) return;
    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    s_node_id = new_id;
    memset(s_peers, 0, sizeof(s_peers));
    reset_to_listen_locked();
    xSemaphoreGive(s_mesh_mutex);
    diag_event_push("mesh", "NodeID changed to %u; LISTEN", new_id);
}

void mesh_set_suspended(bool suspended) {
    if (s_mesh_mutex == NULL) return;
    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    s_rf_suspended = suspended;
    if (suspended) {
        if (s_state != MESH_STATE_SUSPENDED) {
            s_prev_state = s_state;
            s_state = MESH_STATE_SUSPENDED;
        }
    } else {
        if (s_state == MESH_STATE_SUSPENDED) {
            reset_to_listen_locked();
        }
    }
    xSemaphoreGive(s_mesh_mutex);
}

/* Returns true if slot timer phase should be resynced to *out_resync_slot */
bool mesh_on_rx_frame(const uint8_t *raw, int len, int rssi, float snr, uint32_t *out_resync_slot) {
    if (raw == NULL || len < (int)sizeof(packet_handle_t) || s_mesh_mutex == NULL) {
        return false;
    }

    const packet_handle_t *in = (const packet_handle_t *)raw;
    size_t expected = sizeof(packet_handle_t) + in->payload_len;
    if ((size_t)len < expected || len > LORA_MAX_FRAME_LEN) {
        diag_inc_counter(DIAG_CNT_SX_CRC_SW);
        return false;
    }

    if (mesh_calc_crc8(in) != in->crc) {
        diag_inc_counter(DIAG_CNT_SX_CRC_SW);
        dg_adapter_on_rx(in->id_sender, rssi, snr, false);
        return false;
    }

    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);

    if (in->id_sender == s_node_id) {
        /* Ignore our own echoed relay */
        xSemaphoreGive(s_mesh_mutex);
        return false;
    }

    diag_inc_counter(DIAG_CNT_SX_RX_OK);
    dg_adapter_on_rx(in->id_sender, rssi, snr, true);
    bool need_resync = false;
    uint32_t now_ms  = now_ms_u32();

    bool is_dup = dedup_check_and_add(in->id_sender, in->num_packet);
    upsert_peer_locked(in, rssi, snr, now_ms);

    uint16_t merged_bm = s_slot_bitmap | in->slot_bitmap;
    if (in->slot_idx < TDMA_MAX_SLOTS) {
        merged_bm |= (uint16_t)(1U << in->slot_idx);
    }

    /* --- 1. Auto-join from LISTEN --- */
    if (s_state == MESH_STATE_LISTEN && in->master_id != 0) {
        s_master_id      = in->master_id;
        s_my_slot        = pick_free_slot_locked(merged_bm, 0);
        s_slot_bitmap    = merged_bm | (uint16_t)(1U << s_my_slot);
        s_state          = MESH_STATE_SYNCED;
        s_master_seen_ms = now_ms;
        need_resync      = true;
        if (out_resync_slot) *out_resync_slot = (uint32_t)((in->slot_idx + 1U) % TDMA_MAX_SLOTS);
        diag_event_push("mesh", "Joined Master %u -> Slot %u", s_master_id, s_my_slot);
        ESP_LOGI(TAG, "Joined cluster (Master=%u) at Slot %u/%d", s_master_id, s_my_slot, TDMA_MAX_SLOTS);
    }
    /* --- 2. Auto-merge when two independent clusters meet --- */
    else if (s_state == MESH_STATE_MASTER && in->master_id != 0 && in->master_id != s_node_id) {
        uint8_t my_cluster_sz = (uint8_t)(count_active_peers_locked() + 1U);
        bool other_wins = (in->cluster_size > my_cluster_sz) ||
                          (in->cluster_size == my_cluster_sz && in->master_id > s_node_id);
        if (other_wins) {
            s_master_id      = in->master_id;
            s_my_slot        = pick_free_slot_locked(merged_bm, 1);
            s_slot_bitmap    = merged_bm | (uint16_t)(1U << s_my_slot);
            s_state          = MESH_STATE_SYNCED;
            s_master_seen_ms = now_ms;
            need_resync      = true;
            if (out_resync_slot) *out_resync_slot = (uint32_t)((in->slot_idx + 1U) % TDMA_MAX_SLOTS);
            diag_inc_counter(DIAG_CNT_MESH_MERGE);
            diag_event_push("mesh", "Cluster merged -> Master %u (Slot %u)", s_master_id, s_my_slot);
            ESP_LOGW(TAG, "AUTO-MERGE: Yielded master to Node %u, moved to Slot %u", s_master_id, s_my_slot);
        }
    }
    /* --- 3. Slave sync, stronger-cluster migration & collision avoidance --- */
    else if (s_state == MESH_STATE_SYNCED && in->master_id != 0) {
        if (in->master_id == s_master_id) {
            s_slot_bitmap = merged_bm | (uint16_t)(1U << s_my_slot);
            if (in->id_sender == s_master_id || in->id_relay == s_master_id) {
                s_master_seen_ms = now_ms;
                need_resync      = true;
                if (out_resync_slot) *out_resync_slot = (uint32_t)((in->slot_idx + 1U) % TDMA_MAX_SLOTS);
            }
        } else {
            uint8_t my_cluster_sz = (uint8_t)(count_active_peers_locked() + 1U);
            bool migrate = (in->cluster_size > my_cluster_sz) ||
                           (in->cluster_size == my_cluster_sz && in->master_id > s_master_id);
            if (migrate) {
                s_master_id      = in->master_id;
                s_my_slot        = pick_free_slot_locked(merged_bm, 2);
                s_slot_bitmap    = merged_bm | (uint16_t)(1U << s_my_slot);
                s_master_seen_ms = now_ms;
                need_resync      = true;
                if (out_resync_slot) *out_resync_slot = (uint32_t)((in->slot_idx + 1U) % TDMA_MAX_SLOTS);
                diag_inc_counter(DIAG_CNT_MESH_MERGE);
                diag_event_push("mesh", "Migrated to Master %u (Slot %u)", s_master_id, s_my_slot);
                ESP_LOGW(TAG, "Migrated to stronger Master %u at Slot %u", s_master_id, s_my_slot);
            }
        }

        /* Slot collision detection: lower node_id immediately re-rolls slot */
        if (in->id_relay == in->id_sender && in->slot_idx == s_my_slot && s_node_id < in->id_sender) {
            uint8_t old_slot = s_my_slot;
            s_my_slot = pick_free_slot_locked(merged_bm | (uint16_t)(1U << old_slot), s_tx_seq + 3);
            s_slot_bitmap = merged_bm | (uint16_t)(1U << s_my_slot);
            diag_inc_counter(DIAG_CNT_MESH_COLLISION);
            diag_event_push("mesh", "Slot %u collision w/%u -> Slot %u", old_slot, in->id_sender, s_my_slot);
            ESP_LOGW(TAG, "Slot %u collision with Node %u; hopped to Slot %u", old_slot, in->id_sender, s_my_slot);
        }
    }

    /* --- 4. Application packet logging & controlled multi-hop relay --- */
    if (!is_dup) {
        if (in->type_paket == PKT_TYPE_MSG) {
            if (in->id_recipient == PKT_ADDR_BROADCAST || in->id_recipient == s_node_id) {
                char msg_txt[LORA_MAX_MSG_LEN + 1];
                size_t copy_len = (in->payload_len < LORA_MAX_MSG_LEN) ? in->payload_len : LORA_MAX_MSG_LEN;
                memcpy(msg_txt, in->payload, copy_len);
                msg_txt[copy_len] = '\0';
                ESP_LOGI(TAG, "MSG from Node %u (via %u, RSSI=%d): %s",
                         in->id_sender, in->id_relay, rssi, msg_txt);
            }
        } else if (in->type_paket == PKT_TYPE_CMD) {
            if (in->id_recipient == PKT_ADDR_BROADCAST || in->id_recipient == s_node_id) {
                char cmd_txt[LORA_MAX_MSG_LEN + 1];
                size_t copy_len = (in->payload_len < LORA_MAX_MSG_LEN) ? in->payload_len : LORA_MAX_MSG_LEN;
                memcpy(cmd_txt, in->payload, copy_len);
                cmd_txt[copy_len] = '\0';
                ESP_LOGI(TAG, "CMD from Node %u (via %u, RSSI=%d): %s",
                         in->id_sender, in->id_relay, rssi, cmd_txt);
                pending_cmd_t *slot = &s_rcmd_q[s_rcmd_head];
                slot->valid     = true;
                slot->sender_id = in->id_sender;
                strncpy(slot->cmd, cmd_txt, sizeof(slot->cmd) - 1);
                slot->cmd[sizeof(slot->cmd) - 1] = '\0';
                s_rcmd_head = (uint8_t)((s_rcmd_head + 1U) % RCMD_QUEUE_DEPTH);
                if (s_rcmd_head == s_rcmd_tail) {
                    s_rcmd_tail = (uint8_t)((s_rcmd_tail + 1U) % RCMD_QUEUE_DEPTH);
                }
            }
        } else if (in->type_paket == PKT_TYPE_CMD_RESP) {
            if (in->id_recipient == PKT_ADDR_BROADCAST || in->id_recipient == s_node_id) {
                char resp_txt[LORA_MAX_MSG_LEN + 1];
                size_t copy_len = (in->payload_len < LORA_MAX_MSG_LEN) ? in->payload_len : LORA_MAX_MSG_LEN;
                memcpy(resp_txt, in->payload, copy_len);
                resp_txt[copy_len] = '\0';
                ESP_LOGI(TAG, "CMD RESP from Node %u (via %u, RSSI=%d SNR=%.1f): %s",
                         in->id_sender, in->id_relay, rssi, snr, resp_txt);
            }
        } else if (in->type_paket == PKT_TYPE_TELEMETRY && in->payload_len == sizeof(telemetry_payload_t)) {
            telemetry_payload_t pl;
            memcpy(&pl, in->payload, sizeof(pl));
            ESP_LOGI(TAG, "RX Node %u [Slot %u, M=%u] #%u | %u mV (%u%%) | T=%.1fC | RSSI=%d SNR=%.1f",
                     in->id_sender, in->slot_idx, in->master_id, in->num_packet,
                     pl.voltage_mv, pl.soc_percent, pl.temp_deci_c * 0.1f, rssi, snr);
        }

        /* Forward frame if TTL > 1 and not exclusively addressed to us.
         * Never let a rival master's telemetry relay starve our own MASTER beacon,
         * and rate-limit telemetry relays to odd superframes so every node always
         * transmits its own telemetry heartbeat at least every other superframe. */
        bool suppress_rival_telem_relay = (in->type_paket == PKT_TYPE_TELEMETRY &&
                                           s_state == MESH_STATE_MASTER &&
                                           in->master_id != s_node_id);
        bool skip_telem_relay_sf = (in->type_paket == PKT_TYPE_TELEMETRY &&
                                    (((s_current_slot / TDMA_MAX_SLOTS) & 1U) == 0U));
        if (in->ttl > 1 && in->id_recipient != s_node_id &&
            !suppress_rival_telem_relay && !skip_telem_relay_sf &&
            (in->type_paket == PKT_TYPE_MSG ||
             in->type_paket == PKT_TYPE_TELEMETRY ||
             in->type_paket == PKT_TYPE_CMD ||
             in->type_paket == PKT_TYPE_CMD_RESP)) {
            uint8_t relay_buf[LORA_MAX_FRAME_LEN];
            memcpy(relay_buf, raw, expected);
            packet_handle_t *rf = (packet_handle_t *)relay_buf;
            rf->ttl      = (uint8_t)(in->ttl - 1U);
            rf->id_relay = s_node_id;
            rf->slot_idx = s_my_slot;
            rf->crc      = mesh_calc_crc8(rf);
            if (lora_tx_queue_push(relay_buf, (uint8_t)expected, LORA_TX_PRIO_RELAY) == 0) {
                diag_inc_counter(DIAG_CNT_MESH_RELAY);
            }
        }
    }

    xSemaphoreGive(s_mesh_mutex);
    return need_resync;
}

static int build_telemetry_frame_locked(uint8_t *out_buf, size_t max_len) {
    size_t total = sizeof(packet_handle_t) + sizeof(telemetry_payload_t);
    if (total > max_len) return -1;

    eco_telemetry_t  eco  = {0};
    hard_telemetry_t hard = {0};
    eco_get_telemetry(&eco);
    hard_get_telemetry(&hard);

    telemetry_payload_t pl = {
        .voltage_mv      = eco.voltage_mv,
        .soc_percent     = (uint8_t)eco.soc_percent,
        .eco_mode        = (uint8_t)eco.mode,
        .lat_scaled      = hard.lat_scaled,
        .lon_scaled      = hard.lon_scaled,
        .temp_deci_c     = hard.ds18b20_online ? hard.ext_temp_deci_c : hard.rtc_temp_deci_c,
        .sats_used       = hard.sats_used,
        .hard_fault_mask = hard.fault_mask
    };

    uint16_t flags = 0;
    if (hard.gps_fix_valid)          flags |= PKT_FLAG_GPS_FIX;
    if (hard.pps_locked)             flags |= PKT_FLAG_PPS_LOCK;
    if (eco.bq_online)               flags |= PKT_FLAG_BQ_ONLINE;
    if (hard.rtc_online)             flags |= PKT_FLAG_RTC_ONLINE;
    if (s_state == MESH_STATE_MASTER) flags |= PKT_FLAG_IS_MASTER;

    packet_handle_t *pkt = (packet_handle_t *)out_buf;
    pkt->id_recipient = PKT_ADDR_BROADCAST;
    pkt->id_sender    = s_node_id;
    pkt->id_relay     = s_node_id;
    pkt->type_paket   = PKT_TYPE_TELEMETRY;
    pkt->ttl          = TDMA_DEFAULT_TTL;
    pkt->slot_idx     = s_my_slot;
    pkt->master_id    = s_master_id;
    pkt->cluster_size = (uint8_t)(count_active_peers_locked() + 1U);
    pkt->slot_bitmap  = rebuild_bitmap_locked();
    pkt->flags        = flags;
    pkt->num_packet   = ++s_tx_seq;
    pkt->payload_len  = sizeof(telemetry_payload_t);
    memcpy(pkt->payload, &pl, sizeof(telemetry_payload_t));
    pkt->crc          = mesh_calc_crc8(pkt);
    return (int)total;
}

/* Returns true if the node should transmit out_tx_buf in this slot */
bool mesh_on_slot_tick(uint32_t current_slot, uint8_t *out_tx_buf, size_t max_len, int *out_tx_len) {
    if (s_mesh_mutex == NULL || out_tx_buf == NULL || out_tx_len == NULL) return false;
    *out_tx_len = 0;

    uint32_t now_ms = now_ms_u32();
    bool do_tx = false;

    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    s_current_slot = current_slot;

    if (s_rf_suspended || s_state == MESH_STATE_SUSPENDED) {
        xSemaphoreGive(s_mesh_mutex);
        return false;
    }

    uint32_t slot_in_sf = current_slot % TDMA_MAX_SLOTS;
    if (slot_in_sf == 0) {
        prune_expired_peers_locked(now_ms);
    }
    if ((s_state == MESH_STATE_MASTER || s_state == MESH_STATE_SYNCED) &&
        slot_in_sf == s_my_slot) {
        dg_adapter_on_superframe(current_slot / TDMA_MAX_SLOTS,
                                 s_node_id,
                                 (uint8_t)(count_active_peers_locked() + 1U),
                                 rebuild_bitmap_locked(),
                                 s_my_slot, 0U, 0U);
    }

    /* Check passive LISTEN timeout -> self-promote to Master (Slot 0) */
    if (s_state == MESH_STATE_LISTEN) {
        if ((int32_t)(now_ms - s_listen_deadline_ms) >= 0) {
            s_state       = MESH_STATE_MASTER;
            s_master_id   = s_node_id;
            s_my_slot     = 0;
            s_slot_bitmap = rebuild_bitmap_locked();
            diag_event_push("mesh", "Elected MASTER (Node %u, Slot 0)", s_node_id);
            ESP_LOGI(TAG, "Channel clear -> Promoted to MASTER (NodeID=%u, Slot 0)", s_node_id);
        }
        xSemaphoreGive(s_mesh_mutex);
        return false;
    }

    /* Check Master timeout for SYNCED slaves -> deterministic failover election */
    if (s_state == MESH_STATE_SYNCED) {
        uint32_t sf_ms = (uint32_t)((TDMA_SLOT_US * TDMA_MAX_SLOTS) / 1000ULL);
        uint32_t master_timeout_ms = sf_ms * TDMA_MASTER_TIMEOUT_SF;
        if ((now_ms - s_master_seen_ms) > master_timeout_ms) {
            /* Lowest-slot surviving peer takes over as Master immediately */
            bool lowest_slot = true;
            for (int i = 0; i < MESH_MAX_PEERS; i++) {
                if (s_peers[i].active && s_peers[i].slot_idx > 0 && s_peers[i].slot_idx < s_my_slot) {
                    lowest_slot = false;
                    break;
                }
            }
            if (lowest_slot || (now_ms - s_master_seen_ms) > (master_timeout_ms + sf_ms)) {
                s_state       = MESH_STATE_MASTER;
                s_master_id   = s_node_id;
                s_my_slot     = 0;
                s_slot_bitmap = rebuild_bitmap_locked();
                diag_event_push("mesh", "Master failover -> I am MASTER (Node %u)", s_node_id);
                ESP_LOGW(TAG, "Master timeout -> Failover promoted Node %u to MASTER (Slot 0)", s_node_id);
            }
        }
    }

    /* Transmit only in our assigned slot */
    if (slot_in_sf == s_my_slot) {
        lora_tx_item_t queued;
        if (lora_tx_queue_pop(&queued) == 0 && queued.len <= max_len) {
            /* Refresh live cluster metadata on queued TX packets */
            packet_handle_t *qp = (packet_handle_t *)queued.frame;
            qp->slot_idx     = s_my_slot;
            qp->master_id    = s_master_id;
            qp->cluster_size = (uint8_t)(count_active_peers_locked() + 1U);
            qp->slot_bitmap  = rebuild_bitmap_locked();
            qp->crc          = mesh_calc_crc8(qp);
            memcpy(out_tx_buf, queued.frame, queued.len);
            *out_tx_len = (int)queued.len;
            do_tx = true;
        } else {
            int len = build_telemetry_frame_locked(out_tx_buf, max_len);
            if (len > 0) {
                *out_tx_len = len;
                do_tx = true;
            }
        }
    }

    xSemaphoreGive(s_mesh_mutex);
    return do_tx;
}

static int mesh_queue_typed_str(uint8_t dest_id, uint8_t pkt_type, const char *text) {
    if (text == NULL || s_mesh_mutex == NULL) return -1;
    size_t tlen = strlen(text);
    if (tlen == 0) return -1;
    if (tlen > LORA_MAX_MSG_LEN) tlen = LORA_MAX_MSG_LEN;

    uint8_t frame[LORA_MAX_FRAME_LEN];
    size_t total = sizeof(packet_handle_t) + tlen;
    if (total > sizeof(frame)) return -1;

    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    packet_handle_t *pkt = (packet_handle_t *)frame;
    pkt->id_recipient = dest_id;
    pkt->id_sender    = s_node_id;
    pkt->id_relay     = s_node_id;
    pkt->type_paket   = pkt_type;
    pkt->ttl          = TDMA_DEFAULT_TTL;
    pkt->slot_idx     = s_my_slot;
    pkt->master_id    = s_master_id;
    pkt->cluster_size = (uint8_t)(count_active_peers_locked() + 1U);
    pkt->slot_bitmap  = rebuild_bitmap_locked();
    pkt->flags        = (s_state == MESH_STATE_MASTER) ? PKT_FLAG_IS_MASTER : 0;
    pkt->num_packet   = ++s_tx_seq;
    pkt->payload_len  = (uint8_t)tlen;
    memcpy(pkt->payload, text, tlen);
    pkt->crc          = mesh_calc_crc8(pkt);
    xSemaphoreGive(s_mesh_mutex);

    return lora_tx_queue_push(frame, (uint8_t)total, LORA_TX_PRIO_MSG);
}

int mesh_queue_text_msg(uint8_t dest_id, const char *text) {
    return mesh_queue_typed_str(dest_id, PKT_TYPE_MSG, text);
}

int mesh_queue_cmd(uint8_t dest_id, const char *cmd_str) {
    return mesh_queue_typed_str(dest_id, PKT_TYPE_CMD, cmd_str);
}

int mesh_queue_cmd_resp(uint8_t dest_id, const char *resp_str) {
    return mesh_queue_typed_str(dest_id, PKT_TYPE_CMD_RESP, resp_str);
}

bool mesh_take_pending_cmd(uint8_t *out_sender, char *out_cmd, size_t max_len) {
    if (s_mesh_mutex == NULL || out_sender == NULL || out_cmd == NULL || max_len == 0) {
        return false;
    }
    bool found = false;
    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    if (s_rcmd_tail != s_rcmd_head && s_rcmd_q[s_rcmd_tail].valid) {
        *out_sender = s_rcmd_q[s_rcmd_tail].sender_id;
        strncpy(out_cmd, s_rcmd_q[s_rcmd_tail].cmd, max_len - 1);
        out_cmd[max_len - 1] = '\0';
        s_rcmd_q[s_rcmd_tail].valid = false;
        s_rcmd_tail = (uint8_t)((s_rcmd_tail + 1U) % RCMD_QUEUE_DEPTH);
        found = true;
    }
    xSemaphoreGive(s_mesh_mutex);
    return found;
}

void mesh_get_status(mesh_status_t *out) {
    if (out == NULL || s_mesh_mutex == NULL) return;
    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    out->state        = s_state;
    out->node_id      = s_node_id;
    out->master_id    = s_master_id;
    out->my_slot      = s_my_slot;
    out->max_slots    = TDMA_MAX_SLOTS;
    out->cluster_size = (uint8_t)(count_active_peers_locked() + 1U);
    out->slot_bitmap  = s_slot_bitmap;
    out->current_slot = s_current_slot;
    out->rf_suspended = s_rf_suspended;
    xSemaphoreGive(s_mesh_mutex);
}

int mesh_get_peers(mesh_peer_t *out, int max_peers) {
    if (out == NULL || max_peers <= 0 || s_mesh_mutex == NULL) return 0;
    int count = 0;
    xSemaphoreTake(s_mesh_mutex, portMAX_DELAY);
    for (int i = 0; i < MESH_MAX_PEERS && count < max_peers; i++) {
        if (s_peers[i].active) {
            out[count++] = s_peers[i];
        }
    }
    xSemaphoreGive(s_mesh_mutex);
    return count;
}
