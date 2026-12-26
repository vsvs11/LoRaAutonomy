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

#ifndef LAOS_SYSCALL_H
#define LAOS_SYSCALL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Open flags (POSIX-compatible subset) */
#define LAOS_O_RDONLY  0x0001U
#define LAOS_O_WRONLY  0x0002U
#define LAOS_O_RDWR    0x0003U
#define LAOS_O_CREAT   0x0040U
#define LAOS_O_TRUNC   0x0200U
#define LAOS_O_APPEND  0x0400U

/* Standard file descriptors */
#define LAOS_STDIN_FD   0
#define LAOS_STDOUT_FD  1
#define LAOS_STDERR_FD  2

/* Syscall numbers (single ABI boundary between Ring 3 and Ring 0) */
typedef enum {
    SYS_READ    = 0,
    SYS_WRITE   = 1,
    SYS_OPEN    = 2,
    SYS_CLOSE   = 3,
    SYS_STAT    = 4,
    SYS_PIPE    = 5,
    SYS_DUP2    = 6,
    SYS_UNLINK  = 7,
    SYS_MKDIR   = 8,
    SYS_CHMOD   = 9,
    SYS_GETPID  = 10,
    SYS_GETUID  = 11,
    SYS_SETUID  = 12,
    SYS_IOCTL    = 13,
    SYS_UNAME    = 14,
    SYS_GETDENTS = 15,
    SYS_LSEEK    = 16,
    SYS_COUNT    = 17
} laos_syscall_nr_t;

#define LAOS_SEEK_SET  0
#define LAOS_SEEK_CUR  1
#define LAOS_SEEK_END  2

typedef struct {
    uint16_t type;
    uint16_t mode;
    uint16_t uid;
    uint32_t size;
    char     name[48];
} laos_dirent_t;

typedef struct {
    uint16_t mode;
    uint16_t uid;
    uint16_t gid;
    uint32_t size;
    uint8_t  type;
} laos_stat_t;

typedef intptr_t (*laos_sys_fn_t)(intptr_t a0, intptr_t a1, intptr_t a2);

/* Dispatch syscall through the Ring-0 vector table */
intptr_t laos_syscall(int nr, intptr_t a0, intptr_t a1, intptr_t a2);
int      laos_errno_get(void);

#ifdef __cplusplus
}
#endif

#endif /* LAOS_SYSCALL_H */
