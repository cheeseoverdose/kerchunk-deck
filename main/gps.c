// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// NMEA from the GPS into the navigation engine (the same nmea_parse and navigate_fix the DM-32UV uses)
#include "app.h"
#include "position/nmea.h"
#include <string.h>

gps_state_t G;
static char line[NMEA_LINE_MAX + 2];
static int len;
static nmea_fix_t rmc, gga;
static bool have_rmc, have_gga;

static uint32_t days_from_2000(int y, int m, int d)
{
	// days since 2000-01-01 (civil calendar)
	y -= m <= 2;
	int era = y / 400;
	int yoe = y - era * 400;
	int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
	int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
	return (uint32_t)(era * 146097 + doe - 730425);
}

static void push_fix(void)
{
	nav_fix_t f;
	memset(&f, 0, sizeof(f));
	bool fix = (have_rmc && rmc.fix) || (have_gga && gga.fix);
	G.fix = fix;
	if (have_gga) {
		G.sats = gga.sats;
		G.hdop10 = gga.hdop10 == 0xFFFF ? 0 : gga.hdop10;
	}
	if (!fix)
		return;
	const nmea_fix_t *p = have_rmc && rmc.fix ? &rmc : &gga;
	f.lat = p->lat;
	f.lon = p->lon;
	f.alt_m = have_gga && gga.alt_dm != INT32_MIN ? (int16_t)(gga.alt_dm / 10) : NAV_ALT_NONE;
	f.speed_kmh = have_rmc && rmc.speed_kn10 != 0xFFFF ? (uint16_t)(rmc.speed_kn10 * 1852u / 10000u) : NAV_SPEED_NONE;
	f.course = have_rmc && rmc.course10 != 0xFFFF ? (uint16_t)(rmc.course10 / 10) : NAV_COURSE_NONE;
	if (have_rmc && rmc.date_valid && rmc.utc_valid) {
		int d = (int)(rmc.date / 10000), mo = (int)(rmc.date / 100 % 100), y = 2000 + (int)(rmc.date % 100);
		uint32_t hms = rmc.utc_hms;
		f.time = days_from_2000(y, mo, d) * 86400u + hms / 10000 * 3600u + hms / 100 % 100 * 60u + hms % 100;
		app_set_time(f.time);
	}
	f.hdop10 = G.hdop10;
	f.sats = G.sats;
	f.mode = f.alt_m != NAV_ALT_NONE ? 3 : 2;
	app_lock();
	navigate_fix(&f, hw_ms());
	app_unlock();
}

void gps_start(void)
{
	memset(&G, 0, sizeof(G));
	G.present = hw_gps_present();
}

void gps_poll(void)
{
	char b[128];
	int n;
	while ((n = hw_gps_read(b, sizeof(b))) > 0) {
		for (int i = 0; i < n; i++) {
			char c = b[i];
			if (c == '$')
				len = 0;
			if (c == '\r' || c == '\n') {
				if (len > 6) {
					line[len] = 0;
					nmea_fix_t f;
					if (nmea_parse(line, (size_t)len, &f)) {
						G.last_ms = hw_ms();
						G.present = true;
						if (f.kind == NMEA_RMC) {
							rmc = f;
							have_rmc = true;
							push_fix();	// RMC ends each second's group on most receivers
						} else if (f.kind == NMEA_GGA) {
							gga = f;
							have_gga = true;
						}
					}
				}
				len = 0;
			} else if (len < NMEA_LINE_MAX) {
				line[len++] = c;
			}
		}
	}
	if (G.fix && hw_ms() - G.last_ms > 5000)
		G.fix = false;
}
