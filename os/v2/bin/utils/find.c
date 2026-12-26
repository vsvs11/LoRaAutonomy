/*
 * Copyright 2026 vsvs11
 * Licensed under the Apache License, Version 2.0
 */

#include "util_common.h"

int prog_find(int argc, char **argv) {
    const char *root = "/";
    const char *name_pat = NULL;
    int type_flt = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-name") == 0 && i + 1 < argc) name_pat = argv[++i];
        else if (strcmp(argv[i], "-type") == 0 && i + 1 < argc) {
            char t = argv[++i][0];
            type_flt = (t == 'd') ? 1 : (t == 'f' ? 2 : (t == 'c' ? 3 : 0));
        } else if (argv[i][0] == '/') root = argv[i];
    }
    laos_dirent_t ents[48];
    intptr_t n = laos_syscall(SYS_GETDENTS, (intptr_t)ents, 48, (intptr_t)root);
    if (n < 0) return (int)-n;
    for (intptr_t i = 0; i < n; i++) {
        if (type_flt && ents[i].type != type_flt) continue;
        if (name_pat && !strstr(ents[i].name, name_pat)) continue;
        u_puts(LAOS_STDOUT_FD, ents[i].name);
        u_puts(LAOS_STDOUT_FD, "\n");
    }
    return 0;
}
