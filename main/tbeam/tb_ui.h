// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam's screens: a row of pages (Home, Map, Pointer, Messages, Stations) and screens stacked over them, on two
// buttons. The IO17 button pressed is K_NEXT (the next page, the next row, more), held K_OK (open, choose); the BOOT
// button pressed is K_PREV (the page before, the row above, less), held K_BACK (back, cancel; on a page, Home).
#ifndef TB_UI_H
#define TB_UI_H

#include <stdint.h>
#include <stdbool.h>
#include "oled.h"

#define TB_BAR 9		// the status bar: a line of 5x8 text and a rule under it
#define TB_ROW 9		// a list row
#define TB_ROWS 6		// rows under the bar
#define TB_BODY_Y (TB_BAR + 1)

typedef struct tscreen tscreen_t;
struct tscreen {
	const char *title;
	void (*enter)(tscreen_t *s);	// each time it comes to the top
	void (*draw)(tscreen_t *s);	// below the status bar (all of the panel with full)
	bool (*key)(tscreen_t *s, int k);	// true: handled
	void (*tick)(tscreen_t *s);	// four times a second while on top
	void (*leave)(tscreen_t *s);	// when it is taken off the stack (optional)
	void *ctx;
	int sel, top;
	bool full;
};

// The pages, Home first; the stack starts on them
void tb_ui_init(tscreen_t *const *pages, int n);
void tb_push(tscreen_t *s);
void tb_pop(void);
void tb_home(void);			// every screen off the stack, back to the Home page
void tb_show_page(int i);		// every screen off the stack, on page i
tscreen_t *tb_top(void);
bool tb_on_page(void);			// nothing stacked over the pages
void tb_dirty(void);
void tb_toast(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void tb_wake(void);			// the screen on (a message came)
void tb_ui_run_once(void);		// keys, ticks, the screen timer and drawing: call often
// tb_screens.c
void tb_status_bar(const char *title);
void tb_screens_start(void);		// the pages, on Home
void tb_screens_poll(void);		// from the main loop: a new message wakes the screen

// ---- Lists --------------------------------------------------------------------------------------------------------
enum { TROW_HEAD = 1, TROW_DIM = 2 };
typedef struct {
	char label[40];
	char value[24];
	uint8_t flags;
} trow_t;

typedef struct {
	tscreen_t s;
	int (*count)(void *ctx);
	void (*row)(void *ctx, int i, trow_t *r);
	void (*act)(void *ctx, int i);			// K_OK on a row
	void (*header)(void *ctx, int *y);		// drawn above the rows (optional); moves *y down
	void *ctx;
} tlist_t;

void tlist_init(tlist_t *l, const char *title, int (*count)(void *), void (*row)(void *, int, trow_t *),
		void (*act)(void *, int), void *ctx);
void tlist_open(tlist_t *l);			// from the first row
void tlist_draw_rows(tlist_t *l, int y);	// for a screen that draws its own list

// ---- Editors and pickers (tb_edit.c), each a screen of its own ---------------------------------------------------
void tb_pick(const char *title, const char *const *items, int n, int sel, void (*done)(int, void *), void *ctx);
void tb_confirm(const char *question, const char *yes, void (*fn)(void *), void *ctx);
void tb_info(const char *title, const char *text);
// A number, digit by digit: shown with dec decimals (value 4326500, dec 4: "432.6500"); kept within min .. max
void tb_edit_num(const char *title, int32_t value, int32_t min, int32_t max, int dec, const char *unit,
		 void (*done)(int32_t, void *), void *ctx);
// Text a character at a time: TB_ED_CALL letters and digits (a callsign), TB_ED_TEXT a message's characters
enum { TB_ED_CALL, TB_ED_TEXT };
void tb_edit_text(const char *title, const char *init, int maxlen, int mode, void (*done)(const char *, void *),
		  void *ctx);

#endif
