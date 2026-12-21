// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Home, navigation, messages, stations, weather, radio and settings screens
#include "app.h"
#include "bt.h"
#include "ui/ui.h"
#include "navigate/nav_geo.h"
#include "aprs/aprs_fmt.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define LIST(name) static list_t name
static char peer_sel[TL_CALL_LEN];

// ---- Status bar ---------------------------------------------------------------------------------------------------
void app_status_bar(const char *title)
{
	g_fill(0, 0, LCD_W, UI_BAR, th.bar);
	g_clip(0, 0, 150, UI_BAR);
	g_text(&F8, 4, 0, title ? title : "", th.barfg);
	g_noclip();
	char b[16];
	int x = LCD_W - 4;
	app_fmt_time(app_time(), b, sizeof(b));
	x -= g_text_r(&F6, x, 2, b, th.barfg) + 6;
	int pct = hw_battery_pct();
	if (pct >= 0) {
		snprintf(b, sizeof(b), "%d%%", pct);
		x -= g_text_r(&F6, x, 2, b, pct < 15 ? th.warn : th.barfg) + 6;
	} else {
		x -= g_text_r(&F6, x, 2, "USB", th.barfg) + 6;
	}
	if (G.present) {
		snprintf(b, sizeof(b), G.fix ? "GPS%u" : "GPS-", G.sats);
		x -= g_text_r(&F6, x, 2, b, G.fix ? th.barfg : th.warn) + 6;
	}
	if (R.present && S.radio_on) {
		const char *st = R.state == RADIO_TX ? "TX" : (R.state == RADIO_RX ? "RX" : tl_levels[R.last_level].name);
		x -= g_text_r(&F6, x, 2, st, R.state == RADIO_TX ? RGB(255, 120, 100) : th.barfg) + 6;
	}
	int un = msg_unread();
	if (un) {
		snprintf(b, sizeof(b), "MSG %d", un);
		x -= g_text_r(&F6, x, 2, b, RGB(255, 220, 90)) + 6;
	}
	if (app_bench())
		g_text_r(&F6, x, 2, "BENCH", th.warn);
}

// ---- Home ---------------------------------------------------------------------------------------------------------
LIST(home);
enum { H_MAP, H_NAV, H_MSG, H_STA, H_BAL, H_WX, H_RADIO, H_BT, H_SET, H_ABOUT, H_N };

static int home_count(void *c) { (void)c; return H_N; }
static void home_row(void *c, int i, row_t *r)
{
	(void)c;
	static const char *const names[H_N] = { "Map", "Navigate", "Messages", "Stations heard", "Ballistics", "Weather",
						 "Radio", "Bluetooth", "Settings", "About" };
	snprintf(r->label, sizeof(r->label), "%s", names[i]);
	if (i == H_MSG && msg_unread())
		snprintf(r->value, sizeof(r->value), "%d new", msg_unread());
	if (i == H_STA)
		snprintf(r->value, sizeof(r->value), "%d", sta_count());
	if (i == H_MAP && !map_ready())
		snprintf(r->value, sizeof(r->value), "no map pack");
	if (i == H_RADIO && !R.present)
		snprintf(r->value, sizeof(r->value), "not found");
	if (i == H_RADIO && R.present && !S.call[0])
		snprintf(r->value, sizeof(r->value), "set callsign");
	if (i == H_BT) {
		int on = 0;
		for (int k = 0; k < BT_ROLES; k++) {
			bt_status_t st;
			bt_status(k, &st);
			on += st.state == BS_READY || st.state == BS_HEARING;
		}
		if (on)
			snprintf(r->value, sizeof(r->value), "%d connected", on);
	}
}
static void home_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case H_MAP: scr_map_open(false); break;
	case H_NAV: scr_nav_menu(); break;
	case H_MSG: scr_messages_open(); break;
	case H_STA: scr_stations_open(); break;
	case H_BAL: scr_ballistics_open(); break;
	case H_WX: scr_weather_open(); break;
	case H_RADIO: scr_radio_open(); break;
	case H_BT: scr_bt_open(); break;
	case H_SET: scr_settings_open(); break;
	default: scr_about_open(); break;
	}
}
static void home_header(void *c, int *y)
{
	(void)c;
	nav_view_t v;
	app_lock();
	navigate_view(&v);
	app_unlock();
	char b[48], t[16];
	app_fmt_time(app_time(), t, sizeof(t));
	g_text(&F16, 8, *y, t, th.fg);
	if (v.fix) {
		fmt_latlon(b, sizeof(b), v.pos.lat, v.pos.lon);
		g_text(&F6, 110, *y + 2, b, th.fg);
		int32_t e, n;
		if (nav_nztm(v.pos.lat, v.pos.lon, &e, &n)) {
			snprintf(b, sizeof(b), "NZTM %ld %ld", (long)e, (long)n);
			g_text(&F6, 110, *y + 14, b, th.dim);
		}
		snprintf(b, sizeof(b), "%dm  %u km/h", v.pos.alt_m == NAV_ALT_NONE ? 0 : v.pos.alt_m,
			 v.pos.speed_kmh == NAV_SPEED_NONE ? 0 : v.pos.speed_kmh);
		g_text(&F6, 110, *y + 26, b, th.dim);
	} else {
		g_text(&F6, 110, *y + 8, G.present ? "Waiting for a GPS fix" : "No GPS fitted", th.dim);
	}
	*y += 40;
	if (v.target.kind != NAV_TARGET_NONE && v.fix) {
		char d[16], br[16];
		fmt_dist(d, sizeof(d), nav_distance_m(v.pos.lat, v.pos.lon, v.target.lat, v.target.lon));
		fmt_bearing(br, sizeof(br), nav_bearing(v.pos.lat, v.pos.lon, v.target.lat, v.target.lon));
		g_printf(&F6, 8, *y, th.acc, "Going to %s: %s %s", v.target.name, d, br);
		*y += 13;
	}
	weather_t w;
	weather_here_t here = { .pos = v.fix, .lat = v.pos.lat, .lon = v.pos.lon,
				.alt_m = v.fix && v.pos.alt_m != NAV_ALT_NONE ? v.pos.alt_m : WEATHER_ALT_NONE };
	if (weather_get(&w, hw_ms(), &here) && w.temp_c10 != WEATHER_TEMP_NONE) {
		g_printf(&F6, 8, *y, th.dim, "%d.%d" DEG "C %u%% %u hPa  from %s", w.temp_c10 / 10, abs(w.temp_c10 % 10),
			 w.rh10 == WEATHER_U16_NONE ? 0 : w.rh10 / 10, (w.baro_hpa10 ? w.baro_hpa10 : w.press_hpa10) / 10,
			 w.call[0] ? w.call : "sensor");
		*y += 13;
	}
	g_hline(6, *y + 2, LCD_W - 12, th.line);
	*y += 6;
}
static bool home_key(void *c, int i, int k)
{
	(void)c;
	(void)i;
	if (k == 'm') { scr_map_open(false); return true; }
	if (k == 'n') { scr_nav_menu(); return true; }
	if (k == 't') { scr_messages_open(); return true; }
	if (k == 'b') { scr_ballistics_open(); return true; }
	if (k == K_BKSP || k == K_BACK) return true;	// nowhere further back
	return false;
}

void screens_start(void)
{
	list_init(&home, APP_NAME, home_count, home_row, home_act, NULL);
	home.header = home_header;
	home.keyf = home_key;
	ui_push(&home.s);
}

// ---- Navigation menu ----------------------------------------------------------------------------------------------
LIST(navm);
enum { N_REC, N_POINTER, N_WPT, N_MARK, N_COURSES, N_BACK, N_TB, N_STOP, N_TRIP, N_HEARD, N_HEAD, N_SPACING, N_NORTH,
       N_VAR, N_CLEAR, N_RESET, N_N };
static int navm_count(void *c) { (void)c; return N_N; }
static void navm_row(void *c, int i, row_t *r)
{
	(void)c;
	nav_view_t v;
	navigate_view(&v);
	static const char *const names[N_N] = { "Record tracks", "Pointer", "Waypoints", "Mark waypoint", "Courses",
						"Back to start", "TracBack", "Stop navigation", "Trip computer",
						"Heard map", "Settings", "Track spacing", "North", "Magnetic variation",
						"Clear track", "Reset trip" };
	snprintf(r->label, sizeof(r->label), "%s", names[i]);
	switch (i) {
	case N_REC: snprintf(r->value, sizeof(r->value), "%s", v.log_on ? (v.gps_lock ? "Yes" : "Yes, waiting") : "No"); break;
	case N_WPT: snprintf(r->value, sizeof(r->value), "%u", v.wpt_count); break;
	case N_COURSES: snprintf(r->value, sizeof(r->value), "%u", v.course_count); break;
	case N_STOP: if (v.target.kind == NAV_TARGET_NONE) r->flags = ROW_DIM; break;
	case N_HEAD: r->flags = ROW_HEAD; break;
	case N_SPACING: snprintf(r->value, sizeof(r->value), "%u m", v.set.log_m); break;
	case N_NORTH: snprintf(r->value, sizeof(r->value), "%s", v.set.magnetic ? "Magnetic" : "True"); break;
	case N_VAR: snprintf(r->value, sizeof(r->value), "%d" DEG "%s", abs(v.set.variation), v.set.variation >= 0 ? "E" : "W"); break;
	case N_CLEAR: snprintf(r->value, sizeof(r->value), "%lu pts", (unsigned long)v.points); break;
	default: break;
	}
}
static void clear_track(void *c) { (void)c; app_lock(); navigate_track_clear(); app_unlock(); ui_toast("Track cleared"); }
static void reset_trip(void *c) { (void)c; app_lock(); navigate_trip_reset(); app_unlock(); ui_toast("Trip reset"); }
static void set_spacing(int32_t v, void *c)
{
	(void)c;
	nav_view_t nv;
	navigate_view(&nv);
	nv.set.log_m = (uint8_t)v;
	app_lock();
	navigate_set_settings(&nv.set);
	app_unlock();
}
static void set_var(int32_t v, void *c)
{
	(void)c;
	nav_view_t nv;
	navigate_view(&nv);
	nv.set.variation = (int8_t)v;
	app_lock();
	navigate_set_settings(&nv.set);
	app_unlock();
}
static void scr_trip_open(void);
static void scr_courses_open(void);
static void navm_act(void *c, int i)
{
	(void)c;
	nav_view_t v;
	navigate_view(&v);
	app_lock();
	switch (i) {
	case N_REC: navigate_set_log(!v.log_on); break;
	case N_POINTER: app_unlock(); scr_pointer_open(); return;
	case N_WPT: app_unlock(); scr_waypoints_open(); return;
	case N_MARK: {
		uint16_t n = navigate_mark("");
		app_unlock();
		if (n)
			ui_toast("Waypoint %03u marked", n);
		else
			ui_toast("Needs a GPS fix");
		return;
	}
	case N_COURSES: app_unlock(); scr_courses_open(); return;
	case N_BACK: {
		nav_point_t p;
		if (navigate_track_oldest(&p)) {
			navigate_goto_point(p.lat, p.lon, "START");
			app_unlock();
			scr_pointer_open();
			return;
		}
		app_unlock();
		ui_toast("No track yet");
		return;
	}
	case N_TB:
		if (navigate_tracback()) {
			app_unlock();
			scr_pointer_open();
			return;
		}
		app_unlock();
		ui_toast("Needs a fix and a track");
		return;
	case N_STOP: navigate_stop(); break;
	case N_TRIP: app_unlock(); scr_trip_open(); return;
	case N_HEARD: app_unlock(); scr_map_open(true); return;
	case N_SPACING: app_unlock(); ui_edit_num("Track spacing", v.set.log_m, NAV_LOG_M_MIN, NAV_LOG_M_MAX, NAV_LOG_M_STEP, 0, "meters", set_spacing, NULL); return;
	case N_NORTH: v.set.magnetic = !v.set.magnetic; navigate_set_settings(&v.set); break;
	case N_VAR: app_unlock(); ui_edit_num("Variation (east +)", v.set.variation, -60, 60, 1, 0, "degrees", set_var, NULL); return;
	case N_CLEAR: app_unlock(); ui_confirm("Delete the whole track? Waypoints and courses stay.", "Delete track", clear_track, NULL); return;
	case N_RESET: app_unlock(); ui_confirm("Set the trip computer to zero?", "Reset trip", reset_trip, NULL); return;
	default: break;
	}
	app_unlock();
}
void scr_nav_menu(void)
{
	list_init(&navm, "Navigate", navm_count, navm_row, navm_act, NULL);
	list_open(&navm);
}

// ---- Pointer ------------------------------------------------------------------------------------------------------
static screen_t ptr;
static void ptr_draw(screen_t *s)
{
	(void)s;
	nav_view_t v;
	app_lock();
	navigate_view(&v);
	app_unlock();
	if (v.target.kind == NAV_TARGET_NONE) {
		g_text_c(&F8, LCD_W / 2, 100, "Not going anywhere", th.dim);
		g_text_c(&F6, LCD_W / 2, 124, "Pick a waypoint or a course to go to", th.dim);
		return;
	}
	g_text_c(&F12, LCD_W / 2, UI_BAR + 4, v.target.name, th.fg);
	if (v.target.kind == NAV_TARGET_COURSE)
		g_printf(&F6, 8, UI_BAR + 8, th.dim, "%s %u/%u", v.target.course, v.target.leg + 1, v.target.legs);
	if (!v.fix) {
		g_text_c(&F8, LCD_W / 2, 110, "Waiting for GPS", th.warn);
		return;
	}
	uint32_t d = nav_distance_m(v.pos.lat, v.pos.lon, v.target.lat, v.target.lon);
	uint16_t brg = nav_bearing(v.pos.lat, v.pos.lon, v.target.lat, v.target.lon);
	int cxp = 90, cyp = 130, r = 70;
	g_circle(cxp, cyp, r, th.line);
	g_circle(cxp, cyp, r - 1, th.line);
	int rel = brg;
	bool relative = v.moving && v.pos.course != NAV_COURSE_NONE;
	if (relative)
		rel = (brg - v.pos.course + 360) % 360;
	int sn = nav_sin_q14(rel), cs = nav_cos_q14(rel);
	int tx = cxp + (r - 8) * sn / 16384, ty = cyp - (r - 8) * cs / 16384;
	int bx = cxp - (r - 30) * sn / 16384, by = cyp + (r - 30) * cs / 16384;
	int px = 14 * cs / 16384, py = 14 * sn / 16384;
	g_ftri(tx, ty, bx + px, by + py, bx - px, by - py, d < 20 ? th.ok : th.acc);
	if (!relative)
		g_text_c(&F6, cxp, cyp - r - 2 + 4, "N", th.dim);
	char b[32];
	fmt_dist(b, sizeof(b), d);
	g_text(&F16, 178, 70, b, th.fg);
	fmt_bearing(b, sizeof(b), brg);
	g_text(&F12, 178, 108, b, th.fg);
	g_text(&F6, 178, 136, relative ? "the arrow: from the way you walk" : "standing: the arrow points from north", th.dim);
	if (v.pos.speed_kmh != NAV_SPEED_NONE && v.pos.speed_kmh > 0 && v.moving) {
		uint32_t eta = d * 60 / (v.pos.speed_kmh * 1000u / 60u + 1);
		g_printf(&F8, 178, 160, th.dim, "%u km/h, %lu min", v.pos.speed_kmh, (unsigned long)(eta / 60));
	}
	if (v.target.rest_m && v.target.rest_m != NAV_REST_UNKNOWN) {
		fmt_dist(b, sizeof(b), v.target.rest_m);
		g_printf(&F8, 178, 184, th.dim, "Then %s more", b);
	}
	if (d < 20)
		g_text(&F12, 178, 200, "Arrived", th.ok);
}
static void ptr_tick(screen_t *s) { (void)s; ui_dirty(); }
void scr_pointer_open(void)
{
	memset(&ptr, 0, sizeof(ptr));
	ptr.title = "Pointer";
	ptr.draw = ptr_draw;
	ptr.tick = ptr_tick;
	ui_push(&ptr);
}

// ---- Trip computer ------------------------------------------------------------------------------------------------
static screen_t trip;
static void hm(char *b, size_t n, uint32_t s) { snprintf(b, n, "%lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60)); }
static void trip_draw(screen_t *s)
{
	(void)s;
	nav_view_t v;
	app_lock();
	navigate_view(&v);
	app_unlock();
	char a[24], b[24];
	int y = UI_BAR + 6;
	g_printf(&F12, 8, y, th.fg, "%u km/h", v.fix && v.pos.speed_kmh != NAV_SPEED_NONE ? v.pos.speed_kmh : 0);
	fmt_dist(a, sizeof(a), v.trip.odo_m);
	g_text_r(&F12, LCD_W - 8, y, a, th.fg);
	y += 32;
	hm(a, sizeof(a), v.trip.moving_s);
	hm(b, sizeof(b), v.trip.stopped_s);
	g_printf(&F8, 8, y, th.fg, "Moving %s   Stopped %s", a, b);
	y += 20;
	uint32_t mv = v.trip.moving_s ? v.trip.odo_m * 36 / 10 / v.trip.moving_s : 0;
	uint32_t ov = v.trip.moving_s + v.trip.stopped_s ? v.trip.odo_m * 36 / 10 / (v.trip.moving_s + v.trip.stopped_s) : 0;
	g_printf(&F8, 8, y, th.fg, "Average %lu.%lu (moving %lu.%lu) km/h", (unsigned long)(ov / 10), (unsigned long)(ov % 10),
		 (unsigned long)(mv / 10), (unsigned long)(mv % 10));
	y += 20;
	g_printf(&F8, 8, y, th.fg, "Max %u km/h", v.trip.max_kmh);
	y += 20;
	g_printf(&F8, 8, y, th.fg, "Up %lu m  Down %lu m", (unsigned long)v.trip.ascent_m, (unsigned long)v.trip.descent_m);
	y += 20;
	if (v.trip.alt_max != NAV_ALT_NONE)
		g_printf(&F8, 8, y, th.fg, "Highest %d m", v.trip.alt_max);
	y += 24;
	uint32_t rise, set, now = app_time();
	if (v.fix && now && nav_sun_times(now, v.pos.lat, v.pos.lon, &rise, &set) == 0) {
		app_fmt_time(rise, a, sizeof(a));
		app_fmt_time(set, b, sizeof(b));
		g_printf(&F8, 8, y, th.acc, "Sunrise %s   Sunset %s", a, b);
		y += 20;
		if (set > now) {
			hm(a, sizeof(a), set - now);
			g_printf(&F8, 8, y, th.acc, "Daylight left %s", a);
		}
	} else {
		g_text(&F8, 8, y, "Sunrise and sunset need a GPS fix", th.dim);
	}
}
static void scr_trip_open(void)
{
	memset(&trip, 0, sizeof(trip));
	trip.title = "Trip";
	trip.draw = trip_draw;
	trip.tick = ptr_tick;
	ui_push(&trip);
}

// ---- Waypoints ----------------------------------------------------------------------------------------------------
#define WMAX 500
static EXT_BSS struct {
	uint16_t num;
	uint32_t dist;
	char name[NAV_NAME_LEN + 1];
} wl[WMAX];
static int wn;
static nav_view_t wv;

static bool wpt_collect(const nav_wpt_t *w, void *c)
{
	(void)c;
	if (wn >= WMAX)
		return false;
	wl[wn].num = w->number;
	snprintf(wl[wn].name, sizeof(wl[wn].name), "%s", w->name);
	wl[wn].dist = wv.fix ? nav_distance_m(wv.pos.lat, wv.pos.lon, w->lat, w->lon) : 0;
	wn++;
	return true;
}
static int wcmp(const void *a, const void *b)
{
	const uint32_t da = ((const typeof(wl[0]) *)a)->dist, db = ((const typeof(wl[0]) *)b)->dist;
	return da < db ? -1 : da > db;
}
LIST(wlist);
static int wl_count(void *c) { (void)c; return wn; }
static void wl_row(void *c, int i, row_t *r)
{
	(void)c;
	snprintf(r->label, sizeof(r->label), "%s", wl[i].name);
	if (wv.fix)
		fmt_dist(r->value, sizeof(r->value), wl[i].dist);
}
static uint16_t wsel;
LIST(wpage);
static nav_wpt_t wcur;
static int wp_count(void *c) { (void)c; return 6; }
static void wp_row(void *c, int i, row_t *r)
{
	(void)c;
	static const char *const n[] = { "Go to", "Rename", "Delete", "Position", "Height", "Distance" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	if (i == 3)
		fmt_latlon(r->value, sizeof(r->value), wcur.lat, wcur.lon);
	if (i == 4 && wcur.alt_m != NAV_ALT_NONE)
		snprintf(r->value, sizeof(r->value), "%d m", wcur.alt_m);
	if (i == 5 && wv.fix) {
		char d[16], b[16];
		fmt_dist(d, sizeof(d), nav_distance_m(wv.pos.lat, wv.pos.lon, wcur.lat, wcur.lon));
		fmt_bearing(b, sizeof(b), nav_bearing(wv.pos.lat, wv.pos.lon, wcur.lat, wcur.lon));
		snprintf(r->value, sizeof(r->value), "%s %s", d, b);
	}
	if (i >= 3)
		r->flags = ROW_DIM;
}
static void w_rename(const char *t, void *c)
{
	(void)c;
	app_lock();
	navigate_wpt_rename(wcur.number, t);
	navigate_wpt_find(wcur.number, &wcur);
	app_unlock();
}
static void w_delete(void *c)
{
	(void)c;
	app_lock();
	navigate_wpt_delete(wcur.number);
	app_unlock();
	ui_pop();
	ui_toast("Deleted");
}
static void wp_act(void *c, int i)
{
	(void)c;
	if (i == 0) {
		app_lock();
		navigate_goto_wpt(wcur.number);
		app_unlock();
		ui_pop();
		ui_pop();
		scr_pointer_open();
	} else if (i == 1) {
		ui_edit_text("Rename", wcur.name, NAV_NAME_LEN, ED_UPPER, w_rename, NULL);
	} else if (i == 2) {
		ui_confirm("Delete this waypoint? It leaves every course too.", "Delete", w_delete, NULL);
	}
}
static void wl_act(void *c, int i)
{
	(void)c;
	wsel = wl[i].num;
	app_lock();
	bool ok = navigate_wpt_find(wsel, &wcur);
	app_unlock();
	if (!ok)
		return;
	list_init(&wpage, wcur.name, wp_count, wp_row, wp_act, NULL);
	list_open(&wpage);
}
static void wl_enter(screen_t *s)
{
	(void)s;
	app_lock();
	navigate_view(&wv);
	wn = 0;
	navigate_wpt_each(wpt_collect, NULL);
	app_unlock();
	if (wv.fix)
		qsort(wl, (size_t)wn, sizeof(wl[0]), wcmp);
}
void scr_waypoints_open(void)
{
	list_init(&wlist, "Waypoints", wl_count, wl_row, wl_act, NULL);
	wlist.s.enter = wl_enter;
	list_open(&wlist);
}

// ---- Courses ------------------------------------------------------------------------------------------------------
static nav_course_brief_t cl[NAV_COURSE_MAX];
static int cn;
static bool course_collect(const nav_course_brief_t *b, void *c)
{
	(void)c;
	if (cn < NAV_COURSE_MAX)
		cl[cn++] = *b;
	return true;
}
LIST(clist);
static int cl_count(void *c) { (void)c; return cn + 1; }
static void cl_row(void *c, int i, row_t *r)
{
	(void)c;
	if (i == 0) {
		snprintf(r->label, sizeof(r->label), "New course");
		return;
	}
	snprintf(r->label, sizeof(r->label), "%s", cl[i - 1].name);
	snprintf(r->value, sizeof(r->value), "%u points", cl[i - 1].count);
}
static nav_course_t cnew;
static const char *pick_names[WMAX];
static void course_add_pt(int i, void *c);
static void course_pick_next(void)
{
	app_lock();
	navigate_view(&wv);
	wn = 0;
	navigate_wpt_each(wpt_collect, NULL);
	app_unlock();
	if (wn == 0) {
		ui_toast("Mark some waypoints first");
		return;
	}
	for (int i = 0; i < wn; i++)
		pick_names[i] = wl[i].name;
	static char title[32];
	snprintf(title, sizeof(title), "Point %u (Back: done)", cnew.count + 1);
	ui_pick(title, pick_names, wn, 0, course_add_pt, NULL);
}
static void course_add_pt(int i, void *c)
{
	(void)c;
	if (cnew.count < NAV_COURSE_POINTS)
		cnew.points[cnew.count++] = wl[i].num;
	if (cnew.count >= 2) {
		app_lock();
		uint16_t n = navigate_course_save(&cnew);
		app_unlock();
		if (n)
			cnew.number = n;
	}
	course_pick_next();
}
static void course_named(const char *t, void *c)
{
	(void)c;
	memset(&cnew, 0, sizeof(cnew));
	snprintf(cnew.name, sizeof(cnew.name), "%s", t);
	course_pick_next();
}
static int csel;
static const char *const cacts[] = { "Follow", "Follow in reverse", "Delete" };
static void course_do(int a, void *c)
{
	(void)c;
	app_lock();
	bool ok = true;
	if (a == 0 || a == 1)
		ok = navigate_goto_course(cl[csel].number, a == 1);
	else
		navigate_course_delete(cl[csel].number);
	app_unlock();
	if (a < 2 && ok)
		scr_pointer_open();
	else if (a < 2)
		ui_toast("Needs a fix and its waypoints");
}
static void cl_act(void *c, int i)
{
	(void)c;
	if (i == 0) {
		ui_edit_text("Course name", "", NAV_NAME_LEN, ED_UPPER, course_named, NULL);
		return;
	}
	csel = i - 1;
	ui_pick(cl[csel].name, cacts, 3, 0, course_do, NULL);
}
static void cl_enter(screen_t *s)
{
	(void)s;
	cn = 0;
	app_lock();
	navigate_course_each(course_collect, NULL);
	app_unlock();
}
static void scr_courses_open(void)
{
	list_init(&clist, "Courses", cl_count, cl_row, cl_act, NULL);
	clist.s.enter = cl_enter;
	list_open(&clist);
}

// ---- Messages -----------------------------------------------------------------------------------------------------
static char peers[40][TL_CALL_LEN];
static int npeers;
LIST(mlist);
static void ml_enter(screen_t *s)
{
	(void)s;
	npeers = 0;
	app_lock();
	for (int i = 0; i < msg_count() && npeers < 40; i++) {
		const msg_t *m = msg_at(i);
		bool seen = false;
		for (int j = 0; j < npeers; j++)
			if (tl_call_equal(peers[j], m->peer))
				seen = true;
		if (!seen)
			snprintf(peers[npeers++], TL_CALL_LEN, "%s", m->peer);
	}
	app_unlock();
}
static int ml_count(void *c) { (void)c; return npeers + 1; }
static void ml_row(void *c, int i, row_t *r)
{
	(void)c;
	if (i == 0) {
		snprintf(r->label, sizeof(r->label), "New message");
		return;
	}
	const char *p = peers[i - 1];
	int unread = 0;
	const msg_t *last = NULL;
	for (int k = 0; k < msg_count(); k++) {
		const msg_t *m = msg_at(k);
		if (!tl_call_equal(m->peer, p))
			continue;
		if (!last)
			last = m;
		unread += (m->flags & MSG_IN) && !(m->flags & MSG_READ);
	}
	snprintf(r->label, sizeof(r->label), "%s%s", p, unread ? " *" : "");
	if (last)
		snprintf(r->value, sizeof(r->value), "%.18s", last->text);
	if (unread)
		r->flags = ROW_WARN;
}
static screen_t thread;
static void thread_draw(screen_t *s)
{
	(void)s;
	int y = LCD_H - 22;
	g_text(&F6, 8, LCD_H - 14, "Enter: reply", th.dim);
	app_lock();
	for (int k = 0; k < msg_count() && y > UI_BAR + 10; k++) {
		const msg_t *m = msg_at(k);
		if (!tl_call_equal(m->peer, peer_sel))
			continue;
		bool in = m->flags & MSG_IN;
		char st[24] = "";
		if (!in)
			snprintf(st, sizeof(st), "%s", m->flags & MSG_ACKED ? "delivered" : (m->flags & MSG_FAILED ? "not delivered" : "sending"));
		int lines = (int)strlen(m->text) / 34 + 1;
		int h = lines * 12 + 16;
		y -= h + 4;
		int x = in ? 6 : 60;
		g_fill(x, y, 254, h, in ? th.panel : th.sel);
		g_wrap(&F6, x + 4, y + 3, 246, lines, m->text, in ? th.fg : th.selfg);
		char t[16];
		app_fmt_time(m->time, t, sizeof(t));
		g_printf(&F5, x + 4, y + h - 10, in ? th.dim : th.selfg, "%s %s", t, st);
	}
	app_unlock();
}
static void reply_done(const char *t, void *c)
{
	(void)c;
	if (t[0] && !msg_send(peer_sel, t))
		ui_toast("Set your callsign under Radio");
}
static bool thread_key(screen_t *s, int k)
{
	(void)s;
	if (k == K_OK) {
		ui_edit_text(peer_sel, "", MSG_TEXT, ED_TEXT, reply_done, NULL);
		return true;
	}
	return false;
}
static void thread_open(const char *peer)
{
	snprintf(peer_sel, sizeof(peer_sel), "%s", peer);
	msg_mark_read(peer);
	memset(&thread, 0, sizeof(thread));
	thread.title = peer_sel;
	thread.draw = thread_draw;
	thread.key = thread_key;
	thread.tick = ptr_tick;
	ui_push(&thread);
}
static void to_done(const char *t, void *c)
{
	(void)c;
	if (t[0])
		scr_compose(t);
}
static void ml_act(void *c, int i)
{
	(void)c;
	if (i == 0)
		ui_edit_text("To (callsign)", "", 9, ED_UPPER, to_done, NULL);
	else
		thread_open(peers[i - 1]);
}
void scr_messages_open(void)
{
	list_init(&mlist, "Messages", ml_count, ml_row, ml_act, NULL);
	mlist.s.enter = ml_enter;
	mlist.s.tick = ptr_tick;
	list_open(&mlist);
}
void scr_compose(const char *to)
{
	thread_open(to);
	ui_edit_text(to, "", MSG_TEXT, ED_TEXT, reply_done, NULL);
}

// ---- Stations heard -----------------------------------------------------------------------------------------------
LIST(slist);
static int sl_count(void *c) { (void)c; return sta_count(); }
static void sl_row(void *c, int i, row_t *r)
{
	(void)c;
	const station_t *s = sta_at(i);
	nav_view_t v;
	navigate_view(&v);
	snprintf(r->label, sizeof(r->label), "%s%s", s->call, s->top == TL_L_SHARED ? "" : " (fast)");
	if (s->pos && v.fix) {
		char d[16], b[16];
		fmt_dist(d, sizeof(d), nav_distance_m(v.pos.lat, v.pos.lon, s->lat, s->lon));
		fmt_bearing(b, sizeof(b), nav_bearing(v.pos.lat, v.pos.lon, s->lat, s->lon));
		snprintf(r->value, sizeof(r->value), "%s %s", d, b);
	} else {
		app_fmt_ago(s->ms, r->value, sizeof(r->value));
	}
	if (hw_ms() - s->ms > 15 * 60000u)
		r->flags = ROW_DIM;
}
static int ssel;
static void st_do(int a, void *c)
{
	(void)c;
	const station_t *s = sta_at(ssel);
	if (!s)
		return;
	if (a == 0) {
		scr_compose(s->call);
	} else if (a == 1) {
		scr_map_open(true);
	} else if (a == 2 && s->pos) {
		app_lock();
		navigate_goto_point(s->lat, s->lon, s->call);
		app_unlock();
		scr_pointer_open();
	} else if (a == 3) {
		static char txt[400];
		char ll[32] = "no position", ago[24];
		if (s->pos)
			fmt_latlon(ll, sizeof(ll), s->lat, s->lon);
		app_fmt_ago(s->ms, ago, sizeof(ago));
		snprintf(txt, sizeof(txt), "%s\nHeard %s at %d dBm\n%s\n%s\nRadio: %s\n%s", s->call, ago, s->rssi, ll,
			 s->comment, s->top == TL_L_SHARED ? "shared level only (a DM-32UV, or a T-Deck not heard fast yet)" : "has the fast levels",
			 s->wx ? "Sends weather" : "");
		ui_info(s->call, txt);
	}
}
static const char *const sacts[] = { "Message", "Show on the heard map", "Go to", "Details" };
static void sl_act(void *c, int i)
{
	(void)c;
	ssel = i;
	ui_pick(sta_at(i)->call, sacts, 4, 0, st_do, NULL);
}
void scr_stations_open(void)
{
	list_init(&slist, "Stations heard", sl_count, sl_row, sl_act, NULL);
	slist.s.tick = ptr_tick;
	list_open(&slist);
}

// ---- Weather ------------------------------------------------------------------------------------------------------
static screen_t wxs;
static void wx_draw(screen_t *s)
{
	(void)s;
	nav_view_t v;
	navigate_view(&v);
	weather_t w;
	weather_here_t here = { .pos = v.fix, .lat = v.pos.lat, .lon = v.pos.lon,
				.alt_m = v.fix && v.pos.alt_m != NAV_ALT_NONE ? v.pos.alt_m : WEATHER_ALT_NONE };
	int y = UI_BAR + 8;
	if (!weather_get(&w, hw_ms(), &here)) {
		g_wrap(&F8, 8, y, LCD_W - 16, 6,
		       "No reading. The T-Deck takes the weather from APRS weather stations it hears on the channel "
		       "(the nearest within 30 km, under 30 minutes old), as the DM-32UV does.", th.dim);
		return;
	}
	if (w.temp_c10 != WEATHER_TEMP_NONE)
		g_printf(&F16, 8, y, th.fg, "%d.%d" DEG "C", w.temp_c10 / 10, abs(w.temp_c10 % 10));
	y += 40;
	if (w.rh10 != WEATHER_U16_NONE)
		g_printf(&F8, 8, y, th.fg, "Humidity %u%%", w.rh10 / 10);
	y += 20;
	if (w.press_hpa10)
		g_printf(&F8, 8, y, th.fg, "Pressure here %u.%u hPa", w.press_hpa10 / 10, w.press_hpa10 % 10);
	y += 20;
	if (w.baro_hpa10)
		g_printf(&F8, 8, y, th.fg, "Baro (sea level) %u.%u hPa", w.baro_hpa10 / 10, w.baro_hpa10 % 10);
	y += 20;
	if (w.wind_dms != WEATHER_U16_NONE)
		g_printf(&F8, 8, y, th.fg, "Wind %u.%u m/s from %03u" DEG, w.wind_dms / 10, w.wind_dms % 10,
			 w.wind_from == WEATHER_U16_NONE ? 0 : w.wind_from);
	y += 24;
	char ago[24], d[16];
	app_fmt_ago(w.ms, ago, sizeof(ago));
	if (w.dist_m != WEATHER_DIST_NONE) {
		fmt_dist(d, sizeof(d), w.dist_m);
		g_printf(&F8, 8, y, th.acc, "%s, %s, %s", w.call[0] ? w.call : "Sensor", d, ago);
	} else {
		g_printf(&F8, 8, y, th.acc, "%s, %s", w.call[0] ? w.call : "Sensor", ago);
	}
}
void scr_weather_open(void)
{
	memset(&wxs, 0, sizeof(wxs));
	wxs.title = "Weather";
	wxs.draw = wx_draw;
	wxs.tick = ptr_tick;
	ui_push(&wxs);
}

// ---- Radio --------------------------------------------------------------------------------------------------------
LIST(rlist);
enum { R_ON, R_CALL, R_SSID, R_FREQ, R_POWER, R_CALLING, R_TOP, R_BEACON, R_BTEXT, R_BNOW, R_HEAD2, R_BAND, R_TRIM,
       R_HEAD3, R_STATE, R_NOISE, R_LAST, R_COUNT, R_PEERS, R_N };
static int rl_count(void *c) { (void)c; return R_N; }
static void rl_row(void *c, int i, row_t *r)
{
	(void)c;
	static const char *const n[R_N] = { "Radio", "Callsign", "SSID", "Frequency", "Power", "Calling level",
					    "Fastest level", "Position beacon", "Beacon text", "Send position now",
					    "Hardware", "Board", "Frequency trim", "Now", "State", "Noise", "Last heard",
					    "Packets", "Stations and levels" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	switch (i) {
	case R_ON: snprintf(r->value, sizeof(r->value), "%s", S.radio_on ? "On" : "Off"); break;
	case R_CALL: snprintf(r->value, sizeof(r->value), "%s", S.call[0] ? S.call : "not set"); if (!S.call[0]) r->flags = ROW_WARN; break;
	case R_SSID: snprintf(r->value, sizeof(r->value), "%u", S.ssid); break;
	case R_FREQ: snprintf(r->value, sizeof(r->value), "%lu.%04lu MHz", (unsigned long)(S.freq_hz / 1000000),
			      (unsigned long)(S.freq_hz % 1000000 / 100)); break;
	case R_POWER: snprintf(r->value, sizeof(r->value), app_bench() ? "-9 dBm (bench)" : "%d dBm", S.power_dbm); break;
	case R_CALLING: snprintf(r->value, sizeof(r->value), "%s", S.calling == TL_L_SHARED ? "Shared (DM-32UV)" : "LoRa (far)"); break;
	case R_TOP: snprintf(r->value, sizeof(r->value), "%s", tl_levels[S.top].name); break;
	case R_BEACON: if (S.beacon_min) snprintf(r->value, sizeof(r->value), "every %u min", S.beacon_min); else snprintf(r->value, sizeof(r->value), "Off"); break;
	case R_BTEXT: snprintf(r->value, sizeof(r->value), "%.16s", S.beacon_text); break;
	case R_HEAD2: case R_HEAD3: r->flags = ROW_HEAD; break;
	case R_BAND: snprintf(r->value, sizeof(r->value), "%s", S.band == BAND_433 ? "433 MHz" : (S.band == BAND_868 ? "868 MHz" : "915 MHz")); break;
	case R_TRIM: snprintf(r->value, sizeof(r->value), "%+d.%02d ppm", S.trim_cppm / 100, abs(S.trim_cppm % 100)); break;
	case R_STATE: snprintf(r->value, sizeof(r->value), "%s", !R.present ? "no radio" : (R.err[0] ? R.err : (S.radio_on ? "listening" : "off"))); r->flags = ROW_DIM; break;
	case R_NOISE: snprintf(r->value, sizeof(r->value), "%d dBm", R.noise); r->flags = ROW_DIM; break;
	case R_LAST: snprintf(r->value, sizeof(r->value), "%d dBm, %s", R.last_rssi, tl_levels[R.last_level].name); r->flags = ROW_DIM; break;
	case R_COUNT: snprintf(r->value, sizeof(r->value), "%lu out, %lu in", (unsigned long)R.tx_count, (unsigned long)R.rx_count); r->flags = ROW_DIM; break;
	default: break;
	}
}
static void set_call(const char *t, void *c)
{
	(void)c;
	char base[8] = "";
	int n = 0;
	for (const char *p = t; *p && *p != '-' && n < 6; p++)
		if ((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9'))
			base[n++] = *p;
	base[n] = 0;
	snprintf(S.call, sizeof(S.call), "%s", base);
	const char *d = strchr(t, '-');
	if (d)
		S.ssid = (uint8_t)(atoi(d + 1) & 15);
	settings_save();
	radio_reconfigure();
}
static void set_ssid(int32_t v, void *c) { (void)c; S.ssid = (uint8_t)v; settings_save(); radio_reconfigure(); }
static void set_freq(int32_t v, void *c)
{
	(void)c;
	uint32_t hz = (uint32_t)v * 100u;
	if (S.band == BAND_433 && (hz < 430000000u || hz > 440000000u)) {
		ui_toast("The 433 T-Deck works 430-440 MHz");
		return;
	}
	S.freq_hz = hz;
	settings_save();
	radio_reconfigure();
}
static void set_power(int32_t v, void *c) { (void)c; S.power_dbm = (int8_t)v; settings_save(); radio_reconfigure(); }
static void set_trim(int32_t v, void *c) { (void)c; S.trim_cppm = (int16_t)v; settings_save(); radio_reconfigure(); }
static void set_btext(const char *t, void *c) { (void)c; snprintf(S.beacon_text, sizeof(S.beacon_text), "%s", t); settings_save(); }
static const char *const calling_names[] = { "Shared (works with DM-32UVs)", "LoRa SF7 (T-Decks only, farther)" };
static void set_calling(int i, void *c) { (void)c; S.calling = i ? TL_L_LORA7 : TL_L_SHARED; settings_save(); radio_reconfigure(); }
static const char *top_names[TL_LADDER_LEN];
static void set_top(int i, void *c) { (void)c; S.top = tl_ladder[i]; settings_save(); radio_reconfigure(); }
static const char *const band_names[] = { "433 MHz (70 cm)", "868 MHz board (bench test only)", "915 MHz board (bench test only)" };
static void set_band(int i, void *c) { (void)c; S.band = (uint8_t)i; settings_save(); radio_reconfigure(); }
static const char *const beacon_names[] = { "Off", "Every 2 minutes", "Every 5 minutes", "Every 10 minutes", "Every 30 minutes" };
static const uint8_t beacon_min[] = { 0, 2, 5, 10, 30 };
static void set_beacon(int i, void *c) { (void)c; S.beacon_min = beacon_min[i]; settings_save(); }
static void peers_info(void)
{
	static char txt[900];
	int o = 0;
	o += snprintf(txt + o, sizeof(txt) - (size_t)o, "The level each station last asked for:\n");
	app_lock();
	for (unsigned i = 0; i < TL_MAX_PEERS && o < 850; i++) {
		const tl_peer_t *p = &LINK.peers[i];
		if (!p->used || !p->heard_ms)
			continue;
		o += snprintf(txt + o, sizeof(txt) - (size_t)o, "%s: %s, top %s, %d dBm\n", p->call, tl_levels[p->level].name,
			      tl_levels[p->top].name, p->rssi);
	}
	app_unlock();
	ui_info("Stations and levels", txt);
}
static void rl_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case R_ON: S.radio_on = !S.radio_on; settings_save(); break;
	case R_CALL: ui_edit_text("Your callsign", S.call, 6, ED_UPPER, set_call, NULL); break;
	case R_SSID: ui_edit_num("SSID", S.ssid, 0, 15, 1, 0, "", set_ssid, NULL); break;
	case R_FREQ: ui_edit_num("Frequency", (int32_t)(S.freq_hz / 100), 1500000, 9600000, 125, 4, "MHz", set_freq, NULL); break;
	case R_POWER: ui_edit_num("Power", S.power_dbm, -9, 22, 1, 0, "dBm (22 = 160 mW)", set_power, NULL); break;
	case R_CALLING: ui_pick("Calling level", calling_names, 2, S.calling == TL_L_SHARED ? 0 : 1, set_calling, NULL); break;
	case R_TOP:
		for (int k = 0; k < TL_LADDER_LEN; k++)
			top_names[k] = tl_levels[tl_ladder[k]].name;
		ui_pick("Fastest level", top_names, TL_LADDER_LEN, tl_rung(S.top), set_top, NULL);
		break;
	case R_BEACON: ui_pick("Position beacon", beacon_names, 5, 0, set_beacon, NULL); break;
	case R_BTEXT: ui_edit_text("Beacon text", S.beacon_text, 35, ED_TEXT, set_btext, NULL); break;
	case R_BNOW: aprs_beacon_now(); ui_toast("Position sent"); break;
	case R_BAND: ui_pick("This T-Deck's band", band_names, 3, S.band, set_band, NULL); break;
	case R_TRIM: ui_edit_num("Trim (+ runs high)", S.trim_cppm, -2000, 2000, 5, 2, "ppm", set_trim, NULL); break;
	case R_PEERS: peers_info(); break;
	default: break;
	}
}
void scr_radio_open(void)
{
	list_init(&rlist, "Radio", rl_count, rl_row, rl_act, NULL);
	rlist.s.tick = ptr_tick;
	list_open(&rlist);
}

// ---- Settings -----------------------------------------------------------------------------------------------------
LIST(setl);
enum { S_BRIGHT, S_KB, S_NIGHT, S_BEEP, S_WX, S_LAYER, S_HEAD, S_SD, S_MAP, S_AERIAL, S_DELMSG, S_ABOUT, S_N };
static int set_count(void *c) { (void)c; return S_N; }
static void set_row(void *c, int i, row_t *r)
{
	(void)c;
	static const char *const n[S_N] = { "Brightness", "Keyboard light", "Night colors", "Beep for messages",
					    "APRS weather", "Map shows", "Storage", "microSD card", "Map pack",
					    "Aerial photos", "Delete all messages", "About" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	switch (i) {
	case S_BRIGHT: snprintf(r->value, sizeof(r->value), "%u", S.brightness); break;
	case S_KB: snprintf(r->value, sizeof(r->value), "%s", S.kb_light ? "On" : "Off"); break;
	case S_NIGHT: snprintf(r->value, sizeof(r->value), "%s", S.night ? "On" : "Off"); break;
	case S_BEEP: snprintf(r->value, sizeof(r->value), "%s", S.beep_msg ? "On" : "Off"); break;
	case S_WX: snprintf(r->value, sizeof(r->value), "%s", S.aprs_wx == 0 ? "Off" : (S.aprs_wx == 1 ? "All" : "Own call")); break;
	case S_HEAD: r->flags = ROW_HEAD; break;
	case S_SD:
		if (hw_sd_ok())
			snprintf(r->value, sizeof(r->value), "%lu MB free", (unsigned long)(hw_sd_free() / 1000000));
		else
			snprintf(r->value, sizeof(r->value), "none");
		r->flags = ROW_DIM;
		break;
	case S_LAYER: snprintf(r->value, sizeof(r->value), "%s", map_layer_name()); break;
	case S_MAP: snprintf(r->value, sizeof(r->value), "%.24s", map_info()); r->flags = ROW_DIM; break;
	case S_AERIAL: snprintf(r->value, sizeof(r->value), "%.24s", map_aerial_info()); r->flags = ROW_DIM; break;
	default: break;
	}
}
static void set_bright(int32_t v, void *c) { (void)c; S.brightness = (uint8_t)v; hw_backlight(S.brightness); settings_save(); }
static void del_msgs(void *c) { (void)c; msg_delete_all(); ui_toast("Messages deleted"); }
static void set_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case S_BRIGHT: ui_edit_num("Brightness", S.brightness, 1, 16, 1, 0, "", set_bright, NULL); return;
	case S_KB: S.kb_light = S.kb_light ? 0 : 127; hw_kb_light(S.kb_light); break;
	case S_NIGHT: S.night = !S.night; gfx_theme(S.night); break;
	case S_BEEP: S.beep_msg = !S.beep_msg; break;
	case S_WX: S.aprs_wx = (uint8_t)((S.aprs_wx + 1) % 3); app_wx_sources(); break;
	case S_LAYER: map_toggle_layer(); return;
	case S_DELMSG: ui_confirm("Delete every message?", "Delete", del_msgs, NULL); return;
	case S_ABOUT: scr_about_open(); return;
	default: return;
	}
	settings_save();
}
void scr_settings_open(void)
{
	list_init(&setl, "Settings", set_count, set_row, set_act, NULL);
	list_open(&setl);
}

// ---- About --------------------------------------------------------------------------------------------------------
void scr_about_open(void)
{
	static char txt[1400];
	snprintf(txt, sizeof(txt),
		 APP_NAME " " APP_VERSION " for the LilyGO T-Deck and T-Deck Plus.\n"
		 "Talks to Tramper Nav Basic DM-32UVs on the shared level; between T-Decks the speed header and the "
		 "receiver's choice of level set the speed for each burst.\n\n"
		 "Maps: Topo50 and Topo250, sourced from Toitu Te Whenua LINZ, CC BY 4.0.\n"
		 "Navigation, ballistics, APRS formats and weather: Tramper Nav Basic and RadioFoundry, MIT.\n"
		 "Fonts: Spleen by Frederic Cambus (BSD-2-Clause); JetBrains Mono (OFL-1.1).\n"
		 "This firmware: MIT.\n\n"
		 "Keys: trackball moves, press is OK, hold it (or $) for a screen's menu. Enter is OK, Backspace "
		 "goes back. On the map: i and o zoom, c comes back to you, g goes to the crosshair, h the heard map.\n"
		 "Numbers without Sym: w e r s d f z x c are 1 to 9, Space is 0.\n\n"
		 "Carry a map and compass in the hills.");
	ui_info("About", txt);
}
