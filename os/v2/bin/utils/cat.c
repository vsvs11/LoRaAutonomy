/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"

int prog_cat(int argc, char **argv) {
    int f_n = 0, f_b = 0, f_E = 0, f_s = 0;
    int first_file = -1;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            for (const char *p = argv[i] + 1; *p; p++) {
                if (*p == 'n') f_n = 1;
                else if (*p == 'b') f_b = 1;
                else if (*p == 'E') f_E = 1;
                else if (*p == 's') f_s = 1;
            }
        } else { first_file = i; break; }
    }
    char buf[512];
    int n = u_read_all(argc, argv, first_file, buf, sizeof(buf));
    if (n < 0) {
        char e[96];
        snprintf(e, sizeof(e), "cat: %s: %s\n", first_file > 0 ? argv[first_file] : "stdin", laos_strerror(-n));
        u_puts(LAOS_STDERR_FD, e);
        return 1;
    }
    if (!f_n && !f_b && !f_E && !f_s) {
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, n);
        return 0;
    }
    int lno = 0, prev_empty = 0;
    char *p = buf;
    while (p < buf + n) {
        char *nl = strchr(p, '\n');
        int has_nl = (nl != NULL);
        if (nl) *nl = '\0';
        int empty = (p[0] == '\0');
        if (f_s && empty && prev_empty) { if (!has_nl) break; p = nl + 1; continue; }
        prev_empty = empty;
        if (f_b) {
            if (!empty) { char pre[16]; snprintf(pre, sizeof(pre), "%6d\t", ++lno); u_puts(LAOS_STDOUT_FD, pre); }
        } else if (f_n) {
            char pre[16]; snprintf(pre, sizeof(pre), "%6d\t", ++lno); u_puts(LAOS_STDOUT_FD, pre);
        }
        u_puts(LAOS_STDOUT_FD, p);
        if (f_E && has_nl) u_puts(LAOS_STDOUT_FD, "$");
        if (has_nl) u_puts(LAOS_STDOUT_FD, "\n");
        if (!has_nl) break;
        p = nl + 1;
    }
    return 0;
}
