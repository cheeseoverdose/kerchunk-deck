// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The bitmaps are Spleen 2.1.0 by Frederic Cambus (BSD-2-Clause) and JetBrains Mono Bold (OFL-1.1), as converted for
// RadioFoundry (main/ui/fonts/*.inc, LICENSES/). The anti-aliased JetBrains Mono glyphs (two bits a pixel) light a
// pixel at two thirds coverage or more, which keeps their strokes whole on a one-bit panel.
#include "oled.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#define FONT_LATIN1 0	// ASCII only: the degree sign is drawn
#include "../ui/fonts/spleen_5x8.inc"
#include "../ui/fonts/jbmono_6x12.inc"
#include "../ui/fonts/jbmono_8x16.inc"
#include "../ui/fonts/jbmono_12x24.inc"

#define FONT(var, n, N, bpp) const ofont_t var = { N##_W, N##_H, bpp, false, n##_bits, n##_index }
FONT(O5, spleen_5x8, SPLEEN_5X8, 1);
FONT(O6, jbmono_6x12, JBMONO_6X12, JBMONO_6X12_BPP);
FONT(O8, jbmono_8x16, JBMONO_8X16, JBMONO_8X16_BPP);
FONT(O12, jbmono_12x24, JBMONO_12X24, JBMONO_12X24_BPP);

static int cx0 = 0, cy0 = 0, cx1 = OLED_W, cy1 = OLED_H;

void o_clip(int x, int y, int w, int h)
{
	cx0 = x < 0 ? 0 : x;
	cy0 = y < 0 ? 0 : y;
	cx1 = x + w > OLED_W ? OLED_W : x + w;
	cy1 = y + h > OLED_H ? OLED_H : y + h;
}

void o_noclip(void)
{
	cx0 = cy0 = 0;
	cx1 = OLED_W;
	cy1 = OLED_H;
}

void o_clear(void) { memset(hw_oled_fb(), 0, OLED_W * OLED_H); }

void o_px(int x, int y, int c)
{
	if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1)
		return;
	uint8_t *p = hw_oled_fb() + y * OLED_W + x;
	*p = c == C_INV ? (uint8_t)!*p : (uint8_t)(c ? 1 : 0);
}

void o_fill(int x, int y, int w, int h, int c)
{
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++)
			o_px(x + i, y + j, c);
}

void o_hline(int x, int y, int w, int c) { o_fill(x, y, w, 1, c); }
void o_vline(int x, int y, int h, int c) { o_fill(x, y, 1, h, c); }

void o_rect(int x, int y, int w, int h, int c)
{
	o_hline(x, y, w, c);
	o_hline(x, y + h - 1, w, c);
	o_vline(x, y + 1, h - 2, c);
	o_vline(x + w - 1, y + 1, h - 2, c);
}

// The part of a line inside the clip box (Liang-Barsky), so a track point kilometres off the panel at a close zoom
// costs no more than one on it. False: none of it is inside
static bool clip_line(int *x0, int *y0, int *x1, int *y1)
{
	if (*x0 >= cx0 && *x0 < cx1 && *x1 >= cx0 && *x1 < cx1 && *y0 >= cy0 && *y0 < cy1 && *y1 >= cy0 && *y1 < cy1)
		return true;
	if ((*x0 < cx0 && *x1 < cx0) || (*x0 >= cx1 && *x1 >= cx1) || (*y0 < cy0 && *y1 < cy0) || (*y0 >= cy1 && *y1 >= cy1))
		return false;
	double dx = (double)*x1 - *x0, dy = (double)*y1 - *y0, t0 = 0, t1 = 1;
	double p[4] = { -dx, dx, -dy, dy };
	double q[4] = { (double)*x0 - cx0, (double)(cx1 - 1) - *x0, (double)*y0 - cy0, (double)(cy1 - 1) - *y0 };
	for (int i = 0; i < 4; i++) {
		if (p[i] == 0) {
			if (q[i] < 0)
				return false;
			continue;
		}
		double r = q[i] / p[i];
		if (p[i] < 0) {
			if (r > t1)
				return false;
			if (r > t0)
				t0 = r;
		} else {
			if (r < t0)
				return false;
			if (r < t1)
				t1 = r;
		}
	}
	int nx0 = (int)(*x0 + t0 * dx + 0.5), ny0 = (int)(*y0 + t0 * dy + 0.5);
	int nx1 = (int)(*x0 + t1 * dx + 0.5), ny1 = (int)(*y0 + t1 * dy + 0.5);
	*x0 = nx0;
	*y0 = ny0;
	*x1 = nx1;
	*y1 = ny1;
	return true;
}

static void line(int x0, int y0, int x1, int y1, int c, bool dotted)
{
	if (!clip_line(&x0, &y0, &x1, &y1))
		return;
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1, dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1, err = dx + dy, n = 0;
	for (;;) {
		if (!dotted || !(n++ & 1))
			o_px(x0, y0, c);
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

void o_line(int x0, int y0, int x1, int y1, int c) { line(x0, y0, x1, y1, c, false); }
void o_dotted(int x0, int y0, int x1, int y1, int c) { line(x0, y0, x1, y1, c, true); }

void o_circle(int cx, int cy, int r, int c)
{
	int x = r, y = 0, err = 1 - r;
	while (x >= y) {
		o_px(cx + x, cy + y, c);
		o_px(cx - x, cy + y, c);
		o_px(cx + x, cy - y, c);
		o_px(cx - x, cy - y, c);
		if (x != y) {
			o_px(cx + y, cy + x, c);
			o_px(cx - y, cy + x, c);
			o_px(cx + y, cy - x, c);
			o_px(cx - y, cy - x, c);
		}
		y++;
		if (err < 0) {
			err += 2 * y + 1;
		} else {
			x--;
			err += 2 * (y - x) + 1;
		}
	}
}

void o_fcircle(int cx, int cy, int r, int c)
{
	for (int y = -r; y <= r; y++)
		for (int x = -r; x <= r; x++)
			if (x * x + y * y <= r * r + r)
				o_px(cx + x, cy + y, c);
}

void o_ftri(int x0, int y0, int x1, int y1, int x2, int y2, int c)
{
	int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
	int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
	int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
	int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
	long area = (long)(x1 - x0) * (y2 - y0) - (long)(x2 - x0) * (y1 - y0);
	if (area == 0) {
		o_line(x0, y0, x1, y1, c);
		o_line(x1, y1, x2, y2, c);
		return;
	}
	for (int y = miny; y <= maxy; y++)
		for (int x = minx; x <= maxx; x++) {
			long w0 = (long)(x1 - x0) * (y - y0) - (long)(y1 - y0) * (x - x0);
			long w1 = (long)(x2 - x1) * (y - y1) - (long)(y2 - y1) * (x - x1);
			long w2 = (long)(x0 - x2) * (y - y2) - (long)(y0 - y2) * (x - x2);
			if ((area > 0 && w0 >= 0 && w1 >= 0 && w2 >= 0) || (area < 0 && w0 <= 0 && w1 <= 0 && w2 <= 0))
				o_px(x, y, c);
		}
}

// ---- Text ---------------------------------------------------------------------------------------------------------
static void draw_char(const ofont_t *f, int x, int y, uint8_t ch, int c)
{
	if (ch == 0xB0) {	// the degree sign: a small ring at the top of the cell
		if (f->h <= 8) {
			o_px(x + 2, y, c);
			o_px(x + 1, y + 1, c);
			o_px(x + 3, y + 1, c);
			o_px(x + 2, y + 2, c);
		} else {
			o_circle(x + f->w / 2, y + f->h / 6 + 1, f->h / 8, c);
		}
		return;
	}
	unsigned slot = ch >= 0x20 && ch < 0x7F ? ch - 0x20u : '?' - 0x20u;
	const uint8_t *g = f->bits + f->index[slot];
	int top = g[0], rows = g[1];
	g += 2;
	int bpr = (f->w * f->bpp + 7) / 8;
	for (int r = 0; r < rows; r++) {
		const uint8_t *row = g + r * bpr;
		for (int i = 0; i < f->w; i++) {
			int v;
			if (f->bpp == 1) {
				v = (row[i >> 3] >> (7 - (i & 7))) & 1 ? 3 : 0;
			} else {
				int bit = i * 2;
				v = (row[bit >> 3] >> (6 - (bit & 7))) & 3;
			}
			if (v >= 2)
				o_px(x + i, y + top + r, c);
		}
	}
}

int o_textw(const ofont_t *f, const char *s) { return (int)strlen(s) * f->w; }

int o_text(const ofont_t *f, int x, int y, const char *s, int c)
{
	int x0 = x;
	for (; *s; s++) {
		draw_char(f, x, y, (uint8_t)*s, c);
		x += f->w;
	}
	return x - x0;
}

int o_text_r(const ofont_t *f, int xr, int y, const char *s, int c) { return o_text(f, xr - o_textw(f, s), y, s, c); }
int o_text_c(const ofont_t *f, int xc, int y, const char *s, int c) { return o_text(f, xc - o_textw(f, s) / 2, y, s, c); }

int o_printf(const ofont_t *f, int x, int y, int c, const char *fmt, ...)
{
	char b[96];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	return o_text(f, x, y, b, c);
}

int o_wrap(const ofont_t *f, int x, int y, int w, int skip, int max_lines, const char *s, int c)
{
	int cols = w / f->w, n = 0, drawn = 0;
	if (cols < 1)
		return 0;
	while (*s) {
		while (*s == ' ')
			s++;
		if (!*s)
			break;
		// as many whole words as fit; a word longer than the line is cut
		int len = (int)strlen(s), take = len <= cols ? len : cols;
		if (len > cols) {
			int sp = -1;
			for (int i = 0; i <= cols && i < len; i++)
				if (s[i] == ' ')
					sp = i;
			if (sp > 0)
				take = sp;
		}
		const char *nl = memchr(s, '\n', (size_t)take);
		if (nl)
			take = (int)(nl - s);
		if (n >= skip && (max_lines == 0 || drawn < max_lines)) {
			char b[64];
			int k = take < (int)sizeof(b) - 1 ? take : (int)sizeof(b) - 1;
			memcpy(b, s, (size_t)k);
			b[k] = 0;
			o_text(f, x, y + drawn * (f->h + 1), b, c);
			drawn++;
		}
		n++;
		s += take;
		if (*s == '\n')
			s++;
	}
	return n;
}
