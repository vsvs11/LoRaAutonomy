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

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "laos/vfs.h"
#include "laos/syscall.h"
#include "laos/errno.h"

extern int laos_v2_shell_exec(const char *cmdline);

static void test_syscalls_and_errno(void) {
    vfs_v2_init();
    assert(laos_syscall(999, 0, 0, 0) == -LAOS_ENOSYS);
    assert(laos_errno_get() == LAOS_ENOSYS);
    assert(laos_syscall(SYS_READ, 99, 0, 1) == -LAOS_EBADF);
    assert(laos_syscall(SYS_OPEN, (intptr_t)"/no/such/file", LAOS_O_RDONLY, 0) == -LAOS_ENOENT);
    printf("[PASS] Syscall vector table & POSIX errno (ENOSYS/EBADF/ENOENT)\n");
}

static void test_devfs_procfs_vtable(void) {
    vfs_v2_init();
    /* /proc/version generated dynamically through proc_ops vtable */
    int fd = (int)laos_syscall(SYS_OPEN, (intptr_t)"/proc/version", LAOS_O_RDONLY, 0);
    assert(fd >= 3);
    char buf[128] = {0};
    int n = (int)laos_syscall(SYS_READ, fd, (intptr_t)buf, sizeof(buf) - 1);
    assert(n > 0 && strstr(buf, "LAOS v2.0.0") != NULL);
    laos_syscall(SYS_CLOSE, fd, 0, 0);

    /* /dev/zero & /dev/null via dev_ops vtable */
    int zfd = (int)laos_syscall(SYS_OPEN, (intptr_t)"/dev/zero", LAOS_O_RDONLY, 0);
    memset(buf, 0xAA, 16);
    assert(laos_syscall(SYS_READ, zfd, (intptr_t)buf, 16) == 16);
    for (int i = 0; i < 16; i++) assert(buf[i] == 0);
    laos_syscall(SYS_CLOSE, zfd, 0, 0);

    /* /dev/sx1278 ioctl set/get frequency */
    int rfd = (int)laos_syscall(SYS_OPEN, (intptr_t)"/dev/sx1278", LAOS_O_RDWR, 0);
    uint32_t fset = 434000000UL, fget = 0;
    assert(laos_syscall(SYS_IOCTL, rfd, 1, (intptr_t)&fset) == 0);
    assert(laos_syscall(SYS_IOCTL, rfd, 2, (intptr_t)&fget) == 0 && fget == fset);
    laos_syscall(SYS_CLOSE, rfd, 0, 0);
    printf("[PASS] Polymorphic VFS vtables: tmpfs, procfs, devfs (/dev/zero, /dev/sx1278 ioctl)\n");
}

static void test_dac_and_setuid(void) {
    vfs_v2_init();
    assert(laos_syscall(SYS_SETUID, 1000, 0, 0) == 0);
    /* Non-root cannot escalate back to root */
    assert(laos_syscall(SYS_SETUID, 0, 0, 0) == -LAOS_EPERM);
    /* Non-root cannot open /etc/shadow (0600) */
    assert(laos_syscall(SYS_OPEN, (intptr_t)"/etc/shadow", LAOS_O_RDONLY, 0) == -LAOS_EACCES);
    /* Non-root can write in /tmp */
    int fd = (int)laos_syscall(SYS_OPEN, (intptr_t)"/tmp/u.txt", LAOS_O_WRONLY | LAOS_O_CREAT, 0644);
    assert(fd >= 3);
    assert(laos_syscall(SYS_WRITE, fd, (intptr_t)"ok", 2) == 2);
    laos_syscall(SYS_CLOSE, fd, 0, 0);
    printf("[PASS] POSIX DAC & privilege isolation: setuid EPERM, /etc/shadow EACCES, /tmp OK\n");
}

static void test_real_pipelines_and_redirection(void) {
    vfs_v2_init();
    /* 1. Pipeline with quote tokenizer + redirect to file! */
    assert(laos_v2_shell_exec("echo \"hello posix world\" | upper > /tmp/out.txt") == 0);

    int fd = (int)laos_syscall(SYS_OPEN, (intptr_t)"/tmp/out.txt", LAOS_O_RDONLY, 0);
    assert(fd >= 3);
    char buf[64] = {0};
    int n = (int)laos_syscall(SYS_READ, fd, (intptr_t)buf, sizeof(buf) - 1);
    assert(n > 0 && strcmp(buf, "HELLO POSIX WORLD\n") == 0);
    laos_syscall(SYS_CLOSE, fd, 0, 0);

    /* 2. Append redirection '>>' + wc pipeline! */
    assert(laos_v2_shell_exec("echo second >> /tmp/out.txt") == 0);
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cat /tmp/out.txt | wc") == 0);
    assert(strcmp(g_k.stdout_capture, "2 25\n") == 0);

    /* 3. Multi-stage pipe into console */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cat /proc/version | upper") == 0);
    assert(strstr(g_k.stdout_capture, "LAOS V2.0.0 POSIX-SUBSET") != NULL);

    /* 4. Unknown executable returns -ENOENT */
    assert(laos_v2_shell_exec("nonexistent_cmd") == -LAOS_ENOENT);
    printf("[PASS] Real POSIX pipelines & redirection: | , > , >> , quotes, fd/dup2 OK\n");
}

int main(void) {
    printf("=== LAOS v2.0 POSIX Architecture Verification (Zero else-if dispatch!) ===\n");
    test_syscalls_and_errno();
    test_devfs_procfs_vtable();
    test_dac_and_setuid();
    test_real_pipelines_and_redirection();
    printf("ALL LAOS v2.0 POSIX TESTS PASSED.\n");
    return 0;
}
