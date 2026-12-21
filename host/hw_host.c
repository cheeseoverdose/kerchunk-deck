// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The radio's hardware on a computer (the T-Deck's, or the T-Beam's with KD_TBEAM1W=1): a frame in RAM, keys from a
// script, a fake GPS, settings in RAM
#include "hw.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#if KD_TBEAM1W
static uint8_t ofb[OLED_W * OLED_H];
static bool oled_on = true;
uint8_t *hw_oled_fb(void) { return ofb; }
void hw_oled_flush(void) {}
void hw_oled_on(bool on) { oled_on = on; }
bool hw_oled_is_on(void) { return oled_on; }
void hw_oled_contrast(uint8_t level) { (void)level; }
void hw_oled_flip(bool flip) { (void)flip; }
int sim_pa_c10 = 312;
int hw_pa_temp_c10(void) { return sim_pa_c10; }
bool hw_fan_on(void) { return false; }
void hw_led(bool on) { (void)on; }
void hw_rf_mode(int mode) { (void)mode; }
int8_t hw_rf_drive_dbm(int8_t out_dbm) { return (int8_t)(out_dbm - 10); }
int8_t hw_rf_min_dbm(void) { return 1; }
int8_t hw_rf_max_dbm(void) { return 32; }
bool hw_rf_tx_ok(void) { return sim_pa_c10 < 700; }
int hw_battery_mv(void) { return 7820; }
int hw_battery_pct(void) { return 67; }
#else
static uint16_t fb[LCD_W * LCD_H];
uint16_t *hw_fb(void) { return fb; }
void hw_flush(void) {}
void hw_backlight(uint8_t l) { (void)l; }
void hw_kb_light(uint8_t l) { (void)l; }
void hw_rf_mode(int mode) { (void)mode; }
int8_t hw_rf_drive_dbm(int8_t out_dbm) { return out_dbm; }
int8_t hw_rf_min_dbm(void) { return -9; }
int8_t hw_rf_max_dbm(void) { return 22; }
bool hw_rf_tx_ok(void) { return true; }
int hw_battery_mv(void) { return 3910; }
int hw_battery_pct(void) { return 67; }
#endif
static int keys[256], kh, kt;
uint32_t sim_ms = 1000;
const char *sim_sd = "/tmp/sdtest";
static char gpsbuf[4096];
static int gpslen;

void hw_init(void) {}
uint32_t hw_ms(void) { return sim_ms; }
uint32_t hw_rand(void) { return (uint32_t)rand(); }
void hw_delay_ms(uint32_t ms) { sim_ms += ms; }
void sim_key(int k) { keys[kh++ & 255] = k; }
int hw_key(void) { return kt == kh ? K_NONE : keys[kt++ & 255]; }
void hw_power_off(void) {}
bool hw_sd_ok(void) { return true; }
const char *hw_sd_root(void) { return sim_sd; }
const char *hw_flash_root(void) { return "/tmp"; }
uint64_t hw_sd_free(void) { return 28000000000ull; }
bool hw_gps_present(void) { return true; }
void sim_gps(const char *line)
{
	int n = (int)strlen(line);
	if (gpslen + n < (int)sizeof(gpsbuf)) {
		memcpy(gpsbuf + gpslen, line, (size_t)n);
		gpslen += n;
	}
}
int hw_gps_read(char *buf, int max)
{
	int n = gpslen < max ? gpslen : max;
	memcpy(buf, gpsbuf, (size_t)n);
	memmove(gpsbuf, gpsbuf + n, (size_t)(gpslen - n));
	gpslen -= n;
	return n;
}
void hw_gps_write(const char *s) { (void)s; }
void hw_beep(int hz, int ms) { (void)hz; (void)ms; }
void app_lock(void) {}
void app_unlock(void) {}

static struct { char key[16]; uint8_t data[8192]; size_t len; } kv[8];
bool hw_kv_get(const char *key, void *buf, size_t len)
{
	for (int i = 0; i < 8; i++)
		if (kv[i].len == len && strcmp(kv[i].key, key) == 0) {
			memcpy(buf, kv[i].data, len);
			return true;
		}
	return false;
}
bool hw_kv_set(const char *key, const void *buf, size_t len)
{
	for (int i = 0; i < 8; i++)
		if (kv[i].len == 0 || strcmp(kv[i].key, key) == 0) {
			if (len > sizeof(kv[i].data))
				return false;
			snprintf(kv[i].key, sizeof(kv[i].key), "%s", key);
			memcpy(kv[i].data, buf, len);
			kv[i].len = len;
			return true;
		}
	return false;
}
