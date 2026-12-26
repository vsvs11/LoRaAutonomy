# Copyright 2026 vsvs11
# Licensed under the Apache License, Version 2.0
# Standalone portable C99 build for LAOS (LoRaAutonomy OS) — NO PlatformIO, NO ESP-IDF!

CC      := gcc
CFLAGS  := -std=c99 -O2 -Wall -Wextra -Werror \
           -Iboot -Ikernel -Ifs -Ilang -I../lib/dingrid/include
LDFLAGS := -lm

SRCS := boot/laos_boot.c \
        kernel/laos_kernel.c \
        fs/laos_vfs.c \
        lang/laos_vm.c \
        ../lib/dingrid/src/dg_crypto.c \
        ../lib/dingrid/src/dg_compress.c

OBJS := $(SRCS:.c=.o)

.PHONY: all test check-heap clean

all: build_test_laos

test: $(OBJS)
	$(CC) $(CFLAGS) tests/test_laos.c $(OBJS) $(LDFLAGS) -o build_test_laos
	./build_test_laos

check-heap: $(OBJS)
	@! nm -u $(OBJS) | grep -E '\b(malloc|calloc|realloc|free)\b' && echo "OK: ZERO heap allocations across entire LAOS kernel/boot/vfs/vm/crypto!"

clean:
	rm -f $(OBJS) build_test_laos
