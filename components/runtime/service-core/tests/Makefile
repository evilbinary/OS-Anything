CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra
ROOT := $(abspath $(CURDIR)/../../../..)
SRC := $(ROOT)/components/runtime/service-core/src
INC := $(ROOT)/components/runtime/service-core/include
CAP_INC := $(ROOT)/components/runtime/cap/include
BIN := build/test_service

SRCS := \
	$(SRC)/service_core.c \
	$(SRC)/service_registry.c \
	$(SRC)/service_cap.c \
	$(SRC)/service_server.c \
	test_service.c

.PHONY: all test clean

all: $(BIN)

$(BIN): $(SRCS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -I$(INC) -I$(CAP_INC) $(SRCS) -o $@

test: $(BIN)
	./$(BIN)

clean:
	rm -rf build
