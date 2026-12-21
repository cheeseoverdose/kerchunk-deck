// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Pickers and editors on two buttons. Each takes itself off the stack before it calls back, so a callback may open
// the next one (a recipient, then a reply).
#include "tb_ui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// ---- Picker -------------------------------------------------------------------------------------------------------
typedef struct {
	tlist_t l;
	const char *const *items;
	int n;
	const char *question;		// tb_confirm: a line or two above the choices
	void (*done)(int, void *);
	void *ctx;
} pick_t;
static pick_t picks[2];
static int pick_next;

static int pick_count(void *c) { return ((pick_t *)c)->n; }
static void pick_row(void *c, int i, trow_t *r) { snprintf(r->label, sizeof(r->label), "%s", ((pick_t *)c)->items[i]); }
static void pick_act(void *c, int i)
{
	pick_t *p = c;
	void (*done)(int, void *) = p->done;
	void *ctx = p->ctx;
	tb_pop();
	if (done)
		done(i, ctx);
}
static void pick_header(void *c, int *y)
{
	pick_t *p = c;
	if (!p->question)
		return;
	int lines = o_wrap(&O5, 1, *y + 1, OLED_W - 2, 0, 3, p->question, C_ON);
	*y += (lines > 3 ? 3 : lines) * 9 + 2;
}

static pick_t *pick_open(const char *title, const char *const *items, int n, int sel, void (*done)(int, void *),
			 void *ctx)
{
	pick_t *p = &picks[pick_next];
	pick_next ^= 1;
	tlist_init(&p->l, title, pick_count, pick_row, pick_act, p);
	p->items = items;
	p->n = n;
	p->question = NULL;
	p->done = done;
	p->ctx = ctx;
	p->l.header = pick_header;
	tlist_open(&p->l);
	p->l.s.sel = sel >= 0 && sel < n ? sel : 0;
	return p;
}

void tb_pick(const char *title, const char *const *items, int n, int sel, void (*done)(int, void *), void *ctx)
{
	pick_open(title, items, n, sel, done, ctx);
}

// ---- Confirm ------------------------------------------------------------------------------------------------------
static struct {
	const char *items[2];
	char yes[24];
	void (*fn)(void *);
	void *ctx;
} cf;

static void confirm_done(int i, void *c)
{
	(void)c;
	if (i == 0 && cf.fn)
		cf.fn(cf.ctx);
}

void tb_confirm(const char *question, const char *yes, void (*fn)(void *), void *ctx)
{
	snprintf(cf.yes, sizeof(cf.yes), "%s", yes);
	cf.items[0] = cf.yes;
	cf.items[1] = "Cancel";
	cf.fn = fn;
	cf.ctx = ctx;
	pick_t *p = pick_open("Sure?", cf.items, 2, 1, confirm_done, NULL);
	p->question = question;
}

// ---- A page of text -----------------------------------------------------------------------------------------------
static struct {
	tscreen_t s;
	char title[24];
	char text[640];
	int skip, lines;
} inf;

static void info_draw(tscreen_t *s)
{
	(void)s;
	int rows = (OLED_H - TB_BODY_Y) / 9;
	inf.lines = o_wrap(&O5, 1, TB_BODY_Y, OLED_W - 4, inf.skip, rows, inf.text, C_ON);
	if (inf.lines > rows) {
		int h = OLED_H - TB_BODY_Y, bh = h * rows / inf.lines;
		o_vline(OLED_W - 1, TB_BODY_Y + (h - bh) * inf.skip / (inf.lines - rows), bh, C_ON);
	}
}

static bool info_key(tscreen_t *s, int k)
{
	(void)s;
	int rows = (OLED_H - TB_BODY_Y) / 9;
	if (k == K_NEXT) {
		if (inf.skip + rows < inf.lines)
			inf.skip++;
		return true;
	}
	if (k == K_PREV) {
		if (inf.skip > 0)
			inf.skip--;
		return true;
	}
	if (k == K_OK) {
		tb_pop();
		return true;
	}
	return false;
}

void tb_info(const char *title, const char *text)
{
	memset(&inf.s, 0, sizeof(inf.s));
	snprintf(inf.title, sizeof(inf.title), "%s", title);
	snprintf(inf.text, sizeof(inf.text), "%s", text);
	inf.s.title = inf.title;
	inf.s.draw = info_draw;
	inf.s.key = info_key;
	inf.skip = 0;
	inf.lines = 0;
	tb_push(&inf.s);
}

// ---- A number, digit by digit -------------------------------------------------------------------------------------
#define ND_MAX 9
static struct {
	tscreen_t s;
	char title[24];
	char unit[12];
	int32_t min, max;
	int dec, nd, cur;		// cur: 0 the sign (when it has one), then the digits
	bool sign, neg;
	uint8_t d[ND_MAX];
	void (*done)(int32_t, void *);
	void *ctx;
} en;

static int ndigits(int32_t v)
{
	int n = 1;
	for (uint32_t a = (uint32_t)labs((long)v); a >= 10; a /= 10)
		n++;
	return n;
}

static int32_t en_value(void)
{
	int32_t v = 0;
	for (int i = 0; i < en.nd; i++)
		v = v * 10 + en.d[i];
	return en.neg ? -v : v;
}

static void en_draw(tscreen_t *s)
{
	(void)s;
	// the number in 8x16, the digit being set inverted; the unit after it
	char b[ND_MAX + 4];
	int pos[ND_MAX + 3], n = 0, idx = 0;
	if (en.sign) {
		pos[idx++] = n;
		b[n++] = en.neg ? '-' : '+';
	}
	for (int i = 0; i < en.nd; i++) {
		if (en.dec && i == en.nd - en.dec)
			b[n++] = '.';
		pos[idx++] = n;
		b[n++] = (char)('0' + en.d[i]);
	}
	b[n] = 0;
	int uw = en.unit[0] ? o_textw(&O5, en.unit) + 4 : 0;
	int x = (OLED_W - (n * O8.w + uw)) / 2, y = 16;
	o_text(&O8, x, y, b, C_ON);
	int cx = x + pos[en.cur] * O8.w;
	o_fill(cx - 1, y - 1, O8.w + 1, O8.h + 2, C_INV);
	if (uw)
		o_text(&O5, x + n * O8.w + 4, y + 7, en.unit, C_ON);
	o_text(&O5, 1, 38, "IO17 +    BOOT -", C_ON);
	o_text(&O5, 1, 47, "Hold IO17: next digit", C_ON);
	o_text(&O5, 1, 56, "Hold BOOT: digit before", C_ON);
}

static void en_finish(void)
{
	int32_t v = en_value();
	if (v < en.min)
		v = en.min;
	if (v > en.max)
		v = en.max;
	void (*done)(int32_t, void *) = en.done;
	void *ctx = en.ctx;
	bool clamped = v != en_value();
	tb_pop();
	if (clamped)
		tb_toast("Kept within its range");
	if (done)
		done(v, ctx);
}

static bool en_key(tscreen_t *s, int k)
{
	(void)s;
	int last = (en.sign ? 1 : 0) + en.nd - 1;
	bool on_sign = en.sign && en.cur == 0;
	int di = en.cur - (en.sign ? 1 : 0);
	switch (k) {
	case K_NEXT:
	case K_PREV:
		if (on_sign)
			en.neg = !en.neg;
		else
			en.d[di] = (uint8_t)((en.d[di] + (k == K_NEXT ? 1 : 9)) % 10);
		return true;
	case K_OK:
		if (en.cur < last)
			en.cur++;
		else
			en_finish();
		return true;
	case K_BACK:
		if (en.cur > 0)
			en.cur--;
		else
			tb_pop();	// back past the first digit: leave it as it was
		return true;
	}
	return false;
}

void tb_edit_num(const char *title, int32_t value, int32_t min, int32_t max, int dec, const char *unit,
		 void (*done)(int32_t, void *), void *ctx)
{
	memset(&en.s, 0, sizeof(en.s));
	snprintf(en.title, sizeof(en.title), "%s", title);
	snprintf(en.unit, sizeof(en.unit), "%s", unit ? unit : "");
	en.min = min;
	en.max = max;
	en.dec = dec;
	en.nd = ndigits(labs((long)min) > labs((long)max) ? min : max);
	if (en.nd < dec + 1)
		en.nd = dec + 1;
	if (en.nd > ND_MAX)
		en.nd = ND_MAX;
	en.sign = min < 0;
	en.neg = value < 0;
	uint32_t a = (uint32_t)labs((long)value);
	for (int i = en.nd - 1; i >= 0; i--) {
		en.d[i] = (uint8_t)(a % 10);
		a /= 10;
	}
	// start on the first digit that isn't a leading zero of the largest value (430.0000: on the 4)
	en.cur = 0;
	en.done = done;
	en.ctx = ctx;
	en.s.title = en.title;
	en.s.draw = en_draw;
	en.s.key = en_key;
	tb_push(&en.s);
}

// ---- Text, a character at a time ----------------------------------------------------------------------------------
enum { ST_OK, ST_DEL, ST_CASE };
static const char call_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
static const char text_chars[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,?!-'/:()@#&+=";
static struct {
	tscreen_t s;
	char title[24];
	char buf[72];
	int maxlen, mode, sel;
	bool lower;
	void (*done)(const char *, void *);
	void *ctx;
} et;

static int et_specials(void) { return et.mode == TB_ED_TEXT ? 3 : 2; }
static const char *et_chars(void) { return et.mode == TB_ED_TEXT ? text_chars : call_chars; }
static int et_count(void) { return et_specials() + (int)strlen(et_chars()); }

// An item of the strip as it is drawn
static void et_item(int i, char *out)
{
	int sp = et_specials();
	if (i < sp) {
		static const char *const names[3] = { "OK", "DEL", "aA" };
		snprintf(out, 4, "%s", i == ST_CASE && et.lower ? "Aa" : names[i]);
		return;
	}
	char c = et_chars()[i - sp];
	if (et.lower && c >= 'A' && c <= 'Z')
		c = (char)(c - 'A' + 'a');
	out[0] = c == ' ' ? '_' : c;	// a space shows as _
	out[1] = 0;
}

static void et_draw(tscreen_t *s)
{
	(void)s;
	// the text so far, its end if it is long, and the cursor
	int cols = OLED_W / O5.w - 1, len = (int)strlen(et.buf);
	const char *show = len > cols ? et.buf + len - cols : et.buf;
	int w = o_text(&O5, 1, 12, show, C_ON);
	o_fill(1 + w, 12, O5.w - 1, 8, C_ON);
	o_hline(0, 22, OLED_W, C_ON);
	o_printf(&O5, 1, 25, C_ON, "%d/%d", len, et.maxlen);
	// the strip: the chosen item in the middle, inverted, its neighbours either side
	int n = et_count(), y = 36, mid = OLED_W / 2;
	char it[4];
	et_item(et.sel, it);
	int sw = o_textw(&O8, it);
	o_fill(mid - sw / 2 - 2, y - 1, sw + 4, O8.h + 2, C_ON);
	o_text(&O8, mid - sw / 2, y, it, C_OFF);
	int xr = mid + sw / 2 + 5, xl = mid - sw / 2 - 5;
	for (int d = 1; d < n && (xr < OLED_W || xl > 0); d++) {
		char a[4], b[4];
		et_item((et.sel + d) % n, a);
		et_item((et.sel - d + n) % n, b);
		if (xr < OLED_W)
			xr += o_text(&O8, xr, y, a, C_ON) + 4;
		int bw = o_textw(&O8, b);
		if (xl > 0) {
			o_text(&O8, xl - bw, y, b, C_ON);
			xl -= bw + 4;
		}
	}
	o_text(&O5, 1, 55, "Hold IO17: use it", C_ON);
}

static void et_finish(void)
{
	char out[72];
	snprintf(out, sizeof(out), "%s", et.buf);
	void (*done)(const char *, void *) = et.done;
	void *ctx = et.ctx;
	tb_pop();
	if (done)
		done(out, ctx);
}

static bool et_key(tscreen_t *s, int k)
{
	(void)s;
	int n = et_count(), len = (int)strlen(et.buf);
	if (k == K_NEXT || k == K_PREV) {
		et.sel = (et.sel + (k == K_NEXT ? 1 : n - 1)) % n;
		return true;
	}
	if (k != K_OK)
		return false;	// K_BACK: leave it as it was
	if (et.sel == ST_OK) {
		et_finish();
	} else if (et.sel == ST_DEL) {
		if (len)
			et.buf[len - 1] = 0;
	} else if (et.sel == ST_CASE && et.mode == TB_ED_TEXT) {
		et.lower = !et.lower;
	} else if (len >= et.maxlen) {
		tb_toast("That's as long as it goes");
	} else {
		char it[4];
		et_item(et.sel, it);
		et.buf[len] = it[0] == '_' ? ' ' : it[0];
		et.buf[len + 1] = 0;
	}
	return true;
}

void tb_edit_text(const char *title, const char *init, int maxlen, int mode, void (*done)(const char *, void *),
		  void *ctx)
{
	memset(&et.s, 0, sizeof(et.s));
	snprintf(et.title, sizeof(et.title), "%s", title);
	if (maxlen > (int)sizeof(et.buf) - 1)
		maxlen = (int)sizeof(et.buf) - 1;
	snprintf(et.buf, (size_t)maxlen + 1, "%s", init ? init : "");
	et.maxlen = maxlen;
	et.mode = mode;
	et.lower = false;
	et.sel = et_specials() + (mode == TB_ED_TEXT ? 1 : 0);	// on the A
	et.done = done;
	et.ctx = ctx;
	et.s.title = et.title;
	et.s.draw = et_draw;
	et.s.key = et_key;
	tb_push(&et.s);
}
