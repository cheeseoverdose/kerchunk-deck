// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The ballistics calculator: what to dial at the range, the setup, weather, wind, Coriolis, the dope chart and saved
// profiles (the DM-32UV's calculator, laid out for the T-Deck's wide screen)
#include "app.h"
#include "bt.h"
#include "ui/ui.h"
#include "ballistics/ammo.h"
#include "ballistics/optics.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static list_t bl;
static bal_solution_t sol;
enum { B_RANGE, B_PROFILE, B_HEAD1, B_CAL, B_LOAD, B_BC, B_MV, B_CHRONO, B_WEIGHT, B_SIGHT, B_ZERO, B_HEAD2, B_WXFROM, B_TEMP,
       B_PRESS, B_RH, B_WIND, B_WDIR, B_INCL, B_HEAD3, B_SCOPE, B_CLICK, B_COR, B_BEAR, B_DOPE, B_N };

static void changed(void)
{
	if (B.profile >= 0)
		B.changed = true;
	bal_save();
	bal_solve(&sol);
}

static void fmt_ang(char *b, size_t n, int32_t urad)
{
	uint8_t unit = bal_unit();
	int32_t m = opt_urad_to_m(urad < 0 ? -urad : urad, unit);	// thousandths of the unit
	uint16_t click = bal_click();
	snprintf(b, n, "%ld.%ld %s = %ld clicks", (long)(m / 1000), (long)(m % 1000 / 100), unit == OPT_MOA ? "MOA" : "mil",
		 (long)(click ? (m + click / 2) / click : 0));
}

static void bal_header(void *c, int *y)
{
	(void)c;
	char b[48];
	if (!sol.ok) {
		g_text(&F8, 8, *y + 4, "No solution: check the setup", th.warn);
		*y += 28;
		return;
	}
	fmt_ang(b, sizeof(b), sol.elev_urad);
	g_printf(&F12, 8, *y, th.fg, "%s %s", sol.elev_urad >= 0 ? "Up" : "Down", b);
	*y += 26;
	if (abs(sol.wind_urad) < 50) {
		g_text(&F8, 8, *y, "No wind to dial", th.dim);
	} else {
		fmt_ang(b, sizeof(b), sol.wind_urad);
		g_printf(&F8, 8, *y, th.fg, "%s %s", sol.wind_urad > 0 ? "Right" : "Left", b);
	}
	*y += 18;
	uint32_t fps = (uint32_t)((uint64_t)sol.pt.vel_mms * 328084u / 100000000u);
	uint32_t ftlb = (uint32_t)((uint64_t)sol.pt.energy_j * 7376u / 10000u);
	g_printf(&F6, 8, *y, th.dim, "%lu fps  %lu ft-lb  %lu.%02lu s  Weather: %s", (unsigned long)fps, (unsigned long)ftlb,
		 (unsigned long)(sol.pt.tof_us / 1000000), (unsigned long)(sol.pt.tof_us / 10000 % 100), sol.weather_from);
	*y += 14;
	if (B.coriolis)
		g_printf(&F6, 8, *y, th.dim, "Coriolis moves it %ld.%ld cm %s, %ld.%ld cm %s", labs(sol.cor_drift_mm) / 10,
			 labs(sol.cor_drift_mm) % 10, sol.cor_drift_mm < 0 ? "left" : "right", labs(sol.cor_drop_mm) / 10,
			 labs(sol.cor_drop_mm) % 10, sol.cor_drop_mm < 0 ? "down" : "up");
	else
		g_text(&F6, 8, *y, "Left/Right on a row steps it", th.dim);
	*y += 14;
	g_hline(6, *y, LCD_W - 12, th.line);
	*y += 3;
}

static int bal_count(void *c) { (void)c; return B_N; }

static void bal_row(void *c, int i, row_t *r)
{
	(void)c;
	static const char *const n[B_N] = { "Range", "Profile", "Firearm", "Calibre", "Load", "BC", "Velocity",
					    "  from the chronograph", "Bullet",
					    "Sight height", "Zero", "Weather", "Weather from", "Temperature", "Pressure (here)",
					    "Humidity", "Wind", "Wind from", "Incline", "Scope", "Scope", "Click",
					    "Coriolis", "Bearing to target", "Dope chart" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	const bprofile_t *p = &B.cur;
	bool live = B.wx_live && strcmp(sol.weather_from, "Typed") != 0;
	uint8_t nload = 0, first = ammo_first(p->cal, &nload);
	switch (i) {
	case B_RANGE: snprintf(r->value, sizeof(r->value), "%u m", B.range_m); r->flags = ROW_BIG; break;
	case B_PROFILE:
		if (B.profile >= 0)
			snprintf(r->value, sizeof(r->value), "%s%s", B.saved[B.profile].name, B.changed ? "*" : "");
		else
			snprintf(r->value, sizeof(r->value), "None");
		break;
	case B_HEAD1: case B_HEAD2: case B_HEAD3: r->flags = ROW_HEAD; break;
	case B_CAL: snprintf(r->value, sizeof(r->value), "%s", ammo_cal_names[p->cal]); break;
	case B_LOAD:
		if (p->load < nload)
			snprintf(r->value, sizeof(r->value), "%.22s", ammo_loads[first + p->load].name);
		else
			snprintf(r->value, sizeof(r->value), "Own numbers");
		break;
	case B_BC: snprintf(r->value, sizeof(r->value), "%u.%04u %s", p->rifle.bc / 10000, p->rifle.bc % 10000,
			    p->rifle.drag == BALL_G7 ? "G7" : (p->rifle.drag == BALL_G1 ? "G1" : "shot")); break;
	case B_MV: snprintf(r->value, sizeof(r->value), "%lu fps", (unsigned long)((uint32_t)p->rifle.mv_dms * 328084u / 1000000u)); break;
	case B_CHRONO: {
		bl_shot_t sh[BT_SHOTS];
		bl_stats_t st;
		if (bl_stats(sh, bt_shots(sh, BT_SHOTS), &st))
			snprintf(r->value, sizeof(r->value), "%d shot%s, %ld fps", st.n, st.n == 1 ? "" : "s", (long)(st.avg10 + 5) / 10);
		r->flags = ROW_DIM;
		break;
	}
	case B_WEIGHT: snprintf(r->value, sizeof(r->value), "%u.%u gr", p->rifle.weight_dgr / 10, p->rifle.weight_dgr % 10); break;
	case B_SIGHT: snprintf(r->value, sizeof(r->value), "%u mm", p->rifle.sight_mm10 / 10); break;
	case B_ZERO: snprintf(r->value, sizeof(r->value), "%u m", p->rifle.zero_m); break;
	case B_WXFROM: snprintf(r->value, sizeof(r->value), "%s", B.wx_live ? (live ? sol.weather_from : "Live (none now)") : "Typed"); break;
	case B_TEMP: snprintf(r->value, sizeof(r->value), "%d.%d" DEG "C", B.env.temp_c10 / 10, abs(B.env.temp_c10 % 10)); if (live) r->flags = ROW_DIM; break;
	case B_PRESS: snprintf(r->value, sizeof(r->value), "%u hPa", B.env.press_hpa10 / 10); if (live) r->flags = ROW_DIM; break;
	case B_RH: snprintf(r->value, sizeof(r->value), "%u%%", B.env.rh); if (live) r->flags = ROW_DIM; break;
	case B_WIND: snprintf(r->value, sizeof(r->value), "%u km/h", B.env.wind[0].speed_dms * 36u / 100u); break;
	case B_WDIR: snprintf(r->value, sizeof(r->value), "%d o'clock", B.env.wind[0].from_deg / 30 ? B.env.wind[0].from_deg / 30 : 12); break;
	case B_INCL: snprintf(r->value, sizeof(r->value), "%+d" DEG, B.env.incline_d10 / 10); break;
	case B_SCOPE: snprintf(r->value, sizeof(r->value), "%.24s", bal_scope_name()); break;
	case B_CLICK:
		snprintf(r->value, sizeof(r->value), "%u.%03u %s", bal_click() / 1000, bal_click() % 1000, bal_unit() == OPT_MOA ? "MOA" : "mil");
		if (p->scope < OPT_SCOPES)
			r->flags = ROW_DIM;
		break;
	case B_COR: snprintf(r->value, sizeof(r->value), "%s", B.coriolis ? "On" : "Off"); break;
	case B_BEAR: snprintf(r->value, sizeof(r->value), "%u" DEG, B.bearing_d10 / 10); if (!B.coriolis) r->flags = ROW_DIM; break;
	case B_DOPE: snprintf(r->value, sizeof(r->value), "%u-%u m", p->dope_from, p->dope_to); break;
	default: break;
	}
}

static void own_load(void) { B.cur.load = 0xFF; }
static void e_range(int32_t v, void *c) { (void)c; B.range_m = (uint16_t)v; bal_save(); bal_solve(&sol); }
static void e_bc(int32_t v, void *c) { (void)c; B.cur.rifle.bc = (uint16_t)v; own_load(); changed(); }
static void e_mv(int32_t v, void *c) { (void)c; B.cur.rifle.mv_dms = (uint16_t)((uint32_t)v * 3048u / 1000u); own_load(); changed(); }
static void e_weight(int32_t v, void *c) { (void)c; B.cur.rifle.weight_dgr = (uint16_t)v; own_load(); changed(); }
static void e_sight(int32_t v, void *c) { (void)c; B.cur.rifle.sight_mm10 = (uint16_t)(v * 10); changed(); }
static void e_zero(int32_t v, void *c) { (void)c; B.cur.rifle.zero_m = (uint16_t)v; changed(); }
static void e_temp(int32_t v, void *c) { (void)c; B.env.temp_c10 = (int16_t)v; bal_save(); bal_solve(&sol); }
static void e_press(int32_t v, void *c) { (void)c; B.env.press_hpa10 = (uint16_t)(v * 10); bal_save(); bal_solve(&sol); }
static void e_rh(int32_t v, void *c) { (void)c; B.env.rh = (uint8_t)v; bal_save(); bal_solve(&sol); }
static void e_wind(int32_t v, void *c) { (void)c; B.env.wind[0].speed_dms = (uint16_t)(v * 100 / 36); B.env.zones = 1; B.env.wind[0].until_m = 4000; bal_save(); bal_solve(&sol); }
static void e_wdir(int32_t v, void *c) { (void)c; B.env.wind[0].from_deg = (uint16_t)((v % 12) * 30); bal_save(); bal_solve(&sol); }
static void e_incl(int32_t v, void *c) { (void)c; B.env.incline_d10 = (int16_t)(v * 10); bal_save(); bal_solve(&sol); }
static void e_click(int32_t v, void *c) { (void)c; B.cur.click_m = (uint16_t)v; changed(); }
static void e_bear(int32_t v, void *c) { (void)c; B.bearing_d10 = (uint16_t)(v * 10); bal_save(); bal_solve(&sol); }

static void p_cal(int i, void *c) { (void)c; B.cur.cal = (uint8_t)i; uint8_t n; ammo_first((uint8_t)i, &n); (void)n;
	extern void bal_apply_load(uint8_t cal, uint8_t load); bal_apply_load((uint8_t)i, 0); changed(); }
static const char *names[OPT_SCOPES + 1 > 140 ? OPT_SCOPES + 1 : 140];
static void p_load(int i, void *c)
{
	(void)c;
	uint8_t n;
	ammo_first(B.cur.cal, &n);
	if (i >= n) {
		own_load();
	} else {
		extern void bal_apply_load(uint8_t cal, uint8_t load);
		bal_apply_load(B.cur.cal, (uint8_t)i);
	}
	changed();
}
static void p_scope(int i, void *c) { (void)c; B.cur.scope = (uint8_t)i; changed(); }

// ---- Dope chart ---------------------------------------------------------------------------------------------------
static screen_t dope;
static int dope_top;
static void dope_draw(screen_t *s)
{
	(void)s;
	uint16_t ranges[40];
	ball_point_t pts[40];
	uint8_t n = 0;
	bal_dope(B.cur.dope_from, B.cur.dope_every, B.cur.dope_to, ranges, pts, &n);
	bool wind = B.env.zones && B.env.wind[0].speed_dms;
	uint8_t unit = bal_unit();
	int y = UI_BAR + 2;
	g_printf(&F6, 4, y, th.acc, "%5s %8s %s %6s %7s", "m", unit == OPT_MOA ? "MOA" : "mil", wind ? "   wind " : "", "fps", "ft-lb");
	y += 13;
	for (int i = dope_top; i < n && y < LCD_H - 12; i++) {
		char el[16], wd[16] = "";
		if (!pts[i].ok) {
			g_printf(&F8, 4, y, th.dim, "%5u  -", ranges[i]);
			y += 16;
			continue;
		}
		int32_t eu = opt_urad_to_m(ball_urad(pts[i].drop_mm, ranges[i]), unit);
		snprintf(el, sizeof(el), "%s%ld.%ld", eu < 0 ? "-" : "", labs(eu) / 1000, labs(eu) % 1000 / 100);
		if (wind) {
			int32_t wu = opt_urad_to_m(-ball_urad(pts[i].drift_mm, ranges[i]), unit);
			snprintf(wd, sizeof(wd), "%ld.%ld%c", labs(wu) / 1000, labs(wu) % 1000 / 100, wu < 0 ? 'L' : 'R');
		}
		bool here = ranges[i] == B.range_m;
		if (here)
			g_fill(2, y, LCD_W - 4, 16, th.sel);
		g_printf(&F8, 4, y, here ? th.selfg : th.fg, "%5u %6s %6s %5lu %6lu", ranges[i], el, wd,
			 (unsigned long)((uint64_t)pts[i].vel_mms * 328084u / 100000000u), (unsigned long)((uint64_t)pts[i].energy_j * 7376u / 10000u));
		y += 16;
	}
}
static bool dope_key(screen_t *s, int k)
{
	(void)s;
	if (k == K_DOWN) { dope_top++; return true; }
	if (k == K_UP && dope_top > 0) { dope_top--; return true; }
	return false;
}
static void e_dfrom(int32_t v, void *c) { (void)c; B.cur.dope_from = (uint16_t)v; changed(); }
static void e_devery(int32_t v, void *c) { (void)c; B.cur.dope_every = (uint16_t)v; changed(); }
static void e_dto(int32_t v, void *c) { (void)c; B.cur.dope_to = (uint16_t)v; changed(); }
static const char *const dope_acts[] = { "Show the chart", "From", "Every", "To" };
static void dope_pick(int i, void *c)
{
	(void)c;
	if (i == 0) {
		memset(&dope, 0, sizeof(dope));
		dope.title = "Dope chart";
		dope.draw = dope_draw;
		dope.key = dope_key;
		dope_top = 0;
		ui_push(&dope);
	} else if (i == 1) {
		ui_edit_num("Dope from", B.cur.dope_from, 10, 2000, 10, 0, "m", e_dfrom, NULL);
	} else if (i == 2) {
		ui_edit_num("Dope every", B.cur.dope_every, 5, 500, 5, 0, "m", e_devery, NULL);
	} else {
		ui_edit_num("Dope to", B.cur.dope_to, 10, 2000, 10, 0, "m", e_dto, NULL);
	}
}

// ---- Profiles -----------------------------------------------------------------------------------------------------
static list_t pl;
static int psel;
static int pl_count(void *c) { (void)c; return B.nsaved + 1; }
static void pl_row(void *c, int i, row_t *r)
{
	(void)c;
	if (i == B.nsaved) {
		snprintf(r->label, sizeof(r->label), "Save as new");
		return;
	}
	snprintf(r->label, sizeof(r->label), "%s", B.saved[i].name);
	if (i == B.profile)
		snprintf(r->value, sizeof(r->value), B.changed ? "In use, changed" : "In use");
}
static void save_new(const char *t, void *c)
{
	(void)c;
	if (!t[0] || B.nsaved >= BP_MAX) {
		ui_toast(B.nsaved >= BP_MAX ? "8 profiles at most" : "Needs a name");
		return;
	}
	B.saved[B.nsaved] = B.cur;
	snprintf(B.saved[B.nsaved].name, sizeof(B.saved[0].name), "%s", t);
	B.profile = (int8_t)B.nsaved++;
	B.changed = false;
	bal_save();
	ui_toast("Saved %s", t);
}
static void p_rename(const char *t, void *c) { (void)c; snprintf(B.saved[psel].name, sizeof(B.saved[0].name), "%s", t); bal_save(); }
static void p_delete(void *c)
{
	(void)c;
	memmove(&B.saved[psel], &B.saved[psel + 1], sizeof(bprofile_t) * (size_t)(B.nsaved - psel - 1));
	B.nsaved--;
	if (B.profile == psel)
		B.profile = -1;
	else if (B.profile > psel)
		B.profile--;
	bal_save();
}
static const char *const pacts[] = { "Load", "Save changes into it", "Rename", "Delete" };
static void p_act(int a, void *c)
{
	(void)c;
	if (a == 0) {
		B.cur = B.saved[psel];
		B.profile = (int8_t)psel;
		B.changed = false;
		bal_save();
		bal_solve(&sol);
		ui_pop();
	} else if (a == 1) {
		char name[17];
		snprintf(name, sizeof(name), "%s", B.saved[psel].name);
		B.saved[psel] = B.cur;
		snprintf(B.saved[psel].name, sizeof(name), "%s", name);
		B.profile = (int8_t)psel;
		B.changed = false;
		bal_save();
		ui_toast("Saved");
	} else if (a == 2) {
		ui_edit_text("Rename", B.saved[psel].name, 16, ED_TEXT, p_rename, NULL);
	} else {
		ui_confirm("Delete this profile?", "Yes, delete", p_delete, NULL);
	}
}
static void pl_act(void *c, int i)
{
	(void)c;
	if (i == B.nsaved) {
		ui_edit_text("Profile name", ammo_cal_names[B.cur.cal], 16, ED_TEXT, save_new, NULL);
		return;
	}
	psel = i;
	ui_pick(B.saved[i].name, pacts, 4, 0, p_act, NULL);
}

// ---- The main page ------------------------------------------------------------------------------------------------
static void bal_act(void *c, int i)
{
	(void)c;
	const bprofile_t *p = &B.cur;
	uint8_t n = 0, first = ammo_first(p->cal, &n);
	switch (i) {
	case B_RANGE: ui_edit_num("Range", B.range_m, 10, 3000, 20, 0, "m", e_range, NULL); break;
	case B_PROFILE:
		list_init(&pl, "Profiles", pl_count, pl_row, pl_act, NULL);
		list_open(&pl);
		break;
	case B_CAL:
		for (int k = 0; k < AMMO_CALS; k++)
			names[k] = ammo_cal_names[k];
		ui_pick("Calibre", names, AMMO_CALS, p->cal, p_cal, NULL);
		break;
	case B_LOAD:
		for (int k = 0; k < n; k++)
			names[k] = ammo_loads[first + k].name;
		names[n] = "Own numbers";
		ui_pick("Load", names, n + 1, p->load < n ? p->load : n, p_load, NULL);
		break;
	case B_BC: ui_edit_num("BC", p->rifle.bc, 100, 20000, 1, 4, p->rifle.drag == BALL_G7 ? "G7" : "G1", e_bc, NULL); break;
	case B_MV: ui_edit_num("Velocity", (int32_t)(p->rifle.mv_dms * 328084u / 1000000u), 300, 4900, 10, 0, "fps", e_mv, NULL); break;
	case B_CHRONO: scr_chrono_open(); break;
	case B_WEIGHT: ui_edit_num("Bullet weight", p->rifle.weight_dgr, 10, 8000, 10, 1, "grains", e_weight, NULL); break;
	case B_SIGHT: ui_edit_num("Sight height", p->rifle.sight_mm10 / 10, 5, 120, 1, 0, "mm over the bore", e_sight, NULL); break;
	case B_ZERO: ui_edit_num("Zero", p->rifle.zero_m, 10, 1000, 25, 0, "m", e_zero, NULL); break;
	case B_WXFROM: B.wx_live = !B.wx_live; bal_save(); bal_solve(&sol); break;
	case B_TEMP: ui_edit_num("Temperature", B.env.temp_c10, -400, 600, 10, 1, "C", e_temp, NULL); break;
	case B_PRESS: ui_edit_num("Pressure where you are", B.env.press_hpa10 / 10, 300, 1100, 1, 0, "hPa", e_press, NULL); break;
	case B_RH: ui_edit_num("Humidity", B.env.rh, 0, 100, 5, 0, "%", e_rh, NULL); break;
	case B_WIND: ui_edit_num("Wind speed", B.env.wind[0].speed_dms * 36 / 100, 0, 150, 1, 0, "km/h", e_wind, NULL); break;
	case B_WDIR: ui_edit_num("Wind from", B.env.wind[0].from_deg / 30 ? B.env.wind[0].from_deg / 30 : 12, 1, 12, 1, 0, "o'clock (12: from the target)", e_wdir, NULL); break;
	case B_INCL: ui_edit_num("Incline", B.env.incline_d10 / 10, -60, 60, 1, 0, "degrees, up +", e_incl, NULL); break;
	case B_SCOPE:
		for (int k = 0; k < OPT_SCOPES; k++)
			names[k] = opt_scopes[k].name;
		names[OPT_SCOPES] = "Own turrets";
		ui_pick("Scope", names, OPT_SCOPES + 1, p->scope, p_scope, NULL);
		break;
	case B_CLICK:
		if (p->scope >= OPT_SCOPES) {
			B.cur.unit = B.cur.unit == OPT_MIL ? OPT_MOA : OPT_MIL;
			ui_edit_num(B.cur.unit == OPT_MIL ? "Click, mil" : "Click, MOA", B.cur.click_m, 10, 1000, 5, 3,
				    B.cur.unit == OPT_MIL ? "mil (0.100 typical)" : "MOA (0.250 typical)", e_click, NULL);
		}
		break;
	case B_COR: B.coriolis = !B.coriolis; bal_save(); bal_solve(&sol); break;
	case B_BEAR: ui_edit_num("Bearing to the target", B.bearing_d10 / 10, 0, 359, 1, 0, "degrees true", e_bear, NULL); break;
	case B_DOPE: ui_pick("Dope chart", dope_acts, 4, 0, dope_pick, NULL); break;
	default: break;
	}
}

static void bal_adj(void *c, int i, int dir)
{
	(void)c;
	if (i == B_RANGE) {
		int v = (int)B.range_m + dir * 20;
		B.range_m = (uint16_t)(v < 10 ? 10 : (v > 3000 ? 3000 : v));
	} else if (i == B_WIND) {
		int v = (int)B.env.wind[0].speed_dms + dir * 28;	// 1 km/h
		B.env.wind[0].speed_dms = (uint16_t)(v < 0 ? 0 : v);
		B.env.zones = 1;
		B.env.wind[0].until_m = 4000;
	} else if (i == B_WDIR) {
		B.env.wind[0].from_deg = (uint16_t)((B.env.wind[0].from_deg + 360 + dir * 30) % 360);
	} else if (i == B_INCL) {
		B.env.incline_d10 = (int16_t)(B.env.incline_d10 + dir * 10);
	} else {
		return;
	}
	bal_save();
	bal_solve(&sol);
}

static void bal_enter(screen_t *s)
{
	(void)s;
	bal_solve(&sol);
}

static void bal_tick(screen_t *s)
{
	(void)s;
	static uint32_t wx, bs;
	if (weather_serial() != wx || bal_serial() != bs) {	// a new weather reading, a range: work it out again
		wx = weather_serial();
		bs = bal_serial();
		bal_solve(&sol);
		ui_dirty();
	}
}

void bal_apply_load(uint8_t cal, uint8_t load)
{
	uint8_t n = 0, first = ammo_first(cal, &n);
	if (load >= n)
		load = 0;
	const ammo_t *a = &ammo_loads[first + load];
	B.cur.cal = cal;
	B.cur.load = load;
	B.cur.rifle.drag = a->drag;
	B.cur.rifle.bc = a->bc;
	if (a->mv_dms)
		B.cur.rifle.mv_dms = a->mv_dms;
	B.cur.rifle.weight_dgr = a->weight_dgr;
}

void scr_ballistics_open(void)
{
	list_init(&bl, "Ballistics", bal_count, bal_row, bal_act, NULL);
	bl.header = bal_header;
	bl.adj = bal_adj;
	bl.s.enter = bal_enter;
	bl.s.tick = bal_tick;
	list_open(&bl);
}
