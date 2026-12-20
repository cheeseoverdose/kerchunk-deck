// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdarg.h>

#define STACK 12
static screen_t *stack[STACK];
static int depth;
static bool dirty = true;
static char toast[64];
static uint32_t toast_until, last_tick;

void ui_init(void) { depth = 0; }
screen_t *ui_top(void) { return depth ? stack[depth - 1] : NULL; }
void ui_dirty(void) { dirty = true; }
void ui_dirty_from_task(void) { dirty = true; }

void ui_push(screen_t *s)
{
	if (depth < STACK)
		stack[depth++] = s;
	if (s->enter)
		s->enter(s);
	dirty = true;
}

void ui_pop(void)
{
	if (depth > 1)
		depth--;
	screen_t *t = ui_top();
	if (t && t->enter)
		t->enter(t);
	dirty = true;
}

void ui_home(void)
{
	depth = depth ? 1 : 0;
	if (depth && stack[0]->enter)
		stack[0]->enter(stack[0]);
	dirty = true;
}

void ui_toast(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(toast, sizeof(toast), fmt, ap);
	va_end(ap);
	toast_until = hw_ms() + 2500;
	dirty = true;
}

char ui_digit_of(int k)
{
	if (k >= '0' && k <= '9')
		return (char)k;
	static const char letters[] = "wersdfzxc";	// the keys whose symbols are 1 .. 9
	const char *p = k > 0 && k < 128 ? strchr(letters, k | 0x20) : NULL;
	if (p && *p)
		return (char)('1' + (p - letters));
	if (k == ' ')
		return '0';	// the 0 is under the microphone key with Sym; space stands in for it
	return 0;
}

static void draw_all(void)
{
	screen_t *s = ui_top();
	g_noclip();
	if (!s)
		return;
	if (s->full) {
		s->draw(s);
	} else {
		g_fill(0, UI_BAR, LCD_W, LCD_H - UI_BAR, th.bg);
		g_clip(0, UI_BAR, LCD_W, LCD_H - UI_BAR);
		s->draw(s);
		g_noclip();
		app_status_bar(s->title);
	}
	if (toast[0] && (int32_t)(toast_until - hw_ms()) > 0) {
		int w = g_textw(&F8, toast) + 16;
		if (w > LCD_W - 8)
			w = LCD_W - 8;
		int x = (LCD_W - w) / 2, y = LCD_H - 34;
		g_fill(x, y, w, 24, th.bar);
		g_rect(x, y, w, 24, th.acc);
		g_clip(x + 4, y, w - 8, 24);
		g_text(&F8, x + 8, y + 4, toast, th.barfg);
		g_noclip();
	} else {
		toast[0] = 0;
	}
	hw_flush();
}

void ui_run_once(void)
{
	int k;
	while ((k = hw_key()) != K_NONE) {
		screen_t *s = ui_top();
		if (!s)
			break;
		if (k == K_ENTER)
			k = K_OK;
		bool done = s->key ? s->key(s, k) : false;
		if (!done && (k == K_BKSP || k == K_BACK))
			ui_pop();
		dirty = true;
	}
	uint32_t now = hw_ms();
	if (now - last_tick >= 250) {
		last_tick = now;
		screen_t *s = ui_top();
		if (s && s->tick)
			s->tick(s);
		if (toast[0] && (int32_t)(toast_until - now) <= 0)
			dirty = true;
		static uint32_t bar_t;
		if (now - bar_t >= 1000) {	// the clock and the battery
			bar_t = now;
			dirty = true;
		}
	}
	if (dirty) {
		dirty = false;
		draw_all();
	}
}

// ---- Lists --------------------------------------------------------------------------------------------------------
static void list_draw(screen_t *s)
{
	list_t *l = (list_t *)s;
	int y = UI_BAR + 2;
	if (l->header)
		l->header(l->ctx, &y);
	int n = l->count(l->ctx);
	int vis = (LCD_H - y) / UI_ROW;
	if (s->sel >= n)
		s->sel = n ? n - 1 : 0;
	if (s->sel < s->top)
		s->top = s->sel;
	if (s->sel >= s->top + vis)
		s->top = s->sel - vis + 1;
	for (int i = s->top; i < n && i < s->top + vis; i++) {
		row_t r;
		memset(&r, 0, sizeof(r));
		l->row(l->ctx, i, &r);
		int ry = y + (i - s->top) * UI_ROW;
		bool sel = i == s->sel;
		uint16_t fg = r.flags & ROW_WARN ? th.warn : (r.flags & ROW_DIM ? th.dim : th.fg);
		if (r.flags & ROW_HEAD) {
			g_text(&F6, 6, ry + 6, r.label, th.acc);
			g_hline(6 + g_textw(&F6, r.label) + 4, ry + 12, LCD_W - 16 - g_textw(&F6, r.label), th.line);
			continue;
		}
		if (sel) {
			g_fill(2, ry, LCD_W - 10, UI_ROW - 1, th.sel);
			fg = th.selfg;
		}
		int vw = r.value[0] ? g_textw(&F8, r.value) : 0;
		g_clip(6, ry, LCD_W - 20 - vw, UI_ROW);
		g_text(&F8, 8, ry + 2, r.label, fg);
		g_clip(0, UI_BAR, LCD_W, LCD_H - UI_BAR);
		if (r.value[0])
			g_text_r(&F8, LCD_W - 12, ry + 2, r.value, sel ? th.selfg : (r.flags & ROW_DIM ? th.dim : th.acc));
	}
	if (n > vis) {	// scroll bar
		int h = LCD_H - y - 4, bh = h * vis / n;
		if (bh < 8)
			bh = 8;
		int by = y + (h - bh) * s->top / (n - vis);
		g_fill(LCD_W - 5, y, 3, h, th.line);
		g_fill(LCD_W - 5, by, 3, bh, th.dim);
	}
	if (n == 0)
		g_text(&F8, 8, y + 4, "Nothing here yet", th.dim);
}

static bool row_is_head(list_t *l, int i)
{
	row_t r;
	memset(&r, 0, sizeof(r));
	l->row(l->ctx, i, &r);
	return r.flags & ROW_HEAD;
}

static bool list_key(screen_t *s, int k)
{
	list_t *l = (list_t *)s;
	int n = l->count(l->ctx);
	if (k == K_UP || k == K_DOWN) {
		int d = k == K_UP ? -1 : 1;
		for (int t = 0; t < n; t++) {
			s->sel = (s->sel + d + n) % (n ? n : 1);
			if (!row_is_head(l, s->sel))
				break;
		}
		return true;
	}
	if (k == K_OK && n && l->act) {
		l->act(l->ctx, s->sel);
		return true;
	}
	if ((k == K_LEFT || k == K_RIGHT) && n && l->adj) {
		l->adj(l->ctx, s->sel, k == K_LEFT ? -1 : 1);
		return true;
	}
	if (l->keyf && l->keyf(l->ctx, s->sel, k))
		return true;
	return false;
}

static void list_enter(screen_t *s)
{
	list_t *l = (list_t *)s;
	int n = l->count(l->ctx);
	if (n && row_is_head(l, s->sel) && s->sel + 1 < n)
		s->sel++;
}

void list_init(list_t *l, const char *title, int (*count)(void *), void (*row)(void *, int, row_t *),
	       void (*act)(void *, int), void *ctx)
{
	memset(l, 0, sizeof(*l));
	l->s.title = title;
	l->s.draw = list_draw;
	l->s.key = list_key;
	l->s.enter = list_enter;
	l->count = count;
	l->row = row;
	l->act = act;
	l->ctx = ctx;
}

// ---- Text editor --------------------------------------------------------------------------------------------------
static struct {
	screen_t s;
	char buf[128];
	int max, mode;
	void (*done)(const char *, void *);
	void *ctx;
	char hint[100];
} ed;
static char next_hint[100];

void ui_edit_hint(const char *hint)
{
	snprintf(next_hint, sizeof(next_hint), "%s", hint);
}

static void ed_draw(screen_t *s)
{
	(void)s;
	int y = UI_BAR + 8;
	if (ed.hint[0]) {
		y += 12 * g_wrap(&F6, 8, y, LCD_W - 16, 3, ed.hint, th.dim);
	} else {
		g_text(&F6, 8, y, ed.mode == ED_NUMBER ? "Type the number, Enter to keep it" : "Type, Enter to keep it",
		       th.dim);
		y += 12;
	}
	y += 6;
	g_rect(6, y, LCD_W - 12, 4 + 18 * ((int)strlen(ed.buf) / 33 + 1) + 4, th.acc);
	g_wrap(&F9, 12, y + 5, LCD_W - 24, 6, ed.buf, th.fg);
	int len = (int)strlen(ed.buf), col = len % 33, line = len / 33;
	g_fill(12 + col * F9.w, y + 5 + line * 18, 2, 18, th.acc);	// cursor
	g_printf(&F6, 8, LCD_H - 30, th.dim, "%d of %d", len, ed.max);
	g_text(&F6, 8, LCD_H - 16, "Backspace deletes, and on an empty line goes back", th.dim);
}

static bool ed_key(screen_t *s, int k)
{
	(void)s;
	int len = (int)strlen(ed.buf);
	if (k == K_OK) {
		char keep[128];
		strcpy(keep, ed.buf);
		ui_pop();
		if (ed.done)
			ed.done(keep, ed.ctx);
		return true;
	}
	if (k == K_BKSP) {
		if (len == 0)
			return false;	// Back
		ed.buf[len - 1] = 0;
		return true;
	}
	if (k == K_BACK || k == K_MENU)
		return k == K_MENU;
	if (k >= 0x20 && k < 0x7F && len < ed.max) {
		char c = (char)k;
		if (ed.mode == ED_UPPER && c >= 'a' && c <= 'z')
			c = (char)(c - 32);
		if (ed.mode == ED_NUMBER) {
			char d = ui_digit_of(k);
			if (d)
				c = d;
			else if (!(c == '.' || c == '-' || c == 'm' || c == 'i'))
				return true;
			if (c == 'm')
				c = '.';	// the . is on M with Sym
			if (c == 'i')
				c = '-';
		}
		ed.buf[len] = c;
		ed.buf[len + 1] = 0;
		return true;
	}
	return true;
}

void ui_edit_text(const char *title, const char *init, int maxlen, int mode, void (*done)(const char *, void *), void *ctx)
{
	memset(&ed.s, 0, sizeof(ed.s));
	ed.s.title = title;
	ed.s.draw = ed_draw;
	ed.s.key = ed_key;
	snprintf(ed.buf, sizeof(ed.buf), "%s", init ? init : "");
	ed.max = maxlen < 127 ? maxlen : 127;
	ed.mode = mode;
	ed.done = done;
	ed.ctx = ctx;
	snprintf(ed.hint, sizeof(ed.hint), "%s", next_hint);
	next_hint[0] = 0;
	ui_push(&ed.s);
}

// ---- Number editor ------------------------------------------------------------------------------------------------
static struct {
	screen_t s;
	int32_t v, min, max, step;
	int dec;
	char unit[16];
	char typed[16];
	void (*done)(int32_t, void *);
	void *ctx;
} ne;

static void fmt_fixed(char *b, size_t n, int32_t v, int dec)
{
	if (dec == 0) {
		snprintf(b, n, "%ld", (long)v);
		return;
	}
	int32_t p = 1;
	for (int i = 0; i < dec; i++)
		p *= 10;
	snprintf(b, n, "%s%ld.%0*ld", v < 0 ? "-" : "", (long)(labs(v) / p), dec, (long)(labs(v) % p));
}

static void ne_draw(screen_t *s)
{
	(void)s;
	char b[32];
	if (ne.typed[0])
		snprintf(b, sizeof(b), "%s", ne.typed);
	else
		fmt_fixed(b, sizeof(b), ne.v, ne.dec);
	g_text_c(&F16, LCD_W / 2, UI_BAR + 50, b, th.fg);
	g_text_c(&F8, LCD_W / 2, UI_BAR + 88, ne.unit, th.dim);
	char lo[16], hi[16];
	fmt_fixed(lo, sizeof(lo), ne.min, ne.dec);
	fmt_fixed(hi, sizeof(hi), ne.max, ne.dec);
	g_printf(&F6, 8, LCD_H - 44, th.dim, "From %s to %s", lo, hi);
	g_text(&F6, 8, LCD_H - 30, "Trackball up/down steps it, or type the number", th.dim);
	g_text(&F6, 8, LCD_H - 16, "Enter keeps it, Backspace goes back", th.dim);
}

static int32_t parse_fixed(const char *s, int dec)
{
	bool neg = *s == '-';
	if (neg)
		s++;
	int32_t ip = 0, fp = 0;
	int fd = 0;
	while (*s >= '0' && *s <= '9')
		ip = ip * 10 + (*s++ - '0');
	if (*s == '.') {
		s++;
		while (*s >= '0' && *s <= '9' && fd < dec) {
			fp = fp * 10 + (*s++ - '0');
			fd++;
		}
	}
	while (fd < dec) {
		fp *= 10;
		fd++;
	}
	int32_t p = 1;
	for (int i = 0; i < dec; i++)
		p *= 10;
	int32_t v = ip * p + fp;
	return neg ? -v : v;
}

static bool ne_key(screen_t *s, int k)
{
	(void)s;
	if (k == K_UP || k == K_DOWN) {
		if (ne.typed[0]) {
			ne.v = parse_fixed(ne.typed, ne.dec);
			ne.typed[0] = 0;
		}
		// to the next whole step, as the DM-32UV does
		int32_t st = ne.step, v = ne.v;
		if (k == K_UP)
			v = (v >= 0 ? v / st + 1 : -((-v - 1) / st)) * st;
		else
			v = (v > 0 ? (v - 1) / st : -((-v) / st + 1)) * st;
		if (v > ne.max)
			v = ne.max;
		if (v < ne.min)
			v = ne.min;
		ne.v = v;
		return true;
	}
	if (k == K_OK) {
		int32_t v = ne.typed[0] ? parse_fixed(ne.typed, ne.dec) : ne.v;
		if (v < ne.min || v > ne.max) {
			ui_toast("Out of range");
			return true;
		}
		ui_pop();
		if (ne.done)
			ne.done(v, ne.ctx);
		return true;
	}
	if (k == K_BKSP) {
		size_t n = strlen(ne.typed);
		if (n == 0)
			return false;
		ne.typed[n - 1] = 0;
		return true;
	}
	char d = ui_digit_of(k);
	if (k == 'm' || k == '.')
		d = '.';
	if ((k == 'i' || k == '-') && ne.min < 0 && ne.typed[0] == 0)
		d = '-';
	if (d && strlen(ne.typed) < sizeof(ne.typed) - 1) {
		size_t n = strlen(ne.typed);
		ne.typed[n] = d;
		ne.typed[n + 1] = 0;
	}
	return true;
}

void ui_edit_num(const char *title, int32_t value, int32_t min, int32_t max, int32_t step, int dec, const char *unit,
		 void (*done)(int32_t, void *), void *ctx)
{
	memset(&ne.s, 0, sizeof(ne.s));
	ne.s.title = title;
	ne.s.draw = ne_draw;
	ne.s.key = ne_key;
	ne.v = value;
	ne.min = min;
	ne.max = max;
	ne.step = step > 0 ? step : 1;
	ne.dec = dec;
	snprintf(ne.unit, sizeof(ne.unit), "%s", unit ? unit : "");
	ne.typed[0] = 0;
	ne.done = done;
	ne.ctx = ctx;
	ui_push(&ne.s);
}

// ---- Picker -------------------------------------------------------------------------------------------------------
static struct {
	list_t l;
	const char *const *items;
	int n;
	void (*done)(int, void *);
	void *ctx;
} pk;

static int pk_count(void *c) { (void)c; return pk.n; }
static void pk_row(void *c, int i, row_t *r) { (void)c; snprintf(r->label, sizeof(r->label), "%s", pk.items[i]); }
static void pk_act(void *c, int i)
{
	(void)c;
	ui_pop();
	if (pk.done)
		pk.done(i, pk.ctx);
}

void ui_pick(const char *title, const char *const *items, int n, int sel, void (*done)(int, void *), void *ctx)
{
	list_init(&pk.l, title, pk_count, pk_row, pk_act, NULL);
	pk.items = items;
	pk.n = n;
	pk.done = done;
	pk.ctx = ctx;
	pk.l.s.sel = sel < n ? sel : 0;
	pk.l.s.top = 0;
	ui_push(&pk.l.s);
}

// ---- Confirm ------------------------------------------------------------------------------------------------------
static struct {
	list_t l;
	char q[96], yes[32];
	void (*fn)(void *);
	void *ctx;
} cf;

static int cf_count(void *c) { (void)c; return 2; }
static void cf_row(void *c, int i, row_t *r)
{
	(void)c;
	snprintf(r->label, sizeof(r->label), "%s", i == 0 ? "No" : cf.yes);
	if (i == 1)
		r->flags = ROW_WARN;
}
static void cf_act(void *c, int i)
{
	(void)c;
	ui_pop();
	if (i == 1 && cf.fn)
		cf.fn(cf.ctx);
}
static void cf_header(void *c, int *y)
{
	(void)c;
	int lines = g_wrap(&F8, 8, *y + 4, LCD_W - 16, 4, cf.q, th.fg);
	*y += lines * 16 + 12;
}

void ui_confirm(const char *question, const char *yes, void (*fn)(void *), void *ctx)
{
	list_init(&cf.l, "Are you sure?", cf_count, cf_row, cf_act, NULL);
	cf.l.header = cf_header;
	snprintf(cf.q, sizeof(cf.q), "%s", question);
	snprintf(cf.yes, sizeof(cf.yes), "%s", yes);
	cf.fn = fn;
	cf.ctx = ctx;
	cf.l.s.sel = 0;
	ui_push(&cf.l.s);
}

// ---- Info page ----------------------------------------------------------------------------------------------------
static struct {
	screen_t s;
	const char *text;
	int scroll;
} inf;

static void inf_draw(screen_t *s)
{
	(void)s;
	const char *t = inf.text;
	for (int skip = inf.scroll; skip > 0 && *t; skip--) {
		const char *nl = strchr(t, '\n');
		t = nl ? nl + 1 : t + strlen(t);
	}
	g_wrap(&F6, 6, UI_BAR + 4, LCD_W - 12, 18, t, th.fg);
}

static bool inf_key(screen_t *s, int k)
{
	(void)s;
	if (k == K_DOWN)
		inf.scroll++;
	else if (k == K_UP && inf.scroll > 0)
		inf.scroll--;
	else if (k == K_OK)
		ui_pop();
	else
		return false;
	return true;
}

void ui_info(const char *title, const char *text)
{
	memset(&inf.s, 0, sizeof(inf.s));
	inf.s.title = title;
	inf.s.draw = inf_draw;
	inf.s.key = inf_key;
	inf.text = text;
	inf.scroll = 0;
	ui_push(&inf.s);
}
