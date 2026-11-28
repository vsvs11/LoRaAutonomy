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

#include "subsystems/lora_tdma/lora_tasks.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <string.h>

#define MAX_TX_QUEUE 12

static lora_tx_item_t    s_queue[MAX_TX_QUEUE];
static int               s_count = 0;
static SemaphoreHandle_t s_mutex = NULL;

static void ensure_mutex(void) {
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
    }
}

int lora_tx_queue_push(const uint8_t *frame, uint8_t len, int priority) {
    if (frame == NULL || len == 0 || len > LORA_MAX_FRAME_LEN) {
        return -1;
    }
    ensure_mutex();
    if (s_mutex == NULL) return -1;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_count >= MAX_TX_QUEUE) {
        xSemaphoreGive(s_mutex);
        return -1;
    }

    int pos = s_count;
    while (pos > 0 && priority < s_queue[pos - 1].priority) {
        s_queue[pos] = s_queue[pos - 1];
        pos--;
    }
    s_queue[pos].priority = priority;
    s_queue[pos].len      = len;
    memcpy(s_queue[pos].frame, frame, len);
    s_count++;

    xSemaphoreGive(s_mutex);
    return 0;
}

int lora_tx_queue_pop(lora_tx_item_t *out_item) {
    if (out_item == NULL) return -1;
    ensure_mutex();
    if (s_mutex == NULL) return -1;

    xSemaphoreTake(s_mutex, portMAX_DELAY);
    if (s_count <= 0) {
        xSemaphoreGive(s_mutex);
        return -1;
    }

    *out_item = s_queue[0];
    for (int i = 1; i < s_count; i++) {
        s_queue[i - 1] = s_queue[i];
    }
    s_count--;

    xSemaphoreGive(s_mutex);
    return 0;
}

int lora_tx_queue_count(void) {
    ensure_mutex();
    if (s_mutex == NULL) return 0;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    int c = s_count;
    xSemaphoreGive(s_mutex);
    return c;
}

void lora_tx_queue_clear(void) {
    ensure_mutex();
    if (s_mutex == NULL) return;
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_count = 0;
    xSemaphoreGive(s_mutex);
}
