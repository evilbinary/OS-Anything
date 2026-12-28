# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-28

CC := gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra

# MSYS2/MinGW: make clears TMP/TEMP, so GCC falls back to C:\Windows.
TMP := build/tmp
TEMP := build/tmp
TMPDIR := build/tmp
export TMP TEMP TMPDIR

EXE :=
ifeq ($(OS),Windows_NT)
EXE := .exe
endif

TARGET := build/shell-sim$(EXE)

all: $(TARGET)

$(TARGET): src/main.c
	@mkdir -p build/tmp
	$(CC) $(CFLAGS) src/main.c -o $@

test: all
	./$(TARGET) --workload shell-smoke --seed 1 --json

clean:
	rm -rf build

.PHONY: all test clean
