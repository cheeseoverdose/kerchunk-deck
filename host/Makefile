# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
# Host tests: make -C host test
CC ?= gcc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror
TL = ../components/tlink
TLSRC = $(wildcard $(TL)/src/*.c)
BIN = build

all: $(BIN)/test_rs $(BIN)/test_link $(BIN)/test_smodem $(BIN)/test_bt $(BIN)/test_tiles

$(BIN)/%: %.c $(TLSRC) $(wildcard $(TL)/include/*.h)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -I$(TL)/include $< $(TLSRC) -lm -o $@

$(BIN)/test_bt: test_bt.c ../main/bt_parse.c ../main/bt_parse.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -I../main test_bt.c ../main/bt_parse.c -lm -o $@

$(BIN)/test_tiles: test_tiles.c ../main/tiles.c ../main/tiles.h ../components/tjpgd/tjpgd.c
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -I../main -I../components/tjpgd test_tiles.c ../main/tiles.c ../components/tjpgd/tjpgd.c -lz -o $@

test: all
	$(BIN)/test_rs
	$(BIN)/test_link
	$(BIN)/test_smodem
	$(BIN)/test_bt
	$(BIN)/test_tiles

# The screens, drawn on the computer with a test map pack
TNB = ../components/tnb
APPSRC = ../main/app_common.c ../main/gps.c ../main/aprs_svc.c ../main/bal_svc.c ../main/tiles.c ../main/scr_map.c \
	../main/scr_main.c ../main/scr_bal.c ../main/scr_bt.c ../main/bt_parse.c ../main/bt_core.c ../main/tnb_glue.c \
	../main/ui/gfx.c ../main/ui/ui.c ../components/tjpgd/tjpgd.c
TNBSRC = $(wildcard $(TNB)/ballistics/*.c $(TNB)/navigate/*.c $(TNB)/aprs/*.c $(TNB)/position/*.c $(TNB)/weather/*.c)
SIMFLAGS = -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -I../main -I../main/ui -I$(TNB) -I$(TNB)/shim -I$(TL)/include -I../components/tjpgd

$(BIN)/sim: sim_main.c hw_host.c radio_host.c bt_host.c $(APPSRC) $(TNBSRC) $(TLSRC)
	@mkdir -p $(BIN)
	$(CC) $(SIMFLAGS) $^ -lz -lm -o $@

shots: $(BIN)/sim
	python3 ../tools/mappack/build_mappack.py --synthetic --out /tmp/sdtest --min-zoom 9 --max-zoom 15 --bbox 175.50,-39.26,175.66,-39.14 > /dev/null
	python3 ../tools/mappack/build_mappack.py --synthetic --aerial --out /tmp/sdtest --min-zoom 9 --max-zoom 15 --bbox 175.50,-39.26,175.66,-39.14 > /dev/null
	cd $(BIN)/.. && ./build/sim
	python3 ppm2png.py $(BIN)/shots

clean:
	rm -rf $(BIN)
.PHONY: all test clean
