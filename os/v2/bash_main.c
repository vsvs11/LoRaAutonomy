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

#include "laos/vfs.h"
#include "laos/bash.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    vfs_v2_init();
    bash_init();

    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        int rc = bash_exec(argv[2]);
        if (g_k.stdout_cap_len > 0) fwrite(g_k.stdout_capture, 1, g_k.stdout_cap_len, stdout);
        return rc;
    }
    if (argc >= 2) {
        int rc = bash_exec_file(argv[1], argc - 1, argv + 1);
        if (g_k.stdout_cap_len > 0) fwrite(g_k.stdout_capture, 1, g_k.stdout_cap_len, stdout);
        return rc;
    }

    char line[256];
    const char *user = bash_get_var("USER");
    if (!user) user = "root";
    printf("LAOS Bash 2.0 (zero-heap, POSIX-compatible) — type 'help' or 'exit'\n");

    while (!g_bash.should_exit) {
        printf("%s@laos:%s$ ", user, g_bash.cwd);
        fflush(stdout);
        if (!fgets(line, sizeof(line), stdin)) break;
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (len == 0) continue;

        bash_hist_push(line);
        g_k.stdout_cap_len = 0;
        g_k.stdout_capture[0] = '\0';
        int rc = bash_exec(line);
        if (g_k.stdout_cap_len > 0) {
            fwrite(g_k.stdout_capture, 1, g_k.stdout_cap_len, stdout);
            fflush(stdout);
        }
        g_bash.last_status = rc;
    }
    return g_bash.exit_code;
}
