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
#include "subsystems/lora_tdma/lora_packet.h"

#define LORA_TX_PRIO_URGENT     0
#define LORA_TX_PRIO_MSG        1
#define LORA_TX_PRIO_RELAY      2
#define LORA_TX_PRIO_TELEMETRY  3

typedef struct {
    int     priority; /* Lower value = higher priority */
    uint8_t len;
    uint8_t frame[LORA_MAX_FRAME_LEN];
} lora_tx_item_t;

int  lora_tx_queue_push(const uint8_t *frame, uint8_t len, int priority);
int  lora_tx_queue_pop(lora_tx_item_t *out_item);
int  lora_tx_queue_count(void);
void lora_tx_queue_clear(void);
