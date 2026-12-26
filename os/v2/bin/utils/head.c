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

int prog_head(int argc, char **argv) {
    int limit = 10, path_idx = 1;
    if (argc >= 3 && strcmp(argv[1], "-n") == 0) {
        limit = atoi(argv[2]);
        path_idx = 3;
    }
    char buf[512];
    int n = u_read_all(argc, argv, (path_idx < argc ? path_idx : -1), buf, sizeof(buf));
    if (n < 0) return -n;
    int lines = 0;
    for (int i = 0; i < n && lines < limit; i++) {
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)&buf[i], 1);
        if (buf[i] == '\n') lines++;
    }
    return 0;
}
