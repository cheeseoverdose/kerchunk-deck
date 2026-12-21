# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Kerchunk Deck Authors
# Host tests: make -C host test
CC ?= gcc
CFLAGS ?= -O2 -g -Wall -Wextra -Werror
TL = ../components/tlink
TLSRC = $(wildcard $(TL)/src/*.c)
BIN = build

all: $(BIN)/test_rs $(BIN)/test_link $(BIN)/test_smodem $(BIN)/test_bt

$(BIN)/%: %.c $(TLSRC) $(wildcard $(TL)/include/*.h)
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -I$(TL)/include $< $(TLSRC) -lm -o $@

$(BIN)/test_bt: test_bt.c ../main/bt_parse.c ../main/bt_parse.h
	@mkdir -p $(BIN)
	$(CC) $(CFLAGS) -I../main test_bt.c ../main/bt_parse.c -lm -o $@

test: all
	$(BIN)/test_rs
	$(BIN)/test_link
	$(BIN)/test_smodem
	$(BIN)/test_bt

# The screens, drawn on the computer with a test map pack
TNB = ../components/tnb
APPSRC = ../main/app_common.c ../main/gps.c ../main/aprs_svc.c ../main/bal_svc.c ../main/tiles.c ../main/scr_map.c \
	../main/scr_main.c ../main/scr_bal.c ../main/scr_bt.c ../main/bt_parse.c ../main/bt_core.c ../main/tnb_glue.c \
	../main/ui/gfx.c ../main/ui/ui.c
TNBSRC = $(wildcard $(TNB)/ballistics/*.c $(TNB)/navigate/*.c $(TNB)/aprs/*.c $(TNB)/position/*.c $(TNB)/weather/*.c)
SIMFLAGS = -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation -I../main -I../main/ui -I$(TNB) -I$(TNB)/shim -I$(TL)/include

$(BIN)/sim: sim_main.c hw_host.c radio_host.c bt_host.c $(APPSRC) $(TNBSRC) $(TLSRC)
	@mkdir -p $(BIN)
	$(CC) $(SIMFLAGS) $^ -lz -lm -o $@

shots: $(BIN)/sim
	python3 ../tools/mappack/build_mappack.py --synthetic --out /tmp/sdtest --min-zoom 9 --max-zoom 15 --bbox 175.50,-39.26,175.66,-39.14 > /dev/null
	cd $(BIN)/.. && ./build/sim
	python3 ppm2png.py $(BIN)/shots

# The T-Beam 1W's screens, drawn on the computer by pressing its two buttons
TBSRC = ../main/app_common.c ../main/gps.c ../main/aprs_svc.c ../main/tnb_glue.c ../main/tbeam/oled.c \
	../main/tbeam/tb_ui.c ../main/tbeam/tb_edit.c ../main/tbeam/tb_screens.c ../main/tbeam/tb_settings.c
TBFLAGS = $(SIMFLAGS) -DKD_TBEAM1W=1 -I../main/tbeam

$(BIN)/tbeam-sim: tb_sim_main.c hw_host.c radio_host.c tb_web_host.c $(TBSRC) $(TNBSRC) $(TLSRC)
	@mkdir -p $(BIN)
	$(CC) $(TBFLAGS) $^ -lm -o $@

tbeam-shots: $(BIN)/tbeam-sim
	cd $(BIN)/.. && ./build/tbeam-sim
	python3 ppm2png.py $(BIN)/tbeam-shots

clean:
	rm -rf $(BIN)
.PHONY: all test clean shots tbeam-shots
