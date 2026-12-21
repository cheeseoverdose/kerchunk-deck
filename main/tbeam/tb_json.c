// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam's settings as the Wi-Fi page sees them (tb_web.c): every setting as JSON, and the changes the page sends
// through the same checks the buttons use (tb_set_*). Plain C on cJSON, so it runs on a computer too.
#include "tb_json.h"
#include "tb_settings.h"
#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>


cJSON *tb_json_settings(void)
{
	cJSON *j = cJSON_CreateObject();
	char b[24];
	app_lock();
	cJSON_AddStringToObject(j, "board", "LilyGO T-Beam 1W");
	cJSON_AddStringToObject(j, "version", APP_VERSION);
	cJSON_AddStringToObject(j, "call", S.call);
	cJSON_AddNumberToObject(j, "ssid", S.ssid);
	snprintf(b, sizeof(b), "%lu.%04lu", (unsigned long)(S.freq_hz / 1000000), (unsigned long)(S.freq_hz % 1000000 / 100));
	cJSON_AddStringToObject(j, "freq_mhz", b);
	cJSON_AddNumberToObject(j, "freq_min", TB_FREQ_MIN / 1000000);
	cJSON_AddNumberToObject(j, "freq_max", TB_FREQ_MAX / 1000000);
	cJSON_AddNumberToObject(j, "power_dbm", S.power_dbm);
	cJSON_AddNumberToObject(j, "power_min", hw_rf_min_dbm());
	cJSON_AddNumberToObject(j, "power_max", hw_rf_max_dbm());
	cJSON_AddBoolToObject(j, "radio_on", S.radio_on);
	cJSON_AddStringToObject(j, "calling", S.calling == TL_L_SHARED ? "shared" : "lora7");
	cJSON_AddNumberToObject(j, "top", S.top);
	cJSON *lv = cJSON_AddArrayToObject(j, "levels");
	for (int i = 0; i < TL_LADDER_LEN; i++) {
		cJSON *o = cJSON_CreateObject();
		cJSON_AddNumberToObject(o, "id", tl_ladder[i]);
		cJSON_AddStringToObject(o, "name", tl_levels[tl_ladder[i]].name);
		cJSON_AddItemToArray(lv, o);
	}
	cJSON_AddNumberToObject(j, "beacon_min", S.beacon_min);
	cJSON_AddStringToObject(j, "beacon_text", S.beacon_text);
	cJSON_AddNumberToObject(j, "trim_ppm", S.trim_cppm / 100.0);
	cJSON_AddNumberToObject(j, "screen_off", T.screen_off);
	cJSON_AddNumberToObject(j, "contrast", T.contrast);
	cJSON_AddBoolToObject(j, "flip", T.flip);
	cJSON_AddBoolToObject(j, "blink", T.blink);
	cJSON *rp = cJSON_AddArrayToObject(j, "replies");
	for (int i = 0; i < TB_REPLIES; i++)
		cJSON_AddItemToArray(rp, cJSON_CreateString(T.replies[i]));
	cJSON_AddNumberToObject(j, "reply_len", TB_REPLY_LEN);
	app_unlock();
	cJSON_AddNumberToObject(j, "track_m", tb_track_m());
	return j;
}

// "432.65" -> 432650000; 0 when it isn't a frequency
uint32_t tb_parse_mhz(const char *s)
{
	uint64_t hz = 0;
	int frac = -1;
	for (; *s; s++) {
		if (*s == '.' && frac < 0) {
			frac = 0;
		} else if (*s >= '0' && *s <= '9') {
			if (frac >= 6)
				continue;	// past 1 Hz
			hz = hz * 10 + (uint64_t)(*s - '0');
			if (frac >= 0)
				frac++;
			if (hz > 100000000000ull)
				return 0;
		} else if (*s != ' ') {
			return 0;
		}
	}
	for (int i = frac < 0 ? 0 : frac; i < 6; i++)
		hz *= 10;
	return hz > UINT32_MAX ? 0 : (uint32_t)hz;
}

static void refused(cJSON *errs, const char *field, const char *why)
{
	cJSON *o = cJSON_CreateObject();
	cJSON_AddStringToObject(o, "field", field);
	cJSON_AddStringToObject(o, "why", why);
	cJSON_AddItemToArray(errs, o);
}

void tb_json_apply(const cJSON *j, cJSON *errs)
{
	const cJSON *v;
	if ((v = cJSON_GetObjectItem(j, "call")) && cJSON_IsString(v) && strcmp(v->valuestring, S.call) != 0)
		if (!tb_set_call(v->valuestring))
			refused(errs, "call", "A callsign is 3 to 6 letters and digits");
	if ((v = cJSON_GetObjectItem(j, "ssid")) && cJSON_IsNumber(v) && v->valueint != S.ssid)
		tb_set_ssid(v->valueint);
	if ((v = cJSON_GetObjectItem(j, "freq_mhz")) && (cJSON_IsString(v) || cJSON_IsNumber(v))) {
		char b[24];
		if (cJSON_IsString(v))
			snprintf(b, sizeof(b), "%s", v->valuestring);
		else
			snprintf(b, sizeof(b), "%.6f", v->valuedouble);
		uint32_t hz = tb_parse_mhz(b);
		if (hz != S.freq_hz && !tb_set_freq(hz))
			refused(errs, "freq_mhz", "The frequency has to be 430 to 440 MHz");
	}
	if ((v = cJSON_GetObjectItem(j, "power_dbm")) && cJSON_IsNumber(v) && v->valueint != S.power_dbm)
		tb_set_power(v->valueint);
	if ((v = cJSON_GetObjectItem(j, "radio_on")) && cJSON_IsBool(v) && cJSON_IsTrue(v) != S.radio_on)
		tb_set_radio(cJSON_IsTrue(v));
	if ((v = cJSON_GetObjectItem(j, "calling")) && cJSON_IsString(v)) {
		bool shared = strcmp(v->valuestring, "lora7") != 0;
		if (shared != (S.calling == TL_L_SHARED))
			tb_set_calling(shared);
	}
	if ((v = cJSON_GetObjectItem(j, "top")) && cJSON_IsNumber(v) && v->valueint != S.top)
		if (!tb_set_top(v->valueint))
			refused(errs, "top", "Not a level");
	if ((v = cJSON_GetObjectItem(j, "beacon_min")) && cJSON_IsNumber(v) && v->valueint != S.beacon_min)
		tb_set_beacon(v->valueint);
	if ((v = cJSON_GetObjectItem(j, "beacon_text")) && cJSON_IsString(v) && strcmp(v->valuestring, S.beacon_text) != 0)
		tb_set_beacon_text(v->valuestring);
	if ((v = cJSON_GetObjectItem(j, "trim_ppm")) && cJSON_IsNumber(v)) {
		int c = (int)lround(v->valuedouble * 100.0);
		if (c != S.trim_cppm)
			tb_set_trim(c);
	}
	if ((v = cJSON_GetObjectItem(j, "track_m")) && cJSON_IsNumber(v) && v->valueint != tb_track_m())
		tb_set_track_m(v->valueint);
	bool tb_changed = false;
	if ((v = cJSON_GetObjectItem(j, "screen_off")) && cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint < TB_OFF_N) {
		T.screen_off = (uint8_t)v->valueint;
		tb_changed = true;
	}
	if ((v = cJSON_GetObjectItem(j, "contrast")) && cJSON_IsNumber(v) && v->valueint >= 0 && v->valueint < TB_CONTRAST_N) {
		T.contrast = (uint8_t)v->valueint;
		tb_changed = true;
	}
	if ((v = cJSON_GetObjectItem(j, "flip")) && cJSON_IsBool(v)) {
		T.flip = cJSON_IsTrue(v);
		tb_changed = true;
	}
	if ((v = cJSON_GetObjectItem(j, "blink")) && cJSON_IsBool(v)) {
		T.blink = cJSON_IsTrue(v);
		tb_changed = true;
	}
	if (tb_changed) {
		tb_settings_save();
		tb_settings_apply();
	}
	if ((v = cJSON_GetObjectItem(j, "replies")) && cJSON_IsArray(v)) {
		const char *want[TB_REPLIES];
		int n = 0;
		const cJSON *it;
		cJSON_ArrayForEach(it, v) {
			if (n < TB_REPLIES)
				want[n++] = cJSON_IsString(it) ? it->valuestring : "";
		}
		bool same = true;
		for (int i = 0; i < TB_REPLIES; i++)
			same &= strncmp(i < n ? want[i] : "", T.replies[i], TB_REPLY_LEN) == 0;
		if (!same)
			tb_set_replies(want, n);
	}
}

cJSON *tb_json_status(void)
{
	cJSON *j = cJSON_CreateObject();
	int mv = hw_battery_mv(), pct = hw_battery_pct(), t = hw_pa_temp_c10();
	cJSON_AddNumberToObject(j, "battery_mv", mv);
	cJSON_AddNumberToObject(j, "battery_pct", pct);
	cJSON_AddStringToObject(j, "gps", G.present ? (G.fix ? "fix" : "looking") : "none");
	cJSON_AddNumberToObject(j, "sats", G.sats);
	if (t != INT16_MIN)
		cJSON_AddNumberToObject(j, "pa_c", t / 10.0);
	cJSON_AddBoolToObject(j, "fan", hw_fan_on());
	cJSON_AddStringToObject(j, "radio", !R.present ? "no radio" : (!S.radio_on ? "off" : (R.state == RADIO_TX ? "sending" : "listening")));
	cJSON_AddNumberToObject(j, "unread", msg_unread());
	cJSON_AddNumberToObject(j, "heard", sta_count());
	return j;
}
