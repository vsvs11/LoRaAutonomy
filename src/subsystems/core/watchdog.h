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

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <stdint.h>

#define WDT_BIT_CORE    (1UL << 0)
#define WDT_BIT_TDMA    (1UL << 1)
#define WDT_BIT_ECO     (1UL << 2)
#define WDT_BIT_HARD    (1UL << 3)

int         watchdog_init(void);
void        watchdog_register(EventBits_t task_bit);
void        watchdog_unregister(EventBits_t task_bit);
void        watchdog_report(EventBits_t task_bit);
EventBits_t watchdog_get_mask(void);
uint32_t    watchdog_get_age_ms(uint8_t bit_index);
void        watchdog(void *pvParameters);
