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

#ifndef LAOS_UTIL_COMMON_H
#define LAOS_UTIL_COMMON_H

#include "laos/syscall.h"
#include "laos/errno.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static inline void u_puts(int fd, const char *s) {
    laos_syscall(SYS_WRITE, fd, (intptr_t)s, (intptr_t)strlen(s));
}

static inline int u_read_all(int argc, char **argv, int path_idx, char *buf, size_t cap) {
    int fd = LAOS_STDIN_FD;
    int close_it = 0;
    if (path_idx > 0 && path_idx < argc) {
        fd = (int)laos_syscall(SYS_OPEN, (intptr_t)argv[path_idx], LAOS_O_RDONLY, 0);
        if (fd < 0) return fd;
        close_it = 1;
    }
    size_t tot = 0;
    while (tot + 1U < cap) {
        intptr_t n = laos_syscall(SYS_READ, fd, (intptr_t)(buf + tot), cap - 1U - tot);
        if (n <= 0) break;
        tot += (size_t)n;
    }
    buf[tot] = '\0';
    if (close_it) laos_syscall(SYS_CLOSE, fd, 0, 0);
    return (int)tot;
}

#endif /* LAOS_UTIL_COMMON_H */
