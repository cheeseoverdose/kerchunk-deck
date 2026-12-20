// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Drawing into the 320 x 240 RGB565 frame: shapes, lines, text in the Spleen and JetBrains Mono bitmap fonts
#ifndef GFX_H
#define GFX_H

#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

typedef struct {
	uint8_t w, h, ascent, missing, bpp;
	bool latin1;
	const uint8_t *bits;
	const uint16_t *index;
} font_t;

extern const font_t F5, F6, F8, F9, F12, F16;	// 5x8, 6x12, 8x16, 9x18, 12x24, 16x32 cells

#define RGB(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define DEG "\xB0"

typedef struct {
	uint16_t bg, fg, dim, acc, sel, selfg, bar, barfg, warn, ok, line, panel;
} theme_t;
extern theme_t th;
void gfx_theme(bool night);

void g_clip(int x, int y, int w, int h);
void g_noclip(void);
void g_px(int x, int y, uint16_t c);
void g_fill(int x, int y, int w, int h, uint16_t c);
void g_rect(int x, int y, int w, int h, uint16_t c);
void g_hline(int x, int y, int w, uint16_t c);
void g_vline(int x, int y, int h, uint16_t c);
void g_line(int x0, int y0, int x1, int y1, uint16_t c);
void g_line_w(int x0, int y0, int x1, int y1, int w, uint16_t c);
void g_dashed(int x0, int y0, int x1, int y1, int on, int off, uint16_t c);
void g_circle(int cx, int cy, int r, uint16_t c);
void g_fcircle(int cx, int cy, int r, uint16_t c);
void g_ftri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c);
void g_blit(int x, int y, int w, int h, const uint16_t *src, int stride);
uint16_t g_mix(uint16_t a, uint16_t b, int alpha256);	// a over b

// Text: y is the top of the cell. Returns the width drawn
int g_text(const font_t *f, int x, int y, const char *s, uint16_t fg);
int g_textw(const font_t *f, const char *s);
int g_text_r(const font_t *f, int xr, int y, const char *s, uint16_t fg);	// right-aligned at xr
int g_text_c(const font_t *f, int xc, int y, const char *s, uint16_t fg);	// centered on xc
int g_printf(const font_t *f, int x, int y, uint16_t fg, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
// Text on a plate (for map labels): a background box under it
int g_text_plate(const font_t *f, int x, int y, const char *s, uint16_t fg, uint16_t bg);
// Word-wrapped text in a box; returns the lines used. max_lines 0: as many as fit
int g_wrap(const font_t *f, int x, int y, int w, int max_lines, const char *s, uint16_t fg);

#endif
