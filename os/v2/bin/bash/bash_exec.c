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
#include "laos/vfs.h"
#include "laos/errno.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void skip_ws_nl(const char **pp) {
    const char *p = *pp;
    while (*p) {
        if (isspace((unsigned char)*p) || *p == ';') { p++; continue; }
        if (*p == '#') { while (*p && *p != '\n') p++; continue; }
        break;
    }
    *pp = p;
}

static void skip_hws(const char **pp) {
    while (**pp == ' ' || **pp == '\t') (*pp)++;
}

static int is_ident_start(char c) {
    return isalpha((unsigned char)c) || c == '_';
}

static int is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static int is_word_boundary(const char *s, const char *kw) {
    size_t kl = strlen(kw);
    if (strncmp(s, kw, kl) != 0) return 0;
    char next = s[kl];
    return (next == '\0' || isspace((unsigned char)next) || next == ';' ||
            next == '|' || next == '&' || next == ')' || next == '{');
}

/* Read one raw shell token respecting quotes and $(...) / $((...)) */
static int read_raw_token(const char **pp, char *out, size_t cap) {
    skip_hws(pp);
    const char *p = *pp;
    if (!*p || *p == '\n' || *p == ';') return 0;
    if (*p == '#') { while (*p && *p != '\n') p++; *pp = p; return 0; }

    /* Operators */
    if ((p[0] == '&' && p[1] == '&') || (p[0] == '|' && p[1] == '|') ||
        (p[0] == '>' && p[1] == '>') || (p[0] == '<' && p[1] == '<' && p[2] == '<') ||
        (p[0] == '2' && p[1] == '>' && p[2] == '&' && p[3] == '1') ||
        (p[0] == '2' && p[1] == '>')) {
        size_t len = 2;
        if (p[0] == '<' && p[1] == '<' && p[2] == '<') len = 3;
        else if (p[0] == '2' && p[1] == '>' && p[2] == '&' && p[3] == '1') len = 4;
        if (len >= cap) len = cap - 1U;
        memcpy(out, p, len); out[len] = '\0';
        *pp = p + len;
        return 1;
    }
    if (*p == '|' || *p == '>' || *p == '<') {
        out[0] = *p++; out[1] = '\0';
        *pp = p;
        return 1;
    }

    size_t n = 0;
    int in_sq = 0, in_dq = 0, sub_depth = 0;
    while (*p && n + 1 < cap) {
        if (*p == '\'' && !in_dq && sub_depth == 0) {
            in_sq = !in_sq; out[n++] = *p++; continue;
        }
        if (*p == '"' && !in_sq && sub_depth == 0) {
            in_dq = !in_dq; out[n++] = *p++; continue;
        }
        if (*p == '\\' && !in_sq && p[1]) {
            out[n++] = *p++;
            if (n + 1 < cap) out[n++] = *p++;
            continue;
        }
        if (!in_sq && p[0] == '$' && p[1] == '(') {
            sub_depth++; out[n++] = *p++; out[n++] = *p++; continue;
        }
        if (sub_depth > 0) {
            if (*p == '(') sub_depth++;
            else if (*p == ')') sub_depth--;
            out[n++] = *p++;
            continue;
        }
        if (!in_sq && !in_dq) {
            if (isspace((unsigned char)*p) || *p == ';' || *p == '|' ||
                *p == '>' || *p == '<' || (p[0] == '&' && p[1] == '&')) break;
        }
        out[n++] = *p++;
    }
    out[n] = '\0';
    *pp = p;
    return n > 0;
}

/* Simple wildcard matcher for `case`: supports '*' and '?' */
static int glob_match(const char *pat, const char *str) {
    while (*pat && *str) {
        if (*pat == '*') {
            pat++;
            if (!*pat) return 1;
            while (*str) {
                if (glob_match(pat, str)) return 1;
                str++;
            }
            return 0;
        }
        if (*pat == '?' || *pat == *str) { pat++; str++; }
        else return 0;
    }
    while (*pat == '*') pat++;
    return (*pat == '\0' && *str == '\0');
}

/* Extract up to a matching keyword respecting nested blocks */
static int extract_until_kw(const char **pp, const char *open1, const char *open2,
                            const char *stop1, const char *stop2, const char *stop3,
                            char *out, size_t cap, char *matched_kw, size_t kw_cap) {
    const char *p = *pp;
    int depth = 0;
    size_t n = 0;
    int in_sq = 0, in_dq = 0;

    while (*p) {
        if (*p == '\'' && !in_dq) { in_sq = !in_sq; if (n + 1 < cap) out[n++] = *p; p++; continue; }
        if (*p == '"' && !in_sq)  { in_dq = !in_dq; if (n + 1 < cap) out[n++] = *p; p++; continue; }
        if (!in_sq && !in_dq) {
            int at_start = (n == 0 || out[n - 1] == '\n' || out[n - 1] == ';' ||
                            out[n - 1] == ' ' || out[n - 1] == '\t');
            if (at_start) {
                if ((open1 && is_word_boundary(p, open1)) ||
                    (open2 && is_word_boundary(p, open2))) {
                    depth++;
                } else if (depth == 0) {
                    const char *stops[3] = { stop1, stop2, stop3 };
                    for (int k = 0; k < 3; k++) {
                        if (stops[k] && is_word_boundary(p, stops[k])) {
                            while (n > 0 && isspace((unsigned char)out[n - 1])) n--;
                            out[n] = '\0';
                            if (matched_kw && kw_cap) {
                                strncpy(matched_kw, stops[k], kw_cap - 1U);
                                matched_kw[kw_cap - 1U] = '\0';
                            }
                            *pp = p + strlen(stops[k]);
                            return 0;
                        }
                    }
                } else if ((stop1 && is_word_boundary(p, stop1))) {
                    depth--;
                }
            }
        }
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    out[n] = '\0';
    return -1;
}

static int exec_single_command(const char *raw_cmd) {
    char toks[BASH_MAX_ARGS][128];
    int ntok = 0;
    const char *p = raw_cmd;
    while (ntok < (int)BASH_MAX_ARGS && read_raw_token(&p, toks[ntok], sizeof(toks[0]))) {
        ntok++;
    }
    if (ntok == 0) return g_bash.last_status;

    /* Separate leading VAR=VAL assignments, redirections, and argv */
    char argv_buf[BASH_MAX_ARGS][128];
    char *argv[BASH_MAX_ARGS];
    int argc = 0;

    char redir_in[64] = {0}, redir_out[64] = {0}, redir_err[64] = {0}, here_str[128] = {0};
    int redir_app = 0, err_to_out = 0;

    int i = 0;
    /* Handle pure/leading assignments */
    int assign_only = 1;
    for (int k = 0; k < ntok; k++) {
        char *eq = strchr(toks[k], '=');
        if (!eq || eq == toks[k] || !is_ident_start(toks[k][0])) { assign_only = 0; break; }
    }
    if (assign_only) {
        for (int k = 0; k < ntok; k++) {
            char *eq = strchr(toks[k], '=');
            *eq = '\0';
            char val[128];
            bash_expand_word(eq + 1, val, sizeof(val));
            bash_set_var(toks[k], val, -1);
        }
        return 0;
    }

    while (i < ntok) {
        if ((strcmp(toks[i], ">") == 0 || strcmp(toks[i], ">>") == 0) && i + 1 < ntok) {
            redir_app = (toks[i][1] == '>');
            bash_expand_word(toks[i + 1], redir_out, sizeof(redir_out));
            i += 2;
        } else if (strcmp(toks[i], "<") == 0 && i + 1 < ntok) {
            bash_expand_word(toks[i + 1], redir_in, sizeof(redir_in));
            i += 2;
        } else if (strcmp(toks[i], "<<<") == 0 && i + 1 < ntok) {
            bash_expand_word(toks[i + 1], here_str, sizeof(here_str));
            i += 2;
        } else if (strcmp(toks[i], "2>") == 0 && i + 1 < ntok) {
            bash_expand_word(toks[i + 1], redir_err, sizeof(redir_err));
            i += 2;
        } else if (strcmp(toks[i], "2>&1") == 0) {
            err_to_out = 1;
            i++;
        } else {
            bash_expand_word(toks[i], argv_buf[argc], sizeof(argv_buf[0]));
            argv[argc] = argv_buf[argc];
            argc++;
            i++;
        }
    }
    argv[argc] = NULL;
    if (argc == 0) return 0;

    /* Alias expansion for first word */
    const char *al = bash_get_alias(argv[0]);
    if (al && g_bash.depth < (int)BASH_MAX_DEPTH) {
        char expanded[256];
        size_t pos = 0;
        snprintf(expanded, sizeof(expanded), "%s", al);
        pos = strlen(expanded);
        for (int k = 1; k < argc && pos + 2 < sizeof(expanded); k++) {
            expanded[pos++] = ' ';
            size_t l = strlen(argv[k]);
            if (pos + l >= sizeof(expanded)) l = sizeof(expanded) - pos - 1U;
            memcpy(expanded + pos, argv[k], l);
            pos += l;
            expanded[pos] = '\0';
        }
        g_bash.depth++;
        int rc = bash_exec(expanded);
        g_bash.depth--;
        return rc;
    }

    /* Save FDs before redirections */
    int saved_in = g_k.fd_tab[LAOS_STDIN_FD];
    int saved_out = g_k.fd_tab[LAOS_STDOUT_FD];
    int saved_err = g_k.fd_tab[LAOS_STDERR_FD];
    if (saved_in >= 0)  g_k.ofiles[saved_in].refcnt++;
    if (saved_out >= 0) g_k.ofiles[saved_out].refcnt++;
    if (saved_err >= 0) g_k.ofiles[saved_err].refcnt++;

    int tmp_in = -1, tmp_out = -1, tmp_err = -1;
    int here_pipe[2] = {-1, -1};
    int rc = 0;

    if (here_str[0]) {
        if (laos_syscall(SYS_PIPE, (intptr_t)here_pipe, 0, 0) == 0) {
            laos_syscall(SYS_WRITE, here_pipe[1], (intptr_t)here_str, (intptr_t)strlen(here_str));
            laos_syscall(SYS_WRITE, here_pipe[1], (intptr_t)"\n", 1);
            laos_syscall(SYS_CLOSE, here_pipe[1], 0, 0);
            here_pipe[1] = -1;
            laos_syscall(SYS_DUP2, here_pipe[0], LAOS_STDIN_FD, 0);
        }
    } else if (redir_in[0]) {
        char rp[64]; bash_resolve_path(redir_in, rp, sizeof(rp));
        tmp_in = (int)laos_syscall(SYS_OPEN, (intptr_t)rp, LAOS_O_RDONLY, 0);
        if (tmp_in < 0) { rc = 1; goto restore_fds; }
        laos_syscall(SYS_DUP2, tmp_in, LAOS_STDIN_FD, 0);
    }
    if (redir_out[0]) {
        char rp[64]; bash_resolve_path(redir_out, rp, sizeof(rp));
        uint16_t fl = LAOS_O_WRONLY | LAOS_O_CREAT | (redir_app ? LAOS_O_APPEND : LAOS_O_TRUNC);
        tmp_out = (int)laos_syscall(SYS_OPEN, (intptr_t)rp, fl, 0644);
        if (tmp_out < 0) { rc = 1; goto restore_fds; }
        laos_syscall(SYS_DUP2, tmp_out, LAOS_STDOUT_FD, 0);
    }
    if (redir_err[0]) {
        char rp[64]; bash_resolve_path(redir_err, rp, sizeof(rp));
        tmp_err = (int)laos_syscall(SYS_OPEN, (intptr_t)rp, LAOS_O_WRONLY | LAOS_O_CREAT | LAOS_O_TRUNC, 0644);
        if (tmp_err < 0) { rc = 1; goto restore_fds; }
        laos_syscall(SYS_DUP2, tmp_err, LAOS_STDERR_FD, 0);
    } else if (err_to_out) {
        laos_syscall(SYS_DUP2, LAOS_STDOUT_FD, LAOS_STDERR_FD, 0);
    }

    /* Dispatch order: 1) shell function, 2) builtin table, 3) /bin table */
    const char *fbody = bash_get_func(argv[0]);
    if (fbody && g_bash.depth < (int)BASH_MAX_DEPTH) {
        int old_argc = g_bash.pos_argc;
        char old_argv[10][64];
        memcpy(old_argv, g_bash.pos_argv, sizeof(old_argv));
        g_bash.pos_argc = (argc - 1 < 9) ? (argc - 1) : 9;
        strncpy(g_bash.pos_argv[0], argv[0], 63);
        for (int k = 1; k <= g_bash.pos_argc; k++) {
            strncpy(g_bash.pos_argv[k], argv[k], 63);
            g_bash.pos_argv[k][63] = '\0';
        }
        g_bash.depth++;
        g_bash.in_return = 0;
        rc = bash_exec(fbody);
        if (g_bash.in_return) { rc = g_bash.return_code; g_bash.in_return = 0; }
        g_bash.depth--;
        g_bash.pos_argc = old_argc;
        memcpy(g_bash.pos_argv, old_argv, sizeof(old_argv));
    } else {
        bash_builtin_fn bi = bash_resolve_builtin(argv[0]);
        if (bi) {
            rc = bi(argc, argv);
        } else {
            laos_main_fn fn = laos_resolve_bin(argv[0]);
            if (fn) rc = fn(argc, argv);
            else rc = -LAOS_ENOENT;
        }
    }

restore_fds:
    if (here_pipe[0] >= 0) laos_syscall(SYS_CLOSE, here_pipe[0], 0, 0);
    if (tmp_in >= 0)  laos_syscall(SYS_CLOSE, tmp_in, 0, 0);
    if (tmp_out >= 0) laos_syscall(SYS_CLOSE, tmp_out, 0, 0);
    if (tmp_err >= 0) laos_syscall(SYS_CLOSE, tmp_err, 0, 0);

    if (g_k.fd_tab[LAOS_STDIN_FD] != saved_in) {
        laos_syscall(SYS_CLOSE, LAOS_STDIN_FD, 0, 0);
        g_k.fd_tab[LAOS_STDIN_FD] = saved_in;
    } else if (saved_in >= 0) g_k.ofiles[saved_in].refcnt--;

    if (g_k.fd_tab[LAOS_STDOUT_FD] != saved_out) {
        laos_syscall(SYS_CLOSE, LAOS_STDOUT_FD, 0, 0);
        g_k.fd_tab[LAOS_STDOUT_FD] = saved_out;
    } else if (saved_out >= 0) g_k.ofiles[saved_out].refcnt--;

    if (g_k.fd_tab[LAOS_STDERR_FD] != saved_err) {
        laos_syscall(SYS_CLOSE, LAOS_STDERR_FD, 0, 0);
        g_k.fd_tab[LAOS_STDERR_FD] = saved_err;
    } else if (saved_err >= 0) g_k.ofiles[saved_err].refcnt--;

    g_bash.last_status = rc;
    return rc;
}

/* Split a pipeline on unquoted single '|' (not '||') and connect via real SYS_PIPE + SYS_DUP2 */
static int exec_pipeline(const char *line) {
    char stages[4][192];
    int nstages = 0;
    const char *p = line;
    const char *st = p;
    int in_sq = 0, in_dq = 0, sub_d = 0;

    while (*p && nstages < 4) {
        if (*p == '\'' && !in_dq && !sub_d) in_sq = !in_sq;
        else if (*p == '"' && !in_sq && !sub_d) in_dq = !in_dq;
        else if (!in_sq && p[0] == '$' && p[1] == '(') { sub_d++; p += 2; continue; }
        else if (sub_d > 0 && *p == '(') sub_d++;
        else if (sub_d > 0 && *p == ')') sub_d--;
        else if (!in_sq && !in_dq && !sub_d && *p == '|' && p[1] != '|') {
            size_t len = (size_t)(p - st);
            if (len >= sizeof(stages[0])) len = sizeof(stages[0]) - 1U;
            memcpy(stages[nstages], st, len); stages[nstages][len] = '\0';
            nstages++;
            st = p + 1;
        }
        p++;
    }
    if (nstages < 4) {
        size_t len = (size_t)(p - st);
        if (len >= sizeof(stages[0])) len = sizeof(stages[0]) - 1U;
        memcpy(stages[nstages], st, len); stages[nstages][len] = '\0';
        nstages++;
    }
    if (nstages == 1) return exec_single_command(stages[0]);

    int prev_rfd = -1, rc = 0;
    for (int s = 0; s < nstages; s++) {
        int saved_in = g_k.fd_tab[LAOS_STDIN_FD];
        int saved_out = g_k.fd_tab[LAOS_STDOUT_FD];
        if (saved_in >= 0)  g_k.ofiles[saved_in].refcnt++;
        if (saved_out >= 0) g_k.ofiles[saved_out].refcnt++;
        int pfd[2] = {-1, -1};

        if (prev_rfd >= 0) laos_syscall(SYS_DUP2, prev_rfd, LAOS_STDIN_FD, 0);
        if (s + 1 < nstages) {
            if (laos_syscall(SYS_PIPE, (intptr_t)pfd, 0, 0) < 0) return -LAOS_ENOMEM;
            laos_syscall(SYS_DUP2, pfd[1], LAOS_STDOUT_FD, 0);
        }

        rc = exec_single_command(stages[s]);

        if (pfd[1] >= 0) laos_syscall(SYS_CLOSE, pfd[1], 0, 0);
        if (prev_rfd >= 0) laos_syscall(SYS_CLOSE, prev_rfd, 0, 0);
        if (g_k.fd_tab[LAOS_STDIN_FD] != saved_in) {
            laos_syscall(SYS_CLOSE, LAOS_STDIN_FD, 0, 0);
            g_k.fd_tab[LAOS_STDIN_FD] = saved_in;
        } else if (saved_in >= 0) g_k.ofiles[saved_in].refcnt--;
        if (g_k.fd_tab[LAOS_STDOUT_FD] != saved_out) {
            laos_syscall(SYS_CLOSE, LAOS_STDOUT_FD, 0, 0);
            g_k.fd_tab[LAOS_STDOUT_FD] = saved_out;
        } else if (saved_out >= 0) g_k.ofiles[saved_out].refcnt--;
        prev_rfd = pfd[0];
    }
    if (prev_rfd >= 0) laos_syscall(SYS_CLOSE, prev_rfd, 0, 0);
    return rc;
}

/* Execute command with && / || short-circuiting */
static int exec_and_or(const char *line) {
    const char *p = line;
    int rc = 0;
    int next_op = 0; /* 0=run, 1=&&, 2=|| */
    while (*p) {
        skip_hws(&p);
        if (!*p) break;
        const char *st = p;
        int in_sq = 0, in_dq = 0, sub_d = 0;
        int op = 0;
        while (*p) {
            if (*p == '\'' && !in_dq && !sub_d) in_sq = !in_sq;
            else if (*p == '"' && !in_sq && !sub_d) in_dq = !in_dq;
            else if (!in_sq && p[0] == '$' && p[1] == '(') { sub_d++; p += 2; continue; }
            else if (sub_d > 0 && *p == '(') sub_d++;
            else if (sub_d > 0 && *p == ')') sub_d--;
            else if (!in_sq && !in_dq && !sub_d) {
                if (p[0] == '&' && p[1] == '&') { op = 1; break; }
                if (p[0] == '|' && p[1] == '|') { op = 2; break; }
            }
            p++;
        }
        char seg[256];
        size_t len = (size_t)(p - st);
        if (len >= sizeof(seg)) len = sizeof(seg) - 1U;
        memcpy(seg, st, len); seg[len] = '\0';
        if (op) p += 2;

        int run = (next_op == 0) || (next_op == 1 && rc == 0) || (next_op == 2 && rc != 0);
        if (run) rc = exec_pipeline(seg);
        next_op = op;
    }
    return rc;
}

/* Parse & execute compound statements (if/for/while/until/case/function) or simple lines */
int bash_exec(const char *script) {
    bash_init();
    if (!script) return 0;
    if (g_bash.depth >= (int)BASH_MAX_DEPTH) return 1;

    const char *p = script;
    int rc = 0;

    while (*p && !g_bash.should_exit && !g_bash.in_return && !g_bash.loop_break && !g_bash.loop_continue) {
        skip_ws_nl(&p);
        if (!*p) break;

        /* 1. if <cond>; then <body> [elif <cond>; then <body>] [else <body>] fi */
        if (is_word_boundary(p, "if")) {
            p += 2;
            char cond[128], body[256], kw[16];
            if (extract_until_kw(&p, NULL, NULL, "then", NULL, NULL, cond, sizeof(cond), kw, sizeof(kw)) != 0)
                return 2;
            int done = 0;
            int matched = (bash_exec(cond) == 0);
            for (;;) {
                if (extract_until_kw(&p, "if", NULL, "fi", "elif", "else", body, sizeof(body), kw, sizeof(kw)) != 0)
                    return 2;
                if (matched && !done) { rc = bash_exec(body); done = 1; }
                if (strcmp(kw, "fi") == 0) break;
                if (strcmp(kw, "else") == 0) {
                    if (extract_until_kw(&p, "if", NULL, "fi", NULL, NULL, body, sizeof(body), kw, sizeof(kw)) != 0)
                        return 2;
                    if (!done) rc = bash_exec(body);
                    break;
                }
                /* elif */
                if (extract_until_kw(&p, NULL, NULL, "then", NULL, NULL, cond, sizeof(cond), kw, sizeof(kw)) != 0)
                    return 2;
                matched = (!done && bash_exec(cond) == 0);
            }
            continue;
        }

        /* 2. for <var> in <items...>; do <body>; done */
        if (is_word_boundary(p, "for")) {
            p += 3;
            char var[BASH_VAR_NAME_LEN];
            read_raw_token(&p, var, sizeof(var));
            char kw_in[16];
            read_raw_token(&p, kw_in, sizeof(kw_in));
            char items_raw[192], body[256], kw[16];
            if (extract_until_kw(&p, NULL, NULL, "do", NULL, NULL, items_raw, sizeof(items_raw), kw, sizeof(kw)) != 0)
                return 2;
            if (extract_until_kw(&p, "for", "while", "done", NULL, NULL, body, sizeof(body), kw, sizeof(kw)) != 0)
                return 2;
            const char *ip = items_raw;
            char tok[128];
            while (read_raw_token(&ip, tok, sizeof(tok))) {
                char exp[128];
                bash_expand_word(tok, exp, sizeof(exp));
                bash_set_var(var, exp, -1);
                rc = bash_exec(body);
                if (g_bash.loop_break) { g_bash.loop_break = 0; break; }
                if (g_bash.loop_continue) { g_bash.loop_continue = 0; continue; }
                if (g_bash.in_return || g_bash.should_exit) break;
            }
            continue;
        }

        /* 3. while / until <cond>; do <body>; done */
        if (is_word_boundary(p, "while") || is_word_boundary(p, "until")) {
            int is_until = (*p == 'u');
            p += 5;
            char cond[128], body[256], kw[16];
            if (extract_until_kw(&p, NULL, NULL, "do", NULL, NULL, cond, sizeof(cond), kw, sizeof(kw)) != 0)
                return 2;
            if (extract_until_kw(&p, "while", "for", "done", NULL, NULL, body, sizeof(body), kw, sizeof(kw)) != 0)
                return 2;
            int guard = 0;
            while (guard++ < 256) {
                int c = (bash_exec(cond) == 0);
                if (is_until ? c : !c) break;
                rc = bash_exec(body);
                if (g_bash.loop_break) { g_bash.loop_break = 0; break; }
                if (g_bash.loop_continue) { g_bash.loop_continue = 0; continue; }
                if (g_bash.in_return || g_bash.should_exit) break;
            }
            continue;
        }

        /* 4. case <word> in pat) body ;; ... esac */
        if (is_word_boundary(p, "case")) {
            p += 4;
            char word_raw[128], word[128], kw_in[16], rest[256], kw[16];
            read_raw_token(&p, word_raw, sizeof(word_raw));
            bash_expand_word(word_raw, word, sizeof(word));
            read_raw_token(&p, kw_in, sizeof(kw_in));
            if (extract_until_kw(&p, "case", NULL, "esac", NULL, NULL, rest, sizeof(rest), kw, sizeof(kw)) != 0)
                return 2;
            const char *cp = rest;
            while (*cp) {
                skip_ws_nl(&cp);
                if (!*cp) break;
                const char *rp = strchr(cp, ')');
                if (!rp) break;
                char pat[64];
                size_t pl = (size_t)(rp - cp);
                if (pl >= sizeof(pat)) pl = sizeof(pat) - 1U;
                memcpy(pat, cp, pl); pat[pl] = '\0';
                cp = rp + 1;
                const char *end = strstr(cp, ";;");
                char arm[192];
                size_t al = end ? (size_t)(end - cp) : strlen(cp);
                if (al >= sizeof(arm)) al = sizeof(arm) - 1U;
                memcpy(arm, cp, al); arm[al] = '\0';
                cp = end ? (end + 2) : (cp + al);
                if (glob_match(pat, word)) { rc = bash_exec(arm); break; }
            }
            continue;
        }

        /* 5. Function definition: fname() { body } */
        if (is_ident_start(*p)) {
            const char *scan = p;
            while (is_ident_char(*scan)) scan++;
            size_t fnlen = (size_t)(scan - p);
            while (*scan == ' ' || *scan == '\t') scan++;
            if (scan[0] == '(' && scan[1] == ')') {
                char fname[BASH_VAR_NAME_LEN];
                if (fnlen >= sizeof(fname)) fnlen = sizeof(fname) - 1U;
                memcpy(fname, p, fnlen); fname[fnlen] = '\0';
                scan += 2;
                skip_ws_nl(&scan);
                if (*scan == '{') {
                    scan++;
                    const char *bst = scan;
                    int bdepth = 1;
                    while (*scan && bdepth > 0) {
                        if (*scan == '{') bdepth++;
                        else if (*scan == '}') bdepth--;
                        if (bdepth > 0) scan++;
                    }
                    char fbody[BASH_FUNC_BODY_LEN];
                    size_t bl = (size_t)(scan - bst);
                    if (bl >= sizeof(fbody)) bl = sizeof(fbody) - 1U;
                    memcpy(fbody, bst, bl); fbody[bl] = '\0';
                    if (*scan == '}') scan++;
                    bash_set_func(fname, fbody);
                    p = scan;
                    continue;
                }
            }
        }

        /* 6. Simple command line up to unquoted ';', '\n', or '#' */
        const char *st = p;
        int in_sq = 0, in_dq = 0, sub_d = 0;
        while (*p) {
            if (*p == '\'' && !in_dq && !sub_d) in_sq = !in_sq;
            else if (*p == '"' && !in_sq && !sub_d) in_dq = !in_dq;
            else if (!in_sq && p[0] == '$' && p[1] == '(') { sub_d++; p += 2; continue; }
            else if (sub_d > 0 && *p == '(') sub_d++;
            else if (sub_d > 0 && *p == ')') sub_d--;
            else if (!in_sq && !in_dq && !sub_d) {
                if (*p == '\n' || *p == ';') break;
                if (*p == '#' && (p == st || isspace((unsigned char)p[-1]))) break;
            }
            p++;
        }
        char line[256];
        size_t len = (size_t)(p - st);
        if (len >= sizeof(line)) len = sizeof(line) - 1U;
        memcpy(line, st, len); line[len] = '\0';
        if (*p == ';' || *p == '\n') p++;
        if (line[0]) rc = exec_and_or(line);
    }
    return rc;
}

int bash_exec_capture(const char *cmd, char *out, size_t cap) {
    if (!out || cap == 0) return -1;
    out[0] = '\0';
    int saved_out = g_k.fd_tab[LAOS_STDOUT_FD];
    if (saved_out >= 0) g_k.ofiles[saved_out].refcnt++;
    int pfd[2] = {-1, -1};
    int rc = -1;
    if (laos_syscall(SYS_PIPE, (intptr_t)pfd, 0, 0) == 0) {
        laos_syscall(SYS_DUP2, pfd[1], LAOS_STDOUT_FD, 0);
        rc = bash_exec(cmd);
        laos_syscall(SYS_CLOSE, pfd[1], 0, 0);
        pfd[1] = -1;
        if (g_k.fd_tab[LAOS_STDOUT_FD] != saved_out) {
            laos_syscall(SYS_CLOSE, LAOS_STDOUT_FD, 0, 0);
            g_k.fd_tab[LAOS_STDOUT_FD] = saved_out;
        } else if (saved_out >= 0) g_k.ofiles[saved_out].refcnt--;
        intptr_t r = laos_syscall(SYS_READ, pfd[0], (intptr_t)out, (intptr_t)(cap - 1U));
        if (r > 0) out[r] = '\0';
        laos_syscall(SYS_CLOSE, pfd[0], 0, 0);
    } else if (saved_out >= 0) {
        g_k.ofiles[saved_out].refcnt--;
    }
    return rc;
}

int bash_exec_file(const char *path, int argc, char **argv) {
    char rp[64];
    bash_resolve_path(path, rp, sizeof(rp));
    int fd = (int)laos_syscall(SYS_OPEN, (intptr_t)rp, LAOS_O_RDONLY, 0);
    if (fd < 0) return 1;
    char buf[512];
    intptr_t n = laos_syscall(SYS_READ, fd, (intptr_t)buf, sizeof(buf) - 1U);
    laos_syscall(SYS_CLOSE, fd, 0, 0);
    if (n < 0) return 1;
    buf[n] = '\0';

    int old_argc = g_bash.pos_argc;
    char old_argv[10][64];
    memcpy(old_argv, g_bash.pos_argv, sizeof(old_argv));
    g_bash.pos_argc = (argc - 1 < 9) ? (argc - 1) : 9;
    if (g_bash.pos_argc < 0) g_bash.pos_argc = 0;
    strncpy(g_bash.pos_argv[0], path, 63);
    for (int i = 1; i <= g_bash.pos_argc && i < argc; i++) {
        strncpy(g_bash.pos_argv[i], argv[i], 63);
        g_bash.pos_argv[i][63] = '\0';
    }
    int rc = bash_exec(buf);
    g_bash.pos_argc = old_argc;
    memcpy(g_bash.pos_argv, old_argv, sizeof(old_argv));
    return rc;
}

int prog_bash(int argc, char **argv) {
    if (argc >= 3 && strcmp(argv[1], "-c") == 0) {
        return bash_exec(argv[2]);
    }
    if (argc >= 2) {
        return bash_exec_file(argv[1], argc - 1, argv + 1);
    }
    return 0;
}
