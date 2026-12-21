// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#include "tb_settings.h"
#include "app.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>

#define TB_VERSION 1

tb_settings_t T;
const char *const tb_off_names[TB_OFF_N] = { "15 s", "30 s", "1 min", "2 min", "5 min", "Never" };
const char *const tb_contrast_names[TB_CONTRAST_N] = { "Low", "Medium", "High" };
static const char *const default_replies[TB_REPLIES] = { "OK", "Yes", "No", "On my way", "At camp",
							 "Where are you?", "Running late", "Need help" };

static void defaults(void)
{
	memset(&T, 0, sizeof(T));
	T.version = TB_VERSION;
	T.screen_off = TB_OFF_1M;
	T.contrast = TB_CONTRAST_MID;
	T.blink = true;
	for (int i = 0; i < TB_REPLIES; i++)
		snprintf(T.replies[i], sizeof(T.replies[i]), "%s", default_replies[i]);
}

void tb_settings_load(void)
{
	defaults();
	tb_settings_t t;
	if (hw_kv_get("tbeam", &t, sizeof(t)) && t.version == TB_VERSION)
		T = t;
	if (T.screen_off >= TB_OFF_N)
		T.screen_off = TB_OFF_1M;
	if (T.contrast >= TB_CONTRAST_N)
		T.contrast = TB_CONTRAST_MID;
	for (int i = 0; i < TB_REPLIES; i++)
		T.replies[i][TB_REPLY_LEN] = 0;
	T.wifi_pw[sizeof(T.wifi_pw) - 1] = 0;
}

void tb_wifi_pw_make(uint32_t seed)
{
	bool ok = strlen(T.wifi_pw) == 8;
	for (int i = 0; ok && i < 8; i++)
		ok = isdigit((unsigned char)T.wifi_pw[i]);
	if (ok)
		return;
	// the random number, stirred with when a person first opened the Wi-Fi screen (to the microsecond)
	uint32_t r = hw_rand() ^ (seed * 2654435761u);
	r ^= r >> 15;
	r *= 0x2C1B3C6Du;
	r ^= r >> 12;
	snprintf(T.wifi_pw, sizeof(T.wifi_pw), "%08lu", (unsigned long)(r % 100000000u));
	tb_settings_save();
}

void tb_settings_save(void) { hw_kv_set("tbeam", &T, sizeof(T)); }

void tb_settings_apply(void)
{
	static const uint8_t c[TB_CONTRAST_N] = { 0x10, 0x60, 0xFF };
	hw_oled_contrast(c[T.contrast]);
	hw_oled_flip(T.flip);
}

uint32_t tb_screen_off_ms(void)
{
	static const uint32_t ms[TB_OFF_N] = { 15000, 30000, 60000, 120000, 300000, 0 };
	return ms[T.screen_off < TB_OFF_N ? T.screen_off : TB_OFF_1M];
}

int tb_reply_count(void)
{
	int n = 0;
	while (n < TB_REPLIES && T.replies[n][0])
		n++;
	return n;
}

bool tb_clean_call(const char *in, char out[8])
{
	int n = 0;
	for (; *in && n < 6; in++) {
		char c = (char)toupper((unsigned char)*in);
		if (isalnum((unsigned char)c))
			out[n++] = c;
		else if (c == '-')
			break;	// an SSID typed with it: the SSID is a setting of its own
	}
	out[n] = 0;
	return n >= 3;
}

void tb_clean_text(const char *in, char *out, int max)
{
	int n = 0;
	while (*in == ' ')
		in++;
	for (; *in && n < max; in++) {
		unsigned char c = (unsigned char)*in;
		if (c < 0x20 || c > 0x7E || c == '|' || c == '~' || c == '{')
			continue;
		out[n++] = (char)c;
	}
	while (n > 0 && out[n - 1] == ' ')
		n--;
	out[n] = 0;
}

// ---- Changing a setting -------------------------------------------------------------------------------------------
const uint8_t tb_beacon_mins[5] = { 0, 2, 5, 10, 30 };
const char *const tb_beacon_names[5] = { "Off", "Every 2 min", "Every 5 min", "Every 10 min", "Every 30 min" };
const int8_t tb_powers[7] = { 32, 30, 27, 24, 20, 17, 10 };
const char *const tb_power_names[7] = { "1.6 W (32 dBm)", "1 W (30 dBm)", "500 mW (27 dBm)", "250 mW (24 dBm)",
					"100 mW (20 dBm)", "50 mW (17 dBm)", "10 mW (10 dBm)" };

static void saved(bool reconfigure)
{
	settings_save();
	if (reconfigure)
		radio_reconfigure();
}

bool tb_set_call(const char *call)
{
	char c[8];
	if (!tb_clean_call(call, c))
		return false;
	app_lock();
	snprintf(S.call, sizeof(S.call), "%s", c);
	app_unlock();
	saved(true);
	app_wx_sources();	// "own callsign" weather goes by it
	return true;
}

void tb_set_ssid(int ssid)
{
	app_lock();
	S.ssid = (uint8_t)(ssid < 0 ? 0 : (ssid > 15 ? 15 : ssid));
	app_unlock();
	saved(true);
}

bool tb_set_freq(uint32_t hz)
{
	if (hz < TB_FREQ_MIN || hz > TB_FREQ_MAX)
		return false;
	app_lock();
	S.freq_hz = hz;
	app_unlock();
	saved(true);	// the radio task retunes when it sees the change
	return true;
}

void tb_set_power(int dbm)
{
	if (dbm < hw_rf_min_dbm())
		dbm = hw_rf_min_dbm();
	if (dbm > hw_rf_max_dbm())
		dbm = hw_rf_max_dbm();
	app_lock();
	S.power_dbm = (int8_t)dbm;
	app_unlock();
	saved(true);
}

void tb_set_calling(bool shared)
{
	app_lock();
	S.calling = shared ? TL_L_SHARED : TL_L_LORA7;
	app_unlock();
	saved(true);
}

bool tb_set_top(int level)
{
	bool ok = false;
	for (int i = 0; i < TL_LADDER_LEN; i++)
		ok |= tl_ladder[i] == level;
	if (!ok)
		return false;
	app_lock();
	S.top = (uint8_t)level;
	app_unlock();
	saved(true);
	return true;
}

void tb_set_beacon(int minutes)
{
	int best = 0;
	for (int i = 1; i < 5; i++)
		if (abs(tb_beacon_mins[i] - minutes) < abs(tb_beacon_mins[best] - minutes))
			best = i;
	app_lock();
	S.beacon_min = tb_beacon_mins[best];
	app_unlock();
	saved(false);
}

void tb_set_beacon_text(const char *t)
{
	char b[sizeof(S.beacon_text)];
	tb_clean_text(t, b, (int)sizeof(b) - 1);
	app_lock();
	snprintf(S.beacon_text, sizeof(S.beacon_text), "%s", b);
	app_unlock();
	saved(false);
}

void tb_set_trim(int cppm)
{
	if (cppm < -TB_TRIM_MAX)
		cppm = -TB_TRIM_MAX;
	if (cppm > TB_TRIM_MAX)
		cppm = TB_TRIM_MAX;
	app_lock();
	S.trim_cppm = (int16_t)cppm;
	app_unlock();
	saved(true);
}

void tb_set_radio(bool on)
{
	app_lock();
	S.radio_on = on;
	app_unlock();
	saved(true);
}

// The replies cleaned, the empty ones moved to the end so the list on the buttons has no gaps; saved once
static void put_replies(char r[TB_REPLIES][TB_REPLY_LEN + 1])
{
	char out[TB_REPLIES][TB_REPLY_LEN + 1];
	memset(out, 0, sizeof(out));
	int n = 0;
	for (int i = 0; i < TB_REPLIES; i++) {
		char b[TB_REPLY_LEN + 1];
		tb_clean_text(r[i], b, TB_REPLY_LEN);
		if (b[0])
			memcpy(out[n++], b, sizeof(b));
	}
	app_lock();
	memcpy(T.replies, out, sizeof(out));
	app_unlock();
	tb_settings_save();
}

void tb_set_reply(int i, const char *t)
{
	if (i < 0 || i >= TB_REPLIES)
		return;
	char r[TB_REPLIES][TB_REPLY_LEN + 1];
	app_lock();
	memcpy(r, T.replies, sizeof(r));
	app_unlock();
	snprintf(r[i], sizeof(r[i]), "%.*s", TB_REPLY_LEN, t);
	put_replies(r);
}

void tb_set_replies(const char *const *t, int n)
{
	char r[TB_REPLIES][TB_REPLY_LEN + 1];
	memset(r, 0, sizeof(r));
	for (int i = 0; i < n && i < TB_REPLIES; i++)
		snprintf(r[i], sizeof(r[i]), "%.*s", TB_REPLY_LEN, t[i] ? t[i] : "");
	put_replies(r);
}

int tb_track_m(void)
{
	nav_view_t v;
	navigate_view(&v);
	return v.set.log_m ? v.set.log_m : NAV_LOG_M_DEFAULT;
}

void tb_set_track_m(int m)
{
	m = (m + (int)NAV_LOG_M_STEP / 2) / (int)NAV_LOG_M_STEP * (int)NAV_LOG_M_STEP;
	if (m < (int)NAV_LOG_M_MIN)
		m = NAV_LOG_M_MIN;
	if (m > (int)NAV_LOG_M_MAX)
		m = NAV_LOG_M_MAX;
	nav_view_t v;
	navigate_view(&v);
	v.set.log_m = (uint8_t)m;
	navigate_set_settings(&v.set);
}

int tb_power_index(void)
{
	int best = 0;
	for (int i = 1; i < 7; i++)
		if (abs(tb_powers[i] - S.power_dbm) < abs(tb_powers[best] - S.power_dbm))
			best = i;
	return best;
}
