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
    if (argc < 3) return 1;
    intptr_t sfd = laos_syscall(SYS_OPEN, (intptr_t)argv[1], LAOS_O_RDONLY, 0);
    if (sfd < 0) return (int)-sfd;
    intptr_t dfd = laos_syscall(SYS_OPEN, (intptr_t)argv[2], LAOS_O_WRONLY | LAOS_O_CREAT | LAOS_O_TRUNC, 0644);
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
    return 0;
}
