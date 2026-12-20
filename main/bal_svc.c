// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The ballistics calculator's state, saved profiles and the solution, on the Tramper Nav Basic engine (ball_solve,
// the ammo and scope tables) so the T-Deck and the DM-32UV give the same answers.
#include "app.h"
#include "ballistics/ammo.h"
#include "ballistics/optics.h"
#include <string.h>
#include <stdio.h>

ballistics_state_t B;
#define BAL_VERSION 2
typedef struct {
	uint16_t version;
	ballistics_state_t b;
} bal_blob_t;

static void load_from_ammo(bprofile_t *p, uint8_t cal, uint8_t load)
{
	uint8_t n = 0, first = ammo_first(cal, &n);
	if (load >= n)
		load = 0;
	const ammo_t *a = &ammo_loads[first + load];
	p->cal = cal;
	p->load = load;
	p->rifle.drag = a->drag;
	p->rifle.bc = a->bc;
	if (a->mv_dms)
		p->rifle.mv_dms = a->mv_dms;
	p->rifle.weight_dgr = a->weight_dgr;
}

static void defaults(void)
{
	memset(&B, 0, sizeof(B));
	bprofile_t *p = &B.cur;
	snprintf(p->name, sizeof(p->name), "My rifle");
	p->rifle.sight_mm10 = 450;
	p->rifle.zero_m = 100;
	p->rifle.twist_in100 = 1000;
	p->rifle.mv_dms = 8200;
	load_from_ammo(p, AMMO_CAL_308, 0);
	p->scope = OPT_SCOPES;	// own turrets
	p->unit = OPT_MIL;
	p->click_m = 100;
	p->dope_from = 100;
	p->dope_every = 50;
	p->dope_to = 600;
	B.profile = -1;
	B.range_m = 300;
	B.env.temp_c10 = 150;
	B.env.press_hpa10 = 10132;
	B.env.rh = 60;
	B.env.zones = 1;
	B.env.wind[0].until_m = 4000;
	B.env.wind[0].from_deg = 90;
	B.wx_live = true;
}

void bal_load(void)
{
	static bal_blob_t blob;
	defaults();
	if (hw_kv_get("ballistics", &blob, sizeof(blob)) && blob.version == BAL_VERSION)
		B = blob.b;
}

static uint32_t serial;
void bal_changed(void) { serial++; }
uint32_t bal_serial(void) { return serial; }

void bal_save(void)
{
	static bal_blob_t blob;
	blob.version = BAL_VERSION;
	blob.b = B;
	hw_kv_set("ballistics", &blob, sizeof(blob));
}

uint8_t bal_unit(void) { return B.cur.scope < OPT_SCOPES ? opt_scopes[B.cur.scope].unit : B.cur.unit; }
uint16_t bal_click(void) { return B.cur.scope < OPT_SCOPES ? opt_scopes[B.cur.scope].click_m : B.cur.click_m; }
const char *bal_scope_name(void) { return B.cur.scope < OPT_SCOPES ? opt_scopes[B.cur.scope].name : "Own turrets"; }

// The weather the solution uses: the live reading (an APRS station near, as the DM-32UV) or what was typed
static void env_now(ball_env_t *e, char *from, size_t n)
{
	*e = B.env;
	snprintf(from, n, "Typed");
	nav_view_t v;
	navigate_view(&v);
	if (B.wx_live) {
		weather_t w;
		weather_here_t here = { .pos = v.fix, .lat = v.pos.lat, .lon = v.pos.lon,
					.alt_m = v.fix && v.pos.alt_m != NAV_ALT_NONE ? v.pos.alt_m : WEATHER_ALT_NONE };
		if (weather_get(&w, hw_ms(), &here)) {
			if (w.temp_c10 != WEATHER_TEMP_NONE)
				e->temp_c10 = w.temp_c10;
			if (w.press_hpa10)
				e->press_hpa10 = w.press_hpa10;
			if (w.rh10 != WEATHER_U16_NONE)
				e->rh = (uint8_t)(w.rh10 / 10);
			snprintf(from, n, "%s", w.call[0] ? w.call : "Kestrel");
		}
	}
	e->coriolis = B.coriolis && v.fix;
	e->eotvos = B.coriolis && v.fix;
	e->lat_e7 = v.pos.lat;
	e->azimuth_d10 = B.bearing_d10;
}

void bal_solve(bal_solution_t *out)
{
	memset(out, 0, sizeof(*out));
	ball_env_t e;
	env_now(&e, out->weather_from, sizeof(out->weather_from));
	uint16_t r = B.range_m;
	ball_point_t pt;
	app_lock();
	bool ok = ball_solve(&B.cur.rifle, &e, &r, 1, &pt);
	ball_point_t plain = pt;
	if (ok && e.coriolis) {
		ball_env_t e2 = e;
		e2.coriolis = e2.eotvos = false;
		ball_solve(&B.cur.rifle, &e2, &r, 1, &plain);
		ball_solve(&B.cur.rifle, &e, &r, 1, &pt);
	}
	app_unlock();
	out->ok = ok && pt.ok;
	if (!out->ok)
		return;
	out->pt = pt;
	out->elev_urad = ball_urad(pt.drop_mm, r);
	out->wind_urad = -ball_urad(pt.drift_mm, r);	// drift right: dial right is negative, so the sign flips
	out->cor_drop_mm = pt.drop_mm - plain.drop_mm;
	out->cor_drift_mm = pt.drift_mm - plain.drift_mm;
}

bool bal_dope(uint16_t from, uint16_t every, uint16_t to, uint16_t *ranges, ball_point_t *pts, uint8_t *n)
{
	*n = 0;
	if (every == 0)
		return false;
	int dir = to >= from ? 1 : -1;
	for (int r = from; *n < 40; r += dir * every) {
		if ((dir > 0 && r > to) || (dir < 0 && r < to))
			break;
		ranges[(*n)++] = (uint16_t)r;
	}
	// ball_solve wants them ascending
	uint16_t asc[40];
	for (int i = 0; i < *n; i++)
		asc[i] = dir > 0 ? ranges[i] : ranges[*n - 1 - i];
	ball_env_t e;
	char from_s[24];
	env_now(&e, from_s, sizeof(from_s));
	ball_point_t tmp[40];
	app_lock();
	bool ok = ball_solve(&B.cur.rifle, &e, asc, *n, tmp);
	app_unlock();
	for (int i = 0; i < *n; i++)
		pts[i] = dir > 0 ? tmp[i] : tmp[*n - 1 - i];
	return ok;
}
