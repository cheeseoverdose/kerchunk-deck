// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Screens on a stack, the status bar, lists, editors and pickers. Keys come from hw_key(): the trackball moves and
// presses (OK), a long press or $ opens a screen's menu, Enter is OK and Backspace is Back.
#ifndef UI_H
#define UI_H

#include <stdint.h>
#include <stdbool.h>
#include "gfx.h"
#include "hw.h"

#define UI_BAR 16		// the status bar's height
#define UI_ROW 20		// a list row's height

typedef struct screen screen_t;
struct screen {
	const char *title;
	void (*enter)(screen_t *s);	// each time it comes to the top
	void (*draw)(screen_t *s);	// the body, below the status bar (or all of it with full)
	bool (*key)(screen_t *s, int k);	// true: handled. Unhandled K_BACK closes the screen
	void (*tick)(screen_t *s);	// four times a second while on top
	void *ctx;
	int sel, top;
	bool full;
};

void ui_init(void);
void ui_push(screen_t *s);
void ui_pop(void);
screen_t *ui_top(void);
void ui_home(void);			// back to the bottom screen
void ui_dirty(void);
void ui_toast(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void ui_run_once(void);			// input, ticks and drawing: call often
// The status bar: drawn by the app (main/status.c)
void app_status_bar(const char *title);

// ---- Lists --------------------------------------------------------------------------------------------------------
enum { ROW_DIM = 1, ROW_HEAD = 2, ROW_WARN = 4, ROW_BIG = 8 };
typedef struct {
	char label[48];
	char value[40];
	uint8_t flags;
} row_t;

typedef struct {
	screen_t s;
	int (*count)(void *ctx);
	void (*row)(void *ctx, int i, row_t *r);
	void (*act)(void *ctx, int i);			// OK
	void (*adj)(void *ctx, int i, int dir);		// Left / Right (optional)
	bool (*keyf)(void *ctx, int i, int k);		// other keys (optional)
	void (*header)(void *ctx, int *y);		// drawn above the rows (optional); moves *y down
	void *ctx;
} list_t;

void list_init(list_t *l, const char *title, int (*count)(void *), void (*row)(void *, int, row_t *),
	       void (*act)(void *, int), void *ctx);
static inline void list_open(list_t *l) { l->s.sel = 0; l->s.top = 0; ui_push(&l->s); }

// ---- Editors and pickers (each a screen of its own) ---------------------------------------------------------------
enum { ED_TEXT, ED_UPPER, ED_NUMBER };
void ui_edit_text(const char *title, const char *init, int maxlen, int mode, void (*done)(const char *, void *), void *ctx);
void ui_edit_hint(const char *hint);	// the next ui_edit_text's line of help, in place of the usual one
// A number shown with dec decimals (value 1234, dec 1: "123.4"); Up/Down step it, typing replaces it
void ui_edit_num(const char *title, int32_t value, int32_t min, int32_t max, int32_t step, int dec, const char *unit,
		 void (*done)(int32_t, void *), void *ctx);
void ui_pick(const char *title, const char *const *items, int n, int sel, void (*done)(int, void *), void *ctx);
void ui_confirm(const char *question, const char *yes, void (*fn)(void *), void *ctx);
void ui_info(const char *title, const char *text);	// a page of text

// Digits typed on the T-Deck without the symbol key: the letters that carry them (w e r s d f z x c = 1 .. 9)
char ui_digit_of(int k);

#endif
