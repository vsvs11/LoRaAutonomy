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

extern int prog_cp(int argc, char **argv);
int prog_mv(int argc, char **argv) {
    if (argc < 3) return 1;
    int rc = prog_cp(argc, argv);
    if (rc != 0) return rc;
    intptr_t urc = laos_syscall(SYS_UNLINK, (intptr_t)argv[1], 0, 0);
    return (urc == 0) ? 0 : (int)-urc;
}
