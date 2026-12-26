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

#ifndef OS_SHELL_H
#define OS_SHELL_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* OS Privilege Ring Hierarchy (inspired by x86 protection rings) */
typedef enum {
    OS_RING_0_KERNEL  = 0,  /* Full hardware, RF, crypto, reboot, flash */
    OS_RING_1_SERVICE = 1,  /* Mesh, TDMA, OTA, diagnostics */
    OS_RING_3_USER    = 3,  /* Read-only telemetry, VFS /proc, shell utils */
} os_ring_t;

os_ring_t os_shell_get_ring(void);
void      os_shell_set_ring(os_ring_t ring);

/**
 * @brief Dispatch GNU/Linux-like shell commands & virtual /proc VFS.
 * @return true if the command was handled, false if unknown.
 */
bool os_shell_dispatch(const char *cmd, char *args);

/** Print summary of available OS shell commands. */
void os_shell_print_help(void);

#ifdef __cplusplus
}
#endif

#endif /* OS_SHELL_H */
