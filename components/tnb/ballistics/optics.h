// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Riflescopes and reticles for the scope simulator (docs/spec/ballistics.md 5): each scope's power range, field of view,
// focal plane, turret clicks and travel as its maker publishes them, and its reticles as patterns of marks at their
// published spacings (drawn generically: the marks' layout, not the maker's etching). Angles in microradians; a
// reticle's or a turret's own steps in thousandths of its unit (a mil or a minute of angle), "m-units".
#ifndef BALLISTICS_OPTICS_H
#define BALLISTICS_OPTICS_H

#include <stdint.h>
#include <stdbool.h>

enum { OPT_MIL, OPT_MOA };

// How a reticle is laid out
enum {
	RS_HASH,	// a crosshair with hash marks, thick bars beyond its reach
	RS_TREE,	// the same with a holdover tree of dots under the center
	RS_BDC,		// a crosshair with holdover points (bullet drop compensating) and their wind dots
	RS_DUPLEX,	// heavy posts that end at the reach, a fine crosshair between
	RS_FOUR,	// as the duplex with no top post (a "number 4")
	RS_P4,		// hash marks to the reach, thick bars beyond, a range bracket under the center
	RS_HORSESHOE,	// a horseshoe around the center, a tree under it
	RS_CROSS,	// a plain crosshair
	RS_PTC,		// progressively thick: fine lines that taper out to heavy posts, numbered hash marks along the
			// horizontal (wind) and down the vertical (holdovers)
	RS_DOT,		// a red dot sight's dot alone (its diameter in dot)
	RS_LED,		// an etched crosshair with wind marks and a tree of small crosses, a column of lights under the
			// center that the scope's rangefinder lights at the holdover
	RS_IRON,	// iron sights: no reticle, the pistol's own sights over the range (the simulator draws them)
};

typedef struct {
	const char *name;
	uint8_t unit;		// OPT_MIL, OPT_MOA: what its marks measure
	uint8_t style;		// RS_*
	uint16_t dot;		// center dot's diameter (0: none)
	uint16_t fine, fine_to;	// the fine scale near the center: its step and reach (0: none)
	uint16_t minor, major;	// hash marks: the short and the long ones' step (0: none)
	uint16_t reach;		// the fine lines reach this far from the center; the heavy bars or posts start there
	uint16_t bar;		// the heavy bars' or posts' width (0: none)
	uint16_t tree_row, tree_to, tree_dot;	// the tree: a row every tree_row down to tree_to, dots every tree_dot
				// (RS_PTC: fine_to and tree_to are how far the numbered marks go across and down)
	const uint16_t *bdc;	// RS_BDC, RS_P4, RS_HORSESHOE: holds (pairs: how far down, the wind dots either side), 0 ends
	uint8_t approx;		// the maker publishes no full table: the layout is approximate
} opt_reticle_t;

enum {
	RET_APR1C_MIL, RET_APR2D_MIL, RET_APR1C_MOA, RET_APR2D_MOA, RET_EHR1C_MOA, RET_EHR1D_MOA, RET_MPR1C_MIL,
	RET_MPR1C_MOA, RET_MPR1D_MIL, RET_RAPTR1, RET_RAPTR1F, RET_RAPTR1S, RET_LPR1D_MIL, RET_LPR1D_BDC, RET_L4A,
	RET_DUPLEX_IRIS, RET_DUPLEX_VX5, RET_P4FL_MIL, RET_P4FL_MOA, RET_HYPR_MIL, RET_X177, RET_WIND_MOA, RET_RC_MOA,
	RET_3PW_MOA, RET_DOT2, RET_MIL_HASH, RET_MOA_HASH, RET_CROSS, RET_GLOCK, RET_BEAD, RET_COUNT
};
#define RET_NONE	0xFFu

#define OPT_FFP		0x01u	// first focal plane: the reticle grows with the power
#define OPT_FIXED	0x02u	// one power only
#define OPT_DIGITAL	0x04u	// the reticle is drawn on a display and moved, not turrets (it acts the same here)
#define OPT_GUESS	0x08u	// a figure the maker doesn't publish was assumed (docs/spec/ballistics.md 5)
#define OPT_ILLUM	0x10u	// the reticle lights up (the simulator's night vision range takes only these)
#define OPT_LRF		0x20u	// a laser rangefinder and ballistic computer light the holdover on the reticle (a hold
				// scope: its capped turrets stay at zero)
#define OPT_DOT		0x80u	// a red dot sight with no turrets: zeroed at 50 m for good, held over or under
#define OPT_IRON	0x100u	// a pistol's iron sights: no glass, no turrets, no power; their own height over the bore,
				// regulated for 25 m with the top of the front post on the mark (docs/spec/ballistics.md 5.5)
#define OPT_BEAD	0x200u	// with OPT_IRON: a shotgun's bead at the end of its rib, looking down the rib; the pattern
				// centered on the bead at 37 m (40 yd)
#define OPT_PEK		0x40u	// a clickless elevation dial read by a sensor: a display in the view shows the distance
				// it is dialed for, the wind hold there, the rifle's cant and angle

typedef struct {
	const char *name;
	uint16_t mag_lo10, mag_hi10;	// power, x10
	uint16_t fov_lo_cm, fov_hi_cm;	// field of view at 100 m at the lowest and highest power, cm
	uint16_t cal10;		// second focal plane: the power the reticle's marks are true at, x10
	uint8_t objective_mm;
	uint16_t flags;		// OPT_*
	uint8_t unit;		// the turrets' unit
	uint16_t click_m;	// one click, m-units (0.1 mil: 100; 1/4 MOA: 250)
	uint16_t rev_m;		// one turn of the elevation turret, m-units / 10 (10 mil: 1000; 25 MOA: 2500)
	uint16_t elev_t, wind_t;	// the turrets' whole travel, tenths of the unit
	uint16_t dial_t;	// the elevation dial's own limit above zero, tenths (0: half the travel)
	uint8_t reticles[4];	// RET_*, RET_NONE after the last
	uint8_t turret;		// TU_*: how the elevation turret shows its turn
	int8_t zero_stop;	// clicks below zero the zero stop allows (-1: no stop, down to the travel's end)
} opt_scope_t;

// Elevation turrets as their makers build them: numbers on the knob alone; Element's RevTrak (Theos, Nexus Gen 2), a
// window under the knob whose flag turns from 1 to 2 in the second turn, the knob's upper row of numbers for it;
// Element's Helix Gen 2, a knob that climbs as it turns, uncovering a scale on its base, a mark and its value a turn; Leupold's CDS-ZL2, the zero lock's button on the cap
// sinks once a whole turn is dialed; Schmidt & Bender's double turn, a colored band under the knob in the second turn;
// capped turrets (dialed with the cap off), numbers alone; Burris's PEK, a clickless knob with lasered quarter-minute
// marks
enum { TU_PLAIN, TU_REVTRAK, TU_RISE, TU_ZL2, TU_DT, TU_CAPPED, TU_PEK };

// The Eliminator's lights: 177 points 1/5 MOA apart at 20x (Burris), so down 35.2 MOA; the highest holdover it shows
// at low power
#define OPT_LED_PITCH	200	// thousandths of a minute between the lights at 20x
#define OPT_LED_POINTS	177
#define OPT_LED_MOA20	35
#define OPT_LED_MOA_MAX	63

#define OPT_SCOPES	43	// the table's scopes; the custom one after them is built from the profile
extern const opt_scope_t opt_scopes[OPT_SCOPES];
// The custom scope (the profile's): its unit and click, focal plane and power range, with the field of a common
// riflescope (6 m at 100 m at 10x) and a plain hash reticle in its unit
void opt_custom(opt_scope_t *s, uint8_t unit, uint16_t click_m, bool ffp, uint16_t mag_lo10, uint16_t mag_hi10);
extern const opt_reticle_t opt_reticles[RET_COUNT];

// One m-unit (a thousandth of a mil or a minute of angle) in picoradians
static inline uint32_t opt_unit_prad(uint8_t unit) { return unit == OPT_MOA ? 290888u : 1000000u; }
// m-units in microradians (rounded), and back
int32_t opt_m_to_urad(int32_t m, uint8_t unit);
int32_t opt_urad_to_m(int32_t urad, uint8_t unit);
// The field of view at 100 m at a power (x10), cm: the published ends, the field times the power taken as linear
// between them (a scope's apparent field changes little over its range)
uint32_t opt_fov_cm(const opt_scope_t *s, uint16_t mag10);
// The reticles a scope offers, and how many
uint8_t opt_reticle_count(const opt_scope_t *s);

#endif
