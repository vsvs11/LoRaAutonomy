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

int prog_cp(int argc, char **argv) {
    int f_verbose = 0, f_noclobber = 0, f_preserve = 0;
    int first = 1;
    while (first < argc && argv[first][0] == '-' && argv[first][1] != '\0') {
        for (const char *p = argv[first] + 1; *p; p++) {
            if (*p == 'v') f_verbose = 1;
            else if (*p == 'n') f_noclobber = 1;
            else if (*p == 'p') f_preserve = 1;
        }
        first++;
    }
    if (argc - first < 2) return 1;
    const char *src = argv[first];
    const char *dst = argv[first + 1];

    if (f_noclobber) {
        laos_stat_t dst_st;
        if (laos_syscall(SYS_STAT, (intptr_t)dst, (intptr_t)&dst_st, 0) == 0) {
            return 0;
        }
    }

    uint16_t mode = 0644;
    if (f_preserve) {
        laos_stat_t st;
        if (laos_syscall(SYS_STAT, (intptr_t)src, (intptr_t)&st, 0) == 0) mode = st.mode;
    }

    intptr_t sfd = laos_syscall(SYS_OPEN, (intptr_t)src, LAOS_O_RDONLY, 0);
    if (sfd < 0) return (int)-sfd;
    intptr_t dfd = laos_syscall(SYS_OPEN, (intptr_t)dst,
                                LAOS_O_WRONLY | LAOS_O_CREAT | LAOS_O_TRUNC, mode);
    if (dfd < 0) { laos_syscall(SYS_CLOSE, sfd, 0, 0); return (int)-dfd; }

    char buf[128];
    intptr_t n;
    while ((n = laos_syscall(SYS_READ, sfd, (intptr_t)buf, sizeof(buf))) > 0) {
        if (laos_syscall(SYS_WRITE, dfd, (intptr_t)buf, n) != n) {
            laos_syscall(SYS_CLOSE, sfd, 0, 0);
            laos_syscall(SYS_CLOSE, dfd, 0, 0);
            return LAOS_ENOSPC;
        }
    }
    laos_syscall(SYS_CLOSE, sfd, 0, 0);
    laos_syscall(SYS_CLOSE, dfd, 0, 0);
    if (f_preserve) laos_syscall(SYS_CHMOD, (intptr_t)dst, (intptr_t)mode, 0);
    if (f_verbose) {
        char msg[128];
        snprintf(msg, sizeof(msg), "'%s' -> '%s'\n", src, dst);
        u_puts(LAOS_STDOUT_FD, msg);
    }
    return 0;
}
