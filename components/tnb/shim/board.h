// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The part of RadioFoundry's board_t the navigation engine uses: its data flash. The T-Deck's is a raw partition
// (main/tnb_glue.c); the host tools' is RAM.
#ifndef BOARD_H
#define BOARD_H
#include <stdint.h>
#include <stdbool.h>
#include "storage/storage.h"

typedef struct {
	bool (*init)(void);
	uint32_t size;
	uint32_t erase_size;
	bool (*read)(uint32_t addr, void *buf, uint32_t len);
	bool (*write)(uint32_t addr, const void *buf, uint32_t len);
	bool (*erase)(uint32_t addr);
} hal_flash_t;

typedef struct {
	const hal_flash_t *flash;
} board_t;

extern board_t board;
#endif
