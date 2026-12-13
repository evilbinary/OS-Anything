CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra
ROOT := $(abspath $(CURDIR)/../../../..)
SRC := $(ROOT)/components/user/libuser/src
INC := $(ROOT)/components/user/libuser/include
BIN := build/test_core

SRCS := \
	$(SRC)/libuser.c \
	test_core.c

.PHONY: all test clean

all: $(BIN)

$(BIN): $(SRCS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(INC) $(SRCS) -o $@

test: $(BIN)
	./$(BIN)

clean:
	rm -rf build
