// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Settings, time and the small formatting helpers the screens share
#include "app.h"
#if !KD_TBEAM1W
#include "bt.h"
#include "ui/gfx.h"
#else
#define DEG "\xB0"
#endif
#include "navigate/nav_nz.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

settings_t S;
#define SETTINGS_VERSION 3

static void settings_defaults(void)
{
	memset(&S, 0, sizeof(S));
	S.version = SETTINGS_VERSION;
	S.freq_hz = 432650000u;		// the 70 cm data channel from the data radio design
#if KD_TBEAM1W
	S.power_dbm = 30;		// 1 W out of the amplifier (it goes to 32 dBm)
#else
	S.power_dbm = 22;
#endif
	S.calling = TL_L_SHARED;
	S.top = TL_L_FSK15K;
	S.band = BAND_433;
	S.radio_on = true;
	S.beacon_min = 0;
#if KD_TBEAM1W
	snprintf(S.beacon_text, sizeof(S.beacon_text), "T-Beam");
#else
	snprintf(S.beacon_text, sizeof(S.beacon_text), "T-Deck");
#endif
	S.brightness = 12;
	S.kb_light = 0;
	S.aprs_wx = 1;
	S.beep_msg = true;
}

void settings_load(void)
{
	settings_defaults();
	settings_t s;
	if (hw_kv_get("settings", &s, sizeof(s)) && s.version == SETTINGS_VERSION)
		S = s;
	if (S.power_dbm < hw_rf_min_dbm())
		S.power_dbm = hw_rf_min_dbm();
	if (S.power_dbm > hw_rf_max_dbm())
		S.power_dbm = hw_rf_max_dbm();
}

void settings_save(void) { hw_kv_set("settings", &S, sizeof(S)); }

void app_mycall(char out[TL_CALL_LEN])
{
	if (!S.call[0]) {
		out[0] = 0;
		return;
	}
	if (S.ssid)
		snprintf(out, TL_CALL_LEN, "%s-%u", S.call, S.ssid);
	else
		snprintf(out, TL_CALL_LEN, "%s", S.call);
}

uint8_t app_wx_mode(void)
{
	static const uint8_t m[3] = { WEATHER_APRS_OFF, WEATHER_APRS_ALL, WEATHER_APRS_MINE };
	return m[S.aprs_wx < 3 ? S.aprs_wx : 1];
}

bool app_bench(void) { return S.band != BAND_433 && S.freq_hz < 600000000u; }

void app_wx_sources(void)
{
#if KD_TBEAM1W
	weather_set_sources(false, app_wx_mode(), S.call);	// no Bluetooth: APRS weather stations only
#else
	bt_dev_t k;
	bt_dev(BT_KESTREL, &k);
	weather_set_sources(k.on, app_wx_mode(), S.call);
#endif
}

// ---- Time ---------------------------------------------------------------------------------------------------------
static uint32_t t_base, ms_base;

void app_set_time(uint32_t t)
{
	t_base = t;
	ms_base = hw_ms();
}

uint32_t app_time(void) { return t_base ? t_base + (hw_ms() - ms_base) / 1000u : 0; }

void app_local(uint32_t t, int *h, int *m)
{
	int32_t q = nav_nz_utc_q(t);	// quarter hours
	int64_t lt = (int64_t)t + (int64_t)q * 900;
	uint32_t sod = (uint32_t)(lt % 86400);
	*h = (int)(sod / 3600);
	*m = (int)(sod / 60 % 60);
}

void app_fmt_time(uint32_t t, char *b, int n)
{
	if (!t) {
		snprintf(b, (size_t)n, "--:--");
		return;
	}
	int h, m;
	app_local(t, &h, &m);
	snprintf(b, (size_t)n, "%02d:%02d", h, m);
}

void app_fmt_ago(uint32_t ms, char *b, int n)
{
	uint32_t s = (hw_ms() - ms) / 1000u;
	if (s < 60)
		snprintf(b, (size_t)n, "%lus ago", (unsigned long)s);
	else if (s < 3600)
		snprintf(b, (size_t)n, "%lu min ago", (unsigned long)(s / 60));
	else if (s < 86400)
		snprintf(b, (size_t)n, "%luh ago", (unsigned long)(s / 3600));
	else
		snprintf(b, (size_t)n, "%lud ago", (unsigned long)(s / 86400));
}

// ---- Formatting ---------------------------------------------------------------------------------------------------
void fmt_dist(char *b, int n, uint32_t m)
{
	if (m < 1000)
		snprintf(b, (size_t)n, "%lu m", (unsigned long)m);
	else if (m < 100000)
		snprintf(b, (size_t)n, "%lu.%lu km", (unsigned long)(m / 1000), (unsigned long)(m % 1000 / 100));
	else
		snprintf(b, (size_t)n, "%lu km", (unsigned long)(m / 1000));
}

void fmt_bearing(char *b, int n, uint16_t deg)
{
	nav_view_t v;
	navigate_view(&v);
	if (v.set.magnetic) {
		int d = ((int)deg - v.set.variation + 360) % 360;
		snprintf(b, (size_t)n, "%03d" DEG "M", d);
	} else {
		snprintf(b, (size_t)n, "%03d" DEG, deg % 360);
	}
}

void fmt_latlon(char *b, int n, int32_t lat, int32_t lon)
{
	snprintf(b, (size_t)n, "%c%ld.%05ld %c%ld.%05ld", lat < 0 ? 'S' : 'N', labs(lat) / 10000000,
		 labs(lat) % 10000000 / 100, lon < 0 ? 'W' : 'E', labs(lon) / 10000000, labs(lon) % 10000000 / 100);
}
