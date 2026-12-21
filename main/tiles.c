// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The map tiles on the microSD card (docs/maps.md, written by tools/mappack/build_mappack.py), two packs:
//   /maps/topo/<z>/<cx>_<cy>.tdp     LINZ Topo50 and Topo250
//   /maps/aerial/<z>/<cx>_<cy>.tdp   LINZ's aerial photos
// one file per block of 64 x 64 Web Mercator tiles (cx = x / 64, cy = y / 64). A file: "TDPK", version, zoom, the
// tiles' format, the block, then 4096 index entries (offset, length; length 0: no tile, the sea), then the tiles.
// Format 0 (topo): its palette (count, then RGB565 little endian) and the zlib-packed 256 x 256 palette indices.
// Format 1 (aerial): a baseline JPEG, 256 x 256 (components/tjpgd). Decoded tiles stay in PSRAM, the most recently
// used kept, whichever pack they came from.
#include "tiles.h"
#include "hw.h"
#include "tjpgd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>

#ifdef ESP_PLATFORM
#include "miniz.h"
#include "esp_heap_caps.h"
#define BIGALLOC(n) heap_caps_malloc((n), MALLOC_CAP_SPIRAM)
#define FASTALLOC(n) heap_caps_malloc((n), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#else
#include <zlib.h>
#define BIGALLOC(n) malloc(n)
#define FASTALLOC(n) malloc(n)
#endif

#define CACHE 24
#define FILES 4
#define BLOCK 64
#define JWORK (16 * 1024)	// TJpgDec's pool: its tables, the stream buffer and an MCU, with room to spare
enum { FMT_PALETTE, FMT_JPEG };

typedef struct {
	uint8_t layer, z;
	uint32_t x, y;
	uint32_t used;
	bool valid, empty;
	uint16_t *px;
} ctile_t;

typedef struct {
	FILE *f;
	uint8_t layer, z, fmt;
	uint32_t cx, cy;
	uint32_t used;
	bool missing;		// looked for and not there
} cfile_t;

typedef struct {
	const char *dir;	// under maps/
	const char *none;	// the info line with no pack on the card
	char root[48];
	uint8_t zmin, zmax;
	bool ready;
	char info[96];
} layer_t;

static layer_t L[TILES_LAYERS] = {
	[TILES_TOPO] = { .dir = "topo", .none = "No map pack on the card" },
	[TILES_AERIAL] = { .dir = "aerial", .none = "None on the card" },
};
static int cur = TILES_TOPO;
static ctile_t cache[CACHE];
static cfile_t files[FILES];
static uint32_t clock_;
static uint8_t *zbuf, *idx, *jwork;

bool tiles_ready(void) { return L[cur].ready; }
uint8_t tiles_zmin(void) { return L[cur].zmin; }
uint8_t tiles_zmax(void) { return L[cur].zmax; }
const char *tiles_info(void) { return L[cur].info; }
bool tiles_has(int layer) { return layer >= 0 && layer < TILES_LAYERS && L[layer].ready; }
bool tiles_any(void) { return L[TILES_TOPO].ready || L[TILES_AERIAL].ready; }
uint8_t tiles_layer_zmin(int layer) { return L[layer].zmin; }
uint8_t tiles_layer_zmax(int layer) { return L[layer].zmax; }
const char *tiles_layer_info(int layer) { return L[layer].info; }
int tiles_layer(void) { return cur; }

bool tiles_use(int layer)
{
	if (!tiles_has(layer))
		return false;
	cur = layer;
	return true;
}

static void open_layer(layer_t *l, const char *sd_root)
{
	snprintf(l->root, sizeof(l->root), "%s/maps/%s", sd_root, l->dir);
	l->zmin = 255;
	l->zmax = 0;
	for (int z = 0; z <= 18; z++) {
		char p[64];
		snprintf(p, sizeof(p), "%s/%d", l->root, z);
		DIR *d = opendir(p);
		if (!d)
			continue;
		closedir(d);
		if (z < l->zmin)
			l->zmin = (uint8_t)z;
		if (z > l->zmax)
			l->zmax = (uint8_t)z;
	}
	l->ready = l->zmin <= l->zmax;
	if (l->ready)
		snprintf(l->info, sizeof(l->info), "Zoom %u to %u", l->zmin, l->zmax);
	else
		snprintf(l->info, sizeof(l->info), "%s", l->none);
	char p[64];
	snprintf(p, sizeof(p), "%s/info.txt", l->root);
	FILE *f = l->ready ? fopen(p, "r") : NULL;
	if (f) {
		if (fgets(l->info, sizeof(l->info), f)) {
			char *nl = strchr(l->info, '\n');
			if (nl)
				*nl = 0;
		}
		fclose(f);
	}
}

bool tiles_open(const char *sd_root)
{
	for (int i = 0; i < TILES_LAYERS; i++)
		open_layer(&L[i], sd_root);
	if (!zbuf)
		zbuf = BIGALLOC(256 * 256);
	if (!idx)
		idx = malloc(256 * 1024);
	if (!jwork)
		jwork = FASTALLOC(JWORK);
	for (int i = 0; i < CACHE; i++)
		if (!cache[i].px)
			cache[i].px = BIGALLOC(256 * 256 * 2);
	tiles_flush();
	if (!L[cur].ready)
		cur = L[TILES_TOPO].ready || !L[TILES_AERIAL].ready ? TILES_TOPO : TILES_AERIAL;
	return tiles_any();
}

static FILE *file_for(uint8_t layer, uint8_t z, uint32_t cx, uint32_t cy, uint8_t *fmt)
{
	int lru = 0;
	for (int i = 0; i < FILES; i++) {
		cfile_t *c = &files[i];
		if ((c->f || c->missing) && c->layer == layer && c->z == z && c->cx == cx && c->cy == cy) {
			c->used = ++clock_;
			*fmt = c->fmt;
			return c->f;
		}
		if (files[i].used < files[lru].used)
			lru = i;
	}
	cfile_t *c = &files[lru];
	if (c->f)
		fclose(c->f);
	char p[80];
	snprintf(p, sizeof(p), "%s/%u/%lu_%lu.tdp", L[layer].root, z, (unsigned long)cx, (unsigned long)cy);
	c->f = fopen(p, "rb");
	c->missing = c->f == NULL;
	c->layer = layer;
	c->z = z;
	c->cx = cx;
	c->cy = cy;
	c->fmt = FMT_PALETTE;
	c->used = ++clock_;
	if (c->f) {
		uint8_t hdr[8];
		if (fread(hdr, 1, 8, c->f) != 8 || memcmp(hdr, "TDPK", 4) != 0 || hdr[7] > FMT_JPEG) {
			fclose(c->f);
			c->f = NULL;
			c->missing = true;
		} else {
			c->fmt = hdr[7];
		}
	}
	*fmt = c->fmt;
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

// A JPEG tile from memory into a 256 x 256 RGB565 tile
typedef struct {
	const uint8_t *p;
	size_t n, at;
	uint16_t *px;
} jsrc_t;

static size_t jpeg_in(JDEC *jd, uint8_t *buf, size_t n)
{
	jsrc_t *s = jd->device;
	if (n > s->n - s->at)
		n = s->n - s->at;
	if (buf)
		memcpy(buf, s->p + s->at, n);
	s->at += n;
	return n;
}

static int jpeg_out(JDEC *jd, void *bitmap, JRECT *r)
{
	jsrc_t *s = jd->device;
	if (r->right >= 256 || r->bottom >= 256)
		return 0;
	const uint16_t *src = bitmap;
	unsigned w = (unsigned)(r->right - r->left + 1);
	for (unsigned y = r->top; y <= r->bottom; y++, src += w)
		memcpy(&s->px[y * 256 + r->left], src, w * sizeof(uint16_t));
	return 1;
}

static bool jpeg_to(const uint8_t *src, size_t n, uint16_t *px)
{
	if (!jwork)
		return false;
	JDEC jd;
	jsrc_t s = { src, n, 0, px };
	if (jd_prepare(&jd, jpeg_in, jwork, JWORK, &s) != JDR_OK || jd.width != 256 || jd.height != 256)
		return false;
	return jd_decomp(&jd, jpeg_out, 0) == JDR_OK;
}

static bool decode(uint8_t layer, uint8_t z, uint32_t x, uint32_t y, uint16_t *px, bool *empty)
{
	*empty = false;
	uint8_t fmt;
	FILE *f = file_for(layer, z, x / BLOCK, y / BLOCK, &fmt);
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
	if (fmt == FMT_JPEG)
		return jpeg_to(idx, len, px);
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
	return tiles_get_from(cur, z, x, y, empty);
}

const uint16_t *tiles_get_from(int layer, uint8_t z, uint32_t x, uint32_t y, bool *empty)
{
	*empty = false;
	if (!tiles_has(layer) || z < L[layer].zmin || z > L[layer].zmax)
		return NULL;
	int lru = 0;
	for (int i = 0; i < CACHE; i++) {
		ctile_t *c = &cache[i];
		if (c->valid && c->layer == layer && c->z == z && c->x == x && c->y == y) {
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
	bool ok = decode((uint8_t)layer, z, x, y, c->px, &emp);
	c->valid = ok || emp;	// remember the sea too, so it isn't looked up every frame
	c->empty = !ok;
	c->layer = (uint8_t)layer;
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
