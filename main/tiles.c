// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The topo map tiles on the microSD card (docs/maps.md, written by tools/mappack/build_mappack.py):
//   /maps/topo/<z>/<cx>_<cy>.tdp   one file per block of 64 x 64 Web Mercator tiles (cx = x / 64, cy = y / 64)
// A file: "TDPK", version, zoom, the block, then 4096 index entries (offset, length; length 0: no tile, the sea),
// then the tiles. A tile: its palette (count, then RGB565 little endian) and the zlib-packed 256 x 256 palette indices.
// Decoded tiles stay in PSRAM, the most recently used kept.
#include "tiles.h"
#include "hw.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#ifdef ESP_PLATFORM
#include "miniz.h"
#include "esp_heap_caps.h"
#define BIGALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#else
#include <zlib.h>
#define BIGALLOC(n) malloc(n)
#endif

#define CACHE 24
#define FILES 4
#define BLOCK 64

typedef struct {
	uint8_t z;
	uint32_t x, y;
	uint32_t used;
	bool valid, empty;
	uint16_t *px;
} ctile_t;

typedef struct {
	FILE *f;
	uint8_t z;
	uint32_t cx, cy;
	uint32_t used;
	bool missing;		// looked for and not there
} cfile_t;

static ctile_t cache[CACHE];
static cfile_t files[FILES];
static uint32_t clock_;
static char root[48];
static uint8_t zmin = 255, zmax;
static bool ready;
static uint8_t *zbuf, *idx;
static char info[96];

bool tiles_ready(void) { return ready; }
uint8_t tiles_zmin(void) { return zmin; }
uint8_t tiles_zmax(void) { return zmax; }
const char *tiles_info(void) { return info; }

bool tiles_open(const char *sd_root)
{
	snprintf(root, sizeof(root), "%s/maps/topo", sd_root);
	zmin = 255;
	zmax = 0;
	for (int z = 0; z <= 18; z++) {
		char p[64];
		snprintf(p, sizeof(p), "%s/%d", root, z);
		DIR *d = opendir(p);
		if (!d)
			continue;
		closedir(d);
		if (z < zmin)
			zmin = (uint8_t)z;
		if (z > zmax)
			zmax = (uint8_t)z;
	}
	ready = zmin <= zmax;
	if (!zbuf)
		zbuf = BIGALLOC(256 * 256);
	if (!idx)
		idx = malloc(256 * 1024);
	for (int i = 0; i < CACHE; i++)
		if (!cache[i].px)
			cache[i].px = BIGALLOC(256 * 256 * 2);
	snprintf(info, sizeof(info), ready ? "Topo zoom %u to %u" : "No map pack on the card", zmin, zmax);
	char p[64];
	snprintf(p, sizeof(p), "%s/info.txt", root);
	FILE *f = fopen(p, "r");
	if (f) {
		if (fgets(info, sizeof(info), f)) {
			char *nl = strchr(info, '\n');
			if (nl)
				*nl = 0;
		}
		fclose(f);
	}
	return ready;
}

static FILE *file_for(uint8_t z, uint32_t cx, uint32_t cy)
{
	int lru = 0;
	for (int i = 0; i < FILES; i++) {
		cfile_t *c = &files[i];
		if ((c->f || c->missing) && c->z == z && c->cx == cx && c->cy == cy) {
			c->used = ++clock_;
			return c->f;
		}
		if (files[i].used < files[lru].used)
			lru = i;
	}
	cfile_t *c = &files[lru];
	if (c->f)
		fclose(c->f);
	char p[80];
	snprintf(p, sizeof(p), "%s/%u/%lu_%lu.tdp", root, z, (unsigned long)cx, (unsigned long)cy);
	c->f = fopen(p, "rb");
	c->missing = c->f == NULL;
	c->z = z;
	c->cx = cx;
	c->cy = cy;
	c->used = ++clock_;
	if (c->f) {
		char hdr[8];
		if (fread(hdr, 1, 8, c->f) != 8 || memcmp(hdr, "TDPK", 4) != 0) {
			fclose(c->f);
			c->f = NULL;
			c->missing = true;
		}
	}
	return c->f;
}

static bool inflate_to(const uint8_t *src, size_t n, uint8_t *dst, size_t dn)
{
#ifdef ESP_PLATFORM
	size_t got = tinfl_decompress_mem_to_mem(dst, dn, src, n, TINFL_FLAG_PARSE_ZLIB_HEADER);
	return got == dn;
#else
	uLongf out = dn;
	return uncompress(dst, &out, src, n) == Z_OK && out == dn;
#endif
}

static bool decode(uint8_t z, uint32_t x, uint32_t y, uint16_t *px, bool *empty)
{
	*empty = false;
	FILE *f = file_for(z, x / BLOCK, y / BLOCK);
	if (!f) {
		*empty = true;
		return false;
	}
	uint32_t e = (y % BLOCK) * BLOCK + (x % BLOCK);
	uint8_t ent[8];
	if (fseek(f, 32 + (long)e * 8, SEEK_SET) != 0 || fread(ent, 1, 8, f) != 8)
		return false;
	uint32_t off = (uint32_t)ent[0] | (uint32_t)ent[1] << 8 | (uint32_t)ent[2] << 16 | (uint32_t)ent[3] << 24;
	uint32_t len = (uint32_t)ent[4] | (uint32_t)ent[5] << 8 | (uint32_t)ent[6] << 16 | (uint32_t)ent[7] << 24;
	if (len == 0) {
		*empty = true;
		return false;
	}
	if (len > 256 * 1024 || fseek(f, (long)off, SEEK_SET) != 0 || fread(idx, 1, len, f) != len)
		return false;
	unsigned ncol = idx[0] ? idx[0] : 256;
	uint16_t pal[256];
	for (unsigned i = 0; i < ncol; i++)
		pal[i] = (uint16_t)(idx[1 + 2 * i] | idx[2 + 2 * i] << 8);
	size_t hdr = 1 + 2 * ncol;
	if (!inflate_to(idx + hdr, len - hdr, zbuf, 256 * 256))
		return false;
	for (int i = 0; i < 256 * 256; i++)
		px[i] = pal[zbuf[i] < ncol ? zbuf[i] : 0];
	return true;
}

const uint16_t *tiles_get(uint8_t z, uint32_t x, uint32_t y, bool *empty)
{
	*empty = false;
	if (!ready || z < zmin || z > zmax)
		return NULL;
	int lru = 0;
	for (int i = 0; i < CACHE; i++) {
		ctile_t *c = &cache[i];
		if (c->valid && c->z == z && c->x == x && c->y == y) {
			c->used = ++clock_;
			*empty = c->empty;
			return c->empty ? NULL : c->px;
		}
		if (cache[i].used < cache[lru].used)
			lru = i;
	}
	ctile_t *c = &cache[lru];
	if (!c->px)
		return NULL;
	bool emp = false;
	bool ok = decode(z, x, y, c->px, &emp);
	c->valid = ok || emp;	// remember the sea too, so it isn't looked up every frame
	c->empty = !ok;
	c->z = z;
	c->x = x;
	c->y = y;
	c->used = ++clock_;
	*empty = emp;
	return ok ? c->px : NULL;
}

void tiles_flush(void)
{
	for (int i = 0; i < CACHE; i++)
		cache[i].valid = false;
	for (int i = 0; i < FILES; i++) {
		if (files[i].f)
			fclose(files[i].f);
		files[i].f = NULL;
		files[i].missing = false;
		files[i].used = 0;
	}
}
