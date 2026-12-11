# OS-Anything
# Copyright (C) 2026 evilbinary <rootntsd@gmail.com>
# SPDX-License-Identifier: Apache-2.0
# Date: 2026-12-10

CC := gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Iinclude

# MSYS2/MinGW: make clears TMP/TEMP, so GCC falls back to C:\Windows.
TMP := build/tmp
TEMP := build/tmp
TMPDIR := build/tmp
export TMP TEMP TMPDIR

EXE :=
ifeq ($(OS),Windows_NT)
EXE := .exe
endif

TARGET := build/sched$(EXE)
SRC := $(wildcard src/*.c)
OBJ := $(SRC:src/%.c=build/obj/%.o)

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CC) $(OBJ) -o $@

build/obj/%.o: src/%.c
	@mkdir -p build/obj build/tmp
	$(CC) $(CFLAGS) -c $< -o $@

test: all
	./$(TARGET) --workload two-tasks --seed 1 --json

clean:
	rm -rf build

.PHONY: all test clean
