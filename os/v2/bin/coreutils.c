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

/*
 * GNU-style coreutils for LAOS v2.0.
 * STRICT RULE: every utility communicates with the kernel EXCLUSIVELY
 * through laos_syscall() — zero direct kernel structure access!
 */

#include "laos/syscall.h"
#include "laos/errno.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void put_s(int fd, const char *s) {
    laos_syscall(SYS_WRITE, fd, (intptr_t)s, (intptr_t)strlen(s));
}

int prog_true(int argc, char **argv)  { (void)argc; (void)argv; return 0; }
int prog_false(int argc, char **argv) { (void)argc; (void)argv; return 1; }

int prog_whoami(int argc, char **argv) {
    (void)argc; (void)argv;
    long uid = (long)laos_syscall(SYS_GETUID, 0, 0, 0);
    put_s(LAOS_STDOUT_FD, uid == 0 ? "root\n" : (uid < 1000 ? "svc\n" : "user\n"));
    return 0;
}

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
        put_s(LAOS_STDOUT_FD, line);
    }
    return 0;
}

int prog_touch(int argc, char **argv) {
    if (argc < 2) { put_s(LAOS_STDERR_FD, "usage: touch <path>\n"); return 1; }
    intptr_t fd = laos_syscall(SYS_OPEN, (intptr_t)argv[1], LAOS_O_WRONLY | LAOS_O_CREAT, 0644);
    if (fd < 0) return (int)-fd;
    laos_syscall(SYS_CLOSE, fd, 0, 0);
    return 0;
}

int prog_mkdir(int argc, char **argv) {
    if (argc < 2) return 1;
    intptr_t rc = laos_syscall(SYS_MKDIR, (intptr_t)argv[1], 0755, 0);
    return (rc == 0) ? 0 : (int)-rc;
}

int prog_rm(int argc, char **argv) {
    if (argc < 2) return 1;
    intptr_t rc = laos_syscall(SYS_UNLINK, (intptr_t)argv[1], 0, 0);
    return (rc == 0) ? 0 : (int)-rc;
}

int prog_chmod(int argc, char **argv) {
    if (argc < 3) return 1;
    unsigned long mode = strtoul(argv[1], NULL, 8);
    intptr_t rc = laos_syscall(SYS_CHMOD, (intptr_t)argv[2], (intptr_t)mode, 0);
    return (rc == 0) ? 0 : (int)-rc;
}

int prog_stat(int argc, char **argv) {
    if (argc < 2) return 1;
    laos_stat_t st;
    intptr_t rc = laos_syscall(SYS_STAT, (intptr_t)argv[1], (intptr_t)&st, 0);
    if (rc < 0) {
        char e[96];
        snprintf(e, sizeof(e), "stat: %s: %s\n", argv[1], laos_strerror((int)rc));
        put_s(LAOS_STDERR_FD, e);
        return (int)-rc;
    }
    char out[128];
    snprintf(out, sizeof(out), "file=%s type=%u mode=%03o uid=%u size=%lu\n",
             argv[1], (unsigned)st.type, (unsigned)st.mode, (unsigned)st.uid, (unsigned long)st.size);
    put_s(LAOS_STDOUT_FD, out);
    return 0;
}

int prog_cp(int argc, char **argv) {
    if (argc < 3) return 1;
    intptr_t sfd = laos_syscall(SYS_OPEN, (intptr_t)argv[1], LAOS_O_RDONLY, 0);
    if (sfd < 0) return (int)-sfd;
    intptr_t dfd = laos_syscall(SYS_OPEN, (intptr_t)argv[2], LAOS_O_WRONLY | LAOS_O_CREAT | LAOS_O_TRUNC, 0644);
    if (dfd < 0) { laos_syscall(SYS_CLOSE, sfd, 0, 0); return (int)-dfd; }
    char buf[128];
    intptr_t n;
    while ((n = laos_syscall(SYS_READ, sfd, (intptr_t)buf, sizeof(buf))) > 0) {
        if (laos_syscall(SYS_WRITE, dfd, (intptr_t)buf, n) != n) {
            laos_syscall(SYS_CLOSE, sfd, 0, 0);
            laos_syscall(SYS_CLOSE, dfd, 0, 0);
            return LAOS_ENOSPC;
        }
    }
    laos_syscall(SYS_CLOSE, sfd, 0, 0);
    laos_syscall(SYS_CLOSE, dfd, 0, 0);
    return 0;
}

int prog_mv(int argc, char **argv) {
    if (argc < 3) return 1;
    int rc = prog_cp(argc, argv);
    if (rc != 0) return rc;
    intptr_t urc = laos_syscall(SYS_UNLINK, (intptr_t)argv[1], 0, 0);
    return (urc == 0) ? 0 : (int)-urc;
}

static int read_all_stdin_or_file(int argc, char **argv, int path_idx, char *buf, size_t cap) {
    int fd = LAOS_STDIN_FD;
    int close_it = 0;
    if (path_idx > 0 && path_idx < argc) {
        fd = (int)laos_syscall(SYS_OPEN, (intptr_t)argv[path_idx], LAOS_O_RDONLY, 0);
        if (fd < 0) return fd;
        close_it = 1;
    }
    size_t tot = 0;
    while (tot + 1U < cap) {
        intptr_t n = laos_syscall(SYS_READ, fd, (intptr_t)(buf + tot), cap - 1U - tot);
        if (n <= 0) break;
        tot += (size_t)n;
    }
    buf[tot] = '\0';
    if (close_it) laos_syscall(SYS_CLOSE, fd, 0, 0);
    return (int)tot;
}

int prog_grep(int argc, char **argv) {
    if (argc < 2) return 1;
    const char *pat = argv[1];
    char buf[512];
    int n = read_all_stdin_or_file(argc, argv, 2, buf, sizeof(buf));
    if (n < 0) return -n;
    int matched = 0;
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        if (strstr(p, pat)) {
            put_s(LAOS_STDOUT_FD, p);
            put_s(LAOS_STDOUT_FD, "\n");
            matched = 1;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return matched ? 0 : 1;
}

int prog_head(int argc, char **argv) {
    int limit = 10;
    int path_idx = 1;
    if (argc >= 3 && strcmp(argv[1], "-n") == 0) {
        limit = atoi(argv[2]);
        path_idx = 3;
    }
    char buf[512];
    int n = read_all_stdin_or_file(argc, argv, (path_idx < argc ? path_idx : -1), buf, sizeof(buf));
    if (n < 0) return -n;
    int lines = 0;
    for (int i = 0; i < n && lines < limit; i++) {
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)&buf[i], 1);
        if (buf[i] == '\n') lines++;
    }
    return 0;
}

int prog_cmp(int argc, char **argv) {
    if (argc < 3) return 2;
    char a[512], b[512];
    int na = read_all_stdin_or_file(argc, argv, 1, a, sizeof(a));
    int nb = read_all_stdin_or_file(argc, argv, 2, b, sizeof(b));
    if (na < 0 || nb < 0) return 2;
    return (na == nb && memcmp(a, b, (size_t)na) == 0) ? 0 : 1;
}

int prog_hexdump(int argc, char **argv) {
    char buf[512];
    int n = read_all_stdin_or_file(argc, argv, (argc >= 2 ? 1 : -1), buf, sizeof(buf));
    if (n < 0) return -n;
    for (int off = 0; off < n; off += 8) {
        char line[80];
        int p = snprintf(line, sizeof(line), "%04x: ", off);
        for (int i = 0; i < 8 && (off + i) < n; i++) {
            p += snprintf(line + p, sizeof(line) - (size_t)p, "%02x ", (uint8_t)buf[off + i]);
        }
        line[p++] = '\n';
        line[p] = '\0';
        put_s(LAOS_STDOUT_FD, line);
    }
    return 0;
}
