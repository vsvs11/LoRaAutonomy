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

bool    ds18b20_reset(void);
void    ds18b20_write_bit(uint8_t bit);
uint8_t ds18b20_read_bit(void);
void    ds18b20_write_byte(uint8_t data);
uint8_t ds18b20_read_byte(void);
float   ds18b20_read_temp(void);
int     ds18b20_init(void);
