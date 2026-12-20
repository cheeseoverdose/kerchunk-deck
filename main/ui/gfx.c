// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The bitmaps are Spleen 2.1.0 by Frederic Cambus (BSD-2-Clause) and JetBrains Mono Bold, anti-aliased (OFL-1.1),
// as converted for RadioFoundry (ui/fonts/*.inc, LICENSES/).
#include "gfx.h"
#include "hw.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define FONT_LATIN1 1	// the accented letters and the degree sign
#include "fonts/spleen_5x8.inc"
#include "fonts/jbmono_6x12.inc"
#include "fonts/jbmono_8x16.inc"
#include "fonts/jbmono_9x18.inc"
#include "fonts/jbmono_12x24.inc"
#include "fonts/jbmono_16x32.inc"

#define FONT(var, n, N, bpp) const font_t var = { N##_W, N##_H, N##_ASCENT, N##_MISSING, bpp, N##_LATIN1, n##_bits, n##_index }
FONT(F5, spleen_5x8, SPLEEN_5X8, 1);
FONT(F6, jbmono_6x12, JBMONO_6X12, JBMONO_6X12_BPP);
FONT(F8, jbmono_8x16, JBMONO_8X16, JBMONO_8X16_BPP);
FONT(F9, jbmono_9x18, JBMONO_9X18, JBMONO_9X18_BPP);
FONT(F12, jbmono_12x24, JBMONO_12X24, JBMONO_12X24_BPP);
FONT(F16, jbmono_16x32, JBMONO_16X32, JBMONO_16X32_BPP);

theme_t th;

void gfx_theme(bool night)
{
	if (night) {
		th = (theme_t){ .bg = RGB(0, 0, 0), .fg = RGB(230, 120, 100), .dim = RGB(130, 60, 50), .acc = RGB(255, 80, 60),
				.sel = RGB(90, 20, 15), .selfg = RGB(255, 170, 150), .bar = RGB(30, 6, 4),
				.barfg = RGB(230, 120, 100), .warn = RGB(255, 60, 40), .ok = RGB(200, 140, 60),
				.line = RGB(70, 25, 20), .panel = RGB(20, 5, 4) };
	} else {
		th = (theme_t){ .bg = RGB(250, 250, 245), .fg = RGB(20, 24, 28), .dim = RGB(120, 126, 132),
				.acc = RGB(0, 110, 70), .sel = RGB(0, 110, 70), .selfg = RGB(255, 255, 255),
				.bar = RGB(28, 44, 36), .barfg = RGB(235, 240, 235), .warn = RGB(200, 40, 20),
				.ok = RGB(0, 140, 60), .line = RGB(210, 214, 210), .panel = RGB(236, 238, 232) };
	}
}

static int cx0 = 0, cy0 = 0, cx1 = LCD_W, cy1 = LCD_H;

void g_clip(int x, int y, int w, int h)
{
	cx0 = x < 0 ? 0 : x;
	cy0 = y < 0 ? 0 : y;
	cx1 = x + w > LCD_W ? LCD_W : x + w;
	cy1 = y + h > LCD_H ? LCD_H : y + h;
}

void g_noclip(void)
{
	cx0 = cy0 = 0;
	cx1 = LCD_W;
	cy1 = LCD_H;
}

static inline void px(int x, int y, uint16_t c)
{
	if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1)
		hw_fb()[y * LCD_W + x] = c;
}

void g_px(int x, int y, uint16_t c) { px(x, y, c); }

uint16_t g_mix(uint16_t a, uint16_t b, int al)
{
	int ra = a >> 11, ga = (a >> 5) & 63, ba = a & 31;
	int rb = b >> 11, gb = (b >> 5) & 63, bb = b & 31;
	int r = (ra * al + rb * (256 - al)) >> 8, g = (ga * al + gb * (256 - al)) >> 8, bl = (ba * al + bb * (256 - al)) >> 8;
	return (uint16_t)((r << 11) | (g << 5) | bl);
}

void g_fill(int x, int y, int w, int h, uint16_t c)
{
	int x0 = x < cx0 ? cx0 : x, y0 = y < cy0 ? cy0 : y;
	int x1 = x + w > cx1 ? cx1 : x + w, y1 = y + h > cy1 ? cy1 : y + h;
	uint16_t *fb = hw_fb();
	for (int j = y0; j < y1; j++)
		for (int i = x0; i < x1; i++)
			fb[j * LCD_W + i] = c;
}

void g_hline(int x, int y, int w, uint16_t c) { g_fill(x, y, w, 1, c); }
void g_vline(int x, int y, int h, uint16_t c) { g_fill(x, y, 1, h, c); }

void g_rect(int x, int y, int w, int h, uint16_t c)
{
	g_hline(x, y, w, c);
	g_hline(x, y + h - 1, w, c);
	g_vline(x, y, h, c);
	g_vline(x + w - 1, y, h, c);
}

void g_line(int x0, int y0, int x1, int y1, uint16_t c)
{
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
	for (int guard = 0; guard < 4000; guard++) {
		px(x0, y0, c);
		if (x0 == x1 && y0 == y1)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y0 += sy;
		}
	}
}

void g_line_w(int x0, int y0, int x1, int y1, int w, uint16_t c)
{
	if (w <= 1) {
		g_line(x0, y0, x1, y1, c);
		return;
	}
	int r = w / 2;
	bool steep = abs(y1 - y0) > abs(x1 - x0);
	for (int o = -r; o < w - r; o++) {
		if (steep)
			g_line(x0 + o, y0, x1 + o, y1, c);
		else
			g_line(x0, y0 + o, x1, y1 + o, c);
	}
}

void g_dashed(int x0, int y0, int x1, int y1, int on, int off, uint16_t c)
{
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy;
	int n = 0;
	for (int guard = 0; guard < 4000; guard++) {
		if (n % (on + off) < on)
			px(x0, y0, c);
		n++;
		if (x0 == x1 && y0 == y1)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) {
			err += dy;
			x0 += sx;
		}
		if (e2 <= dx) {
			err += dx;
			y0 += sy;
		}
	}
}

void g_circle(int cx, int cy, int r, uint16_t c)
{
	int x = r, y = 0, e = 1 - r;
	while (x >= y) {
		px(cx + x, cy + y, c); px(cx + y, cy + x, c); px(cx - y, cy + x, c); px(cx - x, cy + y, c);
		px(cx - x, cy - y, c); px(cx - y, cy - x, c); px(cx + y, cy - x, c); px(cx + x, cy - y, c);
		y++;
		if (e < 0) {
			e += 2 * y + 1;
		} else {
			x--;
			e += 2 * (y - x) + 1;
		}
	}
}

void g_fcircle(int cx, int cy, int r, uint16_t c)
{
	for (int y = -r; y <= r; y++) {
		int w = 0;
		while ((w + 1) * (w + 1) + y * y <= r * r)
			w++;
		g_hline(cx - w, cy + y, 2 * w + 1, c);
	}
}

void g_ftri(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c)
{
	// sort by y
	if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
	if (y1 > y2) { int t = y1; y1 = y2; y2 = t; t = x1; x1 = x2; x2 = t; }
	if (y0 > y1) { int t = y0; y0 = y1; y1 = t; t = x0; x0 = x1; x1 = t; }
	for (int y = y0; y <= y2; y++) {
		int xa = y2 != y0 ? x0 + (x2 - x0) * (y - y0) / (y2 - y0) : x0;
		int xb;
		if (y < y1)
			xb = y1 != y0 ? x0 + (x1 - x0) * (y - y0) / (y1 - y0) : x0;
		else
			xb = y2 != y1 ? x1 + (x2 - x1) * (y - y1) / (y2 - y1) : x1;
		if (xa > xb) { int t = xa; xa = xb; xb = t; }
		g_hline(xa, y, xb - xa + 1, c);
	}
}

void g_blit(int x, int y, int w, int h, const uint16_t *src, int stride)
{
	uint16_t *fb = hw_fb();
	for (int j = 0; j < h; j++) {
		int yy = y + j;
		if (yy < cy0 || yy >= cy1)
			continue;
		int i0 = x < cx0 ? cx0 - x : 0, i1 = x + w > cx1 ? cx1 - x : w;
		if (i1 > i0)
			memcpy(&fb[yy * LCD_W + x + i0], &src[j * stride + i0], (size_t)(i1 - i0) * 2);
	}
}

// ---- Text ---------------------------------------------------------------------------------------------------------
static const uint8_t *glyph(const font_t *f, uint8_t c, int *top, int *rows)
{
	unsigned slot;
	if (c >= 0x20 && c < 0x7F)
		slot = c - 0x20u;
	else if (c >= 0xA0 && f->latin1)
		slot = 95u + 4u + (c - 0xA0u);
	else if (c == 0xB0)
		return NULL;
	else
		slot = '?' - 0x20u;
	const uint8_t *g = f->bits + f->index[slot];
	*top = g[0];
	*rows = g[1];
	return g + 2;
}

static void draw_char(const font_t *f, int x, int y, uint8_t c, uint16_t fg)
{
	int top, rows;
	const uint8_t *g = glyph(f, c, &top, &rows);
	if (!g) {
		if (c == 0xB0) {	// a degree sign in a font without one
			int r = f->h / 8 + 1;
			g_circle(x + f->w / 2, y + r + 1, r, fg);
		}
		return;
	}
	int bpr = (f->w * f->bpp + 7) / 8;
	uint16_t *fb = hw_fb();
	for (int r = 0; r < rows; r++) {
		int yy = y + top + r;
		if (yy < cy0 || yy >= cy1)
			continue;
		const uint8_t *row = g + r * bpr;
		for (int i = 0; i < f->w; i++) {
			int xx = x + i;
			if (xx < cx0 || xx >= cx1)
				continue;
			int v;
			if (f->bpp == 1) {
				v = (row[i >> 3] >> (7 - (i & 7))) & 1 ? 3 : 0;
			} else {
				int bit = i * 2;
				v = (row[bit >> 3] >> (6 - (bit & 7))) & 3;
			}
			if (v == 0)
				continue;
			uint16_t *p = &fb[yy * LCD_W + xx];
			*p = v == 3 ? fg : g_mix(fg, *p, v * 85);
		}
	}
}

int g_textw(const font_t *f, const char *s) { return (int)strlen(s) * f->w; }

int g_text(const font_t *f, int x, int y, const char *s, uint16_t fg)
{
	int x0 = x;
	for (; *s; s++) {
		draw_char(f, x, y, (uint8_t)*s, fg);
		x += f->w;
	}
	return x - x0;
}

int g_text_r(const font_t *f, int xr, int y, const char *s, uint16_t fg) { return g_text(f, xr - g_textw(f, s), y, s, fg); }
int g_text_c(const font_t *f, int xc, int y, const char *s, uint16_t fg) { return g_text(f, xc - g_textw(f, s) / 2, y, s, fg); }

int g_printf(const font_t *f, int x, int y, uint16_t fg, const char *fmt, ...)
{
	char b[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	return g_text(f, x, y, b, fg);
}

int g_text_plate(const font_t *f, int x, int y, const char *s, uint16_t fg, uint16_t bg)
{
	int w = g_textw(f, s);
	g_fill(x - 1, y, w + 2, f->h, bg);
	return g_text(f, x, y, s, fg);
}

int g_wrap(const font_t *f, int x, int y, int w, int max_lines, const char *s, uint16_t fg)
{
	int cols = w / f->w, lines = 0;
	if (cols < 1)
		return 0;
	while (*s) {
		if (max_lines && lines >= max_lines)
			break;
		int n = (int)strlen(s), take = n;
		const char *nl = strchr(s, '\n');
		if (nl && nl - s < take)
			take = (int)(nl - s);
		if (take > cols) {
			take = cols;
			for (int k = cols; k > cols / 2; k--)
				if (s[k] == ' ') {
					take = k;
					break;
				}
		}
		char line[128];
		if (take > 127)
			take = 127;
		memcpy(line, s, (size_t)take);
		line[take] = 0;
		g_text(f, x, y + lines * f->h, line, fg);
		lines++;
		s += take;
		while (*s == ' ' || *s == '\n')
			s++;
	}
	return lines;
}
