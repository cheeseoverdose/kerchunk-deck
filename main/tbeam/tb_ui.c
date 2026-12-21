// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#include "tb_ui.h"
#include "tb_settings.h"
#include "app.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>

#define STACK 10
static tscreen_t *const *pages;
static int npages, page;
static tscreen_t *stack[STACK];		// over the pages
static int depth;
static volatile bool dirty = true;
static char toast[52];
static uint32_t toast_until, last_tick, last_key, led_ms;

void ui_dirty_from_task(void) { dirty = true; }	// app.h: the radio and GPS tasks
void tb_dirty(void) { dirty = true; }
tscreen_t *tb_top(void) { return depth ? stack[depth - 1] : pages[page]; }
bool tb_on_page(void) { return depth == 0; }

static void enter_top(void)
{
	tscreen_t *t = tb_top();
	if (t->enter)
		t->enter(t);
	dirty = true;
}

void tb_ui_init(tscreen_t *const *p, int n)
{
	pages = p;
	npages = n;
	page = 0;
	depth = 0;
	last_key = hw_ms();
	enter_top();
}

static void set_page(int p)
{
	page = (p % npages + npages) % npages;
	enter_top();
}

void tb_push(tscreen_t *s)
{
	if (depth == STACK) {	// full (it never should be): the newest takes the top's place
		if (stack[depth - 1]->leave)
			stack[depth - 1]->leave(stack[depth - 1]);
		depth--;
	}
	stack[depth++] = s;
	enter_top();
}

void tb_pop(void)
{
	if (depth) {
		tscreen_t *s = stack[--depth];
		if (s->leave)
			s->leave(s);
	}
	enter_top();
}

void tb_show_page(int i)
{
	while (depth) {
		tscreen_t *s = stack[--depth];
		if (s->leave)
			s->leave(s);
	}
	set_page(i);
}

void tb_home(void) { tb_show_page(0); }

void tb_toast(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(toast, sizeof(toast), fmt, ap);
	va_end(ap);
	toast_until = hw_ms() + 2500;
	dirty = true;
}

void tb_wake(void)
{
	last_key = hw_ms();
	if (!hw_oled_is_on())
		hw_oled_on(true);
	dirty = true;
}

static void draw_toast(void)
{
	// one line, or two when it is long; a box with a rule round it, in the middle
	int cols = (OLED_W - 10) / O5.w, len = (int)strlen(toast);
	int lines = len > cols ? 2 : 1;
	int w = (lines == 2 ? cols : len) * O5.w + 8, h = lines * 9 + 5;
	int x = (OLED_W - w) / 2, y = (OLED_H - h) / 2 + 4;
	o_fill(x, y, w, h, C_OFF);
	o_rect(x, y, w, h, C_ON);
	o_wrap(&O5, x + 4, y + 3, w - 8, 0, 2, toast, C_ON);
}

static void draw_all(void)
{
	tscreen_t *s = tb_top();
	o_noclip();
	o_clear();
	if (s->full) {
		s->draw(s);
	} else {
		o_clip(0, TB_BAR, OLED_W, OLED_H - TB_BAR);
		s->draw(s);
		o_noclip();
		tb_status_bar(s->title);
	}
	if (toast[0] && (int32_t)(toast_until - hw_ms()) > 0)
		draw_toast();
	else
		toast[0] = 0;
	hw_oled_flush();
}

void tb_ui_run_once(void)
{
	uint32_t now = hw_ms();
	int k;
	while ((k = hw_key()) != K_NONE) {
		last_key = now;
		if (!hw_oled_is_on()) {	// a press only wakes the screen
			hw_oled_on(true);
			dirty = true;
			continue;
		}
		tscreen_t *s = tb_top();
		bool done = s->key ? s->key(s, k) : false;
		if (!done) {
			if (depth == 0) {
				if (k == K_NEXT)
					set_page(page + 1);
				else if (k == K_PREV)
					set_page(page - 1);
				else if (k == K_BACK)
					set_page(0);
			} else if (k == K_BACK) {
				tb_pop();
			}
		}
		dirty = true;
	}
	if (now - last_tick >= 250) {
		last_tick = now;
		tscreen_t *s = tb_top();
		if (s->tick)
			s->tick(s);
		if (toast[0] && (int32_t)(toast_until - now) <= 0)
			dirty = true;
	}
	uint32_t off = tb_screen_off_ms();
	if (off && hw_oled_is_on() && now - last_key > off)
		hw_oled_on(false);
	if (!hw_oled_is_on() && T.blink && msg_unread() && now - led_ms > 4000) {
		led_ms = now;
		hw_beep(0, 40);	// the LED: a message waits
	}
	if (dirty && hw_oled_is_on()) {
		dirty = false;
		draw_all();
	}
}

// ---- Lists --------------------------------------------------------------------------------------------------------
void tlist_draw_rows(tlist_t *l, int y)
{
	tscreen_t *s = &l->s;
	int n = l->count(l->ctx);
	int rows = (OLED_H - y) / TB_ROW;
	if (rows < 1)
		rows = 1;
	if (s->sel >= n)
		s->sel = n ? n - 1 : 0;
	if (s->sel < 0)
		s->sel = 0;
	if (s->sel < s->top)
		s->top = s->sel;
	if (s->sel >= s->top + rows)
		s->top = s->sel - rows + 1;
	if (s->top > 0 && s->top > n - rows)
		s->top = n - rows > 0 ? n - rows : 0;
	bool bar = n > rows;
	int right = bar ? OLED_W - 3 : OLED_W - 1;
	for (int i = 0; i < rows && s->top + i < n; i++) {
		int idx = s->top + i, ry = y + i * TB_ROW;
		trow_t r;
		memset(&r, 0, sizeof(r));
		l->row(l->ctx, idx, &r);
		bool on = idx == s->sel;
		if (on)
			o_fill(0, ry, right + 1, TB_ROW, C_ON);
		int c = on ? C_OFF : C_ON;
		int vw = r.value[0] ? o_textw(&O5, r.value) : 0;
		int room = (right - 2 - (vw ? vw + 4 : 0)) / O5.w;
		char lab[40];
		snprintf(lab, sizeof(lab), "%s", r.label);
		if (room >= 0 && (int)strlen(lab) > room)
			lab[room] = 0;
		o_text(&O5, 2, ry + 1, lab, c);
		if (vw)
			o_text_r(&O5, right - 1, ry + 1, r.value, c);
		if ((r.flags & TROW_DIM) && !on)	// a row that does nothing now: dotted under
			for (int x = 2; x < 2 + (int)strlen(lab) * O5.w; x += 2)
				o_px(x, ry + 8, C_ON);
	}
	if (!n)
		o_text(&O5, 2, y + 1, "(none)", C_ON);
	if (bar) {
		int h = OLED_H - y, bh = h * rows / n;
		if (bh < 4)
			bh = 4;
		int by = y + (h - bh) * s->top / (n - rows);
		o_vline(OLED_W - 1, by, bh, C_ON);
	}
}

static void list_draw(tscreen_t *s)
{
	tlist_t *l = (tlist_t *)s;
	int y = TB_BODY_Y;
	if (l->header)
		l->header(l->ctx, &y);
	tlist_draw_rows(l, y);
}

static bool list_key(tscreen_t *s, int k)
{
	tlist_t *l = (tlist_t *)s;
	int n = l->count(l->ctx);
	if (k == K_NEXT) {
		if (n)
			s->sel = (s->sel + 1) % n;
		return true;
	}
	if (k == K_PREV) {
		if (n)
			s->sel = (s->sel + n - 1) % n;
		return true;
	}
	if (k == K_OK) {
		if (n && l->act && s->sel < n)
			l->act(l->ctx, s->sel);
		return true;
	}
	return false;
}

void tlist_init(tlist_t *l, const char *title, int (*count)(void *), void (*row)(void *, int, trow_t *),
		void (*act)(void *, int), void *ctx)
{
	memset(l, 0, sizeof(*l));
	l->s.title = title;
	l->s.draw = list_draw;
	l->s.key = list_key;
	l->count = count;
	l->row = row;
	l->act = act;
	l->ctx = ctx;
}

void tlist_open(tlist_t *l)
{
	l->s.sel = 0;
	l->s.top = 0;
	tb_push(&l->s);
}
