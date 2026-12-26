# Copyright 2026 vsvs11
# Licensed under the Apache License, Version 2.0
# LAOS v2.0 POSIX Syscall/VFS/Pipeline Architecture (pure C99, zero heap)

CC     := gcc
CFLAGS := -std=c99 -O2 -Wall -Wextra -Werror -Iinclude -I../lang -Ibin/utils

UTIL_SRCS := $(wildcard bin/utils/*.c)
BASH_SRCS := $(wildcard bin/bash/*.c)
SRCS      := kernel/vfs.c kernel/syscall.c bin/shell.c bin/lcc.c ../lang/laos_vm.c $(BASH_SRCS) $(UTIL_SRCS)
OBJS      := $(SRCS:.c=.o)

.PHONY: all test bash check-heap clean

all: test bash

test: $(OBJS) tests/test_posix.c
	$(CC) $(CFLAGS) tests/test_posix.c $(OBJS) -o build_test_posix
	./build_test_posix

bash: $(OBJS) bash_main.c
	$(CC) $(CFLAGS) bash_main.c $(OBJS) -o build_bash

check-heap: $(OBJS)
	@! nm -u $(OBJS) | grep -E '\b(malloc|calloc|realloc|free)\b' && echo "OK: ZERO heap allocations across LAOS v2.0 kernel/vfs/syscall/shell!"

clean:
	rm -f $(OBJS) build_test_posix build_bash
