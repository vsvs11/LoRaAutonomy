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

#include "laos/syscall.h"
#include "laos/errno.h"
#include "laos/vfs.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int (*laos_main_fn)(int argc, char **argv);
typedef struct {
    const char  *name;
    laos_main_fn main;
} laos_prog_t;

static void write_str(int fd, const char *s) {
    laos_syscall(SYS_WRITE, fd, (intptr_t)s, (intptr_t)strlen(s));
}

/* ---- Userland programs: 100% syscall-only (NO direct kernel struct access!) ---- */
static int prog_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) write_str(LAOS_STDOUT_FD, " ");
        write_str(LAOS_STDOUT_FD, argv[i]);
    }
    write_str(LAOS_STDOUT_FD, "\n");
    return 0;
}

static int prog_uname(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[128];
    intptr_t n = laos_syscall(SYS_UNAME, (intptr_t)buf, sizeof(buf), 0);
    if (n > 0) laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
    return (n >= 0) ? 0 : (int)-n;
}

static int prog_cat(int argc, char **argv) {
    char buf[128];
    if (argc < 2) {
        intptr_t n;
        while ((n = laos_syscall(SYS_READ, LAOS_STDIN_FD, (intptr_t)buf, sizeof(buf))) > 0) {
            laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
        }
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        intptr_t fd = laos_syscall(SYS_OPEN, (intptr_t)argv[i], LAOS_O_RDONLY, 0);
        if (fd < 0) {
            char err[96];
            snprintf(err, sizeof(err), "cat: %s: %s\n", argv[i], laos_strerror((int)fd));
            write_str(LAOS_STDERR_FD, err);
            return 1;
        }
        intptr_t n;
        while ((n = laos_syscall(SYS_READ, fd, (intptr_t)buf, sizeof(buf))) > 0) {
            laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
        }
        laos_syscall(SYS_CLOSE, fd, 0, 0);
    }
    return 0;
}

static int prog_upper(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[128];
    intptr_t n;
    while ((n = laos_syscall(SYS_READ, LAOS_STDIN_FD, (intptr_t)buf, sizeof(buf))) > 0) {
        for (intptr_t i = 0; i < n; i++) buf[i] = (char)toupper((unsigned char)buf[i]);
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
    }
    return 0;
}

static int prog_wc(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[128];
    intptr_t n;
    size_t bytes = 0, lines = 0;
    while ((n = laos_syscall(SYS_READ, LAOS_STDIN_FD, (intptr_t)buf, sizeof(buf))) > 0) {
        bytes += (size_t)n;
        for (intptr_t i = 0; i < n; i++) if (buf[i] == '\n') lines++;
    }
    char out[64];
    snprintf(out, sizeof(out), "%u %u\n", (unsigned)lines, (unsigned)bytes);
    write_str(LAOS_STDOUT_FD, out);
    return 0;
}

static int prog_id(int argc, char **argv) {
    (void)argc; (void)argv;
    char out[64];
    snprintf(out, sizeof(out), "pid=%ld uid=%ld\n",
             (long)laos_syscall(SYS_GETPID, 0, 0, 0),
             (long)laos_syscall(SYS_GETUID, 0, 0, 0));
    write_str(LAOS_STDOUT_FD, out);
    return 0;
}

/* External coreutils & compiler toolchain (all pure syscall programs) */
extern int prog_ls(int argc, char **argv);
extern int prog_touch(int argc, char **argv);
extern int prog_mkdir(int argc, char **argv);
extern int prog_rm(int argc, char **argv);
extern int prog_cp(int argc, char **argv);
extern int prog_mv(int argc, char **argv);
extern int prog_chmod(int argc, char **argv);
extern int prog_stat(int argc, char **argv);
extern int prog_grep(int argc, char **argv);
extern int prog_head(int argc, char **argv);
extern int prog_cmp(int argc, char **argv);
extern int prog_hexdump(int argc, char **argv);
extern int prog_true(int argc, char **argv);
extern int prog_false(int argc, char **argv);
extern int prog_whoami(int argc, char **argv);
extern int prog_lcc(int argc, char **argv);
extern int prog_lrun(int argc, char **argv);

/* Executable table (/bin) — ZERO else-if chains! */
static const laos_prog_t g_bin[] = {
    { "echo",    prog_echo    },
    { "uname",   prog_uname   },
    { "cat",     prog_cat     },
    { "upper",   prog_upper   },
    { "wc",      prog_wc      },
    { "id",      prog_id      },
    { "whoami",  prog_whoami  },
    { "true",    prog_true    },
    { "false",   prog_false   },
    { "ls",      prog_ls      },
    { "touch",   prog_touch   },
    { "mkdir",   prog_mkdir   },
    { "rm",      prog_rm      },
    { "cp",      prog_cp      },
    { "mv",      prog_mv      },
    { "chmod",   prog_chmod   },
    { "stat",    prog_stat    },
    { "grep",    prog_grep    },
    { "head",    prog_head    },
    { "cmp",     prog_cmp     },
    { "hexdump", prog_hexdump },
    { "lcc",     prog_lcc     },
    { "lrun",    prog_lrun    },
    { NULL,      NULL         }
};

static laos_main_fn resolve_bin(const char *name) {
    for (size_t i = 0; g_bin[i].name != NULL; i++) {
        if (strcmp(g_bin[i].name, name) == 0) return g_bin[i].main;
    }
    return NULL;
}

static int tokenize(char *line, char **toks, int max_toks) {
    int n = 0;
    char *p = line;
    while (*p && n < max_toks) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (*p == '|') { toks[n++] = "|"; p++; continue; }
        if (*p == '>' && *(p + 1) == '>') { toks[n++] = ">>"; p += 2; continue; }
        if (*p == '>') { toks[n++] = ">"; p++; continue; }
        if (*p == '"' || *p == '\'') {
            char q = *p++;
            toks[n++] = p;
            while (*p && *p != q) p++;
            if (*p == q) *p++ = '\0';
        } else {
            toks[n++] = p;
            while (*p && !isspace((unsigned char)*p) && *p != '|' && *p != '>') p++;
            if (*p == '|') { *p++ = '\0'; if (n < max_toks) toks[n++] = "|"; }
            else if (*p == '>') {
                int app = (*(p + 1) == '>');
                *p++ = '\0';
                if (app) p++;
                if (n < max_toks) toks[n++] = app ? ">>" : ">";
            } else if (*p) { *p++ = '\0'; }
        }
    }
    return n;
}

/* Executes a real pipeline: e.g. echo "hello world" | upper > /tmp/out.txt */
int laos_v2_shell_exec(const char *cmdline) {
    char buf[256];
    strncpy(buf, cmdline, sizeof(buf) - 1U);
    buf[sizeof(buf) - 1U] = '\0';

    char *toks[32];
    int ntok = tokenize(buf, toks, 32);
    if (ntok == 0) return 0;

    /* Split stages on '|' */
    char *stages[4][16];
    int stage_argc[4] = {0};
    int nstages = 1;
    for (int i = 0; i < ntok; i++) {
        if (strcmp(toks[i], "|") == 0 && nstages < 4) { nstages++; continue; }
        int si = nstages - 1;
        if (stage_argc[si] < 15) stages[si][stage_argc[si]++] = toks[i];
    }

    int prev_rfd = -1;
    int last_rc = 0;
    for (int s = 0; s < nstages; s++) {
        char *argv[16];
        int argc = 0;
        const char *redir_out = NULL;
        int redir_append = 0;

        for (int i = 0; i < stage_argc[s]; i++) {
            if ((strcmp(stages[s][i], ">") == 0 || strcmp(stages[s][i], ">>") == 0) && i + 1 < stage_argc[s]) {
                redir_append = (stages[s][i][1] == '>');
                redir_out = stages[s][++i];
            } else {
                argv[argc++] = stages[s][i];
            }
        }
        argv[argc] = NULL;
        if (argc == 0) continue;

        laos_main_fn fn = resolve_bin(argv[0]);
        if (!fn) return -LAOS_ENOENT;

        int saved_in = g_k.fd_tab[LAOS_STDIN_FD];
        int saved_out = g_k.fd_tab[LAOS_STDOUT_FD];
        if (saved_in >= 0) g_k.ofiles[saved_in].refcnt++;
        if (saved_out >= 0) g_k.ofiles[saved_out].refcnt++;
        int pipe_fds[2] = {-1, -1};
        int rfd_out = -1;

        if (prev_rfd >= 0) {
            laos_syscall(SYS_DUP2, prev_rfd, LAOS_STDIN_FD, 0);
        }
        if (s + 1 < nstages) {
            if (laos_syscall(SYS_PIPE, (intptr_t)pipe_fds, 0, 0) < 0) return -LAOS_ENOMEM;
            laos_syscall(SYS_DUP2, pipe_fds[1], LAOS_STDOUT_FD, 0);
        } else if (redir_out) {
            uint16_t fl = LAOS_O_WRONLY | LAOS_O_CREAT | (redir_append ? LAOS_O_APPEND : LAOS_O_TRUNC);
            rfd_out = (int)laos_syscall(SYS_OPEN, (intptr_t)redir_out, fl, 0644);
            if (rfd_out < 0) {
                g_k.fd_tab[LAOS_STDIN_FD] = saved_in;
                g_k.fd_tab[LAOS_STDOUT_FD] = saved_out;
                return rfd_out;
            }
            laos_syscall(SYS_DUP2, rfd_out, LAOS_STDOUT_FD, 0);
        }

        last_rc = fn(argc, argv);

        /* Restore FDs & close temporary ends */
        if (pipe_fds[1] >= 0) laos_syscall(SYS_CLOSE, pipe_fds[1], 0, 0);
        if (rfd_out >= 0) laos_syscall(SYS_CLOSE, rfd_out, 0, 0);
        if (prev_rfd >= 0) laos_syscall(SYS_CLOSE, prev_rfd, 0, 0);
        if (g_k.fd_tab[LAOS_STDIN_FD] != saved_in) {
            laos_syscall(SYS_CLOSE, LAOS_STDIN_FD, 0, 0);
            g_k.fd_tab[LAOS_STDIN_FD] = saved_in;
        } else if (saved_in >= 0) {
            g_k.ofiles[saved_in].refcnt--;
        }
        if (g_k.fd_tab[LAOS_STDOUT_FD] != saved_out) {
            laos_syscall(SYS_CLOSE, LAOS_STDOUT_FD, 0, 0);
            g_k.fd_tab[LAOS_STDOUT_FD] = saved_out;
        } else if (saved_out >= 0) {
            g_k.ofiles[saved_out].refcnt--;
        }
        prev_rfd = pipe_fds[0];
    }
    if (prev_rfd >= 0) laos_syscall(SYS_CLOSE, prev_rfd, 0, 0);
    return last_rc;
}
