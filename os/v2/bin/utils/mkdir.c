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

int prog_mkdir(int argc, char **argv) {
    int f_parents = 0, f_verbose = 0;
    int first = 1;
    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        for (const char *p = argv[first] + 1; *p; p++) {
            if (*p == 'p') f_parents = 1;
            else if (*p == 'v') f_verbose = 1;
        }
        first++;
    }
    if (first >= argc) return 1;
    int exit_rc = 0;
    for (int i = first; i < argc; i++) {
        char path[64];
        strncpy(path, argv[i], sizeof(path) - 1U);
        path[sizeof(path) - 1U] = '\0';
        if (f_parents) {
            for (char *p = path + 1; *p; p++) {
                if (*p == '/') {
                    *p = '\0';
                    laos_stat_t st;
                    if (laos_syscall(SYS_STAT, (intptr_t)path, (intptr_t)&st, 0) != 0) {
                        if (laos_syscall(SYS_MKDIR, (intptr_t)path, 0755, 0) == 0 && f_verbose) {
                            char msg[96];
                            snprintf(msg, sizeof(msg), "mkdir: created directory '%s'\n", path);
                            u_puts(LAOS_STDOUT_FD, msg);
                        }
                    }
                    *p = '/';
                }
            }
        }
        laos_stat_t st;
        if (f_parents && laos_syscall(SYS_STAT, (intptr_t)path, (intptr_t)&st, 0) == 0) {
            continue;
        }
        intptr_t rc = laos_syscall(SYS_MKDIR, (intptr_t)path, 0755, 0);
        if (rc != 0) {
            exit_rc = (int)-rc;
        } else if (f_verbose) {
            char msg[96];
            snprintf(msg, sizeof(msg), "mkdir: created directory '%s'\n", path);
            u_puts(LAOS_STDOUT_FD, msg);
        }
    }
    return exit_rc;
}
