// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The part of RadioFoundry's core/storage the navigation engine uses, on top of board.flash
#ifndef STORAGE_H
#define STORAGE_H
#include <stdint.h>
#include <stdbool.h>

#define STORAGE_SECTOR 4096u	// the data flash's erase unit

typedef struct {
	uint32_t navigate_addr;
	uint32_t navigate_size;
} hal_flash_map_t;

void storage_lock(void);
void storage_unlock(void);
bool storage_ready(void);
const hal_flash_map_t *storage_map(void);
uint8_t *storage_buffer_acquire(void);	// one erase unit
void storage_buffer_release(void);
bool storage_sector_write(uint32_t addr, const uint8_t *data);	// erase and program one unit
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len);
#endif
