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

#ifndef LAOS_SH_H
#define LAOS_SH_H

#include "laos_boot.h"
#include "laos_kernel.h"
#include "laos_vfs.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    laos_boot_ctrl_t boot;
    laos_kernel_t    kernel;
    laos_vfs_t       vfs;
    int              running;
} laos_sys_t;

void laos_sh_init(laos_sys_t *sys, const laos_hal_t *hal);
void laos_sh_exec(laos_sys_t *sys, char *line);
void laos_sh_prompt(const laos_sys_t *sys);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_SH_H */
