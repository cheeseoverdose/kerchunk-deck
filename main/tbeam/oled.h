// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Drawing on the T-Beam's 128 x 64 OLED (a byte a pixel in hw_oled_fb): shapes, lines and text in the same Spleen
// and JetBrains Mono bitmaps the T-Deck uses, the anti-aliased ones cut to one bit
#ifndef TB_OLED_DRAW_H
#define TB_OLED_DRAW_H

#include <stdint.h>
#include <stdbool.h>
#include "hw.h"

typedef struct {
	uint8_t w, h, bpp;
	bool latin1;
	const uint8_t *bits;
	const uint16_t *index;
} ofont_t;

extern const ofont_t O5, O6, O8, O12;	// 5x8, 6x12, 8x16, 12x24 cells

enum { C_OFF = 0, C_ON = 1, C_INV = 2 };	// dark, lit, the other way round
#define DEG "\xB0"

void o_clear(void);
void o_clip(int x, int y, int w, int h);
void o_noclip(void);
void o_px(int x, int y, int c);
void o_fill(int x, int y, int w, int h, int c);
void o_rect(int x, int y, int w, int h, int c);
void o_hline(int x, int y, int w, int c);
void o_vline(int x, int y, int h, int c);
void o_line(int x0, int y0, int x1, int y1, int c);
void o_dotted(int x0, int y0, int x1, int y1, int c);	// every other pixel
void o_circle(int cx, int cy, int r, int c);
void o_fcircle(int cx, int cy, int r, int c);
void o_ftri(int x0, int y0, int x1, int y1, int x2, int y2, int c);

// Text: y is the top of the cell; returns the width drawn
int o_text(const ofont_t *f, int x, int y, const char *s, int c);
int o_textw(const ofont_t *f, const char *s);
int o_text_r(const ofont_t *f, int xr, int y, const char *s, int c);	// right-aligned at xr
int o_text_c(const ofont_t *f, int xc, int y, const char *s, int c);	// centered on xc
int o_printf(const ofont_t *f, int x, int y, int c, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
// Word-wrapped in a box w wide, from line skip on: returns how many lines the whole text takes. max_lines 0: all
int o_wrap(const ofont_t *f, int x, int y, int w, int skip, int max_lines, const char *s, int c);

#endif
