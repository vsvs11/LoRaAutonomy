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

#include "util_common.h"
#include <ctype.h>

int prog_upper(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[128];
    intptr_t n;
    while ((n = laos_syscall(SYS_READ, LAOS_STDIN_FD, (intptr_t)buf, sizeof(buf))) > 0) {
        for (intptr_t i = 0; i < n; i++) buf[i] = (char)toupper((unsigned char)buf[i]);
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
    }
    return 0;
}
