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

#include "laos/bash.h"
#include "laos/syscall.h"
#include "laos/errno.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void b_puts(int fd, const char *s) {
    laos_syscall(SYS_WRITE, fd, (intptr_t)s, (intptr_t)strlen(s));
}

static int bi_cd(int argc, char **argv) {
    const char *target = (argc >= 2) ? argv[1] : bash_get_var("HOME");
    if (!target || !target[0]) target = "/";
    char resolved[64];
    bash_resolve_path(target, resolved, sizeof(resolved));
    if (strcmp(resolved, "/") != 0) {
        laos_stat_t st;
        if (laos_syscall(SYS_STAT, (intptr_t)resolved, (intptr_t)&st, 0) < 0) {
            char err[96];
            snprintf(err, sizeof(err), "bash: cd: %s: No such directory\n", target);
            b_puts(LAOS_STDERR_FD, err);
            return 1;
        }
        if (st.type != 1) {
            char err[96];
            snprintf(err, sizeof(err), "bash: cd: %s: Not a directory\n", target);
            b_puts(LAOS_STDERR_FD, err);
            return 1;
        }
    }
    bash_set_var("OLDPWD", g_bash.cwd, 1);
    strncpy(g_bash.cwd, resolved, sizeof(g_bash.cwd) - 1U);
    g_bash.cwd[sizeof(g_bash.cwd) - 1U] = '\0';
    bash_set_var("PWD", g_bash.cwd, 1);
    return 0;
}

static int bi_pwd(int argc, char **argv) {
    (void)argc; (void)argv;
    b_puts(LAOS_STDOUT_FD, g_bash.cwd);
    b_puts(LAOS_STDOUT_FD, "\n");
    return 0;
}

static int bi_export(int argc, char **argv) {
    if (argc < 2) {
        for (size_t i = 0; i < BASH_MAX_VARS; i++) {
            if (g_bash.vars[i].used && g_bash.vars[i].exported) {
                char line[192];
                snprintf(line, sizeof(line), "export %s=\"%s\"\n",
                         g_bash.vars[i].name, g_bash.vars[i].val);
                b_puts(LAOS_STDOUT_FD, line);
            }
        }
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) {
            *eq = '\0';
            bash_set_var(argv[i], eq + 1, 1);
            *eq = '=';
        } else {
            const char *cur = bash_get_var(argv[i]);
            bash_set_var(argv[i], cur ? cur : "", 1);
        }
    }
    return 0;
}

static int bi_unset(int argc, char **argv) {
    for (int i = 1; i < argc; i++) bash_unset_var(argv[i]);
    return 0;
}

static int bi_env(int argc, char **argv) {
    (void)argc; (void)argv;
    for (size_t i = 0; i < BASH_MAX_VARS; i++) {
        if (g_bash.vars[i].used && g_bash.vars[i].exported) {
            char line[192];
            snprintf(line, sizeof(line), "%s=%s\n", g_bash.vars[i].name, g_bash.vars[i].val);
            b_puts(LAOS_STDOUT_FD, line);
        }
    }
    return 0;
}

static int bi_local(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) {
            *eq = '\0';
            bash_set_var(argv[i], eq + 1, 0);
            *eq = '=';
        }
    }
    return 0;
}

static int bi_alias(int argc, char **argv) {
    if (argc < 2) {
        for (size_t i = 0; i < BASH_MAX_ALIASES; i++) {
            if (g_bash.aliases[i].used) {
                char line[128];
                snprintf(line, sizeof(line), "alias %s='%s'\n",
                         g_bash.aliases[i].name, g_bash.aliases[i].val);
                b_puts(LAOS_STDOUT_FD, line);
            }
        }
        return 0;
    }
    for (int i = 1; i < argc; i++) {
        char *eq = strchr(argv[i], '=');
        if (eq) {
            *eq = '\0';
            bash_set_alias(argv[i], eq + 1);
            *eq = '=';
        } else {
            const char *v = bash_get_alias(argv[i]);
            if (!v) return 1;
            char line[128];
            snprintf(line, sizeof(line), "alias %s='%s'\n", argv[i], v);
            b_puts(LAOS_STDOUT_FD, line);
        }
    }
    return 0;
}

static int bi_unalias(int argc, char **argv) {
    for (int i = 1; i < argc; i++) bash_unset_alias(argv[i]);
    return 0;
}

static int bi_type(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        char out[128];
        if (bash_get_alias(argv[i])) {
            snprintf(out, sizeof(out), "%s is aliased to `%s'\n", argv[i], bash_get_alias(argv[i]));
        } else if (bash_get_func(argv[i])) {
            snprintf(out, sizeof(out), "%s is a function\n", argv[i]);
        } else if (bash_resolve_builtin(argv[i])) {
            snprintf(out, sizeof(out), "%s is a shell builtin\n", argv[i]);
        } else if (laos_resolve_bin(argv[i])) {
            snprintf(out, sizeof(out), "%s is /bin/%s\n", argv[i], argv[i]);
        } else {
            snprintf(out, sizeof(out), "bash: type: %s: not found\n", argv[i]);
            rc = 1;
        }
        b_puts(rc ? LAOS_STDERR_FD : LAOS_STDOUT_FD, out);
    }
    return rc;
}

static int bi_which(int argc, char **argv) {
    int rc = 0;
    for (int i = 1; i < argc; i++) {
        if (laos_resolve_bin(argv[i])) {
            char out[64];
            snprintf(out, sizeof(out), "/bin/%s\n", argv[i]);
            b_puts(LAOS_STDOUT_FD, out);
        } else {
            rc = 1;
        }
    }
    return rc;
}

/* POSIX/Bash test / [ expression evaluator */
static int test_unary(const char *op, const char *arg) {
    if (strcmp(op, "-z") == 0) return arg[0] == '\0';
    if (strcmp(op, "-n") == 0) return arg[0] != '\0';
    char path[64];
    bash_resolve_path(arg, path, sizeof(path));
    laos_stat_t st;
    int exists = (laos_syscall(SYS_STAT, (intptr_t)path, (intptr_t)&st, 0) == 0);
    if (strcmp(op, "-e") == 0) return exists;
    if (strcmp(op, "-f") == 0) return exists && (st.type == 2);
    if (strcmp(op, "-d") == 0) return exists && (st.type == 1);
    if (strcmp(op, "-s") == 0) return exists && (st.size > 0);
    if (strcmp(op, "-r") == 0) return exists && (st.mode & 0444U);
    if (strcmp(op, "-w") == 0) return exists && (st.mode & 0222U);
    if (strcmp(op, "-x") == 0) return exists && (st.mode & 0111U);
    return 0;
}

static int bi_test(int argc, char **argv) {
    int is_br = (strcmp(argv[0], "[") == 0);
    int end = argc;
    if (is_br) {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0) {
            b_puts(LAOS_STDERR_FD, "bash: [: missing `]'\n");
            return 2;
        }
        end = argc - 1;
    }
    int idx = 1;
    int negate = 0;
    if (idx < end && strcmp(argv[idx], "!") == 0) { negate = 1; idx++; }
    int n = end - idx;
    int res = 0;
    if (n <= 0) res = 0;
    else if (n == 1) res = (argv[idx][0] != '\0');
    else if (n == 2) res = test_unary(argv[idx], argv[idx + 1]);
    else if (n >= 3) {
        const char *a = argv[idx], *op = argv[idx + 1], *b = argv[idx + 2];
        if (strcmp(op, "=") == 0 || strcmp(op, "==") == 0) res = (strcmp(a, b) == 0);
        else if (strcmp(op, "!=") == 0) res = (strcmp(a, b) != 0);
        else {
            long la = strtol(a, NULL, 0), lb = strtol(b, NULL, 0);
            if (strcmp(op, "-eq") == 0) res = (la == lb);
            else if (strcmp(op, "-ne") == 0) res = (la != lb);
            else if (strcmp(op, "-lt") == 0) res = (la < lb);
            else if (strcmp(op, "-le") == 0) res = (la <= lb);
            else if (strcmp(op, "-gt") == 0) res = (la > lb);
            else if (strcmp(op, "-ge") == 0) res = (la >= lb);
            else res = 0;
        }
    }
    if (negate) res = !res;
    return res ? 0 : 1;
}

static int bi_exit(int argc, char **argv) {
    g_bash.should_exit = 1;
    g_bash.exit_code = (argc >= 2) ? (int)strtol(argv[1], NULL, 0) : g_bash.last_status;
    return g_bash.exit_code;
}

static int bi_return(int argc, char **argv) {
    g_bash.in_return = 1;
    g_bash.return_code = (argc >= 2) ? (int)strtol(argv[1], NULL, 0) : g_bash.last_status;
    return g_bash.return_code;
}

static int bi_break(int argc, char **argv) {
    (void)argc; (void)argv;
    g_bash.loop_break = 1;
    return 0;
}

static int bi_continue(int argc, char **argv) {
    (void)argc; (void)argv;
    g_bash.loop_continue = 1;
    return 0;
}

static int bi_source(int argc, char **argv) {
    if (argc < 2) {
        b_puts(LAOS_STDERR_FD, "bash: source: filename argument required\n");
        return 1;
    }
    return bash_exec_file(argv[1], argc - 1, argv + 1);
}

static int bi_eval(int argc, char **argv) {
    char cmd[256];
    size_t pos = 0; cmd[0] = '\0';
    for (int i = 1; i < argc && pos + 2 < sizeof(cmd); i++) {
        if (i > 1) cmd[pos++] = ' ';
        size_t l = strlen(argv[i]);
        if (pos + l >= sizeof(cmd)) l = sizeof(cmd) - pos - 1U;
        memcpy(cmd + pos, argv[i], l);
        pos += l;
        cmd[pos] = '\0';
    }
    return bash_exec(cmd);
}

static int bi_read(int argc, char **argv) {
    const char *vname = (argc >= 2) ? argv[1] : "REPLY";
    char buf[128];
    size_t n = 0;
    char ch;
    while (n + 1 < sizeof(buf)) {
        intptr_t r = laos_syscall(SYS_READ, LAOS_STDIN_FD, (intptr_t)&ch, 1);
        if (r <= 0) break;
        if (ch == '\n') break;
        buf[n++] = ch;
    }
    buf[n] = '\0';
    bash_set_var(vname, buf, -1);
    return (n > 0) ? 0 : 1;
}

static int bi_shift(int argc, char **argv) {
    int k = (argc >= 2) ? (int)strtol(argv[1], NULL, 0) : 1;
    if (k < 0) return 1;
    if (k > g_bash.pos_argc) return 1;
    for (int i = 1; i + k <= g_bash.pos_argc; i++) {
        strncpy(g_bash.pos_argv[i], g_bash.pos_argv[i + k], sizeof(g_bash.pos_argv[i]) - 1U);
    }
    g_bash.pos_argc -= k;
    return 0;
}

static int bi_history(int argc, char **argv) {
    (void)argc; (void)argv;
    for (size_t i = 0; i < g_bash.hist_count; i++) {
        char line[160];
        snprintf(line, sizeof(line), "%4u  %s\n", (unsigned)(i + 1), g_bash.history[i]);
        b_puts(LAOS_STDOUT_FD, line);
    }
    return 0;
}

static int bi_help(int argc, char **argv) {
    (void)argc; (void)argv;
    b_puts(LAOS_STDOUT_FD,
           "LAOS Bash 2.0 (zero-heap, POSIX-compatible)\n"
           "Builtins: cd pwd export unset env local alias unalias type which\n"
           "          test [ exit return break continue source . eval read shift history help\n"
           "Syntax:   if/elif/else/fi  for/in/do/done  while/until/do/done  case/in/esac\n"
           "          fn() { ... }  &&  ||  ;  |  >  >>  <  2>  2>&1  <<<\n"
           "Expand:   $VAR  ${VAR:-def}  ${#VAR}  $((expr))  $(cmd)  $? $$ $# $0..$9\n");
    return 0;
}

typedef struct {
    const char      *name;
    bash_builtin_fn  fn;
} bi_entry_t;

/* Table-driven builtin dispatch — ZERO else-if chains! */
static const bi_entry_t g_builtins[] = {
    { "cd",       bi_cd       },
    { "pwd",      bi_pwd      },
    { "export",   bi_export   },
    { "unset",    bi_unset    },
    { "env",      bi_env      },
    { "local",    bi_local    },
    { "alias",    bi_alias    },
    { "unalias",  bi_unalias  },
    { "type",     bi_type     },
    { "which",    bi_which    },
    { "test",     bi_test     },
    { "[",        bi_test     },
    { "exit",     bi_exit     },
    { "return",   bi_return   },
    { "break",    bi_break    },
    { "continue", bi_continue },
    { "source",   bi_source   },
    { ".",        bi_source   },
    { "eval",     bi_eval     },
    { "read",     bi_read     },
    { "shift",    bi_shift    },
    { "history",  bi_history  },
    { "help",     bi_help     },
    { NULL,       NULL        }
};

bash_builtin_fn bash_resolve_builtin(const char *name) {
    if (!name) return NULL;
    for (size_t i = 0; g_builtins[i].name != NULL; i++) {
        if (strcmp(g_builtins[i].name, name) == 0) return g_builtins[i].fn;
    }
    return NULL;
}
