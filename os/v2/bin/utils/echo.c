/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"

int prog_echo(int argc, char **argv) {
    int f_n = 0, f_e = 0, i = 1;
    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0') {
        int valid = 1;
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p != 'n' && *p != 'e' && *p != 'E') { valid = 0; break; }
        }
        if (!valid) break;
        for (const char *p = argv[i] + 1; *p; p++) {
            if (*p == 'n') f_n = 1;
            else if (*p == 'e') f_e = 1;
            else if (*p == 'E') f_e = 0;
        }
        i++;
    }
    for (int j = i; j < argc; j++) {
        if (j > i) u_puts(LAOS_STDOUT_FD, " ");
        if (!f_e) {
            u_puts(LAOS_STDOUT_FD, argv[j]);
        } else {
            for (const char *p = argv[j]; *p; p++) {
                char ch = *p;
                if (ch == '\\' && p[1]) {
                    p++;
                    if (*p == 'n') ch = '\n';
                    else if (*p == 't') ch = '\t';
                    else if (*p == 'r') ch = '\r';
                    else if (*p == '\\') ch = '\\';
                    else ch = *p;
                }
                laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)&ch, 1);
            }
        }
    }
    if (!f_n) u_puts(LAOS_STDOUT_FD, "\n");
    return 0;
}
