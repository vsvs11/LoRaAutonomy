/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"
#include <ctype.h>

static int str_contains(const char *hay, const char *pat, int ci, int word) {
    size_t plen = strlen(pat);
    if (plen == 0) return 1;
    for (const char *p = hay; *p; p++) {
        size_t j = 0;
        while (j < plen && p[j]) {
            char a = ci ? (char)tolower((unsigned char)p[j]) : p[j];
            char b = ci ? (char)tolower((unsigned char)pat[j]) : pat[j];
            if (a != b) break;
            j++;
        }
        if (j == plen) {
            if (!word) return 1;
            int left_ok = (p == hay) || (!isalnum((unsigned char)p[-1]) && p[-1] != '_');
            int right_ok = (!isalnum((unsigned char)p[plen]) && p[plen] != '_');
            if (left_ok && right_ok) return 1;
        }
    }
    return 0;
}

int prog_grep(int argc, char **argv) {
    int f_i = 0, f_v = 0, f_n = 0, f_c = 0, f_q = 0, f_w = 0, f_l = 0;
    const char *pat = NULL;
    int path_idx = -1;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0' && !pat) {
            for (const char *p = argv[i] + 1; *p; p++) {
                if (*p == 'i') f_i = 1;
                else if (*p == 'v') f_v = 1;
                else if (*p == 'n') f_n = 1;
                else if (*p == 'c') f_c = 1;
                else if (*p == 'q') f_q = 1;
                else if (*p == 'w') f_w = 1;
                else if (*p == 'l') f_l = 1;
            }
        } else if (!pat) pat = argv[i];
        else { path_idx = i; break; }
    }
    if (!pat) return 2;
    char buf[512];
    int n = u_read_all(argc, argv, path_idx, buf, sizeof(buf));
    if (n < 0) return -n;
    int lno = 0, count = 0;
    char *p = buf;
    while (*p) {
        char *nl = strchr(p, '\n');
        if (nl) *nl = '\0';
        lno++;
        int m = str_contains(p, pat, f_i, f_w);
        if (f_v) m = !m;
        if (m) {
            count++;
            if (!f_q && !f_c && !f_l) {
                if (f_n) { char pre[16]; snprintf(pre, sizeof(pre), "%d:", lno); u_puts(LAOS_STDOUT_FD, pre); }
                u_puts(LAOS_STDOUT_FD, p);
                u_puts(LAOS_STDOUT_FD, "\n");
            }
        }
        if (!nl) break;
        p = nl + 1;
    }
    if (f_l && count > 0 && path_idx > 0 && !f_q) {
        u_puts(LAOS_STDOUT_FD, argv[path_idx]);
        u_puts(LAOS_STDOUT_FD, "\n");
    }
    if (f_c && !f_q) {
        char cs[16]; snprintf(cs, sizeof(cs), "%d\n", count); u_puts(LAOS_STDOUT_FD, cs);
    }
    return count > 0 ? 0 : 1;
}
