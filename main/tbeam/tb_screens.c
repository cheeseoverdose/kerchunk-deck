// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The T-Beam's screens. Five pages in a row (Home, Map, Pointer, Messages, Stations): IO17 goes to the next, BOOT to
// the one before; holding IO17 does the page's own thing (Home: the menu; Map: the zoom; Pointer: go to; Messages
// and Stations: the whole list); holding BOOT goes back, and from a page to Home. Everything the T-Deck types is a
// pick from a list here, or a character at a time; the Wi-Fi page is the easy way to set things.
#include "tb_ui.h"
#include "tb_settings.h"
#include "tb_web.h"
#include "app.h"
#include "navigate/nav_geo.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

enum { PG_HOME, PG_MAP, PG_POINTER, PG_MSGS, PG_STATIONS, PG_N };

// ---- Small helpers ------------------------------------------------------------------------------------------------
static bool msg_copy(int i, msg_t *out)
{
	app_lock();
	const msg_t *m = msg_at(i);
	if (m)
		*out = *m;
	app_unlock();
	return m != NULL;
}

static bool sta_copy(int i, station_t *out)
{
	app_lock();
	const station_t *s = sta_at(i);
	if (s)
		*out = *s;
	app_unlock();
	return s != NULL;
}

static void view(nav_view_t *v)
{
	app_lock();
	navigate_view(v);
	app_unlock();
}

static void fmt_freq(char *b, int n, uint32_t hz)
{
	snprintf(b, (size_t)n, "%lu.%04lu", (unsigned long)(hz / 1000000), (unsigned long)(hz % 1000000 / 100));
}

// A distance in 6 characters at most, for the big font: "850m", "12.4km", "120km"
static void fmt_short_dist(char *b, int n, uint32_t m)
{
	if (m < 1000)
		snprintf(b, (size_t)n, "%lum", (unsigned long)m);
	else if (m < 100000)
		snprintf(b, (size_t)n, "%lu.%lukm", (unsigned long)(m / 1000), (unsigned long)(m % 1000 / 100));
	else
		snprintf(b, (size_t)n, "%lukm", (unsigned long)(m / 1000));
}

// How long ago, in a few characters: "now", "45s", "5m", "2h", "3d"
static void fmt_age(char *b, int n, uint32_t ms)
{
	uint32_t s = (hw_ms() - ms) / 1000u;
	if (s < 10)
		snprintf(b, (size_t)n, "now");
	else if (s < 60)
		snprintf(b, (size_t)n, "%lus", (unsigned long)s);
	else if (s < 3600)
		snprintf(b, (size_t)n, "%lum", (unsigned long)(s / 60));
	else if (s < 86400)
		snprintf(b, (size_t)n, "%luh", (unsigned long)(s / 3600));
	else
		snprintf(b, (size_t)n, "%lud", (unsigned long)(s / 86400));
}

// From where we are to a point: false without a fix
static bool from_here(int32_t lat, int32_t lon, uint32_t *dist, uint16_t *brg)
{
	nav_view_t v;
	view(&v);
	if (!v.fix)
		return false;
	*dist = nav_distance_m(v.pos.lat, v.pos.lon, lat, lon);
	*brg = nav_bearing(v.pos.lat, v.pos.lon, lat, lon);
	return true;
}

// Before anything goes out: a callsign, and the radio on
static bool need_call(void)
{
	if (!S.call[0]) {
		tb_toast("Set your callsign first (Menu > Radio)");
		return true;
	}
	if (!S.radio_on) {
		tb_toast("The radio is off (Menu > Radio)");
		return true;
	}
	return false;
}

// ---- Status bar ---------------------------------------------------------------------------------------------------
void tb_status_bar(const char *title)
{
	char b[16];
	int x = OLED_W;
	int pct = hw_battery_pct();
	if (pct >= 0)
		snprintf(b, sizeof(b), "%d%%", pct);
	else
		snprintf(b, sizeof(b), "USB");
	x -= o_text_r(&O5, x, 0, b, C_ON) + 3;
	if (G.present) {
		snprintf(b, sizeof(b), G.fix ? "G%u" : "G-", G.sats);
		x -= o_text_r(&O5, x, 0, b, C_ON) + 3;
	}
	int un = msg_unread();
	if (un) {
		snprintf(b, sizeof(b), "M%d", un);
		int w = o_textw(&O5, b);
		o_fill(x - w - 1, 0, w + 2, 8, C_ON);
		o_text_r(&O5, x, 0, b, C_OFF);
		x -= w + 4;
	}
	const char *rs = NULL;
	if (!S.radio_on)
		rs = "OFF";
	else if (R.state == RADIO_TX)
		rs = "TX";
	else if (!hw_rf_tx_ok())
		rs = "HOT";
	if (rs) {
		int w = o_textw(&O5, rs);
		o_fill(x - w - 1, 0, w + 2, 8, C_ON);
		o_text_r(&O5, x, 0, rs, C_OFF);
		x -= w + 4;
	}
	if (tb_web_on() && (!title || strncmp(title, "Wi-Fi", 5) != 0))
		x -= o_text_r(&O5, x, 0, "WiFi", C_ON) + 3;
	o_clip(0, 0, x - 1, 8);
	o_text(&O5, 0, 0, title ? title : "", C_ON);
	o_noclip();
	o_hline(0, 8, OLED_W, C_ON);
}

// Every page redraws twice a second (the clock, the GPS, the distance)
static void page_tick(tscreen_t *s)
{
	static int n;
	(void)s;
	if (++n & 1)
		tb_dirty();
}

static void hint(const char *s) { o_text(&O5, 0, 56, s, C_ON); }

// ---- Flows the pages and menus share ------------------------------------------------------------------------------
static char to_call[TL_CALL_LEN];
static const char *reply_items[TB_REPLIES + 1];

static void send_text(const char *text)
{
	if (need_call())
		return;
	if (!text[0])
		return;
	if (msg_send(to_call, text))
		tb_toast("Sending to %s", to_call);
	else
		tb_toast("Couldn't send that");
}

static void typed_done(const char *t, void *c)
{
	(void)c;
	char b[MSG_TEXT + 1];
	tb_clean_text(t, b, MSG_TEXT);
	send_text(b);
}

static void reply_done(int i, void *c)
{
	(void)c;
	int n = tb_reply_count();
	if (i < n) {
		char b[TB_REPLY_LEN + 1];
		app_lock();
		snprintf(b, sizeof(b), "%s", T.replies[i]);
		app_unlock();
		send_text(b);
	} else {
		tb_edit_text("Message", "", 60, TB_ED_TEXT, typed_done, NULL);
	}
}

// A reply to someone: the set replies, then typing one
static void reply_to(const char *call)
{
	if (need_call())
		return;
	snprintf(to_call, sizeof(to_call), "%s", call);
	int n = tb_reply_count();
	for (int i = 0; i < n; i++)
		reply_items[i] = T.replies[i];
	reply_items[n] = "Type a message...";
	static char title[TL_CALL_LEN + 4];
	snprintf(title, sizeof(title), "To %s", call);
	tb_pick(title, reply_items, n + 1, 0, reply_done, NULL);
}

// A new message: who to, from those heard and written to, or typed
#define CAND_MAX 24
static char cands[CAND_MAX][TL_CALL_LEN];
static const char *cand_items[CAND_MAX + 1];
static int ncand;

static void add_cand(const char *call)
{
	if (!call[0] || ncand >= CAND_MAX)
		return;
	for (int i = 0; i < ncand; i++)
		if (strcmp(cands[i], call) == 0)
			return;
	snprintf(cands[ncand], sizeof(cands[ncand]), "%s", call);
	ncand++;
}

static void call_typed(const char *t, void *c)
{
	(void)c;
	char base[8];
	if (!tb_clean_call(t, base)) {
		tb_toast("That isn't a callsign");
		return;
	}
	const char *d = strchr(t, '-');
	char call[TL_CALL_LEN];
	if (d && atoi(d + 1) > 0)
		snprintf(call, sizeof(call), "%s-%d", base, atoi(d + 1) & 15);
	else
		snprintf(call, sizeof(call), "%s", base);
	reply_to(call);
}

static void cand_done(int i, void *c)
{
	(void)c;
	if (i < ncand)
		reply_to(cands[i]);
	else
		tb_edit_text("To (callsign)", "", 9, TB_ED_TEXT, call_typed, NULL);
}

static void new_message(void)
{
	if (need_call())
		return;
	ncand = 0;
	station_t st;
	for (int i = 0; sta_copy(i, &st); i++)
		add_cand(st.call);
	msg_t m;
	for (int i = 0; msg_copy(i, &m); i++)
		add_cand(m.peer);
	for (int i = 0; i < ncand; i++)
		cand_items[i] = cands[i];
	cand_items[ncand] = "Type a callsign...";
	tb_pick("Message to", cand_items, ncand + 1, 0, cand_done, NULL);
}

static void mark_here(void)
{
	nav_view_t v;
	view(&v);
	if (!v.fix) {
		tb_toast("No GPS fix to mark");
		return;
	}
	uint16_t n = navigate_mark(NULL);
	if (n)
		tb_toast("Marked waypoint %03u", n);
	else
		tb_toast("Couldn't mark it (memory full?)");
}

static void go_point(int32_t lat, int32_t lon, const char *name)
{
	navigate_goto_point(lat, lon, name);
	tb_toast("Going to %s", name);
	tb_show_page(PG_POINTER);
}

// ---- Waypoints: a list nearest first (or newest first without a fix) -----------------------------------------------
typedef struct {
	uint16_t number;
	char name[NAV_NAME_LEN + 1];
	int32_t lat, lon;
	uint32_t dist;
} wp_t;
static EXT_BSS wp_t wps[NAV_WPT_MAX];
static int nwp;
static tlist_t wpl;
static int wp_sel;
static nav_view_t wpv;

static bool wp_collect(const nav_wpt_t *w, void *c)
{
	(void)c;
	if (nwp >= NAV_WPT_MAX)
		return false;
	wp_t *p = &wps[nwp++];
	p->number = w->number;
	snprintf(p->name, sizeof(p->name), "%s", w->name);
	p->lat = w->lat;
	p->lon = w->lon;
	p->dist = wpv.fix ? nav_distance_m(wpv.pos.lat, wpv.pos.lon, w->lat, w->lon) : UINT32_MAX - w->number;
	return true;
}

static int wp_cmp(const void *a, const void *b)
{
	const wp_t *x = a, *y = b;
	return x->dist < y->dist ? -1 : (x->dist > y->dist ? 1 : 0);
}

static void wp_enter(tscreen_t *s)
{
	(void)s;
	view(&wpv);
	nwp = 0;
	navigate_wpt_each(wp_collect, NULL);
	qsort(wps, (size_t)nwp, sizeof(wps[0]), wp_cmp);
}

static int wp_count(void *c) { (void)c; return nwp; }
static void wp_row(void *c, int i, trow_t *r)
{
	(void)c;
	snprintf(r->label, sizeof(r->label), "%s", wps[i].name);
	if (wpv.fix)
		fmt_dist(r->value, sizeof(r->value), wps[i].dist);
}

static void wp_delete(void *c)
{
	(void)c;
	navigate_wpt_delete(wps[wp_sel].number);
	tb_toast("Deleted %s", wps[wp_sel].name);
}

static const char *const wp_acts[] = { "Go to", "Delete" };
static void wp_do(int a, void *c)
{
	(void)c;
	if (a == 0) {
		if (navigate_goto_wpt(wps[wp_sel].number)) {
			tb_toast("Going to %s", wps[wp_sel].name);
			tb_show_page(PG_POINTER);
		} else {
			tb_toast("It's gone");
		}
	} else {
		tb_confirm("Delete this waypoint?", "Delete", wp_delete, NULL);
	}
}

static void wp_act(void *c, int i)
{
	(void)c;
	wp_sel = i;
	tb_pick(wps[i].name, wp_acts, 2, 0, wp_do, NULL);
}

static void waypoints_open(void)
{
	tlist_init(&wpl, "Waypoints", wp_count, wp_row, wp_act, NULL);
	wpl.s.enter = wp_enter;
	tlist_open(&wpl);
}

// ---- Stations heard -----------------------------------------------------------------------------------------------
static tlist_t stl;
static station_t st_cur;

static int st_count(void *c) { (void)c; return sta_count(); }
static void st_row(void *c, int i, trow_t *r)
{
	(void)c;
	station_t st;
	if (!sta_copy(i, &st))
		return;
	snprintf(r->label, sizeof(r->label), "%s", st.call);
	uint32_t d;
	uint16_t b;
	if (st.pos && from_here(st.lat, st.lon, &d, &b))
		fmt_dist(r->value, sizeof(r->value), d);
	else
		fmt_age(r->value, sizeof(r->value), st.ms);
}

static void st_details(void)
{
	static char t[400];
	char age[24], ll[40];
	app_fmt_ago(st_cur.ms, age, sizeof(age));
	int o = snprintf(t, sizeof(t), "Heard %s at %d dBm.\n", age, st_cur.rssi);
	o += snprintf(t + o, sizeof(t) - (size_t)o, "%s.\n",
		      st_cur.top == TL_L_SHARED ? "A DM-32UV (shared level only)" : "A LoRa radio");
	if (st_cur.pos) {
		fmt_latlon(ll, sizeof(ll), st_cur.lat, st_cur.lon);
		o += snprintf(t + o, sizeof(t) - (size_t)o, "%s\n", ll);
		uint32_t d;
		uint16_t b;
		if (from_here(st_cur.lat, st_cur.lon, &d, &b)) {
			char ds[16], bs[16];
			fmt_dist(ds, sizeof(ds), d);
			fmt_bearing(bs, sizeof(bs), b);
			o += snprintf(t + o, sizeof(t) - (size_t)o, "%s away, %s\n", ds, bs);
		}
	}
	if (st_cur.wx)
		o += snprintf(t + o, sizeof(t) - (size_t)o, "Weather: %d.%d C, %u%%, %u hPa\n", st_cur.temp_c10 / 10,
			      abs(st_cur.temp_c10 % 10), st_cur.rh10 / 10, st_cur.baro_hpa10 / 10);
	if (st_cur.comment[0])
		snprintf(t + o, sizeof(t) - (size_t)o, "\"%s\"", st_cur.comment);
	tb_info(st_cur.call, t);
}

static const char *const st_acts[] = { "Go to", "Message", "Details" };
static void st_do(int a, void *c)
{
	(void)c;
	if (a == 0) {
		if (!st_cur.pos) {
			tb_toast("It hasn't sent where it is");
			return;
		}
		go_point(st_cur.lat, st_cur.lon, st_cur.call);
	} else if (a == 1) {
		reply_to(st_cur.call);
	} else {
		st_details();
	}
}

static void st_act(void *c, int i)
{
	(void)c;
	if (!sta_copy(i, &st_cur))
		return;
	tb_pick(st_cur.call, st_acts, 3, 0, st_do, NULL);
}

static void stations_open(void)
{
	tlist_init(&stl, "Stations heard", st_count, st_row, st_act, NULL);
	tlist_open(&stl);
}

// ---- Messages -----------------------------------------------------------------------------------------------------
static tlist_t mgl;
static msg_t m_cur;
static tscreen_t mview;
static int mview_skip, mview_lines;

static void mark_read(const msg_t *m)
{
	if ((m->flags & MSG_IN) && !(m->flags & MSG_READ)) {
		app_lock();
		msg_mark_read(m->peer);
		app_unlock();
	}
}

static void mview_draw(tscreen_t *s)
{
	(void)s;
	char age[16];
	fmt_age(age, sizeof(age), m_cur.ms);
	o_printf(&O5, 0, TB_BODY_Y, C_ON, "%s %s", (m_cur.flags & MSG_IN) ? "From" : "To", m_cur.peer);
	o_text_r(&O5, OLED_W, TB_BODY_Y, age, C_ON);
	o_hline(0, TB_BODY_Y + 9, OLED_W, C_ON);
	mview_lines = o_wrap(&O5, 0, TB_BODY_Y + 11, OLED_W - 3, mview_skip, 4, m_cur.text, C_ON);
	const char *st = (m_cur.flags & MSG_IN) ? "Hold IO17: reply"
			 : (m_cur.flags & MSG_ACKED) ? "Delivered"
			 : (m_cur.flags & (MSG_FAILED | MSG_REJ)) ? "Not delivered"
			 : "Sending...";
	o_text(&O5, 0, 56, st, C_ON);
}

static bool mview_key(tscreen_t *s, int k)
{
	(void)s;
	if (k == K_NEXT) {
		if (mview_skip + 4 < mview_lines)
			mview_skip++;
		return true;
	}
	if (k == K_PREV) {
		if (mview_skip)
			mview_skip--;
		return true;
	}
	if (k == K_OK) {
		reply_to(m_cur.peer);
		return true;
	}
	return false;
}

static void mview_open(void)
{
	memset(&mview, 0, sizeof(mview));
	mview.title = "Message";
	mview.draw = mview_draw;
	mview.key = mview_key;
	mview_skip = 0;
	mark_read(&m_cur);
	tb_push(&mview);
}

static void del_all(void *c)
{
	(void)c;
	app_lock();
	msg_delete_all();
	app_unlock();
	tb_toast("Messages deleted");
}

static int mg_count(void *c) { (void)c; return msg_count() + 2; }
static void mg_row(void *c, int i, trow_t *r)
{
	(void)c;
	int n = msg_count();
	if (i == 0) {
		snprintf(r->label, sizeof(r->label), "New message");
		return;
	}
	if (i == n + 1) {
		snprintf(r->label, sizeof(r->label), "Delete all");
		return;
	}
	msg_t m;
	if (!msg_copy(i - 1, &m))
		return;
	bool unread = (m.flags & MSG_IN) && !(m.flags & MSG_READ);
	snprintf(r->label, sizeof(r->label), "%s%s %s", unread ? "*" : ((m.flags & MSG_IN) ? "" : ">"), m.peer, m.text);
	fmt_age(r->value, sizeof(r->value), m.ms);
}

static void mg_act(void *c, int i)
{
	(void)c;
	int n = msg_count();
	if (i == 0)
		new_message();
	else if (i == n + 1)
		tb_confirm("Delete every message?", "Delete all", del_all, NULL);
	else if (msg_copy(i - 1, &m_cur))
		mview_open();
}

static void messages_open(void)
{
	tlist_init(&mgl, "Messages", mg_count, mg_row, mg_act, NULL);
	tlist_open(&mgl);
	mgl.s.sel = msg_count() ? 1 : 0;	// on the newest
}

// ---- Page: Home ---------------------------------------------------------------------------------------------------
static void menu_open(void);

static void home_draw(tscreen_t *s)
{
	(void)s;
	char call[TL_CALL_LEN], b[32], f[16];
	app_mycall(call);
	o_text(&O8, 0, TB_BODY_Y + 1, call[0] ? call : "NO CALL", C_ON);
	char t[8];
	app_fmt_time(app_time(), t, sizeof(t));
	o_text_r(&O5, OLED_W, TB_BODY_Y + 1, t, C_ON);
	fmt_freq(f, sizeof(f), S.freq_hz);
	o_printf(&O5, 0, 29, C_ON, "%s MHz", f);
	snprintf(b, sizeof(b), "%d dBm", S.power_dbm);
	o_text_r(&O5, OLED_W, 29, b, C_ON);
	if (!G.present)
		snprintf(b, sizeof(b), "No GPS");
	else if (!G.fix)
		snprintf(b, sizeof(b), "GPS: looking, %u sats", G.sats);
	else {
		nav_view_t v;
		view(&v);
		if (v.pos.alt_m != NAV_ALT_NONE)
			snprintf(b, sizeof(b), "GPS: %u sats, %d m", G.sats, v.pos.alt_m);
		else
			snprintf(b, sizeof(b), "GPS: %u sats", G.sats);
	}
	o_text(&O5, 0, 38, b, C_ON);
	station_t st;
	if (sta_copy(0, &st)) {
		char age[8];
		fmt_age(age, sizeof(age), st.ms);
		snprintf(b, sizeof(b), "Heard %s %s", st.call, age);
	} else {
		snprintf(b, sizeof(b), "Nothing heard yet");
	}
	o_text(&O5, 0, 47, b, C_ON);
	int un = msg_unread();
	if (un) {
		snprintf(b, sizeof(b), " %d new message%s ", un, un == 1 ? "" : "s");
		o_fill(0, 55, o_textw(&O5, b), 9, C_ON);
		o_text(&O5, 0, 56, b, C_OFF);
	} else if (!S.call[0]) {
		hint("Set your callsign: menu");
	} else {
		hint("Hold IO17 for the menu");
	}
}

static bool home_key(tscreen_t *s, int k)
{
	(void)s;
	if (k == K_OK) {
		menu_open();
		return true;
	}
	return false;
}

static tscreen_t pg_home = { .title = "Kerchunk", .draw = home_draw, .key = home_key, .tick = page_tick };

// ---- Page: Map (breadcrumbs) --------------------------------------------------------------------------------------
// North up: the track, waypoints, the way to the target, stations heard. Auto fits the whole track, where the radio is
// and the target onto the screen; holding IO17 steps through fixed scales round where the radio is, then back to auto
#define MAP_PTS 1500
#define MAP_CX (OLED_W / 2)
#define MAP_CY (TB_BAR + (OLED_H - TB_BAR) / 2)
static const uint32_t map_scales[] = { 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000 };	// meters across
#define MAP_NSCALE ((int)(sizeof(map_scales) / sizeof(map_scales[0])))
static int map_zoom = -1;	// -1 auto, else a map_scales row
static EXT_BSS struct {
	int32_t e, n;		// decimeters east and north of where the radio is (mclat, mclon)
	bool seg;		// the first point after a gap: no line to the older one
} mp[MAP_PTS];
static int mpn;
static int32_t mclat, mclon;	// where the radio is (or the newest track point without a fix)
static int32_t moe, mon;	// the middle of the screen, decimeters from there
static uint32_t mscale;		// the scale drawn: meters across

static bool map_newest(const nav_point_t *p, void *c)
{
	nav_point_t *o = c;
	*o = *p;
	return false;
}

static bool map_collect(const nav_point_t *p, void *c)
{
	(void)c;
	if (mpn >= MAP_PTS)
		return false;
	nav_offset_dm(mclat, mclon, p->lat, p->lon, &mp[mpn].e, &mp[mpn].n);
	mp[mpn].seg = p->seg_start;
	mpn++;
	return true;
}

static void map_px(int32_t e, int32_t n, int *x, int *y)
{
	int64_t div = (int64_t)mscale * 10;
	*x = MAP_CX + (int)(((int64_t)e - moe) * OLED_W / div);
	*y = MAP_CY - (int)(((int64_t)n - mon) * OLED_W / div);
}

static void map_ll(int32_t lat, int32_t lon, int *x, int *y)
{
	int32_t e, n;
	nav_offset_dm(mclat, mclon, lat, lon, &e, &n);
	map_px(e, n, x, y);
}

typedef struct {
	uint16_t target;	// the waypoint gone to, 0 none
} map_wctx_t;

static void diamond(int x, int y)
{
	o_ftri(x, y - 3, x + 3, y, x - 3, y, C_ON);
	o_ftri(x - 3, y, x + 3, y, x, y + 3, C_ON);
}

static bool map_wpt(const nav_wpt_t *w, void *c)
{
	map_wctx_t *m = c;
	int x, y;
	map_ll(w->lat, w->lon, &x, &y);
	if (x < -3 || x > OLED_W + 3 || y < TB_BAR - 3 || y > OLED_H + 3)
		return true;
	if (w->number == m->target)
		diamond(x, y);
	else
		o_rect(x - 1, y - 1, 3, 3, C_ON);
	return true;
}

static void map_draw(tscreen_t *s)
{
	(void)s;
	nav_view_t v;
	view(&v);
	bool have = false;
	if (v.fix) {
		mclat = v.pos.lat;
		mclon = v.pos.lon;
		have = true;
	} else {
		nav_point_t p;
		if (navigate_track_each(1, map_newest, &p) == 1) {
			mclat = p.lat;
			mclon = p.lon;
			have = true;
		}
	}
	if (!have) {
		o_text_c(&O5, MAP_CX, 24, "Waiting for GPS", C_ON);
		o_text_c(&O5, MAP_CX, 36, "Your track shows", C_ON);
		o_text_c(&O5, MAP_CX, 45, "here as you go", C_ON);
		return;
	}
	mpn = 0;
	navigate_track_each(MAP_PTS, map_collect, NULL);
	bool target = v.target.kind != NAV_TARGET_NONE;
	int32_t te = 0, tn = 0;
	if (target)
		nav_offset_dm(mclat, mclon, v.target.lat, v.target.lon, &te, &tn);
	if (map_zoom < 0) {
		// the box round everything, its middle in the middle, the closest scale it fits at with 3 pixels spare
		int32_t e0 = 0, e1 = 0, n0 = 0, n1 = 0;
		for (int i = 0; i < mpn; i++) {
			e0 = mp[i].e < e0 ? mp[i].e : e0;
			e1 = mp[i].e > e1 ? mp[i].e : e1;
			n0 = mp[i].n < n0 ? mp[i].n : n0;
			n1 = mp[i].n > n1 ? mp[i].n : n1;
		}
		if (target) {
			e0 = te < e0 ? te : e0;
			e1 = te > e1 ? te : e1;
			n0 = tn < n0 ? tn : n0;
			n1 = tn > n1 ? tn : n1;
		}
		moe = (int32_t)(((int64_t)e0 + e1) / 2);
		mon = (int32_t)(((int64_t)n0 + n1) / 2);
		int64_t a = ((int64_t)e1 - e0) / (OLED_W - 6), b = ((int64_t)n1 - n0) / (OLED_H - TB_BAR - 6);
		int64_t need = a > b ? a : b;	// decimeters a pixel
		uint32_t across = (uint32_t)((need + 1) * OLED_W / 10);
		mscale = map_scales[MAP_NSCALE - 1];
		for (int i = 0; i < MAP_NSCALE; i++)
			if (map_scales[i] >= across) {
				mscale = map_scales[i];
				break;
			}
	} else {
		moe = mon = 0;
		mscale = map_scales[map_zoom];
	}
	// the track, newest first
	int px = 0, py = 0;
	for (int i = 0; i < mpn; i++) {
		int x, y;
		map_px(mp[i].e, mp[i].n, &x, &y);
		if (i > 0 && !mp[i - 1].seg)
			o_line(px, py, x, y, C_ON);
		else
			o_px(x, y, C_ON);
		px = x;
		py = y;
	}
	map_wctx_t wc = { .target = v.target.kind == NAV_TARGET_WPT ? v.target.number : 0 };
	navigate_wpt_each(map_wpt, &wc);
	int mx, my;
	map_px(0, 0, &mx, &my);
	if (target) {
		int x, y;
		map_px(te, tn, &x, &y);
		o_dotted(mx, my, x, y, C_ON);
		if (v.target.kind != NAV_TARGET_WPT)
			diamond(x, y);
	}
	station_t st;
	for (int i = 0; sta_copy(i, &st); i++) {
		if (!st.pos)
			continue;
		int x, y;
		map_ll(st.lat, st.lon, &x, &y);
		o_px(x - 1, y - 1, C_ON);
		o_px(x + 1, y - 1, C_ON);
		o_px(x, y, C_ON);
		o_px(x - 1, y + 1, C_ON);
		o_px(x + 1, y + 1, C_ON);
	}
	// where the radio is: an arrow along the way it moves, a ring standing still
	if (v.fix && v.moving && v.pos.course != NAV_COURSE_NONE) {
		int c = v.pos.course, sn = nav_sin_q14(c), cs = nav_cos_q14(c);
		int sl = nav_sin_q14(c + 140), cl = nav_cos_q14(c + 140), sr = nav_sin_q14(c - 140), cr = nav_cos_q14(c - 140);
		o_ftri(mx + 6 * sn / 16384, my - 6 * cs / 16384, mx + 4 * sl / 16384, my - 4 * cl / 16384,
		       mx + 4 * sr / 16384, my - 4 * cr / 16384, C_ON);
	} else {
		o_fill(mx - 3, my - 3, 7, 7, C_OFF);
		o_circle(mx, my, 3, C_ON);
		o_px(mx, my, C_ON);
	}
	// the scale: a bar a quarter of the way across, bottom left, on a dark plate
	char b[20];
	fmt_dist(b, sizeof(b), mscale / 4);
	if (map_zoom < 0)
		strncat(b, " auto", sizeof(b) - strlen(b) - 1);
	int w = o_textw(&O5, b);
	o_fill(0, OLED_H - 12, (w > OLED_W / 4 ? w : OLED_W / 4) + 3, 12, C_OFF);
	o_text(&O5, 1, OLED_H - 12, b, C_ON);
	o_hline(1, OLED_H - 2, OLED_W / 4, C_ON);
	o_vline(1, OLED_H - 4, 3, C_ON);
	o_vline(OLED_W / 4, OLED_H - 4, 3, C_ON);
	o_fill(OLED_W - 8, TB_BAR + 1, 8, 9, C_OFF);
	o_text(&O5, OLED_W - 6, TB_BAR + 1, "N", C_ON);
	if (!v.fix) {
		o_fill(0, TB_BAR + 1, 31, 9, C_OFF);
		o_text(&O5, 1, TB_BAR + 1, "No fix", C_ON);
	}
}

static bool map_key(tscreen_t *s, int k)
{
	(void)s;
	if (k != K_OK)
		return false;
	map_zoom = map_zoom + 1 >= MAP_NSCALE ? -1 : map_zoom + 1;
	char b[20];
	if (map_zoom < 0) {
		tb_toast("Zoom: auto");
	} else {
		fmt_dist(b, sizeof(b), map_scales[map_zoom]);
		tb_toast("Zoom: %s across", b);
	}
	return true;
}

static tscreen_t pg_map = { .title = "Map", .draw = map_draw, .key = map_key, .tick = page_tick };

// ---- Go to --------------------------------------------------------------------------------------------------------
static tlist_t gol;
enum { GO_START, GO_TRACBACK, GO_WPT, GO_STATION, GO_STOP, GO_N };

static int go_count(void *c) { (void)c; return GO_N; }
static void go_row(void *c, int i, trow_t *r)
{
	(void)c;
	static const char *const n[GO_N] = { "Back to start", "TracBack", "A waypoint", "A station heard", "Stop going" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	if (i == GO_STOP) {
		nav_view_t v;
		view(&v);
		if (v.target.kind == NAV_TARGET_NONE)
			r->flags = TROW_DIM;
	}
}

static void go_act(void *c, int i)
{
	(void)c;
	nav_point_t p;
	switch (i) {
	case GO_START:
		if (navigate_track_oldest(&p))
			go_point(p.lat, p.lon, "START");
		else
			tb_toast("No track yet");
		break;
	case GO_TRACBACK:
		if (navigate_tracback()) {
			tb_toast("Back along the track");
			tb_show_page(PG_POINTER);
		} else {
			tb_toast("Needs a fix and a track");
		}
		break;
	case GO_WPT: waypoints_open(); break;
	case GO_STATION: stations_open(); break;
	case GO_STOP:
		navigate_stop();
		tb_toast("Not going anywhere now");
		tb_pop();
		break;
	}
}

static void goto_open(void)
{
	tlist_init(&gol, "Go to", go_count, go_row, go_act, NULL);
	tlist_open(&gol);
}

// ---- Page: Pointer ------------------------------------------------------------------------------------------------
static void hm(char *b, size_t n, uint32_t s) { snprintf(b, n, "%lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60)); }

static void sun_line(const nav_view_t *v, char *b, size_t n)
{
	uint32_t now = app_time(), rise, set;
	b[0] = 0;
	if (!v->fix || !now)
		return;
	int r = nav_sun_times(now, v->pos.lat, v->pos.lon, &rise, &set);
	if (r == NAV_SUN_UP) {
		snprintf(b, n, "The sun stays up today");
		return;
	}
	if (r != NAV_SUN_OK)
		return;
	char t[8];
	if (now < rise) {
		app_fmt_time(rise, t, sizeof(t));
		snprintf(b, n, "Sunrise %s", t);
	} else if (now < set) {
		app_fmt_time(set, t, sizeof(t));
		uint32_t left = set - now;
		snprintf(b, n, "Sunset %s, %lu:%02lu to go", t, (unsigned long)(left / 3600), (unsigned long)(left / 60 % 60));
	} else {
		app_fmt_time(set, t, sizeof(t));
		snprintf(b, n, "Sunset was %s", t);
	}
}

static void ptr_draw(tscreen_t *s)
{
	(void)s;
	nav_view_t v;
	view(&v);
	char b[32];
	if (v.target.kind == NAV_TARGET_NONE) {
		o_text_c(&O5, OLED_W / 2, TB_BODY_Y + 1, "Not going anywhere", C_ON);
		fmt_dist(b, sizeof(b), v.trip.odo_m);
		o_printf(&O5, 0, 21, C_ON, "Moved %s", b);
		hm(b, sizeof(b), v.trip.moving_s);
		o_printf(&O5, 0, 30, C_ON, "Moving %s, max %u km/h", b, v.trip.max_kmh);
		o_printf(&O5, 0, 39, C_ON, "Up %lu m, down %lu m", (unsigned long)v.trip.ascent_m, (unsigned long)v.trip.descent_m);
		sun_line(&v, b, sizeof(b));
		o_text(&O5, 0, 48, b, C_ON);
		hint("Hold IO17: go to");
		return;
	}
	char name[16];
	snprintf(name, sizeof(name), "%s", v.target.name);
	o_text(&O5, 52, TB_BODY_Y + 1, name, C_ON);
	const int cx = 24, cy = 37, r = 22;
	o_circle(cx, cy, r, C_ON);
	if (!v.fix) {
		o_text_c(&O5, cx, cy - 4, "GPS?", C_ON);
		o_text(&O5, 52, 30, "Waiting for", C_ON);
		o_text(&O5, 52, 39, "a GPS fix", C_ON);
		return;
	}
	uint32_t d = nav_distance_m(v.pos.lat, v.pos.lon, v.target.lat, v.target.lon);
	uint16_t brg = nav_bearing(v.pos.lat, v.pos.lon, v.target.lat, v.target.lon);
	bool relative = v.moving && v.pos.course != NAV_COURSE_NONE;
	int rel = relative ? (brg - v.pos.course + 360) % 360 : brg;
	int sn = nav_sin_q14(rel), cs = nav_cos_q14(rel);
	int tx = cx + (r - 3) * sn / 16384, ty = cy - (r - 3) * cs / 16384;
	int bx = cx - (r - 8) * sn / 16384, by = cy + (r - 8) * cs / 16384;
	int pxo = 7 * cs / 16384, pyo = 7 * sn / 16384;
	o_ftri(tx, ty, bx + pxo, by + pyo, bx - pxo, by - pyo, C_ON);
	if (!relative)
		o_text(&O5, cx - 2, cy - r + 2, "N", C_INV);
	fmt_short_dist(b, sizeof(b), d);
	o_text(&O12, 52, 20, b, C_ON);
	fmt_bearing(b, sizeof(b), brg);
	o_text(&O5, 52, 46, b, C_ON);
	o_text_r(&O5, OLED_W, 46, relative ? "walking" : "from N", C_ON);
	if (d < 20) {
		o_text(&O5, 52, 55, "Arrived", C_ON);
	} else if (v.pos.speed_kmh != NAV_SPEED_NONE && v.pos.speed_kmh > 0 && v.moving) {
		uint32_t mins = d * 60u / (v.pos.speed_kmh * 1000u);
		o_printf(&O5, 52, 55, C_ON, "%u km/h %lu min", v.pos.speed_kmh, (unsigned long)mins);
	} else if (v.target.rest_m && v.target.rest_m != NAV_REST_UNKNOWN) {
		fmt_dist(b, sizeof(b), v.target.rest_m);
		o_printf(&O5, 52, 55, C_ON, "+%s more", b);
	}
}

static bool ptr_key(tscreen_t *s, int k)
{
	(void)s;
	if (k == K_OK) {
		goto_open();
		return true;
	}
	return false;
}

static tscreen_t pg_ptr = { .title = "Pointer", .draw = ptr_draw, .key = ptr_key, .tick = page_tick };

// ---- Page: Messages -----------------------------------------------------------------------------------------------
static void msgp_enter(tscreen_t *s)
{
	(void)s;
	msg_t m;
	if (msg_copy(0, &m))
		mark_read(&m);	// the newest is on the page: read
}

static void msgp_draw(tscreen_t *s)
{
	(void)s;
	msg_t m;
	if (!msg_copy(0, &m)) {
		o_text_c(&O5, OLED_W / 2, 24, "No messages", C_ON);
		hint("Hold IO17: new message");
		return;
	}
	if ((m.flags & MSG_IN) && !(m.flags & MSG_READ))
		mark_read(&m);
	char age[8];
	fmt_age(age, sizeof(age), m.ms);
	o_printf(&O5, 0, TB_BODY_Y, C_ON, "%s %s", (m.flags & MSG_IN) ? "From" : "To", m.peer);
	o_text_r(&O5, OLED_W, TB_BODY_Y, age, C_ON);
	o_hline(0, TB_BODY_Y + 9, OLED_W, C_ON);
	o_wrap(&O5, 0, TB_BODY_Y + 11, OLED_W, 0, 4, m.text, C_ON);
	if (m.flags & MSG_IN)
		hint("Hold IO17: all, reply");
	else
		hint((m.flags & MSG_ACKED) ? "Delivered" : (m.flags & (MSG_FAILED | MSG_REJ)) ? "Not delivered" : "Sending...");
}

static bool msgp_key(tscreen_t *s, int k)
{
	(void)s;
	if (k == K_OK) {
		messages_open();
		return true;
	}
	return false;
}

static tscreen_t pg_msgs = { .title = "Messages", .enter = msgp_enter, .draw = msgp_draw, .key = msgp_key, .tick = page_tick };

// ---- Page: Stations -----------------------------------------------------------------------------------------------
static void stp_draw(tscreen_t *s)
{
	(void)s;
	station_t st;
	if (!sta_copy(0, &st)) {
		o_text_c(&O5, OLED_W / 2, 20, "Nothing heard yet", C_ON);
		o_text_c(&O5, OLED_W / 2, 32, "Stations show here", C_ON);
		o_text_c(&O5, OLED_W / 2, 41, "when they're heard", C_ON);
		return;
	}
	o_text(&O8, 0, TB_BODY_Y + 1, st.call, C_ON);
	char b[32], age[24];
	uint32_t d;
	uint16_t brg;
	if (st.pos && from_here(st.lat, st.lon, &d, &brg)) {
		char ds[16], bs[12];
		fmt_dist(ds, sizeof(ds), d);
		fmt_bearing(bs, sizeof(bs), brg);
		snprintf(b, sizeof(b), "%s, %s", ds, bs);
	} else {
		snprintf(b, sizeof(b), st.pos ? "Where it is: no fix here" : "Sent no position");
	}
	o_text(&O5, 0, 29, b, C_ON);
	app_fmt_ago(st.ms, age, sizeof(age));
	o_printf(&O5, 0, 38, C_ON, "Heard %s", age);
	o_printf(&O5, 0, 47, C_ON, "%s, %d dBm", st.top == TL_L_SHARED ? "DM-32UV" : "LoRa", st.rssi);
	int n = sta_count();
	snprintf(b, sizeof(b), "%d heard. Hold IO17: all", n);
	hint(b);
}

static bool stp_key(tscreen_t *s, int k)
{
	(void)s;
	if (k == K_OK) {
		stations_open();
		return true;
	}
	return false;
}

static tscreen_t pg_sta = { .title = "Stations", .draw = stp_draw, .key = stp_key, .tick = page_tick };

// ---- Radio settings -----------------------------------------------------------------------------------------------
static tlist_t rl;
enum { R_ON, R_CALL, R_SSID, R_FREQ, R_POWER, R_CALLING, R_TOP, R_BEACON, R_BTEXT, R_TRIM, R_PEERS, R_STATE, R_N };
static const char *top_names[TL_LADDER_LEN];
static const char *const calling_names[] = { "Shared (DM-32UVs)", "LoRa SF7 (far)" };

static int rl_count(void *c) { (void)c; return R_N; }
static void rl_row(void *c, int i, trow_t *r)
{
	(void)c;
	static const char *const n[R_N] = { "Radio", "Callsign", "SSID", "Frequency", "Power", "Calling",
					    "Fastest", "Beacon", "Beacon text", "Trim", "Stations, levels", "State" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	switch (i) {
	case R_ON: snprintf(r->value, sizeof(r->value), "%s", S.radio_on ? "On" : "Off"); break;
	case R_CALL: snprintf(r->value, sizeof(r->value), "%s", S.call[0] ? S.call : "not set"); break;
	case R_SSID: snprintf(r->value, sizeof(r->value), "%u", S.ssid); break;
	case R_FREQ: fmt_freq(r->value, sizeof(r->value), S.freq_hz); break;
	case R_POWER: snprintf(r->value, sizeof(r->value), "%d dBm", S.power_dbm); break;
	case R_CALLING: snprintf(r->value, sizeof(r->value), "%s", S.calling == TL_L_SHARED ? "Shared" : "LoRa SF7"); break;
	case R_TOP: snprintf(r->value, sizeof(r->value), "%s", tl_levels[S.top].name); break;
	case R_BEACON:
		if (S.beacon_min)
			snprintf(r->value, sizeof(r->value), "%u min", S.beacon_min);
		else
			snprintf(r->value, sizeof(r->value), "Off");
		break;
	case R_BTEXT: snprintf(r->value, sizeof(r->value), "%.8s", S.beacon_text); break;
	case R_TRIM: snprintf(r->value, sizeof(r->value), "%+d.%02d", S.trim_cppm / 100, abs(S.trim_cppm % 100)); break;
	case R_STATE:
		snprintf(r->value, sizeof(r->value), "%.10s",
			 !R.present ? "no radio" : (!S.radio_on ? "off" : (R.state == RADIO_TX ? "sending" : "listening")));
		break;
	default: break;
	}
}

static void e_call(const char *t, void *c) { (void)c; if (!tb_set_call(t)) tb_toast("A callsign is 3 to 6 letters and digits"); }
static void e_ssid(int32_t v, void *c) { (void)c; tb_set_ssid((int)v); }
static void e_freq(int32_t v, void *c) { (void)c; if (!tb_set_freq((uint32_t)v * 100u)) tb_toast("430 to 440 MHz"); }
static void e_power(int i, void *c) { (void)c; tb_set_power(tb_powers[i]); }
static void e_calling(int i, void *c) { (void)c; tb_set_calling(i == 0); }
static void e_top(int i, void *c) { (void)c; tb_set_top(tl_ladder[i]); }
static void e_beacon(int i, void *c) { (void)c; tb_set_beacon(tb_beacon_mins[i]); }
static void e_btext(const char *t, void *c) { (void)c; tb_set_beacon_text(t); }
static void e_trim(int32_t v, void *c) { (void)c; tb_set_trim((int)v); }

static void peers_info(void)
{
	static char t[600];
	int o = snprintf(t, sizeof(t), "The level each station last asked for:\n");
	int n = 0;
	app_lock();
	for (unsigned i = 0; i < TL_MAX_PEERS && o < 540; i++) {
		const tl_peer_t *p = &LINK.peers[i];
		if (!p->used || !p->heard_ms)
			continue;
		o += snprintf(t + o, sizeof(t) - (size_t)o, "%s: %s, top %s, %d dBm\n", p->call, tl_levels[p->level].name,
			      tl_levels[p->top].name, p->rssi);
		n++;
	}
	app_unlock();
	if (!n)
		snprintf(t + o, sizeof(t) - (size_t)o, "(none heard yet)");
	tb_info("Stations, levels", t);
}

static void state_info(void)
{
	static char t[400];
	int temp = hw_pa_temp_c10();
	int o = snprintf(t, sizeof(t), "%s.\nNoise %d dBm.\nLast heard %d dBm, %s.\n%lu sent, %lu heard, %lu bad.\n",
			 !R.present ? "No radio chip" : (R.err[0] ? R.err : (S.radio_on ? "Listening" : "Off")), R.noise,
			 R.last_rssi, tl_levels[R.last_level].name, (unsigned long)R.tx_count, (unsigned long)R.rx_count,
			 (unsigned long)R.bad_count);
	if (temp != INT16_MIN)
		snprintf(t + o, sizeof(t) - (size_t)o, "Amplifier %d C, fan %s.", temp / 10, hw_fan_on() ? "on" : "off");
	tb_info("Radio state", t);
}

static void rl_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case R_ON:
		tb_set_radio(!S.radio_on);
		tb_toast(S.radio_on ? "Radio on" : "Radio off");
		break;
	case R_CALL: tb_edit_text("Callsign", S.call, 6, TB_ED_CALL, e_call, NULL); break;
	case R_SSID: tb_edit_num("SSID", S.ssid, 0, 15, 0, "", e_ssid, NULL); break;
	case R_FREQ:
		tb_edit_num("Frequency", (int32_t)(S.freq_hz / 100), TB_FREQ_MIN / 100, TB_FREQ_MAX / 100, 4, "MHz", e_freq, NULL);
		break;
	case R_POWER: tb_pick("Power", tb_power_names, 7, tb_power_index(), e_power, NULL); break;
	case R_CALLING: tb_pick("Calling level", calling_names, 2, S.calling == TL_L_SHARED ? 0 : 1, e_calling, NULL); break;
	case R_TOP:
		for (int k = 0; k < TL_LADDER_LEN; k++)
			top_names[k] = tl_levels[tl_ladder[k]].name;
		tb_pick("Fastest level", top_names, TL_LADDER_LEN, tl_rung(S.top), e_top, NULL);
		break;
	case R_BEACON: {
		int sel = 0;
		for (int k = 0; k < 5; k++)
			if (tb_beacon_mins[k] == S.beacon_min)
				sel = k;
		tb_pick("Position beacon", tb_beacon_names, 5, sel, e_beacon, NULL);
		break;
	}
	case R_BTEXT: tb_edit_text("Beacon text", S.beacon_text, 35, TB_ED_TEXT, e_btext, NULL); break;
	case R_TRIM: tb_edit_num("Trim (+ runs high)", S.trim_cppm, -TB_TRIM_MAX, TB_TRIM_MAX, 2, "ppm", e_trim, NULL); break;
	case R_PEERS: peers_info(); break;
	case R_STATE: state_info(); break;
	}
}

static void radio_open(void)
{
	tlist_init(&rl, "Radio", rl_count, rl_row, rl_act, NULL);
	tlist_open(&rl);
}

// ---- Screen settings ----------------------------------------------------------------------------------------------
static tlist_t scl;
enum { SC_OFF, SC_CONTRAST, SC_FLIP, SC_BLINK, SC_N };
static int sc_count(void *c) { (void)c; return SC_N; }
static void sc_row(void *c, int i, trow_t *r)
{
	(void)c;
	static const char *const n[SC_N] = { "Screen off after", "Contrast", "Turn it over", "Blink for messages" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	switch (i) {
	case SC_OFF: snprintf(r->value, sizeof(r->value), "%s", tb_off_names[T.screen_off]); break;
	case SC_CONTRAST: snprintf(r->value, sizeof(r->value), "%s", tb_contrast_names[T.contrast]); break;
	case SC_FLIP: snprintf(r->value, sizeof(r->value), "%s", T.flip ? "Yes" : "No"); break;
	case SC_BLINK: snprintf(r->value, sizeof(r->value), "%s", T.blink ? "Yes" : "No"); break;
	}
}
static void e_off(int i, void *c) { (void)c; T.screen_off = (uint8_t)i; tb_settings_save(); }
static void e_contrast(int i, void *c) { (void)c; T.contrast = (uint8_t)i; tb_settings_save(); tb_settings_apply(); }
static void sc_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case SC_OFF: tb_pick("Screen off after", tb_off_names, TB_OFF_N, T.screen_off, e_off, NULL); break;
	case SC_CONTRAST: tb_pick("Contrast", tb_contrast_names, TB_CONTRAST_N, T.contrast, e_contrast, NULL); break;
	case SC_FLIP:
		T.flip = !T.flip;
		tb_settings_save();
		tb_settings_apply();
		break;
	case SC_BLINK:
		T.blink = !T.blink;
		tb_settings_save();
		break;
	}
}
static void screen_open(void)
{
	tlist_init(&scl, "Screen", sc_count, sc_row, sc_act, NULL);
	tlist_open(&scl);
}

// ---- Replies ------------------------------------------------------------------------------------------------------
static tlist_t rpl;
static int rp_sel;
static int rp_count(void *c) { (void)c; return TB_REPLIES; }
static void rp_row(void *c, int i, trow_t *r)
{
	(void)c;
	snprintf(r->label, sizeof(r->label), "%d %s", i + 1, T.replies[i][0] ? T.replies[i] : "(empty)");
}
static void rp_done(const char *t, void *c) { (void)c; tb_set_reply(rp_sel, t); }
static void rp_act(void *c, int i)
{
	(void)c;
	// an empty one past the first empty one is the same as the first: it goes there
	int n = tb_reply_count();
	rp_sel = i > n ? n : i;
	tb_edit_text("Reply", T.replies[rp_sel], TB_REPLY_LEN, TB_ED_TEXT, rp_done, NULL);
}
static void replies_open(void)
{
	tlist_init(&rpl, "Replies", rp_count, rp_row, rp_act, NULL);
	tlist_open(&rpl);
}

// ---- Track and waypoints ------------------------------------------------------------------------------------------
static tlist_t tkl;
enum { TK_SPACING, TK_WPTS, TK_CLEAR, TK_WCLEAR, TK_N };
static int tk_count(void *c) { (void)c; return TK_N; }
static void tk_row(void *c, int i, trow_t *r)
{
	(void)c;
	static const char *const n[TK_N] = { "Track spacing", "Waypoints", "Clear the track", "Delete all waypoints" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	if (i == TK_SPACING)
		snprintf(r->value, sizeof(r->value), "%d m", tb_track_m());
	if (i == TK_WPTS) {
		nav_view_t v;
		view(&v);
		snprintf(r->value, sizeof(r->value), "%u", v.wpt_count);
	}
}
static void e_spacing(int32_t v, void *c) { (void)c; tb_set_track_m((int)v); }
static void clear_track(void *c) { (void)c; navigate_track_clear(); tb_toast("Track cleared"); }
static void clear_wpts(void *c) { (void)c; navigate_wpt_clear(); tb_toast("Waypoints deleted"); }
static void tk_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case TK_SPACING:
		tb_edit_num("Track spacing", tb_track_m(), NAV_LOG_M_MIN, NAV_LOG_M_MAX, 0, "m", e_spacing, NULL);
		break;
	case TK_WPTS: waypoints_open(); break;
	case TK_CLEAR: tb_confirm("Clear the whole track? Waypoints stay.", "Clear track", clear_track, NULL); break;
	case TK_WCLEAR: tb_confirm("Delete every waypoint?", "Delete all", clear_wpts, NULL); break;
	}
}
static void track_open(void)
{
	tlist_init(&tkl, "Track", tk_count, tk_row, tk_act, NULL);
	tlist_open(&tkl);
}

// ---- Trip computer ------------------------------------------------------------------------------------------------
static tscreen_t trip;
static void trip_draw(tscreen_t *s)
{
	(void)s;
	nav_view_t v;
	view(&v);
	char b[32], c2[16];
	fmt_dist(b, sizeof(b), v.trip.odo_m);
	o_printf(&O5, 0, TB_BODY_Y, C_ON, "Moved     %s", b);
	hm(b, sizeof(b), v.trip.moving_s);
	hm(c2, sizeof(c2), v.trip.stopped_s);
	o_printf(&O5, 0, 19, C_ON, "Moving    %s", b);
	o_printf(&O5, 0, 28, C_ON, "Stopped   %s", c2);
	o_printf(&O5, 0, 37, C_ON, "Top speed %u km/h", v.trip.max_kmh);
	o_printf(&O5, 0, 46, C_ON, "Up %lu m, down %lu m", (unsigned long)v.trip.ascent_m, (unsigned long)v.trip.descent_m);
	hint("Hold IO17: set to zero");
}
static void trip_reset(void *c) { (void)c; navigate_trip_reset(); tb_toast("Trip set to zero"); }
static bool trip_key(tscreen_t *s, int k)
{
	(void)s;
	if (k == K_OK) {
		tb_confirm("Set the trip computer to zero?", "Set to zero", trip_reset, NULL);
		return true;
	}
	return false;
}
static void trip_open(void)
{
	memset(&trip, 0, sizeof(trip));
	trip.title = "Trip";
	trip.draw = trip_draw;
	trip.key = trip_key;
	trip.tick = page_tick;
	tb_push(&trip);
}

// ---- About --------------------------------------------------------------------------------------------------------
static void about_open(void)
{
	static char t[480];
	char call[TL_CALL_LEN];
	app_mycall(call);
	int mv = hw_battery_mv(), temp = hw_pa_temp_c10();
	int o = snprintf(t, sizeof(t), "%s %s for the LilyGO T-Beam 1W (433 MHz).\n", APP_NAME, APP_VERSION);
	o += snprintf(t + o, sizeof(t) - (size_t)o, "Callsign: %s\n", call[0] ? call : "not set");
	if (mv > 0)
		o += snprintf(t + o, sizeof(t) - (size_t)o, "Battery: %d.%02d V\n", mv / 1000, mv % 1000 / 10);
	else
		o += snprintf(t + o, sizeof(t) - (size_t)o, "Battery: none (on USB)\n");
	if (temp != INT16_MIN)
		o += snprintf(t + o, sizeof(t) - (size_t)o, "Amplifier: %d C\n", temp / 10);
	o += snprintf(t + o, sizeof(t) - (size_t)o, "GPS: %s\n", G.present ? (G.fix ? "fix" : "looking") : "none");
	snprintf(t + o, sizeof(t) - (size_t)o,
		 "Keys: IO17 next, hold for OK. BOOT back a row, hold to go back.\nMIT licence. Maps: none (breadcrumbs).");
	tb_info("About", t);
}

// ---- Wi-Fi settings -----------------------------------------------------------------------------------------------
static tscreen_t wifi;
static void wifi_draw(tscreen_t *s)
{
	(void)s;
	if (!tb_web_on()) {
		o_text(&O5, 0, TB_BODY_Y + 1, "The Wi-Fi didn't start.", C_ON);
		hint("Hold BOOT to go back");
		return;
	}
	o_text(&O5, 0, TB_BODY_Y, "Join this Wi-Fi:", C_ON);
	o_text(&O5, 0, 19, tb_web_ssid(), C_ON);
	o_printf(&O5, 0, 28, C_ON, "Password %s", T.wifi_pw);
	o_text(&O5, 0, 37, "Then open " TB_WEB_IP, C_ON);
	int n = tb_web_clients();
	o_text(&O5, 0, 46, n ? "Phone joined" : "No phone yet", C_ON);
	uint32_t left = tb_web_left_s();
	o_printf(&O5, 0, 56, C_ON, "Off in %lu:%02lu (hold BOOT)", (unsigned long)(left / 60), (unsigned long)(left % 60));
}
static void wifi_tick(tscreen_t *s)
{
	(void)s;
	tb_dirty();
	if (tb_web_on() && tb_web_left_s() == 0) {
		tb_pop();
		tb_toast("Wi-Fi off");
	}
}
static void wifi_leave(tscreen_t *s)
{
	(void)s;
	tb_web_stop();
}
static void wifi_open(void)
{
	memset(&wifi, 0, sizeof(wifi));
	wifi.title = "Wi-Fi settings";
	wifi.draw = wifi_draw;
	wifi.tick = wifi_tick;
	wifi.leave = wifi_leave;
	tb_web_start();
	tb_push(&wifi);
}

// ---- The menu -----------------------------------------------------------------------------------------------------
static tlist_t menu;
enum { M_MARK, M_GOTO, M_SEND, M_MSG, M_LOG, M_WIFI, M_RADIO, M_SCREEN, M_REPLIES, M_TRACK, M_TRIP, M_ABOUT, M_N };
static int menu_count(void *c) { (void)c; return M_N; }
static void menu_row(void *c, int i, trow_t *r)
{
	(void)c;
	static const char *const n[M_N] = { "Mark waypoint", "Go to", "Send position", "New message", "Record track",
					    "Wi-Fi settings", "Radio", "Screen", "Replies", "Track, waypoints",
					    "Trip computer", "About" };
	snprintf(r->label, sizeof(r->label), "%s", n[i]);
	if (i == M_LOG) {
		nav_view_t v;
		view(&v);
		snprintf(r->value, sizeof(r->value), "%s", v.log_on ? "Yes" : "No");
	}
}
static void menu_act(void *c, int i)
{
	(void)c;
	switch (i) {
	case M_MARK: mark_here(); break;
	case M_GOTO: goto_open(); break;
	case M_SEND: {
		if (need_call())
			break;
		nav_view_t v;
		view(&v);
		if (!v.fix) {
			tb_toast("No GPS fix to send");
			break;
		}
		aprs_beacon_now();
		tb_toast("Position sent");
		break;
	}
	case M_MSG: new_message(); break;
	case M_LOG: {
		nav_view_t v;
		view(&v);
		navigate_set_log(!v.log_on);
		tb_toast(v.log_on ? "Not recording the track" : "Recording the track");
		break;
	}
	case M_WIFI: wifi_open(); break;
	case M_RADIO: radio_open(); break;
	case M_SCREEN: screen_open(); break;
	case M_REPLIES: replies_open(); break;
	case M_TRACK: track_open(); break;
	case M_TRIP: trip_open(); break;
	case M_ABOUT: about_open(); break;
	}
}
static void menu_open(void)
{
	tlist_init(&menu, "Menu", menu_count, menu_row, menu_act, NULL);
	tlist_open(&menu);
}

// ---- Start, and what the main loop looks at -----------------------------------------------------------------------
static tscreen_t *const pages[PG_N] = { &pg_home, &pg_map, &pg_ptr, &pg_msgs, &pg_sta };

void tb_screens_start(void) { tb_ui_init(pages, PG_N); }

// A new message: the screen on, and who it's from
void tb_screens_poll(void)
{
	static int last_unread = -1;
	int un = msg_unread();
	if (last_unread >= 0 && un > last_unread) {
		msg_t m;
		for (int i = 0; msg_copy(i, &m); i++)
			if ((m.flags & MSG_IN) && !(m.flags & MSG_READ)) {
				tb_wake();
				tb_toast("Message from %s", m.peer);
				break;
			}
	}
	last_unread = un;
}
