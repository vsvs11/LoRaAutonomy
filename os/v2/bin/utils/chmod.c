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

static uint16_t apply_symbolic_mode(uint16_t cur, const char *spec) {
    uint16_t who = 0;
    const char *p = spec;
    while (*p == 'u' || *p == 'g' || *p == 'o' || *p == 'a') {
        if (*p == 'u') who |= 0700U;
        else if (*p == 'g') who |= 0070U;
        else if (*p == 'o') who |= 0007U;
        else if (*p == 'a') who |= 0777U;
        p++;
    }
    if (who == 0) who = 0777U;
    char op = *p++;
    uint16_t bits = 0;
    while (*p) {
        if (*p == 'r') bits |= 0444U;
        else if (*p == 'w') bits |= 0222U;
        else if (*p == 'x') bits |= 0111U;
        p++;
    }
    uint16_t mask = (uint16_t)(who & bits);
    if (op == '+') return (uint16_t)(cur | mask);
    if (op == '-') return (uint16_t)(cur & ~mask);
    if (op == '=') return (uint16_t)((cur & ~who) | mask);
    return cur;
}

int prog_chmod(int argc, char **argv) {
    int f_verbose = 0;
    int first = 1;
    while (first < argc && argv[first][0] == '-' && argv[first][1] == 'v') {
        f_verbose = 1;
        first++;
    }
    if (argc - first < 2) return 1;
    const char *spec = argv[first];
    const char *path = argv[first + 1];

    uint16_t new_mode;
    if (spec[0] >= '0' && spec[0] <= '7') {
        new_mode = (uint16_t)(strtoul(spec, NULL, 8) & 0777U);
    } else {
        laos_stat_t st;
        if (laos_syscall(SYS_STAT, (intptr_t)path, (intptr_t)&st, 0) != 0) return 1;
        new_mode = apply_symbolic_mode(st.mode, spec);
    }
    intptr_t rc = laos_syscall(SYS_CHMOD, (intptr_t)path, (intptr_t)new_mode, 0);
    if (rc == 0 && f_verbose) {
        char msg[96];
        snprintf(msg, sizeof(msg), "mode of '%s' changed to %04o\n", path, (unsigned)new_mode);
        u_puts(LAOS_STDOUT_FD, msg);
    }
    return (rc == 0) ? 0 : (int)-rc;
}
