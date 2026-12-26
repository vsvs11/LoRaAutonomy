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

int prog_grep(int argc, char **argv) {
    if (argc < 2) return 1;
    const char *pat = argv[1];
    char buf[512];
    int n = u_read_all(argc, argv, 2, buf, sizeof(buf));
    if (n < 0) return -n;
    int matched = 0;
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        if (strstr(p, pat)) {
            u_puts(LAOS_STDOUT_FD, p);
            u_puts(LAOS_STDOUT_FD, "\n");
            matched = 1;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return matched ? 0 : 1;
}
