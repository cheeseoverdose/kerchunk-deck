// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// New Zealand's clock and map grid (docs/spec/navigate.md 8), integers only as the rest of core/navigate: what the
// clock there reads at a time, and a position on the grid its topographic maps are drawn on. Built with
// CONFIG_NAV_NZ.
#ifndef NAV_NZ_H
#define NAV_NZ_H

#include <stdint.h>
#include <stdbool.h>

// New Zealand's clock at a time (as nav_fix_t.time: seconds since 2000-01-01 00:00 UTC), as its offset from UTC in
// quarter hours: 52 while daylight saving runs (UTC+13: from the last Sunday of September, 2:00 standard time, to
// the first Sunday of April, 3:00 daylight time), else 48 (UTC+12). The rule in force since 2007, for 2000 to 2099
int8_t nav_nz_utc_q(uint32_t t);

// A position (1e-7 degree) on the New Zealand Transverse Mercator 2000 grid (LINZS25002: GRS80, the central meridian
// 173 E, scale 0.9996, false origin 1,600,000 m east and 10,000,000 m north), in millimeters: within 5 cm of the
// exact projection, a centimeter in the North Island. False outside the grid's country (south of 25 S to 55 S,
// within 8 degrees of the meridian), with nothing written
bool nav_nztm_mm(int32_t lat_e7, int32_t lon_e7, int64_t *east_mm, int64_t *north_mm);
// The same to the nearest meter
bool nav_nztm(int32_t lat_e7, int32_t lon_e7, int32_t *east_m, int32_t *north_m);

#endif
