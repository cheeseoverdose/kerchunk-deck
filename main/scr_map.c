// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The map: LINZ Topo50 (zoomed in) and Topo250 (zoomed out) tiles from the card, with the track, waypoints, the way
// to the target, where you are, and on the heard map the APRS stations. The trackball pans (a crosshair then marks the
// middle); i and o zoom; c or Space comes back to you; Enter marks a waypoint (at the crosshair when panned).
#include "app.h"
#include "ui/ui.h"
#include "tiles.h"
#include "navigate/nav_geo.h"
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#define MAP_Y UI_BAR
#define MAP_H (LCD_H - UI_BAR)
#define ZMIN 5
#define ZMAX_DIGITAL 17

static screen_t scr;
static bool heard_mode;
static bool panned;
static double cx, cy;		// the middle, world pixels at zoom zv
static int zv = 14;		// the view's zoom (above the pack's top it magnifies)
static int32_t clat, clon;	// the middle as lat/lon (1e-7)
static const uint16_t SEA = RGB(206, 228, 242), LAND = RGB(238, 236, 226);
static const uint16_t AERIAL_SEA = RGB(36, 60, 84);	// the sea beside the aerial photos

static double world_n(int z) { return 256.0 * (double)(1u << z); }

static void ll_to_world(int32_t lat, int32_t lon, int z, double *x, double *y)
{
	double n = world_n(z), la = lat / 1e7 * M_PI / 180.0;
	*x = (lon / 1e7 + 180.0) / 360.0 * n;
	*y = (1.0 - log(tan(la) + 1.0 / cos(la)) / M_PI) / 2.0 * n;
}

static void world_to_ll(double x, double y, int z, int32_t *lat, int32_t *lon)
{
	double n = world_n(z);
	*lon = (int32_t)((x / n * 360.0 - 180.0) * 1e7);
	double t = M_PI * (1.0 - 2.0 * y / n);
	*lat = (int32_t)(atan(sinh(t)) * 180.0 / M_PI * 1e7);
}

// Overlays: lat/lon to the screen, linear about the middle (exact enough across one screen)
static float kx, ky;
static void prep_proj(void)
{
	world_to_ll(cx, cy, zv, &clat, &clon);
	float n = (float)world_n(zv);
	kx = n / 360.0f / 1e7f;
	ky = kx / cosf((float)clat / 1e7f * (float)M_PI / 180.0f);
}

static void to_screen(int32_t lat, int32_t lon, int *x, int *y)
{
	*x = LCD_W / 2 + (int)lroundf((float)(lon - clon) * kx);
	*y = MAP_Y + MAP_H / 2 - (int)lroundf((float)(lat - clat) * ky);
}

static void center_on_me(void)
{
	nav_view_t v;
	navigate_view(&v);
	int32_t lat = -386860000, lon = 1760700000;	// Taupo until the GPS has a fix
	if (v.fix || v.pos.lat) {
		lat = v.pos.lat;
		lon = v.pos.lon;
	}
	ll_to_world(lat, lon, zv, &cx, &cy);
	panned = false;
}

static void set_zoom(int z)
{
	if (z < ZMIN)
		z = ZMIN;
	if (z > ZMAX_DIGITAL)
		z = ZMAX_DIGITAL;
	double f = ldexp(1.0, z - zv);
	cx *= f;
	cy *= f;
	zv = z;
}

static uint32_t m_per_px10(void)
{
	return (uint32_t)(156543.03 * 10.0 * cos(clat / 1e7 * M_PI / 180.0) / (double)(1u << zv));
}

// ---- Tiles --------------------------------------------------------------------------------------------------------
static void draw_scaled(const uint16_t *t, int sx, int sy, int f, int ox, int oy, int w, int h)
{
	// part of tile t from (ox, oy), w x h source pixels, magnified f times to the screen at (sx, sy)
	uint16_t *fb = hw_fb();
	for (int j = 0; j < h * f; j++) {
		int yy = sy + j;
		if (yy < MAP_Y || yy >= LCD_H)
			continue;
		const uint16_t *row = t + (oy + j / f) * 256 + ox;
		for (int i = 0; i < w * f; i++) {
			int xx = sx + i;
			if (xx >= 0 && xx < LCD_W)
				fb[yy * LCD_W + xx] = row[i / f];
		}
	}
}

static void draw_tiles(void)
{
	if (!tiles_ready()) {
		g_fill(0, MAP_Y, LCD_W, MAP_H, LAND);
		return;
	}
	int zt = zv > tiles_zmax() ? tiles_zmax() : zv;
	if (zt < tiles_zmin())
		zt = tiles_zmin();
	int f = 1 << (zv - zt > 0 ? zv - zt : 0);
	double scale = ldexp(1.0, zt - zv);		// tile-zoom pixels per view pixel
	double wx0 = cx * scale - (LCD_W / 2) * scale, wy0 = cy * scale - (MAP_H / 2) * scale;
	double wx1 = wx0 + LCD_W * scale, wy1 = wy0 + MAP_H * scale;
	if (zv < zt) {	// zoomed out past the pack: show what there is of the top level, shrunk is too slow; fill
		g_fill(0, MAP_Y, LCD_W, MAP_H, LAND);
		return;
	}
	uint32_t ntile = 1u << zt;
	for (int64_t ty = (int64_t)floor(wy0 / 256); ty <= (int64_t)floor(wy1 / 256); ty++) {
		for (int64_t tx = (int64_t)floor(wx0 / 256); tx <= (int64_t)floor(wx1 / 256); tx++) {
			int sx = (int)lround((tx * 256 - wx0) / scale), sy = MAP_Y + (int)lround((ty * 256 - wy0) / scale);
			int size = 256 * f;
			if (ty < 0 || ty >= ntile || tx < 0 || tx >= ntile) {
				g_fill(sx, sy, size, size, SEA);
				continue;
			}
			bool empty;
			const uint16_t *t = tiles_get((uint8_t)zt, (uint32_t)tx, (uint32_t)ty, &empty);
			bool aerial = tiles_layer() == TILES_AERIAL;
			if (!t && aerial && zt >= tiles_layer_zmin(TILES_TOPO) && zt <= tiles_layer_zmax(TILES_TOPO)) {
				// no photo here: the topo map, where there is one
				bool e2;
				t = tiles_get_from(TILES_TOPO, (uint8_t)zt, (uint32_t)tx, (uint32_t)ty, &e2);
			}
			if (!t) {
				g_fill(sx, sy, size, size, empty ? (aerial ? AERIAL_SEA : SEA) : LAND);
				continue;
			}
			if (f == 1) {
				g_clip(0, MAP_Y, LCD_W, MAP_H);
				g_blit(sx, sy, 256, 256, t, 256);
				g_noclip();
			} else {
				// only the part on the screen
				int ox = sx < 0 ? (-sx) / f : 0, oy = sy < MAP_Y ? (MAP_Y - sy) / f : 0;
				int w = 256 - ox, h = 256 - oy;
				if (w > LCD_W / f + 2)
					w = LCD_W / f + 2;
				if (h > MAP_H / f + 2)
					h = MAP_H / f + 2;
				draw_scaled(t, sx + ox * f, sy + oy * f, f, ox, oy, w, h);
			}
		}
	}
}

// ---- Overlays -----------------------------------------------------------------------------------------------------
typedef struct {
	int px, py;
	bool have;
	int n;
} track_ctx_t;

static bool track_pt(const nav_point_t *p, void *c)
{
	track_ctx_t *t = c;
	int x, y;
	to_screen(p->lat, p->lon, &x, &y);
	if (t->have && !p->seg_start && (abs(x - t->px) < 2000 && abs(y - t->py) < 2000))
		g_line_w(t->px, t->py, x, y, 3, RGB(200, 30, 140));
	t->px = x;
	t->py = y;
	t->have = true;
	t->n++;
	return true;
}

static bool wpt_pt(const nav_wpt_t *w, void *c)
{
	(void)c;
	int x, y;
	to_screen(w->lat, w->lon, &x, &y);
	if (x < -40 || x > LCD_W + 40 || y < MAP_Y - 20 || y > LCD_H + 20)
		return true;
	uint16_t col = w->symbol == NAV_SYM_TARGET || w->symbol == NAV_SYM_SHOT ? RGB(220, 20, 20) : RGB(20, 40, 160);
	g_fill(x - 3, y - 3, 7, 7, col);
	g_rect(x - 4, y - 4, 9, 9, RGB(255, 255, 255));
	g_text_plate(&F6, x + 6, y - 6, w->name, RGB(20, 20, 20), RGB(255, 255, 235));
	return true;
}

static bool aprs_pt(const nav_aprs_pt_t *p, void *c)
{
	(void)c;
	int x, y;
	to_screen(p->lat, p->lon, &x, &y);
	g_fcircle(x, y, 3, RGB(230, 120, 0));
	return true;
}

static void draw_me(const nav_view_t *v)
{
	if (!v->fix)
		return;
	int x, y;
	to_screen(v->pos.lat, v->pos.lon, &x, &y);
	uint16_t c = RGB(230, 30, 30);
	if (v->moving && v->pos.course != NAV_COURSE_NONE) {
		int a = v->pos.course;
		int s = nav_sin_q14(a), co = nav_cos_q14(a);
		int tx = x + 12 * s / 16384, ty = y - 12 * co / 16384;
		int lx = x + (-7 * co - 6 * s) / 16384, ly = y + (-7 * s + 6 * co) / 16384;
		int rx = x + (7 * co - 6 * s) / 16384, ry = y + (7 * s + 6 * co) / 16384;
		g_ftri(tx, ty, lx, ly, rx, ry, c);
	} else {
		g_circle(x, y, 7, c);
		g_circle(x, y, 8, RGB(255, 255, 255));
		g_fcircle(x, y, 3, c);
	}
}

static void draw_scale(void)
{
	uint32_t mpp10 = m_per_px10();
	static const uint32_t steps[] = { 10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000 };
	uint32_t m = steps[0];
	for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
		if (steps[i] * 10 / (mpp10 ? mpp10 : 1) <= 110)
			m = steps[i];
	int w = (int)(m * 10 / (mpp10 ? mpp10 : 1));
	int x = 8, y = LCD_H - 10;
	g_fill(x - 2, y - 13, w + 50, 18, RGB(255, 255, 255));
	g_fill(x, y, w, 3, RGB(0, 0, 0));
	g_vline(x, y - 4, 7, RGB(0, 0, 0));
	g_vline(x + w - 1, y - 4, 7, RGB(0, 0, 0));
	char b[16];
	fmt_dist(b, sizeof(b), m);
	g_text(&F6, x + w + 4, y - 9, b, RGB(0, 0, 0));
}

static void draw_info(const nav_view_t *v)
{
	char b[64], d[16], br[16];
	g_fill(0, MAP_Y, LCD_W, 14, RGB(255, 255, 255));
	if (panned) {
		int32_t lat, lon;
		world_to_ll(cx, cy, zv, &lat, &lon);
		if (v->fix) {
			fmt_dist(d, sizeof(d), nav_distance_m(v->pos.lat, v->pos.lon, lat, lon));
			fmt_bearing(br, sizeof(br), nav_bearing(v->pos.lat, v->pos.lon, lat, lon));
			snprintf(b, sizeof(b), "%s %s  ", d, br);
		} else {
			b[0] = 0;
		}
		char ll[32];
		fmt_latlon(ll, sizeof(ll), lat, lon);
		strncat(b, ll, sizeof(b) - strlen(b) - 1);
		g_text(&F6, 4, MAP_Y + 1, b, RGB(0, 0, 0));
		// crosshair
		int x = LCD_W / 2, y = MAP_Y + MAP_H / 2;
		g_hline(x - 12, y, 9, RGB(0, 0, 0));
		g_hline(x + 4, y, 9, RGB(0, 0, 0));
		g_vline(x, y - 12, 9, RGB(0, 0, 0));
		g_vline(x, y + 4, 9, RGB(0, 0, 0));
	} else if (!v->fix) {
		g_text(&F6, 4, MAP_Y + 1, G.present ? "Waiting for GPS fix" : "No GPS: pan with the trackball", RGB(0, 0, 0));
	} else if (v->target.kind != NAV_TARGET_NONE) {
		fmt_dist(d, sizeof(d), nav_distance_m(v->pos.lat, v->pos.lon, v->target.lat, v->target.lon));
		fmt_bearing(br, sizeof(br), nav_bearing(v->pos.lat, v->pos.lon, v->target.lat, v->target.lon));
		snprintf(b, sizeof(b), "To %s: %s %s", v->target.name, d, br);
		g_text(&F6, 4, MAP_Y + 1, b, RGB(0, 0, 0));
	} else {
		fmt_latlon(b, sizeof(b), v->pos.lat, v->pos.lon);
		g_text(&F6, 4, MAP_Y + 1, b, RGB(0, 0, 0));
	}
	snprintf(b, sizeof(b), "z%d", zv);
	g_text_r(&F6, LCD_W - 4, MAP_Y + 1, b, RGB(90, 90, 90));
	// north
	g_ftri(LCD_W - 14, MAP_Y + 20, LCD_W - 19, MAP_Y + 32, LCD_W - 9, MAP_Y + 32, RGB(200, 20, 20));
	g_text(&F6, LCD_W - 17, MAP_Y + 33, "N", RGB(0, 0, 0));
}

static void map_draw(screen_t *s)
{
	(void)s;
	nav_view_t v;
	app_lock();
	navigate_view(&v);
	app_unlock();
	if (!panned && v.fix)
		ll_to_world(v.pos.lat, v.pos.lon, zv, &cx, &cy);
	prep_proj();
	g_clip(0, MAP_Y, LCD_W, MAP_H);
	draw_tiles();
	g_clip(0, MAP_Y, LCD_W, MAP_H);
	app_lock();
	if (heard_mode) {
		navigate_aprs_each(app_time(), NAV_APRS_SHOW_S, aprs_pt, NULL);
		for (int i = 0; i < sta_count(); i++) {
			const station_t *st = sta_at(i);
			if (!st->pos)
				continue;
			int x, y;
			to_screen(st->lat, st->lon, &x, &y);
			g_fcircle(x, y, 5, RGB(230, 120, 0));
			g_text_plate(&F6, x + 7, y - 6, st->call, RGB(0, 0, 0), RGB(255, 236, 200));
		}
	} else {
		track_ctx_t tc = { 0, 0, false, 0 };
		navigate_track_each(20000, track_pt, &tc);
		navigate_wpt_each(wpt_pt, NULL);
		if (v.fix && v.target.kind != NAV_TARGET_NONE) {
			int x0, y0, x1, y1;
			to_screen(v.pos.lat, v.pos.lon, &x0, &y0);
			to_screen(v.target.lat, v.target.lon, &x1, &y1);
			g_dashed(x0, y0, x1, y1, 6, 4, RGB(20, 40, 160));
		}
	}
	app_unlock();
	draw_me(&v);
	draw_info(&v);
	draw_scale();
	if (tiles_layer() == TILES_AERIAL)	// LINZ's credit for its imagery, on a plate: grey on the photos is lost
		g_text_plate(&F5, LCD_W - 3 - g_textw(&F5, "Sourced from LINZ. CC BY 4.0"), LCD_H - 9,
			     "Sourced from LINZ. CC BY 4.0", RGB(240, 240, 240), RGB(40, 40, 40));
	else
		g_text_r(&F5, LCD_W - 3, LCD_H - 9, "LINZ CC BY 4.0", RGB(60, 60, 60));
	g_noclip();
	if (heard_mode)
		g_text_plate(&F8, LCD_W / 2 - 24, MAP_Y + 16, "Heard", RGB(255, 255, 255), RGB(200, 100, 0));
}

static void mark_here(void)
{
	char name[NAV_NAME_LEN + 1] = "";
	uint16_t n;
	app_lock();
	if (panned) {
		int32_t lat, lon;
		world_to_ll(cx, cy, zv, &lat, &lon);
		n = navigate_mark_at(lat, lon, name);
	} else {
		n = navigate_mark(name);
	}
	app_unlock();
	if (n)
		ui_toast("Waypoint %03u marked", n);
	else
		ui_toast(panned ? "Couldn't mark it" : "Needs a GPS fix");
}

// The topo maps or the aerial photos, remembered across restarts
static bool layer_loaded;

static void layer_load(void)
{
	uint8_t l;
	layer_loaded = true;
	if (hw_kv_get("maplayer", &l, 1))
		tiles_use(l);
}

bool map_toggle_layer(void)
{
	if (!layer_loaded)
		layer_load();
	int want = tiles_layer() == TILES_AERIAL ? TILES_TOPO : TILES_AERIAL;
	if (!tiles_use(want)) {
		ui_toast(want == TILES_AERIAL ? "No aerial photos on the card" : "No topo maps on the card");
		return false;
	}
	uint8_t l = (uint8_t)want;
	hw_kv_set("maplayer", &l, 1);
	ui_toast(want == TILES_AERIAL ? "Aerial photos" : "Topo map");
	ui_dirty();
	return true;
}

const char *map_layer_name(void)
{
	if (!layer_loaded)
		layer_load();
	return tiles_layer() == TILES_AERIAL ? "Aerial photos" : "Topo";
}

static bool map_key(screen_t *s, int k)
{
	(void)s;
	int step = 24;
	switch (k) {
	case K_UP: cy -= step; panned = true; return true;
	case K_DOWN: cy += step; panned = true; return true;
	case K_LEFT: cx -= step; panned = true; return true;
	case K_RIGHT: cx += step; panned = true; return true;
	case 'i': case 'I': set_zoom(zv + 1); return true;
	case 'o': case 'O': set_zoom(zv - 1); return true;
	case 'c': case 'C': case ' ': center_on_me(); return true;
	case K_OK: mark_here(); return true;
	case 'g': case 'G':
		if (panned) {
			int32_t lat, lon;
			world_to_ll(cx, cy, zv, &lat, &lon);
			app_lock();
			navigate_goto_point(lat, lon, "MAP");
			app_unlock();
			ui_toast("Going there");
		}
		return true;
	case 'h': case 'H':
		heard_mode = !heard_mode;
		return true;
	case 'a': case 'A':
		map_toggle_layer();
		return true;
	case K_MENU:
		scr_nav_menu();
		return true;
	default:
		return false;
	}
}

static void map_tick(screen_t *s)
{
	(void)s;
	static uint32_t serial;
	nav_view_t v;
	navigate_view(&v);
	if (v.serial != serial) {
		serial = v.serial;
		ui_dirty();
	}
}

void scr_map_open(bool heard)
{
	memset(&scr, 0, sizeof(scr));
	scr.title = heard ? "Heard map" : "Map";
	scr.draw = map_draw;
	scr.key = map_key;
	scr.tick = map_tick;
	heard_mode = heard;
	if (!layer_loaded)
		layer_load();
	if (!panned)
		center_on_me();
	ui_push(&scr);
}

bool map_ready(void) { return tiles_any(); }
const char *map_info(void) { return tiles_layer_info(TILES_TOPO); }
const char *map_aerial_info(void) { return tiles_layer_info(TILES_AERIAL); }
