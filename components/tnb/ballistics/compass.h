// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Which way a compass on the host port points, for the calculator's Coriolis bearing (docs/spec/ballistics.md 7.2): a
// bridge (the Pi) sends an NMEA 0183 heading sentence as a bare '$' line, the way the weather instrument's MDA comes in
// (core/aprs/aprs_host.c, docs/spec/weather.md 2). Any talker, with its checksum:
//
//   HDT  heading, degrees true                       $HCHDT,87.5,T*hh
//   HDG  the sensor's heading, its deviation and     $HCHDG,66.8,0.2,E,20.5,E*hh
//        the magnetic variation, E or W: true with the variation (heading + deviation + variation), magnetic without
//   HDM  heading, degrees magnetic                   $HCHDM,67.0,M*hh
//
// The newest counts for COMPASS_STALE_MS.
//
// And an aim (docs/spec/ballistics.md 7.3): the bearing, the angle up or down and the range to a target, taken once,
// for the calculator's typed bearing, incline and range: from a phone (the Pi's Sight page) or a rangefinder. A
// sentence of our own, sent three times, the same sequence number in each:
//
//   $PTNBA,<sequence>,<P|R>,<bearing>,<T|M>,<incline>,<range>*hh     $PTNBA,4182,P,87.6,T,-12.4,*hh
//
// from the phone (P) or a rangefinder (R); a bearing in degrees, true or magnetic, an incline in degrees, up positive,
// and the range along the line of sight in meters: any of them may be empty, not all.
//
// And a setting of the calculator's profile (docs/spec/ballistics.md 7.4), from the Pi's settings page: one of the
// profile's values (its index in the record, docs/spec/ballistics.md 4) as it is stored, applied as the radio's own
// row or picker applies it. Sent three times, the same sequence number in each; each new one is queued:
//
//   $PTNBS,<sequence>,<index>,<value>*hh                              $PTNBS,4183,7,200*hh  (the zero range, 200 m)
//
// And an operation on the calculator's saved profiles (docs/spec/ballistics.md 4.2), from the same page: save the
// calculator's values into profile <slot> (S; slot 0: the first free one, under the name), load it (L), rename it (R),
// delete it (D). Queued with the settings, in the order they came, under one sequence number with them:
//
//   $PTNBP,<sequence>,<S|L|R|D>,<slot>,<name>*hh                       $PTNBP,4184,S,0,Tikka 308*hh
//
// The name: 1 to COMPASS_NAME_MAX printable characters but $ * , ! \ ^ ~, not starting or ending with a space. A
// rename and a new profile need one; a save over a profile keeps its name when it's empty, a load and a delete ignore it
//
// The host link task writes, the UI task reads: every call takes the lock set with compass_set_lock (short copies
// only). Built with the calculator where the weather instrument's lines come in
#ifndef BALLISTICS_COMPASS_H
#define BALLISTICS_COMPASS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config.h"

#define COMPASS_BUILT		(CONFIG_BALLISTICS && CONFIG_WEATHER)
// A compass sends a heading a second or more: one older than this is the compass gone (unplugged, or the bridge's
// program stopped)
#define COMPASS_STALE_MS	5000u

typedef struct {
	uint16_t deg10;		// 0.1 degree, 0..3599
	bool true_north;	// from true north; else from magnetic north (a magnetic heading without its variation)
	uint32_t ms;		// when it came (the clock compass_nmea was given)
	uint32_t serial;	// moves with every heading taken
} compass_t;

#define COMPASS_AIM_RANGE_MAX	9999u	// meters
typedef struct {
	bool rangefinder;	// from a rangefinder; else a phone
	bool bearing;		// a bearing came ...
	uint16_t deg10;		// ... 0.1 degree, 0..3599
	bool true_north;	// ... from true north; else magnetic
	bool incline;		// an incline came ...
	int16_t incl10;		// ... 0.1 degree, up positive, -900..900
	uint16_t range_m;	// the range along the line of sight, meters (0: none came)
	uint32_t serial;	// moves with every new aim (a sequence number not seen last)
} compass_aim_t;

#define COMPASS_SETS	16	// settings and operations queued for the UI task (a newer one past these is dropped)
#define COMPASS_OPS	2	// ... of them operations on the saved profiles (their names wait here)
#define COMPASS_SLOTS	8	// the saved profiles' slots, 1-8
#define COMPASS_NAME_MAX 16	// a saved profile's name, characters at most
typedef struct {
	uint8_t op;		// 0: a setting; 'S', 'L', 'R', 'D': an operation on a saved profile
	uint8_t index;		// a setting's: the profile value's index (BP_*); an operation's: the slot (0: a free one)
	int16_t value;		// a setting's: as stored
} compass_set_t;

void compass_set_lock(void (*lock)(void), void (*unlock)(void));
// A '$' line from the host port: true when it is a heading sentence (HDT, HDG, HDM), an aim (PTNBA), a setting
// (PTNBS) or an operation on the saved profiles (PTNBP), taken or not
bool compass_nmea(const char *s, size_t n, uint32_t now_ms);
// The newest heading while it is fresh
bool compass_get(compass_t *out, uint32_t now_ms);
// The newest aim since the radio started (false: none)
bool compass_aim(compass_aim_t *out);
// The oldest setting or operation not taken yet, taken (false: none); an operation's name with it in name (at least
// COMPASS_NAME_MAX + 1 bytes; "" for a setting)
bool compass_set_next(compass_set_t *out, char *name);

#endif
