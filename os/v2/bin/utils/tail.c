/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"

int prog_tail(int argc, char **argv) {
    int n_lines = 10, n_bytes = -1, path_idx = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) { n_lines = atoi(argv[++i]); }
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) { n_bytes = atoi(argv[++i]); }
        else { path_idx = i; break; }
    }
    char buf[512];
    int n = u_read_all(argc, argv, path_idx, buf, sizeof(buf));
    if (n < 0) return -n;
    if (n_bytes >= 0) {
        int start = (n > n_bytes) ? (n - n_bytes) : 0;
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)(buf + start), n - start);
        return 0;
    }
    int found = 0, i = n;
    if (i > 0 && buf[i - 1] == '\n') i--;
    while (i > 0) {
        if (buf[i - 1] == '\n') {
            if (++found >= n_lines) break;
        }
        i--;
    }
    laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)(buf + i), n - i);
    return 0;
}
