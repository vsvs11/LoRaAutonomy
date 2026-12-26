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
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bash_state_t g_bash;

static void safe_copy(char *dst, size_t cap, const char *src) {
    if (!cap) return;
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1U;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

void bash_init(void) {
    if (g_bash.initialized) return;
    memset(&g_bash, 0, sizeof(g_bash));
    g_bash.initialized = 1;
    safe_copy(g_bash.cwd, sizeof(g_bash.cwd), "/");
    safe_copy(g_bash.pos_argv[0], sizeof(g_bash.pos_argv[0]), "bash");
    bash_set_var("PATH", "/bin:/usr/bin", 1);
    bash_set_var("HOME", "/root", 1);
    bash_set_var("PWD", "/", 1);
    bash_set_var("USER", "root", 1);
    bash_set_var("SHELL", "/bin/bash", 1);
    bash_set_var("IFS", " \t\n", 0);
}

const char *bash_get_var(const char *name) {
    if (!name || !name[0]) return NULL;
    for (size_t i = 0; i < BASH_MAX_VARS; i++) {
        if (g_bash.vars[i].used && strcmp(g_bash.vars[i].name, name) == 0) {
            return g_bash.vars[i].val;
        }
    }
    return NULL;
}

int bash_set_var(const char *name, const char *val, int exported) {
    if (!name || !name[0]) return -1;
    for (size_t i = 0; i < BASH_MAX_VARS; i++) {
        if (g_bash.vars[i].used && strcmp(g_bash.vars[i].name, name) == 0) {
            safe_copy(g_bash.vars[i].val, sizeof(g_bash.vars[i].val), val ? val : "");
            if (exported >= 0) g_bash.vars[i].exported = (uint8_t)(exported ? 1 : 0);
            return 0;
        }
    }
    for (size_t i = 0; i < BASH_MAX_VARS; i++) {
        if (!g_bash.vars[i].used) {
            g_bash.vars[i].used = 1;
            g_bash.vars[i].exported = (uint8_t)(exported > 0 ? 1 : 0);
            safe_copy(g_bash.vars[i].name, sizeof(g_bash.vars[i].name), name);
            safe_copy(g_bash.vars[i].val, sizeof(g_bash.vars[i].val), val ? val : "");
            return 0;
        }
    }
    return -1;
}

int bash_unset_var(const char *name) {
    for (size_t i = 0; i < BASH_MAX_VARS; i++) {
        if (g_bash.vars[i].used && strcmp(g_bash.vars[i].name, name) == 0) {
            g_bash.vars[i].used = 0;
            g_bash.vars[i].name[0] = '\0';
            g_bash.vars[i].val[0] = '\0';
            return 0;
        }
    }
    return -1;
}

const char *bash_get_alias(const char *name) {
    for (size_t i = 0; i < BASH_MAX_ALIASES; i++) {
        if (g_bash.aliases[i].used && strcmp(g_bash.aliases[i].name, name) == 0) {
            return g_bash.aliases[i].val;
        }
    }
    return NULL;
}

int bash_set_alias(const char *name, const char *val) {
    if (!name || !name[0]) return -1;
    for (size_t i = 0; i < BASH_MAX_ALIASES; i++) {
        if (g_bash.aliases[i].used && strcmp(g_bash.aliases[i].name, name) == 0) {
            safe_copy(g_bash.aliases[i].val, sizeof(g_bash.aliases[i].val), val ? val : "");
            return 0;
        }
    }
    for (size_t i = 0; i < BASH_MAX_ALIASES; i++) {
        if (!g_bash.aliases[i].used) {
            g_bash.aliases[i].used = 1;
            safe_copy(g_bash.aliases[i].name, sizeof(g_bash.aliases[i].name), name);
            safe_copy(g_bash.aliases[i].val, sizeof(g_bash.aliases[i].val), val ? val : "");
            return 0;
        }
    }
    return -1;
}

int bash_unset_alias(const char *name) {
    for (size_t i = 0; i < BASH_MAX_ALIASES; i++) {
        if (g_bash.aliases[i].used && strcmp(g_bash.aliases[i].name, name) == 0) {
            g_bash.aliases[i].used = 0;
            return 0;
        }
    }
    return -1;
}

const char *bash_get_func(const char *name) {
    for (size_t i = 0; i < BASH_MAX_FUNCS; i++) {
        if (g_bash.funcs[i].used && strcmp(g_bash.funcs[i].name, name) == 0) {
            return g_bash.funcs[i].body;
        }
    }
    return NULL;
}

int bash_set_func(const char *name, const char *body) {
    if (!name || !name[0] || !body) return -1;
    for (size_t i = 0; i < BASH_MAX_FUNCS; i++) {
        if (g_bash.funcs[i].used && strcmp(g_bash.funcs[i].name, name) == 0) {
            safe_copy(g_bash.funcs[i].body, sizeof(g_bash.funcs[i].body), body);
            return 0;
        }
    }
    for (size_t i = 0; i < BASH_MAX_FUNCS; i++) {
        if (!g_bash.funcs[i].used) {
            g_bash.funcs[i].used = 1;
            safe_copy(g_bash.funcs[i].name, sizeof(g_bash.funcs[i].name), name);
            safe_copy(g_bash.funcs[i].body, sizeof(g_bash.funcs[i].body), body);
            return 0;
        }
    }
    return -1;
}

void bash_hist_push(const char *line) {
    if (!line || !line[0]) return;
    if (g_bash.hist_count < BASH_MAX_HISTORY) {
        safe_copy(g_bash.history[g_bash.hist_count++], BASH_HIST_LEN, line);
    } else {
        for (size_t i = 1; i < BASH_MAX_HISTORY; i++) {
            memcpy(g_bash.history[i - 1], g_bash.history[i], BASH_HIST_LEN);
        }
        safe_copy(g_bash.history[BASH_MAX_HISTORY - 1], BASH_HIST_LEN, line);
    }
}

void bash_resolve_path(const char *in, char *out, size_t cap) {
    if (!in || !in[0]) { safe_copy(out, cap, g_bash.cwd); return; }
    char raw[128];
    if (in[0] == '/') {
        safe_copy(raw, sizeof(raw), in);
    } else if (strcmp(g_bash.cwd, "/") == 0) {
        snprintf(raw, sizeof(raw), "/%s", in);
    } else {
        snprintf(raw, sizeof(raw), "%s/%s", g_bash.cwd, in);
    }
    /* Normalize '.', '..' and duplicate '/' */
    char parts[12][24];
    int np = 0;
    const char *p = raw;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *st = p;
        while (*p && *p != '/') p++;
        size_t len = (size_t)(p - st);
        if (len == 1 && st[0] == '.') continue;
        if (len == 2 && st[0] == '.' && st[1] == '.') {
            if (np > 0) np--;
            continue;
        }
        if (np < 12) {
            if (len >= sizeof(parts[0])) len = sizeof(parts[0]) - 1U;
            memcpy(parts[np], st, len);
            parts[np][len] = '\0';
            np++;
        }
    }
    if (np == 0) { safe_copy(out, cap, "/"); return; }
    size_t pos = 0;
    out[0] = '\0';
    for (int i = 0; i < np && pos + 2 < cap; i++) {
        out[pos++] = '/';
        size_t l = strlen(parts[i]);
        if (pos + l >= cap) l = cap - pos - 1U;
        memcpy(out + pos, parts[i], l);
        pos += l;
        out[pos] = '\0';
    }
}

/* ---- Recursive-descent integer arithmetic parser for $(( ... )) ---- */
typedef struct {
    const char *s;
    int         ok;
} arith_t;

static void a_ws(arith_t *a) {
    while (*a->s && isspace((unsigned char)*a->s)) a->s++;
}

static long a_or(arith_t *a);

static long a_primary(arith_t *a) {
    a_ws(a);
    if (*a->s == '(') {
        a->s++;
        long v = a_or(a);
        a_ws(a);
        if (*a->s == ')') a->s++;
        else a->ok = 0;
        return v;
    }
    if (*a->s == '+') { a->s++; return a_primary(a); }
    if (*a->s == '-') { a->s++; return -a_primary(a); }
    if (*a->s == '!') { a->s++; return !a_primary(a); }
    if (*a->s == '$') { a->s++; }
    if (isdigit((unsigned char)*a->s)) {
        char *end = NULL;
        long v = strtol(a->s, &end, 0);
        a->s = end;
        return v;
    }
    if (isalpha((unsigned char)*a->s) || *a->s == '_') {
        char name[BASH_VAR_NAME_LEN];
        size_t n = 0;
        while ((isalnum((unsigned char)*a->s) || *a->s == '_') && n + 1 < sizeof(name)) {
            name[n++] = *a->s++;
        }
        name[n] = '\0';
        const char *val = bash_get_var(name);
        return val ? strtol(val, NULL, 0) : 0;
    }
    a->ok = 0;
    return 0;
}

static long a_mul(arith_t *a) {
    long v = a_primary(a);
    for (;;) {
        a_ws(a);
        char op = *a->s;
        if (op == '*' || op == '/' || op == '%') {
            a->s++;
            long r = a_primary(a);
            if (op == '*') v *= r;
            else if (r == 0) { a->ok = 0; return 0; }
            else if (op == '/') v /= r;
            else v %= r;
        } else break;
    }
    return v;
}

static long a_add(arith_t *a) {
    long v = a_mul(a);
    for (;;) {
        a_ws(a);
        char op = *a->s;
        if (op == '+' || op == '-') {
            a->s++;
            long r = a_mul(a);
            v = (op == '+') ? (v + r) : (v - r);
        } else break;
    }
    return v;
}

static long a_cmp(arith_t *a) {
    long v = a_add(a);
    for (;;) {
        a_ws(a);
        if (a->s[0] == '<' && a->s[1] == '=') { a->s += 2; v = (v <= a_add(a)); }
        else if (a->s[0] == '>' && a->s[1] == '=') { a->s += 2; v = (v >= a_add(a)); }
        else if (a->s[0] == '=') {
            if (a->s[1] == '=') a->s += 2; else a->s += 1;
            v = (v == a_add(a));
        }
        else if (a->s[0] == '!' && a->s[1] == '=') { a->s += 2; v = (v != a_add(a)); }
        else if (a->s[0] == '<') { a->s++; v = (v < a_add(a)); }
        else if (a->s[0] == '>') { a->s++; v = (v > a_add(a)); }
        else break;
    }
    return v;
}

static long a_and(arith_t *a) {
    long v = a_cmp(a);
    for (;;) {
        a_ws(a);
        if (a->s[0] == '&' && a->s[1] == '&') { a->s += 2; long r = a_cmp(a); v = (v && r); }
        else break;
    }
    return v;
}

static long a_or(arith_t *a) {
    long v = a_and(a);
    for (;;) {
        a_ws(a);
        if (a->s[0] == '|' && a->s[1] == '|') { a->s += 2; long r = a_and(a); v = (v || r); }
        else break;
    }
    return v;
}

long bash_eval_arith(const char *expr, int *ok) {
    arith_t a = { expr ? expr : "", 1 };
    long v = a_or(&a);
    a_ws(&a);
    if (*a.s != '\0') a.ok = 0;
    if (ok) *ok = a.ok;
    return v;
}

/* ---- Word expansion: quotes, $VAR, ${VAR:-def}, ${#VAR}, $((expr)), $(cmd) ---- */
static void append_str(char *dst, size_t cap, size_t *pos, const char *s) {
    while (*s && *pos + 1 < cap) {
        dst[(*pos)++] = *s++;
    }
    dst[*pos] = '\0';
}

static int lookup_special_or_var(const char *name, char *out, size_t cap) {
    if (strcmp(name, "?") == 0) { snprintf(out, cap, "%d", g_bash.last_status); return 1; }
    if (strcmp(name, "$") == 0) { snprintf(out, cap, "%ld", (long)laos_syscall(SYS_GETPID, 0, 0, 0)); return 1; }
    if (strcmp(name, "#") == 0) { snprintf(out, cap, "%d", g_bash.pos_argc); return 1; }
    if (strcmp(name, "@") == 0 || strcmp(name, "*") == 0) {
        size_t p = 0; out[0] = '\0';
        for (int i = 1; i <= g_bash.pos_argc && i < 10; i++) {
            if (i > 1) append_str(out, cap, &p, " ");
            append_str(out, cap, &p, g_bash.pos_argv[i]);
        }
        return 1;
    }
    if (name[0] >= '0' && name[0] <= '9' && name[1] == '\0') {
        int idx = name[0] - '0';
        if (idx <= g_bash.pos_argc) safe_copy(out, cap, g_bash.pos_argv[idx]);
        else out[0] = '\0';
        return 1;
    }
    const char *v = bash_get_var(name);
    if (v) { safe_copy(out, cap, v); return 1; }
    out[0] = '\0';
    return 0;
}

int bash_expand_word(const char *src, char *dst, size_t cap) {
    size_t pos = 0;
    dst[0] = '\0';
    int in_sq = 0, in_dq = 0;
    const char *p = src;

    while (*p && pos + 1 < cap) {
        if (*p == '\'' && !in_dq) {
            in_sq = !in_sq;
            p++;
            continue;
        }
        if (*p == '"' && !in_sq) {
            in_dq = !in_dq;
            p++;
            continue;
        }
        if (*p == '\\' && !in_sq && p[1]) {
            if (in_dq && p[1] != '"' && p[1] != '\\' && p[1] != '$' && p[1] != '`') {
                dst[pos++] = *p++;
            } else {
                p++;
                dst[pos++] = *p++;
            }
            dst[pos] = '\0';
            continue;
        }
        if (*p == '$' && !in_sq) {
            p++;
            if (p[0] == '(' && p[1] == '(') {
                /* Arithmetic expansion $(( ... )) */
                p += 2;
                const char *st = p;
                int depth = 0;
                while (*p) {
                    if (p[0] == '(') depth++;
                    else if (p[0] == ')' && depth == 0 && p[1] == ')') break;
                    else if (p[0] == ')') depth--;
                    p++;
                }
                char expr[128];
                size_t len = (size_t)(p - st);
                if (len >= sizeof(expr)) len = sizeof(expr) - 1U;
                memcpy(expr, st, len); expr[len] = '\0';
                if (p[0] == ')' && p[1] == ')') p += 2;
                char exp_expr[128];
                bash_expand_word(expr, exp_expr, sizeof(exp_expr));
                int ok = 0;
                long val = bash_eval_arith(exp_expr, &ok);
                char num[32];
                snprintf(num, sizeof(num), "%ld", ok ? val : 0L);
                append_str(dst, cap, &pos, num);
                continue;
            }
            if (*p == '(') {
                /* Command substitution $( ... ) */
                p++;
                const char *st = p;
                int depth = 1;
                while (*p && depth > 0) {
                    if (*p == '(') depth++;
                    else if (*p == ')') depth--;
                    if (depth > 0) p++;
                }
                char subcmd[192];
                size_t len = (size_t)(p - st);
                if (len >= sizeof(subcmd)) len = sizeof(subcmd) - 1U;
                memcpy(subcmd, st, len); subcmd[len] = '\0';
                if (*p == ')') p++;
                char subout[256];
                bash_exec_capture(subcmd, subout, sizeof(subout));
                /* Strip trailing newlines like real Bash */
                size_t sl = strlen(subout);
                while (sl > 0 && subout[sl - 1] == '\n') subout[--sl] = '\0';
                append_str(dst, cap, &pos, subout);
                continue;
            }
            if (*p == '{') {
                p++;
                int get_len = 0;
                if (*p == '#') { get_len = 1; p++; }
                const char *st = p;
                while (*p && *p != '}' && !(p[0] == ':' && (p[1] == '-' || p[1] == '='))) p++;
                char name[BASH_VAR_NAME_LEN];
                size_t nl = (size_t)(p - st);
                if (nl >= sizeof(name)) nl = sizeof(name) - 1U;
                memcpy(name, st, nl); name[nl] = '\0';
                char op = '\0';
                char def[128] = {0};
                if (p[0] == ':' && (p[1] == '-' || p[1] == '=')) {
                    op = p[1];
                    p += 2;
                    const char *ds = p;
                    while (*p && *p != '}') p++;
                    size_t dl = (size_t)(p - ds);
                    if (dl >= sizeof(def)) dl = sizeof(def) - 1U;
                    memcpy(def, ds, dl); def[dl] = '\0';
                }
                if (*p == '}') p++;
                char val[128];
                int found = lookup_special_or_var(name, val, sizeof(val));
                if (get_len) {
                    char num[24];
                    snprintf(num, sizeof(num), "%u", (unsigned)strlen(val));
                    append_str(dst, cap, &pos, num);
                } else if ((!found || val[0] == '\0') && op) {
                    char exp_def[128];
                    bash_expand_word(def, exp_def, sizeof(exp_def));
                    if (op == '=') bash_set_var(name, exp_def, -1);
                    append_str(dst, cap, &pos, exp_def);
                } else {
                    append_str(dst, cap, &pos, val);
                }
                continue;
            }
            /* Simple $VAR or $? $$ $# $@ $* $0..$9 */
            char name[BASH_VAR_NAME_LEN];
            if (*p == '?' || *p == '$' || *p == '#' || *p == '@' || *p == '*' || isdigit((unsigned char)*p)) {
                name[0] = *p++; name[1] = '\0';
            } else if (isalpha((unsigned char)*p) || *p == '_') {
                size_t n = 0;
                while ((isalnum((unsigned char)*p) || *p == '_') && n + 1 < sizeof(name)) {
                    name[n++] = *p++;
                }
                name[n] = '\0';
            } else {
                dst[pos++] = '$';
                dst[pos] = '\0';
                continue;
            }
            char val[128];
            lookup_special_or_var(name, val, sizeof(val));
            append_str(dst, cap, &pos, val);
            continue;
        }
        dst[pos++] = *p++;
        dst[pos] = '\0';
    }
    return 0;
}
