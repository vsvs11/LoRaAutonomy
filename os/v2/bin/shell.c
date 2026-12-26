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
#include "laos/bash.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char  *name;
    laos_main_fn main;
} laos_prog_t;

static void write_str(int fd, const char *s) {
    laos_syscall(SYS_WRITE, fd, (intptr_t)s, (intptr_t)strlen(s));
}

/* ---- Userland programs: 100% syscall-only (NO direct kernel struct access!) ---- */
static int prog_uname(int argc, char **argv) {
    (void)argc; (void)argv;
    char buf[128];
    intptr_t n = laos_syscall(SYS_UNAME, (intptr_t)buf, sizeof(buf), 0);
    if (n > 0) laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
    return (n >= 0) ? 0 : (int)-n;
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

static int prog_id(int argc, char **argv) {
    (void)argc; (void)argv;
    char out[64];
    snprintf(out, sizeof(out), "pid=%ld uid=%ld\n",
             (long)laos_syscall(SYS_GETPID, 0, 0, 0),
             (long)laos_syscall(SYS_GETUID, 0, 0, 0));
    write_str(LAOS_STDOUT_FD, out);
    return 0;
}

/* External standalone coreutils (bin/utils) & compiler toolchain */
extern int prog_echo(int argc, char **argv);
extern int prog_cat(int argc, char **argv);
extern int prog_wc(int argc, char **argv);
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
extern int prog_tail(int argc, char **argv);
extern int prog_find(int argc, char **argv);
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
    { "tail",    prog_tail    },
    { "find",    prog_find    },
    { "cmp",     prog_cmp     },
    { "hexdump", prog_hexdump },
    { "lcc",     prog_lcc     },
    { "lrun",    prog_lrun    },
    { "bash",    prog_bash    },
    { NULL,      NULL         }
};

laos_main_fn laos_resolve_bin(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; g_bin[i].name != NULL; i++) {
        if (strcmp(g_bin[i].name, name) == 0) return g_bin[i].main;
    }
    return NULL;
}

int laos_list_bins(const char **out, int max_n) {
    int n = 0;
    for (size_t i = 0; g_bin[i].name != NULL && n < max_n; i++) {
        out[n++] = g_bin[i].name;
    }
    return n;
}

/* Delegate execution to full LAOS Bash engine (zero-heap, POSIX-compatible) */
int laos_v2_shell_exec(const char *cmdline) {
    return bash_exec(cmdline);
}
