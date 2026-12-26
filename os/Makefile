# Copyright 2026 vsvs11
# Licensed under the Apache License, Version 2.0
# Standalone portable C99 build for LAOS (LoRaAutonomy OS) — NO PlatformIO, NO ESP-IDF!

CC      := gcc
CFLAGS  := -std=c99 -O2 -Wall -Wextra -Werror \
           -Iboot -Ikernel -Ifs -Ilang -Ish -I../lib/dingrid/include
LDFLAGS := -lm

CORE_SRCS := boot/laos_boot.c \
             kernel/laos_kernel.c \
             fs/laos_vfs.c \
             lang/laos_vm.c \
             sh/laos_sh.c \
             ../lib/dingrid/src/dg_crypto.c \
             ../lib/dingrid/src/dg_compress.c

CORE_OBJS := $(CORE_SRCS:.c=.o)

.PHONY: all shell test check-heap clean

all: build/laos

build_test_laos: $(CORE_OBJS) tests/test_laos.c
	$(CC) $(CFLAGS) tests/test_laos.c $(CORE_OBJS) $(LDFLAGS) -o build_test_laos

shell: $(CORE_OBJS) main_posix.c
	@mkdir -p build
	$(CC) $(CFLAGS) main_posix.c $(CORE_OBJS) $(LDFLAGS) -o build/laos

build/laos: shell

test: $(CORE_OBJS)
	$(CC) $(CFLAGS) tests/test_laos.c $(CORE_OBJS) $(LDFLAGS) -o build_test_laos
	./build_test_laos

check-heap: $(CORE_OBJS)
	@! nm -u $(CORE_OBJS) | grep -E '\b(malloc|calloc|realloc|free)\b' && echo "OK: ZERO heap allocations across entire LAOS kernel/boot/vfs/vm/sh/crypto!"

clean:
	rm -rf $(CORE_OBJS) build build_test_laos
