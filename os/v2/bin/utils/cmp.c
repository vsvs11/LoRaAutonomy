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

int prog_cmp(int argc, char **argv) {
    if (argc < 3) return 2;
    char a[512], b[512];
    int na = u_read_all(argc, argv, 1, a, sizeof(a));
    int nb = u_read_all(argc, argv, 2, b, sizeof(b));
    if (na < 0 || nb < 0) return 2;
    return (na == nb && memcmp(a, b, (size_t)na) == 0) ? 0 : 1;
}
