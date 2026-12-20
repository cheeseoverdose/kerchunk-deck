// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Which way a compass on the host port points (compass.h)
#include "ballistics/compass.h"
#if COMPASS_BUILT
#include <string.h>
#include "position/nmea.h"

#define FIELDS	7	// PTNBA: the address, then 6 (HDG 5)

static void nolock(void) {}
static void (*lock_fn)(void) = nolock;
static void (*unlock_fn)(void) = nolock;

static compass_t last;
static bool have;
static compass_aim_t aim;
static uint32_t aim_seq;
static bool aim_have;
static compass_set_t sets[COMPASS_SETS];
static uint8_t set_first, set_count;
static uint32_t set_seq;
static bool set_have;
static char op_names[COMPASS_OPS][COMPASS_NAME_MAX + 1];	// the operations' names, in the order they're queued
static uint8_t op_first, op_count;

void compass_set_lock(void (*lock)(void), void (*unlock)(void))
{
	lock_fn = lock != NULL ? lock : nolock;
	unlock_fn = unlock != NULL ? unlock : nolock;
}

// A heading or an angle in field i, 0.1 degree rounded, under 360: false when empty, malformed or out of range
static bool degrees(const char **f, const uint8_t *fl, uint8_t nf, uint8_t i, int32_t *out)
{
	uint32_t v;
	if (i >= nf || fl[i] == 0 || !nmea_number(f[i], fl[i], 2, &v) || v > 36000u) {
		return false;
	}
	*out = (int32_t)((v + 5u) / 10u);
	return true;
}

// An angle east (+) or west (-), from its number and its letter: 0 when it isn't there (and false when malformed)
static bool east(const char **f, const uint8_t *fl, uint8_t nf, uint8_t i, int32_t *out, bool *there)
{
	*out = 0;
	*there = i < nf && fl[i] != 0;
	if (!*there) {
		return true;
	}
	if (!degrees(f, fl, nf, i, out) || *out > 1800 || i + 1u >= nf || fl[i + 1u] != 1 ||
	    (f[i + 1u][0] != 'E' && f[i + 1u][0] != 'W')) {
		return false;
	}
	if (f[i + 1u][0] == 'W') {
		*out = -*out;
	}
	return true;
}

// An angle up (+) or down (-) in field i, 0.1 degree rounded, within 90 degrees: false when malformed or out of range
static bool signed_deg(const char **f, const uint8_t *fl, uint8_t i, int32_t *out)
{
	const char *p = f[i];
	uint8_t len = fl[i];
	bool neg = len > 0 && p[0] == '-';
	if (len > 0 && (p[0] == '-' || p[0] == '+')) {
		p++;
		len--;
	}
	uint32_t v;
	if (len == 0 || !nmea_number(p, len, 2, &v) || v > 9000u) {
		return false;
	}
	*out = (int32_t)((v + 5u) / 10u) * (neg ? -1 : 1);
	return true;
}

// An aim: taken when its sequence number isn't the last one's (it comes three times), its fields all well formed (a
// malformed one drops the sentence: half an aim is no aim). Fields: 1 sequence, 2 P or R, 3 bearing, 4 T or M,
// 5 incline, 6 range
static void aim_sentence(const char **f, const uint8_t *fl, uint8_t nf)
{
	uint32_t seq, range = 0;	// range: 0.1 m, then m
	int32_t deg = 0, incl = 0;
	bool has_deg = nf > 3 && fl[3] != 0, has_incl = nf > 5 && fl[5] != 0, has_range = nf > 6 && fl[6] != 0;
	if (nf < 3 || !nmea_number(f[1], fl[1], 0, &seq) || fl[2] != 1 || (f[2][0] != 'P' && f[2][0] != 'R') ||
	    (!has_deg && !has_incl && !has_range)) {
		return;
	}
	if (has_deg && (!degrees(f, fl, nf, 3, &deg) || nf < 5 || fl[4] != 1 || (f[4][0] != 'T' && f[4][0] != 'M'))) {
		return;
	}
	if (has_incl && !signed_deg(f, fl, 5, &incl)) {
		return;
	}
	if (has_range && (!nmea_number(f[6], fl[6], 1, &range) || (range = (range + 5u) / 10u) == 0 ||
			  range > COMPASS_AIM_RANGE_MAX)) {
		return;
	}
	lock_fn();
	if (!aim_have || seq != aim_seq) {
		aim_have = true;
		aim_seq = seq;
		aim.rangefinder = f[2][0] == 'R';
		aim.bearing = has_deg;
		aim.deg10 = (uint16_t)(deg % 3600);
		aim.true_north = has_deg && f[4][0] == 'T';
		aim.incline = has_incl;
		aim.incl10 = (int16_t)incl;
		aim.range_m = (uint16_t)range;
		aim.serial++;
	}
	unlock_fn();
}

// A setting: queued when its sequence number isn't the last one's (it comes three times). Fields: 1 sequence, 2 the
// value's index, 3 the value, a whole number with its sign. A malformed field drops the sentence
static void set_sentence(const char **f, const uint8_t *fl, uint8_t nf)
{
	uint32_t seq, index, v;
	if (nf < 4 || !nmea_number(f[1], fl[1], 0, &seq) || fl[2] == 0 || !nmea_number(f[2], fl[2], 0, &index) ||
	    index > 255u || fl[3] == 0) {
		return;
	}
	const char *p = f[3];
	uint8_t len = fl[3];
	bool neg = p[0] == '-';
	if (p[0] == '-' || p[0] == '+') {
		p++;
		len--;
	}
	if (len == 0 || !nmea_number(p, len, 0, &v) || v > (neg ? 32768u : 32767u)) {
		return;
	}
	lock_fn();
	if ((!set_have || seq != set_seq) && set_count < COMPASS_SETS) {
		set_have = true;
		set_seq = seq;
		compass_set_t *s = &sets[(set_first + set_count) % COMPASS_SETS];
		s->op = 0;
		s->index = (uint8_t)index;
		s->value = (int16_t)(neg ? -(int32_t)v : (int32_t)v);
		set_count++;
	}
	unlock_fn();
}

// An operation on a saved profile: queued with the settings, in order, when its sequence number isn't the last one's
// (one number for both). Fields: 1 sequence, 2 S, L, R or D, 3 the slot (0-8; 0 for S alone), 4 the name (1-16
// characters, not $ * , ! \ ^ ~, no space at either end; a rename and a new profile need it). A malformed field, or
// no room for it or its name, drops the sentence
static void op_sentence(const char **f, const uint8_t *fl, uint8_t nf)
{
	uint32_t seq, slot;
	if (nf < 4 || !nmea_number(f[1], fl[1], 0, &seq) || fl[2] != 1 || f[2][0] == '\0' ||
	    strchr("SLRD", f[2][0]) == NULL || fl[3] == 0 || !nmea_number(f[3], fl[3], 0, &slot) || slot > COMPASS_SLOTS) {
		return;
	}
	char op = f[2][0];
	uint8_t nl = nf > 4 ? fl[4] : 0;
	if (nl > COMPASS_NAME_MAX || (slot == 0 && op != 'S') || (nl == 0 && (op == 'R' || slot == 0))) {
		return;
	}
	for (uint8_t i = 0; i < nl; i++) {
		char c = f[4][i];
		if (c < 0x20 || c > 0x7e || strchr("$*,!\\^~", c) != NULL) {
			return;
		}
	}
	if (nl != 0 && (f[4][0] == ' ' || f[4][nl - 1u] == ' ')) {
		return;
	}
	lock_fn();
	if ((!set_have || seq != set_seq) && set_count < COMPASS_SETS && op_count < COMPASS_OPS) {
		set_have = true;
		set_seq = seq;
		compass_set_t *s = &sets[(set_first + set_count) % COMPASS_SETS];
		s->op = (uint8_t)op;
		s->index = (uint8_t)slot;
		s->value = 0;
		set_count++;
		char *name = op_names[(op_first + op_count) % COMPASS_OPS];
		memcpy(name, nl != 0 ? f[4] : "", nl);
		name[nl] = '\0';
		op_count++;
	}
	unlock_fn();
}

bool compass_nmea(const char *s, size_t n, uint32_t now_ms)
{
	const char *f[FIELDS];
	uint8_t fl[FIELDS];
	uint8_t nf = nmea_fields(s, n, f, fl, FIELDS);
	if (nf == 0 || fl[0] != 5) {
		return false;	// not a sentence, or not one of these
	}
	if (memcmp(f[0], "PTNBA", 5) == 0) {
		aim_sentence(f, fl, nf);
		return true;
	}
	if (memcmp(f[0], "PTNBS", 5) == 0) {
		set_sentence(f, fl, nf);
		return true;
	}
	if (memcmp(f[0], "PTNBP", 5) == 0) {
		op_sentence(f, fl, nf);
		return true;
	}
	const char *kind = f[0] + 2;	// after the talker
	bool hdt = memcmp(kind, "HDT", 3) == 0, hdm = memcmp(kind, "HDM", 3) == 0, hdg = memcmp(kind, "HDG", 3) == 0;
	if (!hdt && !hdm && !hdg) {
		return false;
	}
	int32_t deg;
	if (!degrees(f, fl, nf, 1, &deg)) {
		return true;	// a heading sentence without a heading (the sensor not ready): nothing taken
	}
	bool true_north = hdt;
	if (hdt || hdm) {
		// the reference letter, when there is one, is the sentence's own
		if (nf > 2 && fl[2] != 0 && (fl[2] != 1 || f[2][0] != (hdt ? 'T' : 'M'))) {
			return true;
		}
	} else {
		int32_t dev, var;
		bool dev_there, var_there;
		if (!east(f, fl, nf, 2, &dev, &dev_there) || !east(f, fl, nf, 4, &var, &var_there)) {
			return true;
		}
		deg += dev + var;
		true_north = var_there;
	}
	deg %= 3600;
	if (deg < 0) {
		deg += 3600;
	}
	lock_fn();
	last.deg10 = (uint16_t)deg;
	last.true_north = true_north;
	last.ms = now_ms;
	last.serial++;
	have = true;
	unlock_fn();
	return true;
}

bool compass_get(compass_t *out, uint32_t now_ms)
{
	lock_fn();
	*out = last;
	bool fresh = have && (int32_t)(now_ms - last.ms) < (int32_t)COMPASS_STALE_MS;
	unlock_fn();
	return fresh;
}

bool compass_aim(compass_aim_t *out)
{
	lock_fn();
	*out = aim;
	bool got = aim_have;
	unlock_fn();
	return got;
}

bool compass_set_next(compass_set_t *out, char *name)
{
	lock_fn();
	bool got = set_count > 0;
	name[0] = '\0';
	if (got) {
		*out = sets[set_first];
		set_first = (uint8_t)((set_first + 1u) % COMPASS_SETS);
		set_count--;
		if (out->op != 0 && op_count > 0) {
			memcpy(name, op_names[op_first], COMPASS_NAME_MAX + 1);
			op_first = (uint8_t)((op_first + 1u) % COMPASS_OPS);
			op_count--;
		}
	}
	unlock_fn();
	return got;
}
#endif
