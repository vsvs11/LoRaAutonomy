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

int prog_ls(int argc, char **argv) {
    int long_fmt = 0;
    const char *prefix = "/";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-l") == 0) long_fmt = 1;
        else prefix = argv[i];
    }
    laos_dirent_t ents[32];
    intptr_t n = laos_syscall(SYS_GETDENTS, (intptr_t)ents, 32, (intptr_t)prefix);
    if (n < 0) return (int)-n;
    for (intptr_t i = 0; i < n; i++) {
        char line[128];
        if (long_fmt) {
            char tc = (ents[i].type == 1) ? 'd' : (ents[i].type == 3 ? 'c' : '-');
            snprintf(line, sizeof(line), "%c%03o uid=%-4u %5lu %s\n",
                     tc, (unsigned)ents[i].mode, (unsigned)ents[i].uid,
                     (unsigned long)ents[i].size, ents[i].name);
        } else {
            snprintf(line, sizeof(line), "%s\n", ents[i].name);
        }
        u_puts(LAOS_STDOUT_FD, line);
    }
    return 0;
}
