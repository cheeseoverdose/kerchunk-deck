// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam's own settings, beside the shared ones (settings_t S): the screen, the set replies, the Wi-Fi password.
// Saved in NVS under their own key, so the shared settings keep the T-Deck's layout.
#ifndef TB_SETTINGS_H
#define TB_SETTINGS_H

#include <stdint.h>
#include <stdbool.h>

#define TB_REPLIES 8
#define TB_REPLY_LEN 40		// an APRS message carries 67; a reply stays short enough to read on the screen
#define TB_WIFI_MIN 10		// minutes the Wi-Fi stays on after the phone's last request

enum { TB_OFF_15S, TB_OFF_30S, TB_OFF_1M, TB_OFF_2M, TB_OFF_5M, TB_OFF_NEVER, TB_OFF_N };
enum { TB_CONTRAST_LOW, TB_CONTRAST_MID, TB_CONTRAST_HIGH, TB_CONTRAST_N };

typedef struct {
	uint16_t version;
	uint8_t screen_off;		// TB_OFF_*
	uint8_t contrast;		// TB_CONTRAST_*
	bool flip;			// the screen turned 180 degrees
	bool blink;			// the LED blinks while a message is unread
	char replies[TB_REPLIES][TB_REPLY_LEN + 1];
	char wifi_pw[9];		// eight digits, made up the first time the Wi-Fi goes on
} tb_settings_t;

extern tb_settings_t T;
extern const char *const tb_off_names[TB_OFF_N];
extern const char *const tb_contrast_names[TB_CONTRAST_N];

void tb_settings_load(void);
void tb_settings_save(void);
void tb_settings_apply(void);		// the screen's contrast and turn
void tb_wifi_pw_make(uint32_t seed);	// the Wi-Fi password, the first time the Wi-Fi is turned on
uint32_t tb_screen_off_ms(void);	// 0: never
int tb_reply_count(void);		// the replies that aren't empty, from the first
// A callsign as the radio keeps it: letters and digits only, upper case, at most 6 (false: none left)
bool tb_clean_call(const char *in, char out[8]);
// Text for a message, a reply or the beacon: printable ASCII, no '|' '~' '{' (APRS uses them), trimmed
void tb_clean_text(const char *in, char *out, int max);

// ---- Changing a setting: the same checks from the buttons and from the Wi-Fi page; each saves and applies it ----
#define TB_FREQ_MIN 430000000u	// the 70 cm band, as the T-Deck 433 keeps to
#define TB_FREQ_MAX 440000000u
#define TB_TRIM_MAX 2000	// 0.01 ppm: +-20 ppm
extern const uint8_t tb_beacon_mins[5];
extern const char *const tb_beacon_names[5];
extern const int8_t tb_powers[7];
extern const char *const tb_power_names[7];
bool tb_set_call(const char *call);	// false: not a callsign (letters and digits, 3 to 6)
void tb_set_ssid(int ssid);		// 0 .. 15
bool tb_set_freq(uint32_t hz);		// false: outside the band
void tb_set_power(int dbm);		// kept within what the board does
void tb_set_calling(bool shared);	// the shared level (DM-32UVs) or LoRa SF7
bool tb_set_top(int level);		// one of tl_ladder
void tb_set_beacon(int minutes);	// the nearest of tb_beacon_mins
void tb_set_beacon_text(const char *t);
void tb_set_trim(int cppm);
void tb_set_radio(bool on);
void tb_set_reply(int i, const char *t);
void tb_set_replies(const char *const *t, int n);	// all of them at once (the Wi-Fi page), n at most TB_REPLIES
void tb_set_track_m(int m);		// the track log's spacing, 5 .. 50 m
int tb_track_m(void);
int tb_power_index(void);		// the tb_powers row nearest the setting

#endif
