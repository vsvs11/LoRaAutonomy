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
#include <stddef.h>
#include <stdbool.h>

int      i2c_bus_init(void);
void     i2c_bus_lock(void);
void     i2c_bus_unlock(void);
bool     i2c_bus_probe(uint8_t addr);
int      i2c_bus_write(uint8_t addr, uint8_t reg, const uint8_t *data, size_t len);
int      i2c_bus_read(uint8_t addr, uint8_t reg, uint8_t *data, size_t len);
uint32_t i2c_bus_get_err_count(void);
