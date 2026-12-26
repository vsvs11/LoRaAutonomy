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

int prog_stat(int argc, char **argv) {
    if (argc < 2) return 1;
    laos_stat_t st;
    intptr_t rc = laos_syscall(SYS_STAT, (intptr_t)argv[1], (intptr_t)&st, 0);
    if (rc < 0) {
        char e[96];
        snprintf(e, sizeof(e), "stat: %s: %s\n", argv[1], laos_strerror((int)rc));
        u_puts(LAOS_STDERR_FD, e);
        return (int)-rc;
    }
    char out[128];
    snprintf(out, sizeof(out), "file=%s type=%u mode=%03o uid=%u size=%lu\n",
             argv[1], (unsigned)st.type, (unsigned)st.mode, (unsigned)st.uid, (unsigned long)st.size);
    u_puts(LAOS_STDOUT_FD, out);
    return 0;
}
