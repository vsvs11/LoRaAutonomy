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
 * lcc — Portable Mini-C Recursive-Descent Compiler targeting LAOS Bytecode VM.
 * lrun — Executes compiled .lbin binaries loaded from VFS via syscalls.
 *
 * Supported grammar:
 *   stmt   := 'let' ident '=' expr ';'
 *           | ident '=' expr ';'
 *           | 'print' '(' expr ')' ';'
 *   expr   := term (('+' | '-') term)*
 *   term   := factor (('*' | '/' | '%') factor)*
 *   factor := INT | ident | '(' expr ')' | '-' factor
 */

#include "laos/syscall.h"
#include "laos/errno.h"
#include "laos_vm.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p;
    uint8_t    *out;
    size_t      cap;
    size_t      pos;
    int         err;
} lcc_t;

static void emit1(lcc_t *c, uint8_t b) {
    if (c->pos + 1U > c->cap) { c->err = -1; return; }
    c->out[c->pos++] = b;
}

static void emit_push(lcc_t *c, int32_t v) {
    uint32_t u = (uint32_t)v;
    if (c->pos + 5U > c->cap) { c->err = -1; return; }
    c->out[c->pos++] = VM_OP_PUSH;
    c->out[c->pos++] = (uint8_t)(u & 0xFFU);
    c->out[c->pos++] = (uint8_t)((u >> 8) & 0xFFU);
    c->out[c->pos++] = (uint8_t)((u >> 16) & 0xFFU);
    c->out[c->pos++] = (uint8_t)((u >> 24) & 0xFFU);
}

static void skip_ws(lcc_t *c) {
    while (*c->p && isspace((unsigned char)*c->p)) c->p++;
}

static void parse_expr(lcc_t *c);

static int var_slot(const char *name) {
    unsigned char ch = (unsigned char)tolower((unsigned char)name[0]);
    if (ch >= 'a' && ch <= 'p') return (int)(ch - 'a');
    return (int)(ch % LAOS_VM_REGS_MAX);
}

static void parse_ident(lcc_t *c, char *buf, size_t cap) {
    skip_ws(c);
    size_t n = 0;
    while (*c->p && (isalnum((unsigned char)*c->p) || *c->p == '_') && n + 1U < cap) {
        buf[n++] = *c->p++;
    }
    buf[n] = '\0';
}

static void parse_factor(lcc_t *c) {
    skip_ws(c);
    if (*c->p == '(') {
        c->p++;
        parse_expr(c);
        skip_ws(c);
        if (*c->p == ')') c->p++;
        else c->err = -2;
    } else if (*c->p == '-') {
        c->p++;
        emit_push(c, 0);
        parse_factor(c);
        emit1(c, VM_OP_SUB);
    } else if (isdigit((unsigned char)*c->p)) {
        char *end = NULL;
        long v = strtol(c->p, &end, 0);
        c->p = end;
        emit_push(c, (int32_t)v);
    } else if (isalpha((unsigned char)*c->p)) {
        char id[16];
        parse_ident(c, id, sizeof(id));
        emit1(c, VM_OP_LOAD);
        emit1(c, (uint8_t)var_slot(id));
    } else {
        c->err = -3;
    }
}

static void parse_term(lcc_t *c) {
    parse_factor(c);
    for (;;) {
        skip_ws(c);
        char op = *c->p;
        if (op != '*' && op != '/' && op != '%') break;
        c->p++;
        parse_factor(c);
        emit1(c, (op == '*') ? VM_OP_MUL : (op == '/' ? VM_OP_DIV : VM_OP_MOD));
    }
}

static void parse_expr(lcc_t *c) {
    parse_term(c);
    for (;;) {
        skip_ws(c);
        char op = *c->p;
        if (op != '+' && op != '-') break;
        c->p++;
        parse_term(c);
        emit1(c, (op == '+') ? VM_OP_ADD : VM_OP_SUB);
    }
}

static int compile_src(const char *src, uint8_t *out, size_t cap) {
    lcc_t c = { .p = src, .out = out, .cap = cap, .pos = 0, .err = 0 };
    while (!c.err) {
        skip_ws(&c);
        if (!*c.p) break;
        char kw[16];
        parse_ident(&c, kw, sizeof(kw));
        if (strcmp(kw, "let") == 0) {
            char vname[16];
            parse_ident(&c, vname, sizeof(vname));
            skip_ws(&c);
            if (*c.p != '=') { c.err = -4; break; }
            c.p++;
            parse_expr(&c);
            emit1(&c, VM_OP_STORE);
            emit1(&c, (uint8_t)var_slot(vname));
        } else if (strcmp(kw, "print") == 0) {
            skip_ws(&c);
            if (*c.p != '(') { c.err = -5; break; }
            c.p++;
            parse_expr(&c);
            skip_ws(&c);
            if (*c.p != ')') { c.err = -6; break; }
            c.p++;
            emit1(&c, VM_OP_PRINT);
        } else if (kw[0]) {
            skip_ws(&c);
            if (*c.p != '=') { c.err = -7; break; }
            c.p++;
            parse_expr(&c);
            emit1(&c, VM_OP_STORE);
            emit1(&c, (uint8_t)var_slot(kw));
        } else {
            c.err = -8;
            break;
        }
        skip_ws(&c);
        if (*c.p == ';') c.p++;
    }
    emit1(&c, VM_OP_HALT);
    return c.err ? c.err : (int)c.pos;
}

/* Usage: lcc <src.lc> -o <out.lbin> */
int prog_lcc(int argc, char **argv) {
    if (argc < 4 || strcmp(argv[2], "-o") != 0) {
        const char *u = "usage: lcc <src.lc> -o <out.lbin>\n";
        laos_syscall(SYS_WRITE, LAOS_STDERR_FD, (intptr_t)u, (intptr_t)strlen(u));
        return 1;
    }
    intptr_t sfd = laos_syscall(SYS_OPEN, (intptr_t)argv[1], LAOS_O_RDONLY, 0);
    if (sfd < 0) return (int)-sfd;
    char src[512];
    intptr_t sn = laos_syscall(SYS_READ, sfd, (intptr_t)src, sizeof(src) - 1U);
    laos_syscall(SYS_CLOSE, sfd, 0, 0);
    if (sn <= 0) return 1;
    src[sn] = '\0';

    uint8_t bin[256];
    int bn = compile_src(src, bin, sizeof(bin));
    if (bn < 0) {
        char e[64];
        snprintf(e, sizeof(e), "lcc: compile error %d\n", bn);
        laos_syscall(SYS_WRITE, LAOS_STDERR_FD, (intptr_t)e, (intptr_t)strlen(e));
        return 1;
    }
    intptr_t dfd = laos_syscall(SYS_OPEN, (intptr_t)argv[3], LAOS_O_WRONLY | LAOS_O_CREAT | LAOS_O_TRUNC, 0755);
    if (dfd < 0) return (int)-dfd;
    laos_syscall(SYS_WRITE, dfd, (intptr_t)bin, bn);
    laos_syscall(SYS_CLOSE, dfd, 0, 0);
    return 0;
}

/* Usage: lrun <prog.lbin> */
int prog_lrun(int argc, char **argv) {
    if (argc < 2) return 1;
    intptr_t fd = laos_syscall(SYS_OPEN, (intptr_t)argv[1], LAOS_O_RDONLY, 0);
    if (fd < 0) return (int)-fd;
    uint8_t bin[256];
    intptr_t bn = laos_syscall(SYS_READ, fd, (intptr_t)bin, sizeof(bin));
    laos_syscall(SYS_CLOSE, fd, 0, 0);
    if (bn <= 0) return 1;

    laos_vm_t vm;
    int rc = laos_vm_run(&vm, bin, (size_t)bn, 10000);
    if (rc != 0) return -rc;
    if (vm.out_len > 0) {
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)vm.out_buf, vm.out_len);
    }
    return 0;
}
