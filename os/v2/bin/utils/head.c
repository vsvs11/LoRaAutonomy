/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"

int prog_head(int argc, char **argv) {
    int n_lines = 10, n_bytes = -1, path_idx = -1;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-n") == 0 && i + 1 < argc) { n_lines = atoi(argv[++i]); }
        else if (strncmp(argv[i], "-n", 2) == 0 && argv[i][2]) { n_lines = atoi(argv[i] + 2); }
        else if (strcmp(argv[i], "-c") == 0 && i + 1 < argc) { n_bytes = atoi(argv[++i]); }
        else if (strncmp(argv[i], "-c", 2) == 0 && argv[i][2]) { n_bytes = atoi(argv[i] + 2); }
        else { path_idx = i; break; }
    }
    char buf[512];
    int n = u_read_all(argc, argv, path_idx, buf, sizeof(buf));
    if (n < 0) return -n;
    if (n_bytes >= 0) {
        int out = (n_bytes < n) ? n_bytes : n;
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)buf, out);
        return 0;
    }
    int lines = 0;
    for (int i = 0; i < n && lines < n_lines; i++) {
        laos_syscall(SYS_WRITE, LAOS_STDOUT_FD, (intptr_t)&buf[i], 1);
        if (buf[i] == '\n') lines++;
    }
    return 0;
}
