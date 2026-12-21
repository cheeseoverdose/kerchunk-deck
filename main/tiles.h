// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#ifndef TILES_H
#define TILES_H
#include <stdint.h>
#include <stdbool.h>

// The packs on the card: the topo maps and the aerial photos (tiles.c)
enum { TILES_TOPO, TILES_AERIAL, TILES_LAYERS };

bool tiles_open(const char *sd_root);	// both packs; true if either is there
bool tiles_any(void);
bool tiles_has(int layer);
bool tiles_use(int layer);		// the pack the map draws from (false, and no change, if it isn't there)
int tiles_layer(void);
uint8_t tiles_layer_zmin(int layer);
uint8_t tiles_layer_zmax(int layer);
const char *tiles_layer_info(int layer);	// the pack's info.txt first line, or what's missing
// The pack in use
bool tiles_ready(void);
uint8_t tiles_zmin(void);
uint8_t tiles_zmax(void);
const char *tiles_info(void);
// A 256 x 256 RGB565 tile, or NULL; *empty when the pack has nothing there (the sea, or off the map)
const uint16_t *tiles_get(uint8_t z, uint32_t x, uint32_t y, bool *empty);
const uint16_t *tiles_get_from(int layer, uint8_t z, uint32_t x, uint32_t y, bool *empty);
void tiles_flush(void);
#endif
