// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// The riflescopes and reticles (optics.h). Figures from the makers' product pages and manuals (Element Optics,
// Schmidt & Bender, Leupold), December 2026; a figure a maker doesn't publish is assumed and the scope marked
// OPT_GUESS. A reticle's layout is its published spacings drawn as plain marks; approx: only some are published
#include "config.h"
#include "optics.h"

// The tables are the range simulator's (CONFIG_BALLISTICS_SIM); the calculator alone uses only the custom scope
#if CONFIG_BALLISTICS_SIM
#define R(...)	{ __VA_ARGS__, RET_NONE, RET_NONE, RET_NONE }

// Holds under the center: how far down, and the wind dots' distance either side (0: none), m-units; 0 ends
static const uint16_t raptr1[] = { 290, 0, 700, 260, 1660, 410, 2820, 550, 0 };
static const uint16_t raptr1f[] = { 2400, 890, 5800, 1410, 9600, 0, 0 };
static const uint16_t raptr1s[] = { 2400, 900, 5800, 1400, 9600, 0, 0 };
static const uint16_t lpr_bdc[] = { 4000, 1500, 8000, 2500, 13000, 3500, 0 };
// The P4's range bracket: steps that a 50 cm target fills at 500, 400, 300 and 200 m (the step's height), and the
// bracket's width either side
static const uint16_t p4_mil[] = { 1000, 500, 1250, 500, 1670, 500, 2500, 500, 0 };
static const uint16_t p4_moa[] = { 3440, 1720, 4300, 1720, 5730, 1720, 8590, 1720, 0 };

const opt_reticle_t opt_reticles[RET_COUNT] = {
	// name, unit, style, dot, fine, fine_to, minor, major, reach, bar, tree_row, tree_to, tree_dot, holds, approx
	[RET_APR1C_MIL] = { "APR-1C MRAD", OPT_MIL, RS_HASH, 75, 100, 1000, 500, 1000, 10000, 300, 0, 0, 0, 0, 1 },
	[RET_APR2D_MIL] = { "APR-2D MRAD", OPT_MIL, RS_TREE, 75, 100, 1000, 200, 1000, 10000, 300, 1000, 10000, 500, 0,
			    1 },
	[RET_APR1C_MOA] = { "APR-1C MOA", OPT_MOA, RS_HASH, 250, 250, 2000, 1000, 2000, 30000, 1000, 0, 0, 0, 0, 1 },
	[RET_APR2D_MOA] = { "APR-2D MOA", OPT_MOA, RS_TREE, 250, 250, 2000, 500, 2000, 30000, 1000, 2000, 30000, 1000,
			    0, 1 },
	[RET_EHR1C_MOA] = { "EHR-1C MOA", OPT_MOA, RS_HASH, 0, 0, 0, 1000, 2000, 20000, 1000, 0, 0, 0, 0, 1 },
	[RET_EHR1D_MOA] = { "EHR-1D MOA", OPT_MOA, RS_TREE, 250, 0, 0, 1000, 2000, 20000, 1000, 2000, 20000, 2000, 0,
			    1 },
	[RET_MPR1C_MIL] = { "MPR-1C MRAD", OPT_MIL, RS_HASH, 100, 250, 250, 500, 1000, 8000, 300, 0, 0, 0, 0, 1 },
	[RET_MPR1C_MOA] = { "MPR-1C MOA", OPT_MOA, RS_HASH, 250, 1000, 1000, 1000, 2000, 25000, 1000, 0, 0, 0, 0, 1 },
	[RET_MPR1D_MIL] = { "MPR-1D MRAD", OPT_MIL, RS_TREE, 100, 250, 250, 500, 1000, 8000, 300, 1000, 6000, 1000, 0,
			    1 },
	[RET_RAPTR1] = { "RAPTR-1", OPT_MIL, RS_BDC, 200, 0, 0, 0, 0, 6000, 300, 0, 0, 0, raptr1, 0 },
	[RET_RAPTR1F] = { "RAPTR-1F", OPT_MOA, RS_BDC, 450, 0, 0, 0, 0, 20000, 1000, 0, 0, 0, raptr1f, 0 },
	[RET_RAPTR1S] = { "RAPTR-1S", OPT_MOA, RS_BDC, 450, 0, 0, 0, 0, 20000, 1000, 0, 0, 0, raptr1s, 0 },
	[RET_LPR1D_MIL] = { "LPR-1D MRAD", OPT_MIL, RS_TREE, 200, 0, 0, 500, 1000, 8000, 400, 1000, 6000, 1000, 0, 1 },
	[RET_LPR1D_BDC] = { "LPR-1D BDC", OPT_MOA, RS_BDC, 600, 0, 0, 0, 0, 25000, 1500, 0, 0, 0, lpr_bdc, 1 },
	[RET_L4A] = { "L4A", OPT_MIL, RS_FOUR, 300, 0, 0, 0, 0, 5000, 600, 0, 0, 0, 0, 1 },
	[RET_DUPLEX_IRIS] = { "Duplex", OPT_MOA, RS_DUPLEX, 0, 0, 0, 0, 0, 12000, 1500, 0, 0, 0, 0, 1 },
	[RET_DUPLEX_VX5] = { "Duplex", OPT_MOA, RS_DUPLEX, 0, 0, 0, 0, 0, 14000, 1400, 0, 0, 0, 0, 1 },
	[RET_P4FL_MIL] = { "P4 Fine MRAD", OPT_MIL, RS_P4, 0, 0, 0, 500, 1000, 10000, 400, 0, 0, 0, p4_mil, 0 },
	[RET_P4FL_MOA] = { "P4 Fine MOA", OPT_MOA, RS_P4, 0, 0, 0, 2000, 4000, 34000, 1400, 0, 0, 0, p4_moa, 1 },
	[RET_HYPR_MIL] = { "Digital MRAD", OPT_MIL, RS_HASH, 100, 0, 0, 500, 1000, 10000, 0, 0, 0, 0, 0, 1 },
	// Burris publishes no full tables for these: the Eliminator's etching is laid out from reviews (hash marks along
	// the horizontal, a sparse tree of small crosses), the others from their manuals' partial figures (marks every
	// minute numbered every two, the taper starting 13 MOA out, 10 MOA on the Wind MOA)
	[RET_X177] = { "X177", OPT_MOA, RS_LED, 0, 0, 10000, 2000, 0, 25000, 1500, 5000, 35000, 5000, 0, 1 },
	[RET_WIND_MOA] = { "Wind MOA", OPT_MOA, RS_PTC, 0, 0, 10000, 1000, 2000, 10000, 2000, 0, 0, 0, 0, 1 },
	[RET_RC_MOA] = { "RC-MOA", OPT_MOA, RS_PTC, 0, 0, 8000, 1000, 2000, 13000, 2000, 0, 12000, 0, 0, 1 },
	[RET_DOT2] = { "2 MOA dot", OPT_MOA, RS_DOT, 2000, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
	[RET_3PW_MOA] = { "3PW-MOA", OPT_MOA, RS_PTC, 0, 0, 10000, 1000, 2000, 13000, 4300, 0, 10000, 0, 0, 1 },
	[RET_MIL_HASH] = { "Mil hash", OPT_MIL, RS_HASH, 0, 0, 0, 500, 1000, 10000, 300, 0, 0, 0, 0, 0 },
	[RET_MOA_HASH] = { "MOA hash", OPT_MOA, RS_HASH, 0, 0, 0, 2000, 10000, 30000, 1000, 0, 0, 0, 0, 0 },
	[RET_CROSS] = { "Crosshair", OPT_MIL, RS_CROSS, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
	[RET_GLOCK] = { "White U, white dot", OPT_MOA, RS_IRON, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
	[RET_BEAD] = { "Brass bead, mid bead", OPT_MOA, RS_IRON, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },
};

#define MIL	OPT_MIL, 100	// 0.1 mil clicks
#define MOA	OPT_MOA, 250	// 1/4 MOA clicks
#define FFP	OPT_FFP
#define FIX	(OPT_FFP | OPT_FIXED)
#define IL	OPT_ILLUM	// an illuminated reticle: the Helix HD, HDLR and HD Compact, Titan, Nexus, Theos,
				// Immersive, HYPR-7, the S&B P4FL, the Eliminator 6 and the Veracity PH from 2024; not the
				// Helix Gen 1 and 2, the Iris, the Duplexes or the first Veracity PH (its display lights, its
				// reticle doesn't)
#define MOA8	OPT_MOA, 125	// 1/8 MOA clicks
#define MOA10	OPT_MOA, 100	// clickless, read to 1/10 MOA

const opt_scope_t opt_scopes[OPT_SCOPES] = {
	// name, power, field at 100 m (cm), SFP's true power, objective, flags, unit and click, a turn (m-units / 10),
	// elevation and windage travel and the dial's limit (tenths), reticles
	{ "Element Helix HD 1-8x24 SFP", 10, 80, 4100, 513, 80, 24, IL, MIL, 600, 400, 400, 0,
	  R(RET_L4A), TU_CAPPED, -1 },
	{ "Element Helix 4-16x44 FFP MOA", 40, 160, 1010, 250, 0, 44, FFP, MOA, 2000, 900, 450, 0,
	  R(RET_MPR1C_MOA), TU_RISE, 0 },
	{ "Element Helix 4-16x44 FFP MRAD", 40, 160, 1010, 250, 0, 44, FFP, MIL, 800, 261, 130, 0,
	  R(RET_MPR1C_MIL), TU_RISE, 0 },
	{ "Element Helix 6-24x50 FFP MOA", 60, 240, 670, 170, 0, 50, FFP, MOA, 2000, 650, 400, 0,
	  { RET_APR1C_MOA, RET_APR2D_MOA, RET_NONE, RET_NONE }, TU_RISE, 0 },
	{ "Element Helix 6-24x50 FFP MRAD", 60, 240, 670, 170, 0, 50, FFP, MIL, 800, 189, 116, 0,
	  { RET_APR1C_MIL, RET_APR2D_MIL, RET_NONE, RET_NONE }, TU_RISE, 0 },
	{ "Element Helix 6-24x50 SFP MOA", 60, 240, 670, 170, 240, 50, 0, MOA, 2000, 650, 400, 0,
	  R(RET_APR1C_MOA), TU_RISE, 0 },
	{ "Element Helix 6-24x50 SFP MRAD", 60, 240, 670, 170, 240, 50, 0, MIL, 800, 189, 116, 0,
	  R(RET_APR1C_MIL), TU_RISE, 0 },
	{ "Element Helix HD 2-16x50 SFP", 20, 160, 2020, 251, 80, 50, IL, MIL, 600, 290, 130, 0,
	  R(RET_RAPTR1), TU_CAPPED, -1 },
	{ "Element Helix HDLR 2-16x50 MRAD", 20, 160, 2020, 251, 160, 50, IL, MIL, 600, 290, 130, 0,
	  R(RET_APR1C_MIL), TU_PLAIN, 0 },
	{ "Element Helix HDLR 2-16x50 MOA", 20, 160, 2020, 251, 160, 50, OPT_GUESS | IL, MOA, 2000, 1000, 450, 0,
	  R(RET_APR1C_MOA), TU_PLAIN, 0 },
	{ "Element Helix HD 2-12x42 SFP", 20, 120, 2100, 350, 80, 42, IL, MOA, 2500, 1350, 1350, 0,
	  R(RET_RAPTR1F), TU_CAPPED, -1 },
	{ "Element Titan 5-25x56 FFP MOA", 50, 250, 800, 160, 0, 56, FFP | IL, MOA, 2500, 900, 500, 0,
	  { RET_APR1C_MOA, RET_APR2D_MOA, RET_NONE, RET_NONE }, TU_PLAIN, 0 },
	{ "Element Titan 5-25x56 FFP MRAD", 50, 250, 800, 160, 0, 56, FFP | IL, MIL, 1000, 262, 145, 0,
	  { RET_APR1C_MIL, RET_APR2D_MIL, RET_NONE, RET_NONE }, TU_PLAIN, 0 },
	{ "Element Titan 3-18x50 FFP MOA", 30, 180, 1375, 228, 0, 50, FFP | IL, MOA, 2500, 1500, 500, 0,
	  R(RET_APR2D_MOA), TU_PLAIN, 0 },
	{ "Element Titan 3-18x50 FFP MRAD", 30, 180, 1375, 228, 0, 50, FFP | IL, MIL, 1000, 436, 145, 0,
	  R(RET_APR2D_MIL), TU_PLAIN, 0 },
	{ "Element Nexus 4-25x50 FFP MOA", 40, 250, 970, 160, 0, 50, FFP | IL, MOA, 2500, 1000, 400, 0,
	  { RET_APR1C_MOA, RET_APR2D_MOA, RET_NONE, RET_NONE }, TU_REVTRAK, 5 },
	{ "Element Nexus 4-25x50 FFP MRAD", 40, 250, 970, 160, 0, 50, FFP | IL, MIL, 1000, 290, 116, 0,
	  { RET_APR1C_MIL, RET_APR2D_MIL, RET_NONE, RET_NONE }, TU_REVTRAK, 5 },
	{ "Element Nexus 5-20x50 FFP MOA", 50, 200, 780, 190, 0, 50, FFP | IL, MOA, 2000, 800, 500, 0,
	  { RET_EHR1C_MOA, RET_EHR1D_MOA, RET_NONE, RET_NONE }, TU_PLAIN, 0 },
	{ "Element Nexus 5-20x50 FFP MRAD", 50, 200, 780, 190, 0, 50, FFP | IL, MIL, 1000, 232, 145, 0,
	  { RET_APR1C_MIL, RET_APR2D_MIL, RET_NONE, RET_NONE }, TU_PLAIN, 0 },
	{ "Element Theos 2-10x42 FFP MRAD", 20, 100, 1900, 380, 0, 42, FFP | IL, MIL, 1200, 430, 290, 0,
	  R(RET_MPR1D_MIL), TU_REVTRAK, 5 },
	{ "Element Theos 6-36x56 FFP MOA", 60, 360, 680, 110, 0, 56, FFP | IL, MOA, 3000, 1000, 400, 0,
	  R(RET_APR2D_MOA), TU_REVTRAK, 5 },
	{ "Element Theos 6-36x56 FFP MRAD", 60, 360, 680, 110, 0, 56, FFP | IL, MIL, 1200, 290, 116, 0,
	  R(RET_APR2D_MIL), TU_REVTRAK, 5 },
	{ "Element Iris 4-12x44 SFP", 40, 120, 870, 290, 80, 44, 0, MOA, 1200, 650, 650, 0,
	  R(RET_RAPTR1S), TU_CAPPED, -1 },
	{ "Element Iris 3-9x40 SFP", 30, 90, 1160, 380, 90, 40, 0, MOA, 1200, 800, 800, 0,
	  R(RET_DUPLEX_IRIS), TU_CAPPED, -1 },
	{ "Element Immersive 5x30 MRAD", 50, 50, 1020, 1020, 0, 30, FIX | IL, MIL, 600, 280, 280, 0,
	  R(RET_LPR1D_MIL), TU_PLAIN, -1 },
	{ "Element Immersive 5x30 MOA", 50, 50, 1020, 1020, 0, 30, FIX | IL, MOA, 1500, 830, 830, 0,
	  R(RET_LPR1D_BDC), TU_PLAIN, -1 },
	{ "Element Immersive 10x40 MRAD", 100, 100, 1140, 1140, 0, 40, FIX | IL, MIL, 600, 280, 280, 0,
	  R(RET_APR1C_MIL), TU_PLAIN, -1 },
	{ "Element Immersive 10x40 MOA", 100, 100, 1140, 1140, 0, 40, FIX | IL, MOA, 1500, 830, 830, 0,
	  R(RET_APR1C_MOA), TU_PLAIN, -1 },
	{ "Element Immersive 14x50 MRAD", 140, 140, 960, 960, 0, 50, FIX | IL, MIL, 600, 280, 280, 0,
	  R(RET_APR1C_MIL), TU_PLAIN, -1 },
	{ "Element Immersive 14x50 MOA", 140, 140, 960, 960, 0, 50, FIX | IL, MOA, 1500, 830, 830, 0,
	  R(RET_APR1C_MOA), TU_PLAIN, -1 },
	{ "Element HYPR-7 7x50 digital", 70, 70, 880, 880, 0, 50, FIX | OPT_DIGITAL | OPT_GUESS | IL, MIL, 1000, 235, 235,
	  0, R(RET_HYPR_MIL), TU_PLAIN, -1 },
	{ "S&B PM II 5-25x56 MRAD", 50, 250, 530, 150, 0, 56, FFP | OPT_GUESS | IL, MIL, 1300, 260, 120, 0,
	  R(RET_P4FL_MIL), TU_DT, 0 },
	{ "S&B PM II 5-25x56 MOA", 50, 250, 530, 150, 0, 56, FFP | OPT_GUESS | IL, MOA, 3000, 650, 320, 0,
	  R(RET_P4FL_MOA), TU_DT, 0 },
	{ "Leupold VX-5HD 3-15x44 Duplex", 30, 150, 1277, 263, 150, 44, 0, MOA, 2000, 750, 750, 380,
	  R(RET_DUPLEX_VX5), TU_ZL2, 0 },
	{ "Leupold VX-5HD Gen 2 3-15x44", 30, 150, 1260, 267, 150, 44, 0, MOA, 2000, 850, 850, 380,
	  R(RET_DUPLEX_VX5), TU_ZL2, 0 },
	// Burris: the Eliminator 6 (a hold scope: the rangefinder lights the holdover; capped turrets, the turn assumed),
	// the Veracity PH line (one-turn PEK dial to 33.8 MOA over zero, windage 12 MOA either way)
	{ "Burris Eliminator 6 4-20x52", 40, 200, 1017, 217, 200, 52, OPT_LRF | OPT_GUESS | IL, MOA8, 1500, 400, 400, 0,
	  R(RET_X177), TU_CAPPED, -1 },
	{ "Burris Veracity PH 2.5-12x42", 25, 120, 1433, 300, 0, 42, FFP | OPT_PEK | IL, MOA10, 3600, 1200, 240, 338,
	  R(RET_3PW_MOA), TU_PEK, 0 },
	{ "Burris Veracity PH 3-15x44", 30, 150, 1200, 250, 0, 44, FFP | OPT_PEK | IL, MOA10, 3600, 1000, 240, 338,
	  R(RET_RC_MOA), TU_PEK, 0 },
	{ "Burris Veracity PH 4-20x50", 40, 200, 867, 183, 0, 50, FFP | OPT_PEK | IL, MOA10, 3600, 800, 240, 338,
	  R(RET_RC_MOA), TU_PEK, 0 },
	{ "Burris Veracity PH 4-20x50 2023", 40, 200, 867, 183, 0, 50, FFP | OPT_PEK, MOA10, 3600, 660, 240, 338,
	  R(RET_WIND_MOA), TU_PEK, 0 },
	// Aimpoint's Micro H-2: a 2 MOA dot at 1x; its 1/2 MOA adjustments left alone, zeroed at 50 m (the simulator's
	// field through it is a 17 degree view)
	{ "Aimpoint Micro H-2", 10, 10, 3000, 3000, 0, 20, FIX | IL | OPT_DOT, OPT_MOA, 500, 6000, 100, 100, 0,
	  R(RET_DOT2), TU_CAPPED, -1 },
	// Glock's polymer sights: a white U round the rear notch, a white dot on the front post; fixed, 25 m with the
	// post's top on the mark (a center hold). No glass: the range at its own size (the radio held at about 35 cm
	// shows about 6 degrees across, so its view is that wide)
	{ "Glock factory sights", 10, 10, 1050, 1050, 0, 0, FIX | OPT_IRON, OPT_MOA, 250, 6000, 100, 100, 0,
	  R(RET_GLOCK), TU_CAPPED, -1 },
	// A field shotgun's sights: a brass bead at the muzzle and a smaller mid bead on an 8 mm vent rib, looked down
	// with both eyes open; no glass, the view about 8 degrees across (a little wider than the pistol's)
	{ "Shotgun bead and rib", 10, 10, 1400, 1400, 0, 0, FIX | OPT_IRON | OPT_BEAD, OPT_MOA, 250, 6000, 100, 100, 0,
	  R(RET_BEAD), TU_CAPPED, -1 },
};

#endif

int32_t opt_m_to_urad(int32_t m, uint8_t unit)
{
	int64_t p = (int64_t)m * opt_unit_prad(unit);
	return (int32_t)(p >= 0 ? (p + 500000) / 1000000 : (p - 500000) / 1000000);
}

int32_t opt_urad_to_m(int32_t urad, uint8_t unit)
{
	int64_t p = (int64_t)urad * 1000000, d = opt_unit_prad(unit);
	return (int32_t)(p >= 0 ? (p + d / 2) / d : (p - d / 2) / d);
}

uint32_t opt_fov_cm(const opt_scope_t *s, uint16_t mag10)
{
	if (mag10 < s->mag_lo10)
		mag10 = s->mag_lo10;
	if (mag10 > s->mag_hi10)
		mag10 = s->mag_hi10;
	// field x power at each end (cm x power x 10), on a line between them
	int32_t klo = (int32_t)s->fov_lo_cm * s->mag_lo10, khi = (int32_t)s->fov_hi_cm * s->mag_hi10;
	int32_t span = (int32_t)s->mag_hi10 - s->mag_lo10;
	int32_t k = span > 0 ? klo + (khi - klo) * ((int32_t)mag10 - s->mag_lo10) / span : klo;
	return (uint32_t)((k + mag10 / 2) / mag10);
}

uint8_t opt_reticle_count(const opt_scope_t *s)
{
	uint8_t n = 0;
	while (n < 4 && s->reticles[n] != RET_NONE)
		n++;
	return n;
}

void opt_custom(opt_scope_t *s, uint8_t unit, uint16_t click_m, bool ffp, uint16_t mag_lo10, uint16_t mag_hi10)
{
	if (mag_lo10 < 10)
		mag_lo10 = 10;
	if (mag_hi10 < mag_lo10)
		mag_hi10 = mag_lo10;
	*s = (opt_scope_t){
		.name = "Custom", .mag_lo10 = mag_lo10, .mag_hi10 = mag_hi10,
		.fov_lo_cm = (uint16_t)(60000u / mag_lo10), .fov_hi_cm = (uint16_t)(60000u / mag_hi10),
		.cal10 = mag_hi10, .objective_mm = 50,
		.flags = (uint16_t)((ffp ? OPT_FFP : 0) | (mag_lo10 == mag_hi10 ? OPT_FIXED : 0) | OPT_GUESS),
		.unit = unit, .click_m = click_m ? click_m : (unit == OPT_MOA ? 250 : 100),
		.rev_m = unit == OPT_MOA ? 2500 : 1000, .elev_t = unit == OPT_MOA ? 1000 : 300,
		.wind_t = unit == OPT_MOA ? 600 : 160,
		.reticles = { unit == OPT_MOA ? RET_MOA_HASH : RET_MIL_HASH, RET_CROSS, RET_NONE, RET_NONE },
		.turret = TU_PLAIN, .zero_stop = -1,
	};
}
