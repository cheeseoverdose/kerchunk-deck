// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// What the Tramper Nav Basic modules expect around them (components/tnb/shim): the navigation engine's data flash is
// the "nav" partition on the T-Deck (2 MB: waypoints, courses, about 55,000 track points and the APRS log), and RAM
// on the host.
#include "board.h"
#include "storage/storage.h"
#include "hw.h"
#include <string.h>
#include <stdlib.h>

#define NAV_AREA (2u * 1024u * 1024u)

#ifdef ESP_PLATFORM
#include "esp_partition.h"
#include "esp_heap_caps.h"
static const esp_partition_t *part;

static bool f_init(void)
{
	part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "nav");
	return part != NULL;
}
static bool f_read(uint32_t a, void *b, uint32_t n) { return part && esp_partition_read(part, a, b, n) == ESP_OK; }
static bool f_write(uint32_t a, const void *b, uint32_t n) { return part && esp_partition_write(part, a, b, n) == ESP_OK; }
static bool f_erase(uint32_t a) { return part && esp_partition_erase_range(part, a, STORAGE_SECTOR) == ESP_OK; }
static void *buf_alloc(void) { return heap_caps_malloc(STORAGE_SECTOR, MALLOC_CAP_INTERNAL); }
#else
static uint8_t *ram;
static bool f_init(void)
{
	if (!ram) {
		ram = malloc(NAV_AREA);
		memset(ram, 0xFF, NAV_AREA);
	}
	return true;
}
static bool f_read(uint32_t a, void *b, uint32_t n) { memcpy(b, ram + a, n); return a + n <= NAV_AREA; }
static bool f_write(uint32_t a, const void *b, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++)
		ram[a + i] &= ((const uint8_t *)b)[i];	// programming only clears bits, as flash does
	return a + n <= NAV_AREA;
}
static bool f_erase(uint32_t a) { memset(ram + a, 0xFF, STORAGE_SECTOR); return true; }
static void *buf_alloc(void) { return malloc(STORAGE_SECTOR); }
#endif

static hal_flash_t flash = { .init = f_init, .size = NAV_AREA, .erase_size = STORAGE_SECTOR, .read = f_read,
			     .write = f_write, .erase = f_erase };
board_t board = { .flash = &flash };
static const hal_flash_map_t map = { .navigate_addr = 0, .navigate_size = NAV_AREA };
static bool ready;
static uint8_t *sector;

bool tnb_glue_init(void)
{
	ready = f_init();
	sector = buf_alloc();
	return ready && sector;
}

void storage_lock(void) { app_lock(); }
void storage_unlock(void) { app_unlock(); }
bool storage_ready(void) { return ready; }
const hal_flash_map_t *storage_map(void) { return ready ? &map : NULL; }
uint8_t *storage_buffer_acquire(void) { return sector; }
void storage_buffer_release(void) {}

bool storage_sector_write(uint32_t addr, const uint8_t *data)
{
	app_lock();
	bool ok = f_erase(addr) && f_write(addr, data, STORAGE_SECTOR);
	app_unlock();
	return ok;
}

uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;
	crc = ~crc;
	while (len--) {
		crc ^= *p++;
		for (int i = 0; i < 8; i++)
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
	}
	return ~crc;
}
