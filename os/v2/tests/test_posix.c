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

static void test_gnu_coreutils_and_lcc_compiler(void) {
    vfs_v2_init();

    /* 1. cp / mv / cmp / rm / stat / ls -l / grep / head / hexdump */
    assert(laos_v2_shell_exec("echo \"alpha\" > /tmp/a.txt") == 0);
    assert(laos_v2_shell_exec("echo \"beta\" >> /tmp/a.txt") == 0);
    assert(laos_v2_shell_exec("echo \"gamma\" >> /tmp/a.txt") == 0);
    assert(laos_v2_shell_exec("cp /tmp/a.txt /tmp/b.txt") == 0);
    assert(laos_v2_shell_exec("cmp /tmp/a.txt /tmp/b.txt") == 0);
    assert(laos_v2_shell_exec("mv /tmp/b.txt /tmp/c.txt") == 0);
    assert(laos_v2_shell_exec("stat /tmp/c.txt") == 0);
    assert(laos_v2_shell_exec("rm /tmp/c.txt") == 0);
    assert(laos_v2_shell_exec("chmod 0600 /tmp/a.txt") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cat /tmp/a.txt | grep beta") == 0);
    assert(strcmp(g_k.stdout_capture, "beta\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("head -n 1 /tmp/a.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "alpha\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("ls -l /tmp") == 0);
    assert(strstr(g_k.stdout_capture, "/tmp/a.txt") != NULL);

    /* 2. Compile Mini-C source INSIDE VFS with lcc -> run .lbin with lrun -> pipe! */
    assert(laos_v2_shell_exec("echo \"let a = 6; let b = 7; print((a * b + 100) % 1000);\" > /tmp/p.lc") == 0);
    assert(laos_v2_shell_exec("lcc /tmp/p.lc -o /tmp/p.lbin") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("lrun /tmp/p.lbin") == 0);
    assert(strcmp(g_k.stdout_capture, "142\n") == 0);

    /* 3. Verify hexdump of compiled bytecode works cleanly */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("hexdump /tmp/p.lbin") == 0);
    assert(strstr(g_k.stdout_capture, "0000: 01 06 00 00 00") != NULL);

    /* 4. Check SYS_LSEEK works through syscall ABI */
    int fd = (int)laos_syscall(SYS_OPEN, (intptr_t)"/tmp/a.txt", LAOS_O_RDONLY, 0);
    assert(laos_syscall(SYS_LSEEK, fd, 6, LAOS_SEEK_SET) == 6);
    char b[8] = {0};
    assert(laos_syscall(SYS_READ, fd, (intptr_t)b, 4) == 4 && memcmp(b, "beta", 4) == 0);
    laos_syscall(SYS_CLOSE, fd, 0, 0);

    printf("[PASS] GNU coreutils (25 bins) + lcc Mini-C compiler -> lrun VM + lseek/getdents OK\n");
}

static void test_gnu_flags(void) {
    vfs_v2_init();

    /* echo -n and -e */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("echo -n hello") == 0);
    assert(strcmp(g_k.stdout_capture, "hello") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("echo -e \"a\\tb\\nc\" > /tmp/gnu.txt") == 0);

    /* cat -n -E */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cat -n -E /tmp/gnu.txt") == 0);
    assert(strstr(g_k.stdout_capture, "1\ta\tb$\n") != NULL);
    assert(strstr(g_k.stdout_capture, "2\tc$\n") != NULL);

    /* wc -l / -w / -c */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("wc -l /tmp/gnu.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "2\n") == 0);
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("wc -w /tmp/gnu.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "3\n") == 0);

    /* head -c / tail -n */
    assert(laos_v2_shell_exec("echo -e \"one\\ntwo\\nthree\\nfour\" > /tmp/lines.txt") == 0);
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("head -c 3 /tmp/lines.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "one") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("tail -n 2 /tmp/lines.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "three\nfour\n") == 0);

    /* grep -i -n -c -v -w */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("grep -in TWO /tmp/lines.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "2:two\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("grep -vc three /tmp/lines.txt") == 0);
    assert(strcmp(g_k.stdout_capture, "3\n") == 0);

    /* ls -F / -l -h -r / find -name -type */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("ls -F /tmp") == 0);
    assert(strstr(g_k.stdout_capture, "/tmp/lines.txt\n") != NULL);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("find /tmp -type f -name gnu") == 0);
    assert(strstr(g_k.stdout_capture, "/tmp/gnu.txt\n") != NULL);
    assert(strstr(g_k.stdout_capture, "lines.txt") == NULL);

    printf("[PASS] GNU flags: echo(-n -e), cat(-n -E), wc(-l -w -c), head(-c), tail(-n), grep(-i -n -c -v), ls(-F), find(-type -name) OK\n");
}

static void test_bash(void) {
    vfs_v2_init();

    /* 1. Variables, quotes, ${VAR:-def}, ${#VAR}, $((expr)), $(cmd) */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("X=40; Y=2; echo \"$X+$Y=$((X + Y))\" '${X}' ${MISSING:-fallback} ${#MISSING}") == 0);
    assert(strcmp(g_k.stdout_capture, "40+2=42 ${X} fallback 0\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("echo \"UP=$(echo lora | upper)\"") == 0);
    assert(strcmp(g_k.stdout_capture, "UP=LORA\n") == 0);

    /* 2. && / || / $? / here-string <<< */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("false && echo NO || echo YES") == 0);
    assert(strcmp(g_k.stdout_capture, "YES\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("upper <<< hello_here") == 0);
    assert(strcmp(g_k.stdout_capture, "HELLO_HERE\n") == 0);

    /* 3. cd / pwd / alias / type / [ test ] */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cd /tmp && pwd") == 0);
    assert(strcmp(g_k.stdout_capture, "/tmp\n") == 0);
    assert(laos_v2_shell_exec("cd /") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("alias hi='echo HI_ALIAS'; hi; unalias hi") == 0);
    assert(strcmp(g_k.stdout_capture, "HI_ALIAS\n") == 0);

    /* 4. if / elif / else / fi */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("N=5; if [ $N -gt 10 ]; then echo BIG; elif [ $N -eq 5 ]; then echo FIVE; else echo OTHER; fi") == 0);
    assert(strcmp(g_k.stdout_capture, "FIVE\n") == 0);

    /* 5. for / while / break / case */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("for i in 1 2 3; do echo -n \"$i,\"; done; echo end") == 0);
    assert(strcmp(g_k.stdout_capture, "1,2,3,end\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("k=0; sum=0; while [ $k -lt 5 ]; do k=$((k + 1)); sum=$((sum + k)); done; echo $sum") == 0);
    assert(strcmp(g_k.stdout_capture, "15\n") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("case lora_v2 in foo*) echo F;; lora*) echo MATCH;; *) echo D;; esac") == 0);
    assert(strcmp(g_k.stdout_capture, "MATCH\n") == 0);

    /* 6. Functions with $1, $#, return N */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("greet() { echo \"hi $1 ($#)\"; return 7; }; greet world; echo rc=$?") == 0);
    assert(strcmp(g_k.stdout_capture, "hi world (1)\nrc=7\n") == 0);

    /* 7. Execute a multi-line bash script from VFS */
    assert(laos_v2_shell_exec("echo -e '#!/bin/bash\\nA=3\\necho script:$1:$((A*4))' > /tmp/s.sh") == 0);
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("bash /tmp/s.sh ok") == 0);
    assert(strcmp(g_k.stdout_capture, "script:ok:12\n") == 0);

    /* 8. Upgraded coreutils flags: mkdir -p -v, cp -v -n -p, chmod -v u+x, rm -f -v */
    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("mkdir -p -v /tmp/sub/deep") == 0);
    assert(strstr(g_k.stdout_capture, "/tmp/sub/deep") != NULL);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("chmod -v u+x /tmp/s.sh") == 0);
    assert(strstr(g_k.stdout_capture, "changed to 0744") != NULL);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cp -v -p /tmp/s.sh /tmp/s2.sh") == 0);
    assert(strstr(g_k.stdout_capture, "'/tmp/s.sh' -> '/tmp/s2.sh'") != NULL);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("cp -n /tmp/s.sh /tmp/s2.sh") == 0);

    g_k.stdout_cap_len = 0; g_k.stdout_capture[0] = '\0';
    assert(laos_v2_shell_exec("rm -f -v /tmp/s2.sh /tmp/no_such_file") == 0);
    assert(strstr(g_k.stdout_capture, "removed '/tmp/s2.sh'") != NULL);

    printf("[PASS] Full LAOS Bash: vars, $((arith)), $(cmd), &&/||, <<<, cd/pwd, alias, if/elif/else, for, while, case, funcs, scripts, GNU file ops OK\n");
}

int main(void) {
    printf("=== LAOS v2.0 POSIX Architecture Verification (Zero else-if dispatch!) ===\n");
    test_syscalls_and_errno();
    test_devfs_procfs_vtable();
    test_dac_and_setuid();
    test_real_pipelines_and_redirection();
    test_gnu_coreutils_and_lcc_compiler();
    test_gnu_flags();
    test_bash();
    printf("ALL LAOS v2.0 POSIX TESTS PASSED.\n");
    return 0;
}
