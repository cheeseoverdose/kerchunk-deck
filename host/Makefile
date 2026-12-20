# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Tramper Deck Authors
# Host tests: make -C host test
CC ?= gcc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror
TL = ../components/tlink
TLSRC = $(wildcard $(TL)/src/*.c)
BIN = build

all: $(BIN)/test_rs $(BIN)/test_link $(BIN)/test_smodem

$(BIN)/%: %.c $(TLSRC) $(wildcard $(TL)/include/*.h)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -I$(TL)/include $< $(TLSRC) -lm -o $@

test: all
	$(BIN)/test_rs
	$(BIN)/test_link
	$(BIN)/test_smodem

clean:
	rm -rf $(BIN)
.PHONY: all test clean
