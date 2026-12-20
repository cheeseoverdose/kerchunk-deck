// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Bluetooth devices (docs/bluetooth.md): a Kestrel DROP's weather for the calculator, an FX chronograph's shots for
// its velocity, a rangefinder's range and angle. bt_core.c keeps what they gave and what the user set; the Bluetooth
// stack's side (bt_nimble.c on the T-Deck) finds them, connects and reads, and calls the btc_ functions. The UI calls
// the bt_ functions; bt_ui_poll() from the UI loop puts new ranges into the calculator and asks for pairing codes.
#ifndef BT_H
#define BT_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "bt_parse.h"

enum { BT_KESTREL, BT_CHRONO, BT_RANGE, BT_ROLES };
extern const char *const bt_role_name[BT_ROLES];

// What a device's connection is doing
enum { BS_OFF, BS_NONE, BS_LOOKING, BS_CONNECTING, BS_PAIRING, BS_SETUP, BS_READY, BS_HEARING };

typedef struct {
	bool on, known;
	uint8_t addr[6], addr_type;
	uint8_t kind;		// BL_K_*: an FX Pocket is heard, an FX Pocket Pro connected to
	char name[24];
} bt_dev_t;

typedef struct {
	uint8_t state;
	char text[48];
	int8_t rssi;
	uint32_t ms;		// when it last sent something (hw_ms), 0 never
} bt_status_t;

#define BT_FOUND 24
typedef struct {
	uint8_t addr[6], addr_type;
	char name[32];
	int8_t rssi;
	uint8_t kind;
	uint32_t ms;
} bt_found_t;

typedef struct {
	bl_kestrel_t k;
	uint32_t ms;		// when it was read; 0 never
} bt_kestrel_t;

typedef struct {
	bool want;
	uint8_t role, action;	// action: 2 type the device's code, 3 show ours, 4 compare numbers
	uint32_t num;		// the number to show or compare
	char who[24];
} bt_pair_t;

#define BT_SHOTS 100
#define BT_LISTEN_S (4u * 3600u)	// Listen: a session at the bench, then it stops by itself

// ---- For the screens ----------------------------------------------------------------------------------------------
void bt_init(void);			// the stored settings and shots; then the stack (bt_stack_start)
bool bt_available(void);		// the stack started
void bt_dev(int role, bt_dev_t *out);
void bt_status(int role, bt_status_t *out);
void bt_set_on(int role, bool on);
void bt_forget(int role);		// forget the device (and its pairing)
void bt_find(bool on);			// the Find list: look for every device about
int bt_found(bt_found_t *out, int max);	// strongest first
void bt_take(int role, const bt_found_t *f);
bool bt_kestrel(bt_kestrel_t *out);
// Pairing: what the device asks, and the answer (ok false: refuse). bt_pair_code: the Pro's code typed beforehand
bool bt_pair_wanted(bt_pair_t *out);
void bt_pair_answer(bool ok, uint32_t code);
void bt_pair_code(uint32_t code);
// The chronograph: listen for shots (FX Pocket: a broadcast heard only while listening), the string since New string
void bt_listen(bool on);
bool bt_listening(uint32_t *left_s);
int bt_shots(bl_shot_t *out, int max);	// oldest first
void bt_shot_drop(int i);		// drop a shot from the numbers, or count it again
void bt_shots_new(void);
uint32_t bt_shots_serial(void);		// changes with every shot or change
// The rangefinder: its ranges into the calculator; the last one decoded
bool bt_take_ranges(void);
void bt_set_take_ranges(bool on);
bool bt_decoder(char *range, char *angle, size_t n);	// what was found: false when none
void bt_forget_decoder(void);
bool bt_range_last(double *m, double *deg, bool *has_deg, uint32_t *ms);
// The explorer (Learn): what the rangefinder sends, searched for the numbers it showed
void bt_explore(bool on, bool yards);
bool bt_exploring(void);
uint32_t bt_explore_seen(void);		// payloads since the last mark
int bt_explore_marks(void);
bool bt_explore_mark(const char *range, const char *angle);	// false: not a number
bool bt_explore_busy(void);		// reading what can be read before the mark counts
int bt_explore_report(char *out, size_t n);
bool bt_explore_can_use(void);
void bt_explore_use(void);
void bt_explore_undo(void);
const char *bt_explore_log(void);	// the file it writes what came in to, "" none
// From the UI loop: shots and ranges in, files written, pairing asked for (the screens' part: scr_bt_poll)
typedef struct {
	bool range;		// a new range for the calculator
	double m, deg;
	bool has_deg;
	int shots;		// new shots
	uint16_t fps10;		// the last one's
} bt_news_t;
bool bt_ui_poll(bt_news_t *news);

// ---- For the stack side -------------------------------------------------------------------------------------------
typedef struct {
	bool find, listen, explore;
	bt_dev_t dev[BT_ROLES];
	bool reads;		// the explorer wants the readable characteristics read (then btc_rf_reads_done)
	bool forget[BT_ROLES];	// drop that device's pairing and connection
	bool answered;		// a pairing answer is waiting
	bool pair_ok;
	uint32_t pair_code;
} btc_wants_t;
void btc_wants(btc_wants_t *w);		// takes the one-shot requests
void btc_state(int role, uint8_t state, const char *text);
void btc_rssi(int role, int8_t rssi);
void btc_heard(const uint8_t addr[6], uint8_t type, int8_t rssi, const bl_adv_t *adv);
void btc_kestrel(const bl_kestrel_t *k);
void btc_pro_data(const uint8_t *d, size_t n);
int btc_rf_source(const bl_uuid_t *uuid, uint8_t props);	// numbers the rangefinder's characteristics
void btc_rf_sources_clear(void);
void btc_rf_data(int src, const uint8_t *d, size_t n, bool read);
void btc_rf_reads_done(void);
// A pairing asks the user: true with *code when the answer is already there (a code typed beforehand)
bool btc_pair_ask(int role, uint8_t action, uint32_t num, uint32_t *code);
void btc_pair_end(void);

// The stack (bt_nimble.c on the T-Deck, a stand-in on the computer)
bool bt_stack_start(void);
#endif
