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
#include <string.h>

typedef struct {
    const char  *name;
    laos_main_fn main;
} laos_prog_t;

/* Standalone coreutils (bin/utils), compiler toolchain, and Bash */
extern int prog_echo(int argc, char **argv);
extern int prog_uname(int argc, char **argv);
extern int prog_cat(int argc, char **argv);
extern int prog_upper(int argc, char **argv);
extern int prog_wc(int argc, char **argv);
extern int prog_id(int argc, char **argv);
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

/* Executable table (/bin) — ZERO inline programs, ZERO else-if chains! */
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
