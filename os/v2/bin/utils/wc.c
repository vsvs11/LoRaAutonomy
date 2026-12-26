/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"
#include <ctype.h>

int prog_wc(int argc, char **argv) {
    int f_l = 0, f_w = 0, f_c = 0, path_idx = -1;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            for (const char *p = argv[i] + 1; *p; p++) {
                if (*p == 'l') f_l = 1;
                else if (*p == 'w') f_w = 1;
                else if (*p == 'c') f_c = 1;
            }
        } else { path_idx = i; break; }
    }
    char buf[512];
    int n = u_read_all(argc, argv, path_idx, buf, sizeof(buf));
    if (n < 0) return -n;
    int lines = 0, words = 0, in_w = 0;
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\n') lines++;
        if (isspace((unsigned char)buf[i])) in_w = 0;
        else if (!in_w) { in_w = 1; words++; }
    }
    char out[64];
    if (!f_l && !f_w && !f_c) snprintf(out, sizeof(out), "%d %d\n", lines, n);
    else if (f_l && !f_w && !f_c) snprintf(out, sizeof(out), "%d\n", lines);
    else if (!f_l && f_w && !f_c) snprintf(out, sizeof(out), "%d\n", words);
    else if (!f_l && !f_w && f_c) snprintf(out, sizeof(out), "%d\n", n);
    else snprintf(out, sizeof(out), "%d %d %d\n", lines, words, n);
    u_puts(LAOS_STDOUT_FD, out);
    return 0;
}
