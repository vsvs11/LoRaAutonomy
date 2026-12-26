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

#include <stdbool.h>
#include <stdint.h>

void     tdma(void *pvParameters);
void     tdma_set_rf_suspend(bool suspend);
bool     tdma_is_rf_suspended(void);
int      tdma_set_tx_power(int dbm);
int      tdma_set_sf(int sf);
void     tdma_set_hopping(bool enable);
bool     tdma_is_hopping(void);
void     tdma_set_freq_khz(uint32_t freq_khz);
uint8_t  tdma_get_hop_channel(void);
uint32_t tdma_get_hop_count(void);
uint32_t tdma_get_current_slot(void);
