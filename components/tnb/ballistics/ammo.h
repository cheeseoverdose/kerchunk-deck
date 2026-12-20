// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Factory loads for the hunter's calculator (docs/spec/ballistics.md 4): what Gun City NZ had in stock at a store
// (not only from the supplier) on 2026-12-10 (the 9 mm Luger and .45 ACP loads on 2026-12-11), with the BC and muzzle
// velocity the maker publishes. No figure is estimated: where the maker gives no BC but its own velocity at 50 yd,
// the BC is the one that velocity takes; a load with neither is left out. CCI's rimfire (all Gun City lists, in stock
// or to order from the supplier, but the shot shells) from CCI's 2025 catalog: its velocities at 50 yd give the BCs. Air rifle pellets and slugs carry H&N's own
// BC and no velocity, which their rifle sets (the calculator keeps the one entered). Asked for by name: Hornady's .50
// BMG 750 gr A-MAX Match, at its published G1 BC and velocity, and the US military's .50 M8 API
#ifndef BALLISTICS_AMMO_H
#define BALLISTICS_AMMO_H

#include <stdint.h>

enum {
	AMMO_CAL_65CM, AMMO_CAL_65PRC, AMMO_CAL_7PRC, AMMO_CAL_243, AMMO_CAL_270, AMMO_CAL_308,
	AMMO_CAL_223, AMMO_CAL_338LM, AMMO_CAL_300BLK, AMMO_CAL_22AIR, AMMO_CAL_50BMG, AMMO_CAL_9MM, AMMO_CAL_45ACP,
	AMMO_CAL_22LR, AMMO_CAL_22WMR, AMMO_CAL_17HMR,
	AMMO_CALS
};

typedef struct {
	const char *name;	// maker, weight in grains, bullet: "Hornady 143 ELD-X PH"
	uint8_t cal;		// AMMO_CAL_*
	uint8_t drag;		// BALL_G1, BALL_G7: the maker's drag model for it (G7 where it gives both)
	uint16_t bc;		// ten-thousandths
	uint16_t mv_dms;	// the maker's muzzle velocity, 0.1 m/s; 0: none published (an air rifle's)
	uint16_t weight_dgr;	// 0.1 grain
} ammo_t;

#define AMMO_COUNT	136
extern const ammo_t ammo_loads[AMMO_COUNT];	// by calibre, in AMMO_CAL_* order
extern const char *const ammo_cal_names[AMMO_CALS];

// The loads of calibre cal: the first one's index, and how many (*n)
uint8_t ammo_first(uint8_t cal, uint8_t *n);

#endif
