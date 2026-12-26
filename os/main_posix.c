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

#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <time.h>
#include "laos_sh.h"

static uint64_t posix_tick_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

int main(void) {
    laos_hal_t hal = { .tick_ms = posix_tick_ms };
    laos_sys_t sys;
    laos_sh_init(&sys, &hal);

    printf("LAOS v1.0 (Portable C99 Microkernel OS) — type 'help' or 'exit'\n");
    char line[256];
    while (sys.running) {
        laos_sh_prompt(&sys);
        if (!fgets(line, sizeof(line), stdin)) break;
        laos_sh_exec(&sys, line);
    }
    return 0;
}
