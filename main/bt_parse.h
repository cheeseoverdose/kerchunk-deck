// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// What the Bluetooth devices send, worked out with no Bluetooth stack (host tested): advertising data, the Kestrel
// DROP's readings (as Kerchunk's kestrel_drop.py reads them), FX chronographs' shots (chrono.py), a shot string's
// numbers, and the rangefinder explorer (rangefinder_explorer.py): where in what a rangefinder sends the range and
// angle you typed are, and reading them from there once found. docs/bluetooth.md has the devices' details.
#ifndef BT_PARSE_H
#define BT_PARSE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// ---- UUIDs: 16 bytes in the air's order (least significant first), as NimBLE keeps them --------------------------
typedef struct {
	uint8_t b[16];
} bl_uuid_t;
// "12630000-cc25-497d-9854-9b6c02c77054", or 4 hex digits for a 16-bit UUID on the Bluetooth base
bool bl_uuid_parse(const char *s, bl_uuid_t *u);
void bl_uuid16(uint16_t v, bl_uuid_t *u);
bool bl_uuid_is16(const bl_uuid_t *u, uint16_t *v);
bool bl_uuid_eq(const bl_uuid_t *a, const bl_uuid_t *b);
// "fff1" for one on the base, else the whole UUID in lower case (n >= 37)
void bl_uuid_text(const bl_uuid_t *u, char *out, size_t n);

// ---- Advertising data (an advert and its scan response, parsed into one) -----------------------------------------
#define BL_ADV_SVCS 4
typedef struct {
	char name[32];
	uint8_t mfr[31];	// the first manufacturer data, its company first (2 bytes, little endian)
	uint8_t mfr_len;
	bl_uuid_t svc[BL_ADV_SVCS];	// service UUIDs (16-bit ones on the base)
	uint8_t nsvc;
} bl_adv_t;
void bl_adv_parse(const uint8_t *d, size_t n, bl_adv_t *a);	// adds to *a (zero it first)

// What a device looks like it is
enum { BL_K_OTHER, BL_K_KESTREL, BL_K_FX_PRO, BL_K_FX_POCKET, BL_K_RANGE, BL_K_N };
extern const char *const bl_kind_name[BL_K_N];
uint8_t bl_kind(const bl_adv_t *a);

// ---- Kestrel DROP D3 --------------------------------------------------------------------------------------------
// Its measurement service 12630000-cc25-497d-9854-9b6c02c77054: one characteristic per field, read (never written:
// 12630100.. are its settings, 85920000.. its command channel). A value is a flag byte (0x07 a reading, 0x00 none)
// then the number, little endian
enum { KD_TEMP, KD_RH, KD_HEAT, KD_DEW, KD_PRESS, KD_DA, KD_N };
typedef struct {
	uint16_t id;	// 0x0001: characteristic 12630001-...
	uint8_t nbytes;
	bool sign;
	const char *name;
} kd_field_t;
extern const kd_field_t kd_fields[KD_N];
// Units: temperature, heat index and dew point 0.01 C, humidity 0.01 %, station pressure 0.1 hPa, density altitude
// 0.1 m
typedef struct {
	bool have[KD_N];
	int32_t v[KD_N];
} bl_kestrel_t;
#define KD_NAME_HINT "D3 -"	// it advertises as "D3 - <serial>"
void bl_kestrel_uuid(int field, bl_uuid_t *u);	// field -1: the service
bool bl_kestrel_value(const uint8_t *d, size_t n, int field, int32_t *out);
// The NMEA MDA sentence for a reading, as Kerchunk's bridge sends the DM-32UV ("$WIMDA,...*hh\r\n"): its length
int bl_kestrel_mda(const bl_kestrel_t *k, char *out, size_t n);

// ---- FX chronographs ---------------------------------------------------------------------------------------------
// Pocket V2 and D1: manufacturer data under company 0x0059: 0x30, a length, the firmware, the model (57 65 FD CE V2,
// 57 65 FD CD D1), the battery %, the shot counter and the last shot's fps (big endian). A shot is the counter
// moving on. Pocket Pro: service 5445883a-3cab-42e5-b625-ca4e243f5a2c, characteristic ...5a2d notifies each shot as
// ASCII "fps,angle,bc,drag"; it pairs once with the 6-digit code its About screen shows
enum { FX_NONE, FX_V2, FX_D1, FX_POCKET, FX_PRO };
extern const char *const bl_fx_name[5];
typedef struct {
	uint8_t model;
	uint8_t battery;
	uint16_t counter, fps;
	char fw[10];
} bl_fx_adv_t;
bool bl_fx_adv(const uint8_t *mfr, size_t n, bl_fx_adv_t *out);	// mfr with its company id first
typedef struct {
	float fps, angle, bc;
	char drag[4];	// "G1", "G7", "RA4", "GA" or ""
} bl_fx_shot_t;
bool bl_fx_pro(const uint8_t *d, size_t n, bl_fx_shot_t *out);
void bl_fx_pro_uuid(bool shot_char, bl_uuid_t *u);
// A broadcaster's counter: true for a new shot (missed: shots before it that weren't heard). The first count heard
// isn't one (that shot came before we listened); a count going back is the chronograph started again
typedef struct {
	bool have;
	uint16_t last;
} bl_fx_counter_t;
bool bl_fx_count(bl_fx_counter_t *c, uint16_t counter, int *missed);

// ---- A shot string -----------------------------------------------------------------------------------------------
typedef struct {
	uint32_t t;		// app_time(): seconds since 2000 (0: the clock wasn't set)
	uint16_t fps10;		// 0.1 fps
	uint8_t dropped;	// left out of the numbers
	uint8_t model;		// FX_*
} bl_shot_t;
typedef struct {
	int n;
	int32_t avg10, sd10, es10, lo10, hi10;	// 0.1 fps; sd10 needs two shots (a sample's: n - 1)
	bool sd;
} bl_stats_t;
bool bl_stats(const bl_shot_t *s, int n, bl_stats_t *out);	// false: no shot counts

// ---- The rangefinder explorer ------------------------------------------------------------------------------------
// Each mark is what the rangefinder showed (range, and angle if it shows one) and what came in since the last mark:
// every place that could hold those numbers (byte offset, encoding, unit, scale) is a candidate; the places that held
// them in every mark are what's left. Range a few targets at different distances, uphill and down
enum { RK_RANGE, RK_ANGLE, RK_LEVEL, RK_N };	// the horizontal distance: from the range and angle typed
enum { RL_M, RL_YD, RL_DEG, RL_DEG90, RL_ABSDEG, RL_COS, RL_RAD, RL_N };
enum { RE_U8, RE_I8, RE_U16LE, RE_I16LE, RE_U16BE, RE_I16BE, RE_U24LE, RE_I24LE, RE_U24BE, RE_I24BE, RE_U32LE,
       RE_I32LE, RE_U32BE, RE_I32BE, RE_BCD16, RE_BCD24, RE_BCD32, RE_F32LE, RE_F32BE, RE_F64LE, RE_F64BE, RE_ASCII,
       RE_N };
extern const char *const rfx_enc_name[RE_N];
typedef struct {
	uint8_t src;		// the source (a characteristic, or the advert): the caller's numbering
	uint8_t enc;		// RE_*
	uint8_t label;		// RL_*
	uint8_t scale;		// 10^scale: the number sent is the value x that
	int16_t at;		// byte offset; for RE_ASCII the number's place in the text (0 the first)
} rfx_key_t;
#define RF_CAND 160		// candidates kept per kind
#define RF_PEND 96		// payloads kept between marks
#define RF_PAYLOAD 64		// bytes kept of each
typedef struct {
	bool yards;			// the rangefinder shows yards
	int marks;			// targets marked
	int nk[RK_N];			// marks that had each kind
	rfx_key_t cand[RK_N][RF_CAND];	// the places left
	int ncand[RK_N];
	bool full[RK_N];		// a mark found more than RF_CAND: some were left out
	// the last mark undone takes these back
	rfx_key_t prev[RK_N][RF_CAND];
	int nprev[RK_N], nkprev[RK_N];
	bool can_undo;
	// what came since the last mark (the newest RF_PEND)
	struct {
		uint8_t src, n;
		uint8_t d[RF_PAYLOAD];
	} pend[RF_PEND];
	int npend, pend_head;
	uint32_t seen;			// payloads since the last mark (including those that fell out)
} rfx_explorer_t;
void rfx_init(rfx_explorer_t *x, bool yards);
void rfx_payload(rfx_explorer_t *x, uint8_t src, const uint8_t *d, size_t n);
// A target: the range and the angle as the rangefinder showed them (text, as typed: the decimals set the tolerance;
// angle "" for none). Returns false for a range that isn't a number. found[k]: the candidates this mark had
bool rfx_mark(rfx_explorer_t *x, const char *range, const char *angle, int found[RK_N]);
void rfx_undo(rfx_explorer_t *x);
// The candidates of a kind, best first (plain encodings, then the source, then the offset): how many
int rfx_best(const rfx_explorer_t *x, int kind, rfx_key_t *out, int max);
// "meters in 1/10, u16le" (n >= 48)
void rfx_describe(const rfx_key_t *k, char *out, size_t n);
// Every place in d holding value (in the units shown) to within tol: up to max keys, of source src
int rfx_hits(const uint8_t *d, size_t n, uint8_t src, int kind, double value, double tol, bool yards, rfx_key_t *out,
	    int max);
double rfx_tolerance(int decimals);
// Reading a value from a place: the number in the key's unit (meters or yards, degrees, cosine, radians)
bool rfx_decode(const rfx_key_t *k, const uint8_t *d, size_t n, double *out);
// What a decoded number means: meters for a range, degrees for an angle (|deg| and cos have no sign)
double rfx_meters(const rfx_key_t *k, double v);
double rfx_degrees(const rfx_key_t *k, double v);
#endif
