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

int prog_hexdump(int argc, char **argv) {
    char buf[512];
    int n = u_read_all(argc, argv, (argc >= 2 ? 1 : -1), buf, sizeof(buf));
    if (n < 0) return -n;
    for (int off = 0; off < n; off += 8) {
        char line[80];
        int p = snprintf(line, sizeof(line), "%04x: ", off);
        for (int i = 0; i < 8 && (off + i) < n; i++) {
            p += snprintf(line + p, sizeof(line) - (size_t)p, "%02x ", (uint8_t)buf[off + i]);
        }
        line[p++] = '\n';
        line[p] = '\0';
        u_puts(LAOS_STDOUT_FD, line);
    }
    return 0;
}
