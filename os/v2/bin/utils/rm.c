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

int prog_rm(int argc, char **argv) {
    int f_force = 0, f_verbose = 0, f_rec = 0;
    int first = 1;
    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        for (const char *p = argv[first] + 1; *p; p++) {
            if (*p == 'f') f_force = 1;
            else if (*p == 'v') f_verbose = 1;
            else if (*p == 'r' || *p == 'R') f_rec = 1;
        }
        first++;
    }
    if (first >= argc) return f_force ? 0 : 1;
    int exit_rc = 0;
    for (int i = first; i < argc; i++) {
        (void)f_rec;
        intptr_t rc = laos_syscall(SYS_UNLINK, (intptr_t)argv[i], 0, 0);
        if (rc != 0) {
            if (!f_force) {
                char err[96];
                snprintf(err, sizeof(err), "rm: cannot remove '%s': %s\n",
                         argv[i], laos_strerror((int)rc));
                u_puts(LAOS_STDERR_FD, err);
                exit_rc = 1;
            }
        } else if (f_verbose) {
            char msg[96];
            snprintf(msg, sizeof(msg), "removed '%s'\n", argv[i]);
            u_puts(LAOS_STDOUT_FD, msg);
        }
    }
    return exit_rc;
}
