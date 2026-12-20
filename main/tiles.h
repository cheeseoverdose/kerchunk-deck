// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#ifndef TILES_H
#define TILES_H
#include <stdint.h>
#include <stdbool.h>

bool tiles_open(const char *sd_root);
bool tiles_ready(void);
uint8_t tiles_zmin(void);
uint8_t tiles_zmax(void);
const char *tiles_info(void);
// A 256 x 256 RGB565 tile, or NULL; *empty when the pack has nothing there (the sea, or off the map)
const uint16_t *tiles_get(uint8_t z, uint32_t x, uint32_t y, bool *empty);
void tiles_flush(void);
#endif
