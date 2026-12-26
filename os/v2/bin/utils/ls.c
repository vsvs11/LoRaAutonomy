/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"

static void fmt_mode(uint16_t type, uint16_t m, char out[11]) {
    out[0] = (type == 1) ? 'd' : (type == 3 ? 'c' : '-');
    out[1] = (m & 0400) ? 'r' : '-'; out[2] = (m & 0200) ? 'w' : '-'; out[3] = (m & 0100) ? 'x' : '-';
    out[4] = (m & 0040) ? 'r' : '-'; out[5] = (m & 0020) ? 'w' : '-'; out[6] = (m & 0010) ? 'x' : '-';
    out[7] = (m & 0004) ? 'r' : '-'; out[8] = (m & 0002) ? 'w' : '-'; out[9] = (m & 0001) ? 'x' : '-';
    out[10] = '\0';
}

int prog_ls(int argc, char **argv) {
    int f_long = 0, f_all = 0, f_human = 0, f_class = 0, f_dir = 0, f_rev = 0;
    const char *prefix = "/";
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != '\0') {
            for (const char *p = argv[i] + 1; *p; p++) {
                if (*p == 'l') f_long = 1;
                else if (*p == 'a') f_all = 1;
                else if (*p == 'h') f_human = 1;
                else if (*p == 'F') f_class = 1;
                else if (*p == 'd') f_dir = 1;
                else if (*p == 'r') f_rev = 1;
                else if (*p == '1') { /* default 1/line */ }
            }
        } else {
            prefix = argv[i];
        }
    }
    laos_dirent_t ents[48];
    intptr_t n = laos_syscall(SYS_GETDENTS, (intptr_t)ents, 48, (intptr_t)prefix);
    if (n < 0) return (int)-n;
    for (intptr_t k = 0; k < n; k++) {
        intptr_t i = f_rev ? (n - 1 - k) : k;
        const char *base = strrchr(ents[i].name, '/');
        base = base ? (base + 1) : ents[i].name;
        if (!f_all && base[0] == '.') continue;
        if (f_dir && ents[i].type != 1) continue;
        char ind = f_class ? (ents[i].type == 1 ? '/' : (ents[i].type == 3 ? '@' : ((ents[i].mode & 0111) ? '*' : '\0'))) : '\0';
        char line[140];
        if (f_long) {
            char ms[11], sz[16];
            fmt_mode(ents[i].type, ents[i].mode, ms);
            if (f_human && ents[i].size >= 1024U)
                snprintf(sz, sizeof(sz), "%luK", (unsigned long)((ents[i].size + 512U) / 1024U));
            else
                snprintf(sz, sizeof(sz), "%lu", (unsigned long)ents[i].size);
            snprintf(line, sizeof(line), "%s uid=%-4u %5s %s%c\n",
                     ms, (unsigned)ents[i].uid, sz, ents[i].name, ind ? ind : ' ');
            if (!ind) { size_t l = strlen(line); if (l >= 2) { line[l - 2] = '\n'; line[l - 1] = '\0'; } }
        } else {
            if (ind) snprintf(line, sizeof(line), "%s%c\n", ents[i].name, ind);
            else     snprintf(line, sizeof(line), "%s\n", ents[i].name);
        }
        u_puts(LAOS_STDOUT_FD, line);
    }
    return 0;
}
