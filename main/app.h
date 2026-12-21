// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The shared state and the services behind the screens. Lock with app_lock() around anything another task changes.
#ifndef APP_H
#define APP_H

#include <stdint.h>
#include <stdbool.h>
#include "hw.h"
#include "tl_link.h"
#include "navigate/navigate.h"
#include "weather/weather.h"
#include "ballistics/ballistics.h"

#define APP_NAME "Kerchunk Deck"
#define APP_VERSION "0.1"

// ---- Settings (saved in NVS) ----------------------------------------------------------------------------------------
enum { BAND_433, BAND_868, BAND_915 };
typedef struct {
	uint16_t version;
	char call[8];			// the base callsign, typed by the user on the radio ("" until then)
	uint8_t ssid;			// 0..15
	uint32_t freq_hz;		// the channel the T-Deck and the DM-32UVs share
	int8_t power_dbm;		// -9 .. 22
	uint8_t calling;		// TL_L_SHARED or TL_L_LORA7
	uint8_t top;			// the fastest level to use
	uint8_t band;			// which T-Deck: BAND_433 (70 cm), or another band's board on the bench
	int16_t trim_cppm;		// frequency correction, 0.01 ppm (positive: the radio runs high, so tune lower)
	bool radio_on;
	uint8_t beacon_min;		// position beacon every N minutes, 0 off
	char beacon_text[36];
	uint8_t brightness;		// 1..16
	uint8_t kb_light;		// 0..255
	bool night;
	uint8_t aprs_wx;		// weather from APRS stations: 0 off, 1 all, 2 own callsign
	bool beep_msg;			// a tone for each new message
} settings_t;
extern settings_t S;
void settings_load(void);
void settings_save(void);
void app_mycall(char out[TL_CALL_LEN]);	// "ZL1ABC-7", or "" when not set
bool app_bench(void);			// a board for another band, tuned to 70 cm: low power only
uint8_t app_wx_mode(void);		// S.aprs_wx as weather_set_sources takes it
void app_wx_sources(void);		// the weather module's sources: the Kestrel DROP when it is on, APRS as set

// ---- Time ---------------------------------------------------------------------------------------------------------
uint32_t app_time(void);		// seconds since 2000-01-01 UTC, 0 until the GPS has given it
void app_set_time(uint32_t t);
void app_local(uint32_t t, int *h, int *m);	// New Zealand time (summer time by itself)
void app_fmt_time(uint32_t t, char *buf, int n);	// "14:05"
void app_fmt_ago(uint32_t t, char *buf, int n);	// "5 min ago"

// ---- GPS ----------------------------------------------------------------------------------------------------------
typedef struct {
	bool present;			// a GPS is fitted
	bool fix;
	uint8_t sats;
	uint16_t hdop10;
	uint32_t last_ms;		// the last sentence
} gps_state_t;
extern gps_state_t G;
void gps_start(void);
void gps_poll(void);			// reads what came in (its own task on the T-Deck)

// ---- Radio --------------------------------------------------------------------------------------------------------
enum { RADIO_OFF, RADIO_IDLE, RADIO_RX, RADIO_TX };
typedef struct {
	bool present;			// the SX1262 answered
	uint8_t state;			// RADIO_*
	int16_t last_rssi, noise;
	uint8_t last_level;
	uint32_t tx_count, rx_count, bad_count;
	uint32_t keyed_ms;		// this transmission so far
	char err[32];
} radio_state_t;
extern radio_state_t R;
extern tl_link_t LINK;			// lock before use
void radio_start(void);			// its own task
void radio_reconfigure(void);		// after a settings change
// Queues a message on the link (locks inside); returns its handle or -1
int radio_send(const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len, bool reliable);

// ---- APRS over the link: messages, stations, positions, weather ------------------------------------------------
#define MSG_TEXT 67
enum { MSG_IN = 1, MSG_ACKED = 2, MSG_FAILED = 4, MSG_READ = 8, MSG_SENT = 16, MSG_REJ = 32 };
typedef struct {
	uint32_t time;			// app_time(), or 0
	uint32_t ms;			// hw_ms() when stored
	char peer[TL_CALL_LEN];		// who it's from (in) or to (out)
	char text[MSG_TEXT + 1];
	char msgno[6];
	uint8_t flags;
	uint8_t tries;
	uint32_t next_ms;		// out, waiting for an ack: when to send it again
} msg_t;

#define MSG_MAX 200
int msg_count(void);
const msg_t *msg_at(int i);		// 0 the newest
int msg_unread(void);
void msg_mark_read(const char *peer);
bool msg_send(const char *to, const char *text);
void msg_delete_all(void);

#define STA_MAX 32
typedef struct {
	char call[TL_CALL_LEN];
	uint32_t ms, time;
	bool pos;
	int32_t lat, lon;
	uint16_t course, speed_kmh;
	char sym[3];
	char comment[44];
	int16_t rssi;
	uint8_t top;			// its top level: TL_L_SHARED for a DM-32UV
	bool wx;
	int16_t temp_c10;
	uint16_t rh10, baro_hpa10;
} station_t;
int sta_count(void);
const station_t *sta_at(int i);		// most recently heard first

void aprs_start(void);
void aprs_poll(void);			// retries and beacons; called from the UI loop
void aprs_beacon_now(void);
// From the radio task: a message off the link (copied)
void aprs_on_deliver(const char *src, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len,
		     uint8_t level, int rssi);
void aprs_on_status(int handle, int state, uint32_t done, uint32_t total, uint8_t level);

// ---- Ballistics ---------------------------------------------------------------------------------------------------
#define BP_MAX 8
typedef struct {
	char name[17];
	uint8_t cal, load;		// ammo table: calibre and load index (load 0xFF: own numbers)
	ball_rifle_t rifle;
	uint8_t scope;			// opt_scopes[] index, OPT_SCOPES for own turrets
	uint8_t unit;			// own turrets: OPT_MIL / OPT_MOA
	uint16_t click_m;		// own turrets' click
	uint16_t dope_from, dope_every, dope_to;
} bprofile_t;

typedef struct {
	bprofile_t cur;			// the calculator's setup
	int8_t profile;			// the saved profile in use, -1 none
	bool changed;			// differs from that profile
	uint16_t range_m;
	ball_env_t env;			// weather, wind, incline, Coriolis
	bool wx_live;			// use the weather reading when there is one
	bool coriolis;
	uint16_t bearing_d10;
	bprofile_t saved[BP_MAX];
	uint8_t nsaved;
} ballistics_state_t;
extern ballistics_state_t B;
void bal_load(void);
void bal_save(void);
void bal_changed(void);			// B changed outside the calculator's screen (a rangefinder, a chronograph)
uint32_t bal_serial(void);
// The solution at the calculator's range: false when it can't be worked out
typedef struct {
	bool ok;
	ball_point_t pt;
	int32_t elev_urad, wind_urad;	// to dial: up and right positive
	int32_t cor_drop_mm, cor_drift_mm;	// what Coriolis adds
	char weather_from[24];
} bal_solution_t;
void bal_solve(bal_solution_t *out);
bool bal_dope(uint16_t from, uint16_t every, uint16_t to, uint16_t *ranges, ball_point_t *pts, uint8_t *n);
uint8_t bal_unit(void);		// OPT_MIL / OPT_MOA of the scope in use
uint16_t bal_click(void);
const char *bal_scope_name(void);

// ---- Maps ---------------------------------------------------------------------------------------------------------
bool map_ready(void);			// a tile pack is on the card (topo, aerial or both)
const char *map_info(void);		// the topo pack's info line
const char *map_aerial_info(void);	// the aerial pack's
bool map_toggle_layer(void);		// topo <-> aerial photos (a toast says which, or what's missing)
const char *map_layer_name(void);

void ui_dirty_from_task(void);

// ---- Screens ------------------------------------------------------------------------------------------------------
void screens_start(void);		// the Home screen
void scr_map_open(bool heard);
void scr_nav_menu(void);
void scr_messages_open(void);
void scr_compose(const char *to);
void scr_stations_open(void);
void scr_ballistics_open(void);
void scr_settings_open(void);
void scr_radio_open(void);
void scr_pointer_open(void);
void scr_waypoints_open(void);
void scr_weather_open(void);
void scr_about_open(void);
void scr_bt_open(void);			// Bluetooth devices
void scr_chrono_open(void);		// the chronograph's string
void scr_bt_poll(void);			// from the UI loop: new ranges and shots, pairing codes

// Formatting
void fmt_dist(char *b, int n, uint32_t m);	// "850 m", "12.4 km"
void fmt_bearing(char *b, int n, uint16_t deg);	// "291°" or "291°M"
void fmt_latlon(char *b, int n, int32_t lat, int32_t lon);

#endif
