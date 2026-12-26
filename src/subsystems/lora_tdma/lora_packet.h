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

#include <stddef.h>
#include <stdint.h>

#define PKT_TYPE_BEACON     0x01
#define PKT_TYPE_TELEMETRY  0x02
#define PKT_TYPE_MSG        0x03
#define PKT_TYPE_CMD        0x04
#define PKT_TYPE_CMD_RESP   0x05

#define PKT_ADDR_BROADCAST  0xFF

#define PKT_FLAG_GPS_FIX    (1U << 0)
#define PKT_FLAG_PPS_LOCK   (1U << 1)
#define PKT_FLAG_BQ_ONLINE  (1U << 2)
#define PKT_FLAG_RTC_ONLINE (1U << 3)
#define PKT_FLAG_IS_MASTER  (1U << 4)

#define LORA_MAX_FRAME_LEN  128
#define LORA_MAX_MSG_LEN    80

typedef struct __attribute__((packed)) {
    uint16_t voltage_mv;
    uint8_t  soc_percent;
    uint8_t  eco_mode;
    int32_t  lat_scaled;       /* Decimal degrees * 1e6 */
    int32_t  lon_scaled;       /* Decimal degrees * 1e6 */
    int16_t  temp_deci_c;      /* 0.1 C resolution */
    uint8_t  sats_used;
    uint8_t  hard_fault_mask;
} telemetry_payload_t;         /* 16 bytes */

typedef struct __attribute__((packed)) {
    uint8_t  id_recipient;     /* Destination node ID (0xFF = broadcast) */
    uint8_t  id_sender;        /* Originating node ID (1..254) */
    uint8_t  id_relay;         /* Last-hop transmitter ID */
    uint8_t  type_paket;       /* PKT_TYPE_* */
    uint8_t  ttl;              /* Remaining hop count (1..4) */
    uint8_t  slot_idx;         /* Transmitter TDMA slot (0..15) */
    uint8_t  master_id;        /* Active cluster master ID */
    uint8_t  cluster_size;     /* Active node count known to sender */
    uint16_t slot_bitmap;      /* Occupied slot bitmask (bits 0..15) */
    uint16_t flags;            /* PKT_FLAG_* */
    uint8_t  num_packet;       /* Monotonic per-sender sequence number */
    uint8_t  crc;              /* SW CRC-8 (poly 0x07) over header + payload */
    uint8_t  payload_len;      /* Payload byte count */
    uint8_t  payload[];
} packet_handle_t;             /* 15-byte header + payload */
