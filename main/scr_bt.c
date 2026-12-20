// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The Bluetooth screens: the devices, Find devices, the Kestrel DROP, the chronograph and its string, the
// rangefinder and its explorer (Learn); and from the UI loop, new ranges into the calculator and pairing codes
#include "app.h"
#include "bt.h"
#include "ui/ui.h"
#include "weather/weather.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define LIST(name) static list_t name

// -1.5 as "-1.5": a number in tenths with its sign kept under one
static void tenths(char *b, size_t n, long v)
{
	snprintf(b, n, "%s%ld.%ld", v < 0 ? "-" : "", labs(v) / 10, labs(v) % 10);
}

// 2795.3 fps as "2,795.3"
static void fps_text(char *b, size_t n, long fps10)
{
	long w = fps10 / 10;
	if (w >= 1000)
		snprintf(b, n, "%ld,%03ld.%ld", w / 1000, w % 1000, fps10 % 10);
	else
		snprintf(b, n, "%ld.%ld", w, fps10 % 10);
}

static void ago(char *b, size_t n, uint32_t ms)
{
	uint32_t s = (hw_ms() - ms) / 1000;
	if (!ms)
		snprintf(b, n, "never");
	else if (s < 60)
		snprintf(b, n, "%lu s ago", (unsigned long)s);
	else if (s < 3600)
		snprintf(b, n, "%lu min ago", (unsigned long)(s / 60));
	else
		snprintf(b, n, "%lu h ago", (unsigned long)(s / 3600));
}

static void addr_text(char *b, size_t n, const uint8_t a[6])
{
	snprintf(b, n, "%02X:%02X:%02X:%02X:%02X:%02X", a[5], a[4], a[3], a[2], a[1], a[0]);
}

static void dev_row(int role, row_t *r)
{
	bt_dev_t d;
	bt_dev(role, &d);
	snprintf(r->label, sizeof(r->label), "Device");
	if (d.known)
		snprintf(r->value, sizeof(r->value), "%s", d.name);
	else {
		snprintf(r->value, sizeof(r->value), role == BT_RANGE ? "pick one in Find" : "the first heard");
		r->flags = ROW_DIM;
	}
}

static void status_row(int role, row_t *r)
{
	bt_status_t s;
	bt_status(role, &s);
	snprintf(r->label, sizeof(r->label), "%s", s.text);
	r->flags = s.state == BS_READY || s.state == BS_HEARING ? 0 : ROW_DIM;
	if (s.state >= BS_SETUP && s.rssi)
		snprintf(r->value, sizeof(r->value), "%d dBm", s.rssi);
}

static int forget_role;
static void do_forget(void *c)
{
	(void)c;
	bt_forget(forget_role);
	ui_toast("Forgotten");
}
static void ask_forget(int role)
{
	bt_dev_t d;
	bt_dev(role, &d);
	if (!d.known)
		return;
	forget_role = role;
	char q[64];
	snprintf(q, sizeof(q), "Forget %s?", d.name);
	ui_confirm(q, "Forget it", do_forget, NULL);
}

// ---- Find devices -------------------------------------------------------------------------------------------------
LIST(findl);
static bt_found_t fl[BT_FOUND];
static int nfl;
static uint32_t find_alive;
static bt_found_t picked;

static int find_count(void *c) { (void)c; return nfl; }
static void find_row(void *c, int i, row_t *r)
{
	(void)c;
	const bt_found_t *f = &fl[i];
	if (f->name[0])
		snprintf(r->label, sizeof(r->label), "%s", f->name);
	else
		addr_text(r->label, sizeof(r->label), f->addr);
	const char *k = f->kind ? bl_kind_name[f->kind] : "";
	if (f->name[0] && strstr(f->name, k))
		k = "";	// its name says it
	snprintf(r->value, sizeof(r->value), "%s%s%d dBm", k, k[0] ? "  " : "", f->rssi);
	if (!f->kind && !f->name[0])
		r->flags = ROW_DIM;
}
static void picked_role(int role, void *c)
{
	(void)c;
	bt_take(role, &picked);
	ui_toast("%s: %s", bt_role_name[role], picked.name[0] ? picked.name : "taken");
	ui_pop();	// back from Find
}
static void find_act(void *c, int i)
{
	(void)c;
	picked = fl[i];
	static const char *const roles[BT_ROLES] = { "Kestrel DROP (weather)", "Chronograph", "Rangefinder" };
	int sel = picked.kind == BL_K_KESTREL ? BT_KESTREL : picked.kind == BL_K_FX_PRO || picked.kind == BL_K_FX_POCKET ?
		  BT_CHRONO : BT_RANGE;
	ui_pick("Use it as", roles, BT_ROLES, sel, picked_role, NULL);
}
static void find_header(void *c, int *y)
{
	(void)c;
	g_text(&F6, 8, *y, nfl ? "Strongest first. OK on one to use it" : "Looking: switch the device on, close", th.dim);
	g_text(&F6, 8, *y + 12, nfl ? "(its phone app may hold it: close that)" : "its phone app (it may hold the device)",
	       th.dim);
	*y += 28;
}
static void find_tick(screen_t *s)
{
	(void)s;
	find_alive = hw_ms();
	bt_find(true);
	nfl = bt_found(fl, BT_FOUND);
	ui_dirty();
}
static void find_enter(screen_t *s)
{
	find_tick(s);
}
static void find_open(void)
{
	list_init(&findl, "Find devices", find_count, find_row, find_act, NULL);
	findl.header = find_header;
	findl.s.tick = find_tick;
	findl.s.enter = find_enter;
	list_open(&findl);
}

// ---- The Kestrel DROP ---------------------------------------------------------------------------------------------
LIST(kesl);
enum { K_ON, K_DEV, K_STATUS, K_FORGET, K_HEAD, K_TEMP, K_RH, K_PRESS, K_DEW, K_DA, K_HEAT, K_N };
static int kes_count(void *c) { (void)c; return K_N; }
static void kes_row(void *c, int i, row_t *r)
{
	(void)c;
	bt_dev_t d;
	bt_dev(BT_KESTREL, &d);
	bt_kestrel_t k;
	bool have = bt_kestrel(&k) && hw_ms() - k.ms < WEATHER_STALE_MS;
	char b[24];
	static const int field[K_N] = { [K_TEMP] = KD_TEMP, [K_RH] = KD_RH, [K_PRESS] = KD_PRESS, [K_DEW] = KD_DEW,
					 [K_DA] = KD_DA, [K_HEAT] = KD_HEAT };
	switch (i) {
	case K_ON:
		snprintf(r->label, sizeof(r->label), "Use it");
		snprintf(r->value, sizeof(r->value), d.on ? "On" : "Off");
		break;
	case K_DEV: dev_row(BT_KESTREL, r); break;
	case K_STATUS: status_row(BT_KESTREL, r); break;
	case K_HEAD:
		ago(b, sizeof(b), k.ms);
		snprintf(r->label, sizeof(r->label), "Reading, %s", b);
		r->flags = ROW_HEAD;
		break;
	case K_FORGET:
		snprintf(r->label, sizeof(r->label), "Forget it");
		if (!d.known)
			r->flags = ROW_DIM;
		break;
	default: {
		int f = field[i];
		snprintf(r->label, sizeof(r->label), "%s", kd_fields[f].name);
		if (!have || !k.k.have[f]) {
			snprintf(r->value, sizeof(r->value), "-");
			r->flags = ROW_DIM;
			break;
		}
		long v = k.k.v[f];
		switch (f) {
		case KD_RH: snprintf(r->value, sizeof(r->value), "%ld%%", (v + 50) / 100); break;
		case KD_PRESS: tenths(b, sizeof(b), v); snprintf(r->value, sizeof(r->value), "%s hPa", b); break;
		case KD_DA: snprintf(r->value, sizeof(r->value), "%ld m", lround(v / 10.0)); break;
		default: tenths(b, sizeof(b), lround(v / 10.0)); snprintf(r->value, sizeof(r->value), "%s" DEG "C", b); break;
		}
	}
	}
}
static void kes_act(void *c, int i)
{
	(void)c;
	bt_dev_t d;
	bt_dev(BT_KESTREL, &d);
	if (i == K_ON) {
		bt_set_on(BT_KESTREL, !d.on);
		if (!d.on)
			ui_toast(d.known ? "Looking for it" : "Looking for one: switch it on");
	} else if (i == K_FORGET) {
		ask_forget(BT_KESTREL);
	} else if (i == K_DEV && !d.known) {
		find_open();
	}
}
static void kes_tick(screen_t *s) { (void)s; ui_dirty(); }
static void kestrel_open(void)
{
	list_init(&kesl, "Kestrel DROP", kes_count, kes_row, kes_act, NULL);
	kesl.s.tick = kes_tick;
	list_open(&kesl);
}

// ---- The chronograph ----------------------------------------------------------------------------------------------
LIST(chl);
static bl_shot_t cs[BT_SHOTS];
static int ncs;
static bl_stats_t cst;
static bool cst_ok;
static uint32_t ch_serial = 0xFFFFFFFFu;
enum { C_LISTEN, C_USE, C_NEW, C_DEV, C_STATUS, C_CODE, C_FORGET, C_HEAD, C_N };

static void ch_load(void)
{
	uint32_t s = bt_shots_serial();
	if (s == ch_serial)
		return;
	ch_serial = s;
	ncs = bt_shots(cs, BT_SHOTS);
	cst_ok = bl_stats(cs, ncs, &cst);
}
static int ch_count(void *c) { (void)c; ch_load(); return C_N + ncs; }
static void ch_row(void *c, int i, row_t *r)
{
	(void)c;
	bt_dev_t d;
	bt_dev(BT_CHRONO, &d);
	char b[24];
	switch (i) {
	case C_LISTEN: {
		uint32_t left;
		bool on = bt_listening(&left);
		snprintf(r->label, sizeof(r->label), "Listen");
		if (on)
			snprintf(r->value, sizeof(r->value), "On, %lu:%02lu left", (unsigned long)(left / 3600),
				 (unsigned long)(left / 60 % 60));
		else
			snprintf(r->value, sizeof(r->value), "Off");
		break;
	}
	case C_USE:
		snprintf(r->label, sizeof(r->label), "Use the average as velocity");
		if (!cst_ok)
			r->flags = ROW_DIM;
		break;
	case C_NEW:
		snprintf(r->label, sizeof(r->label), "New string");
		break;
	case C_DEV: dev_row(BT_CHRONO, r); break;
	case C_STATUS: status_row(BT_CHRONO, r); break;
	case C_CODE:
		snprintf(r->label, sizeof(r->label), "Pocket Pro's pairing code");
		snprintf(r->value, sizeof(r->value), "type it");
		if (d.known && d.kind != BL_K_FX_PRO)
			r->flags = ROW_DIM;
		break;
	case C_FORGET:
		snprintf(r->label, sizeof(r->label), "Forget it");
		if (!d.known)
			r->flags = ROW_DIM;
		break;
	case C_HEAD:
		snprintf(r->label, sizeof(r->label), ncs ? "Shots, newest first (OK drops one)" : "No shots yet");
		r->flags = ROW_HEAD;
		break;
	default: {
		int k = ncs - 1 - (i - C_N);	// newest first
		const bl_shot_t *s = &cs[k];
		fps_text(b, sizeof(b), s->fps10);
		snprintf(r->label, sizeof(r->label), "%d.  %s fps", k + 1, b);
		if (s->dropped) {
			snprintf(r->value, sizeof(r->value), "dropped");
			r->flags = ROW_DIM;
		} else if (s->t) {
			app_fmt_time(s->t, r->value, sizeof(r->value));
		}
	}
	}
}
static void code_done(const char *s, void *c)
{
	(void)c;
	if (strlen(s) != 6 || strspn(s, "0123456789") != 6) {
		ui_toast("The code is 6 digits");
		return;
	}
	bt_pair_code((uint32_t)atol(s));
	ui_toast("Taken for the next pairing");
}
static void new_string(void *c)
{
	(void)c;
	bt_shots_new();
}
static void ch_act(void *c, int i)
{
	(void)c;
	bt_dev_t d;
	bt_dev(BT_CHRONO, &d);
	switch (i) {
	case C_LISTEN: {
		bool on = !bt_listening(NULL);
		if (on && !d.on)
			bt_set_on(BT_CHRONO, true);
		bt_listen(on);
		if (on)
			ui_toast(d.known ? "Listening" : "Listening: the first FX heard is taken");
		break;
	}
	case C_USE: {
		if (!cst_ok)
			break;
		// fps to 0.1 m/s; the temperature it was measured at: the Kestrel's, else the calculator's
		long dms = lround(cst.avg10 * 0.3048);
		bt_kestrel_t k;
		int16_t t = B.env.temp_c10;
		const char *from = "the calculator's";
		if (bt_kestrel(&k) && hw_ms() - k.ms < WEATHER_STALE_MS && k.k.have[KD_TEMP]) {
			t = (int16_t)lround(k.k.v[KD_TEMP] / 10.0);
			from = "the Kestrel's";
		}
		B.cur.rifle.mv_dms = (uint16_t)dms;
		B.cur.rifle.mv_temp_c10 = t;
		B.changed = B.profile >= 0;
		bal_save();
		bal_changed();
		char f[16], tt[12];
		fps_text(f, sizeof(f), cst.avg10);
		tenths(tt, sizeof(tt), t);
		ui_toast("Velocity %s fps at %s" DEG "C (%s)", f, tt, from);
		break;
	}
	case C_NEW:
		if (ncs)
			ui_confirm("Start a new string?", "New string", new_string, NULL);
		break;
	case C_DEV:
		if (!d.known)
			find_open();
		break;
	case C_CODE:
		ui_edit_hint("The 6 digits on the Pocket Pro's About screen: taken for its next pairing");
		ui_edit_text("Pairing code", "", 6, ED_NUMBER, code_done, NULL);
		break;
	case C_FORGET:
		ask_forget(BT_CHRONO);
		break;
	case C_HEAD:
		break;
	default:
		bt_shot_drop(ncs - 1 - (i - C_N));
		break;
	}
}
static void ch_header(void *c, int *y)
{
	(void)c;
	ch_load();
	if (!cst_ok) {
		g_text(&F6, 8, *y, "Listen, then shoot over it: each shot lands here", th.dim);
		*y += 16;
		return;
	}
	char a[16], sd[16], es[16], lo[16], hi[16];
	fps_text(a, sizeof(a), cst.avg10);
	tenths(sd, sizeof(sd), cst.sd10);
	tenths(es, sizeof(es), cst.es10);
	fps_text(lo, sizeof(lo), cst.lo10);
	fps_text(hi, sizeof(hi), cst.hi10);
	g_printf(&F8, 8, *y, th.fg, "%s fps", a);
	char ends[40];
	snprintf(ends, sizeof(ends), "low %s  high %s", lo, hi);
	g_text_r(&F6, LCD_W - 10, *y + 3, ends, th.dim);
	g_printf(&F6, 8, *y + 18, th.dim, "%d shot%s   SD %s   spread %s fps", cst.n, cst.n == 1 ? "" : "s",
		 cst.sd ? sd : "-", es);
	*y += 32;
	g_hline(6, *y, LCD_W - 12, th.line);
	*y += 3;
}
static void ch_tick(screen_t *s) { (void)s; ui_dirty(); }

void scr_chrono_open(void)
{
	list_init(&chl, "Chronograph", ch_count, ch_row, ch_act, NULL);
	chl.header = ch_header;
	chl.s.tick = ch_tick;
	ch_serial = 0xFFFFFFFFu;
	list_open(&chl);
}

// ---- The rangefinder's explorer (Learn) ---------------------------------------------------------------------------
LIST(xl);
enum { X_MARK, X_USE, X_UNDO, X_UNIT, X_N };
static bool x_yards;
static char x_range[16];
static char x_report[1200];

static int x_count(void *c) { (void)c; return X_N; }
static void x_row(void *c, int i, row_t *r)
{
	(void)c;
	switch (i) {
	case X_MARK:
		snprintf(r->label, sizeof(r->label), bt_explore_busy() ? "Reading it..." : "Mark a target");
		break;
	case X_USE:
		snprintf(r->label, sizeof(r->label), "Use what was found");
		if (!bt_explore_can_use())
			r->flags = ROW_DIM;
		break;
	case X_UNDO:
		snprintf(r->label, sizeof(r->label), "Take back the last target");
		if (!bt_explore_marks())
			r->flags = ROW_DIM;
		break;
	default:
		snprintf(r->label, sizeof(r->label), "It shows");
		snprintf(r->value, sizeof(r->value), x_yards ? "yards" : "meters");
		break;
	}
}
static void angle_done(const char *s, void *c)
{
	(void)c;
	if (!bt_explore_mark(x_range, s))
		ui_toast("The range isn't a number");
}
static void range_done(const char *s, void *c)
{
	(void)c;
	snprintf(x_range, sizeof(x_range), "%s", s);
	if (!s[0])
		return;
	ui_edit_hint("The angle it showed, as shown (I types -, M types .). Nothing if it shows none.");
	ui_edit_text("Angle shown", "", 8, ED_NUMBER, angle_done, NULL);
}
static void use_found(void *c)
{
	(void)c;
	bt_explore_use();
	ui_toast("Its ranges go to the calculator now");
}
static void x_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case X_MARK:
		if (!bt_explore_busy()) {
			ui_edit_hint("The range it showed, with the decimals it showed (M types the .)");
			ui_edit_text("Range shown", "", 8, ED_NUMBER, range_done, NULL);
		}
		break;
	case X_USE:
		if (bt_explore_can_use())
			ui_confirm("Read the range (and angle) from there from now on?", "Use it", use_found, NULL);
		break;
	case X_UNDO:
		bt_explore_undo();
		break;
	default:
		break;
	}
}
static void x_adj(void *c, int i, int dir)
{
	(void)c;
	(void)dir;
	if (i == X_UNIT && !bt_explore_marks()) {
		x_yards = !x_yards;
		bt_explore(true, x_yards);	// a fresh start in the other unit
	}
}
static void x_header(void *c, int *y)
{
	(void)c;
	bt_status_t s;
	bt_status(BT_RANGE, &s);
	g_printf(&F6, 8, *y, s.state == BS_READY ? th.fg : th.warn, "%s", s.text);
	g_printf(&F6, 8, *y + 12, th.dim, "Targets %d, %lu came in since the last", bt_explore_marks(),
		 (unsigned long)bt_explore_seen());
	*y += 26;
	bt_explore_report(x_report, sizeof(x_report));
	if (!x_report[0])
		snprintf(x_report, sizeof(x_report),
			 "In LOS mode, range a target, then Mark it: type the range and the angle it showed. Five or so, "
			 "at different distances, some uphill and some down. Close its phone app first.");
	int lines = g_wrap(&F6, 8, *y, LCD_W - 16, 8, x_report, th.fg);
	*y += lines * 12 + 4;
	g_hline(6, *y, LCD_W - 12, th.line);
	*y += 3;
}
static bool x_key(void *c, int i, int k)
{
	(void)c;
	(void)i;
	if (k == K_BACK || k == K_BKSP)
		bt_explore(false, x_yards);
	return false;
}
static void x_tick(screen_t *s) { (void)s; ui_dirty(); }
static void explorer_open(void)
{
	list_init(&xl, "Learn rangefinder", x_count, x_row, x_act, NULL);
	xl.header = x_header;
	xl.adj = x_adj;
	xl.keyf = x_key;
	xl.s.tick = x_tick;
	bt_explore(true, x_yards);
	list_open(&xl);
}

// ---- The rangefinder ----------------------------------------------------------------------------------------------
LIST(rfl);
enum { F_ON, F_DEV, F_STATUS, F_TAKE, F_LAST, F_HEAD, F_RANGE, F_ANGLE, F_LEARN, F_UNLEARN, F_FORGET, F_N };
static char dec_r[96], dec_a[96];
static int rf_count(void *c) { (void)c; return F_N; }
static void rf_row(void *c, int i, row_t *r)
{
	(void)c;
	bt_dev_t d;
	bt_dev(BT_RANGE, &d);
	bool learned = bt_decoder(dec_r, dec_a, sizeof(dec_r));
	switch (i) {
	case F_ON:
		snprintf(r->label, sizeof(r->label), "Use it");
		snprintf(r->value, sizeof(r->value), d.on ? "On" : "Off");
		break;
	case F_DEV: dev_row(BT_RANGE, r); break;
	case F_STATUS: status_row(BT_RANGE, r); break;
	case F_TAKE:
		snprintf(r->label, sizeof(r->label), "Ranges into the calculator");
		snprintf(r->value, sizeof(r->value), bt_take_ranges() ? "On" : "Off");
		break;
	case F_LAST: {
		double m, deg;
		bool hd;
		uint32_t ms;
		snprintf(r->label, sizeof(r->label), "Last");
		if (bt_range_last(&m, &deg, &hd, &ms)) {
			char a[16], t[16];
			tenths(a, sizeof(a), lround(deg * 10));
			ago(t, sizeof(t), ms);
			if (hd)
				snprintf(r->value, sizeof(r->value), "%ld m %s" DEG ", %s", lround(m), a, t);
			else
				snprintf(r->value, sizeof(r->value), "%ld m, %s", lround(m), t);
		} else {
			snprintf(r->value, sizeof(r->value), "none yet");
			r->flags = ROW_DIM;
		}
		break;
	}
	case F_HEAD:
		snprintf(r->label, sizeof(r->label), learned ? "Where it sends them" : "Not learned yet: Learn it");
		r->flags = ROW_HEAD;
		break;
	case F_RANGE:
	case F_ANGLE:
		snprintf(r->label, sizeof(r->label), "%s", learned ? (i == F_RANGE ? dec_r : dec_a) : "-");
		r->flags = ROW_DIM;
		break;
	case F_LEARN:
		snprintf(r->label, sizeof(r->label), "Learn it");
		if (!d.known)
			r->flags = ROW_DIM;
		break;
	case F_UNLEARN:
		snprintf(r->label, sizeof(r->label), "Forget what was learned");
		if (!learned)
			r->flags = ROW_DIM;
		break;
	default:
		snprintf(r->label, sizeof(r->label), "Forget it");
		if (!d.known)
			r->flags = ROW_DIM;
		break;
	}
}
static void unlearn(void *c)
{
	(void)c;
	bt_forget_decoder();
}
static void rf_act(void *c, int i)
{
	(void)c;
	bt_dev_t d;
	bt_dev(BT_RANGE, &d);
	switch (i) {
	case F_ON:
		bt_set_on(BT_RANGE, !d.on);
		break;
	case F_DEV:
		if (!d.known)
			find_open();
		break;
	case F_TAKE:
		bt_set_take_ranges(!bt_take_ranges());
		break;
	case F_LEARN:
		if (!d.known) {
			find_open();
			break;
		}
		if (!d.on)
			bt_set_on(BT_RANGE, true);
		explorer_open();
		break;
	case F_UNLEARN:
		if (bt_decoder(dec_r, dec_a, sizeof(dec_r)))
			ui_confirm("Forget where its range and angle are?", "Forget", unlearn, NULL);
		break;
	case F_FORGET:
		ask_forget(BT_RANGE);
		break;
	default:
		break;
	}
}
static void rf_tick(screen_t *s) { (void)s; ui_dirty(); }
static void range_open(void)
{
	list_init(&rfl, "Rangefinder", rf_count, rf_row, rf_act, NULL);
	rfl.s.tick = rf_tick;
	list_open(&rfl);
}

// ---- Bluetooth ----------------------------------------------------------------------------------------------------
LIST(btl);
enum { B_KES, B_CHR, B_RNG, B_FIND, B_N };
static int bt_count(void *c) { (void)c; return B_N; }
static void bt_row(void *c, int i, row_t *r)
{
	(void)c;
	if (i == B_FIND) {
		snprintf(r->label, sizeof(r->label), "Find devices");
		return;
	}
	bt_status_t s;
	bt_status(i, &s);
	snprintf(r->label, sizeof(r->label), "%s", bt_role_name[i]);
	static const char *const word[] = { [BS_OFF] = "Off", [BS_NONE] = "Waiting", [BS_LOOKING] = "Looking",
					    [BS_CONNECTING] = "Connecting", [BS_PAIRING] = "Pairing",
					    [BS_SETUP] = "Connecting", [BS_READY] = "Connected", [BS_HEARING] = "Hearing it" };
	snprintf(r->value, sizeof(r->value), "%s", s.state <= BS_HEARING ? word[s.state] : "");
	if (i == BT_CHRONO && s.state == BS_NONE)
		snprintf(r->value, sizeof(r->value), "Not listening");
	if (s.state == BS_OFF)
		r->flags = ROW_DIM;
}
static void bt_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case B_KES: kestrel_open(); break;
	case B_CHR: scr_chrono_open(); break;
	case B_RNG: range_open(); break;
	default: find_open(); break;
	}
}
static void bt_header(void *c, int *y)
{
	(void)c;
	if (!bt_available()) {
		g_text(&F6, 8, *y, "Bluetooth couldn't start", th.warn);
		*y += 14;
	}
	g_text(&F6, 8, *y, "Weather, shots and ranges for the calculator", th.dim);
	*y += 16;
}
static void bt_tick(screen_t *s) { (void)s; ui_dirty(); }

void scr_bt_open(void)
{
	list_init(&btl, "Bluetooth", bt_count, bt_row, bt_act, NULL);
	btl.header = bt_header;
	btl.s.tick = bt_tick;
	list_open(&btl);
}

// ---- From the UI loop ---------------------------------------------------------------------------------------------
static bool prompting;

static void pair_done(const char *s, void *c)
{
	(void)c;
	bool ok = strlen(s) == 6 && strspn(s, "0123456789") == 6;
	bt_pair_answer(ok, ok ? (uint32_t)atol(s) : 0);
	if (!ok)
		ui_toast("The code is 6 digits: try again");
}
static void pair_yes(void *c)
{
	(void)c;
	bt_pair_answer(true, 0);
}

void scr_bt_poll(void)
{
	if (find_alive && hw_ms() - find_alive > 1500) {	// Find devices was left
		find_alive = 0;
		bt_find(false);
	}
	bt_pair_t p;
	if (bt_pair_wanted(&p)) {
		if (!prompting) {
			prompting = true;
			static char q[96];	// the screens keep the pointer
			const char *who = p.who[0] ? p.who : "the device";
			if (p.action == 2) {
				snprintf(q, sizeof(q), "Pairing with %.24s: type the 6-digit code it shows (the Pocket Pro: "
					 "its About screen)", who);
				ui_edit_hint(q);
				ui_edit_text("Pairing code", "", 6, ED_NUMBER, pair_done, NULL);
			} else if (p.action == 3) {
				snprintf(q, sizeof(q), "Type %06lu on %.24s to pair it.", (unsigned long)p.num, who);
				ui_info("Pairing", q);
			} else {
				snprintf(q, sizeof(q), "Does %.24s show %06lu?", who, (unsigned long)p.num);
				ui_confirm(q, "Yes, pair", pair_yes, NULL);
			}
		}
	} else {
		prompting = false;
	}
	bt_news_t n;
	if (!bt_ui_poll(&n))
		return;
	if (n.range && bt_take_ranges()) {
		long m = lround(n.m);
		B.range_m = (uint16_t)(m < 1 ? 1 : m > 3999 ? 3999 : m);
		char a[16] = "";
		if (n.has_deg) {
			long d = lround(n.deg * 10);
			B.env.incline_d10 = (int16_t)(d < -750 ? -750 : d > 750 ? 750 : d);
			tenths(a, sizeof(a), d);
		}
		bal_save();
		bal_changed();
		hw_beep(1800, 60);
		if (n.has_deg)
			ui_toast("Range %u m, angle %s" DEG, B.range_m, a);
		else
			ui_toast("Range %u m", B.range_m);
	}
	if (n.shots) {
		char f[16];
		fps_text(f, sizeof(f), n.fps10);
		hw_beep(2400, 40);
		if (n.shots == 1)
			ui_toast("Shot: %s fps", f);
		else
			ui_toast("%d shots, the last %s fps", n.shots, f);
	}
	ui_dirty();
}
