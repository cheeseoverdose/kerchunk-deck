// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Flat-earth geometry for navigation on foot or by car (docs/spec/navigate.md 3): positions in 1e-7 degree, offsets on
// a plane through the first point (equirectangular, the mean of both latitudes), integers only. Good to a few tenths
// of a percent over tens of kilometers, which is all a walking pointer and a plot need; no libm (the platforms build
// without it).
#ifndef NAV_GEO_H
#define NAV_GEO_H

#include <stdint.h>

// One meter of latitude in 1e-7 degree is 1e7 / 111195 (a sphere of radius 6371 km)
#define NAV_M_PER_DEG		111195u

// cos and sin of a whole degree (any sign or size), x 16384
int32_t nav_cos_q14(int32_t deg);
int32_t nav_sin_q14(int32_t deg);
// cos of a latitude in 1e-7 degree, interpolated between whole degrees, x 16384
int32_t nav_cos_lat_q14(int32_t lat_e7);
// Where (lat, lon) is from (lat0, lon0): east and north in decimeters, clamped to +-2e9. The longitude difference
// takes the short way round
void nav_offset_dm(int32_t lat0, int32_t lon0, int32_t lat, int32_t lon, int32_t *east_dm, int32_t *north_dm);
// The point east_dm, north_dm from (lat0, lon0)
void nav_move(int32_t lat0, int32_t lon0, int32_t east_dm, int32_t north_dm, int32_t *lat, int32_t *lon);
// Meters between two points, and the bearing from the first to the second in degrees 0..359 (0 north, clockwise; 0
// for the same point)
uint32_t nav_distance_m(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2);
uint16_t nav_bearing(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2);
// The bearing of an offset (east, north) in tenths of a degree 0..3599
uint16_t nav_bearing_d10(int32_t east, int32_t north);
// sqrt of a 64-bit value, rounded down
uint32_t nav_isqrt64(uint64_t v);

// Sunrise and sunset at a place (NOAA's sunrise equation, to about a minute away from the polar circles) on the day
// whose mean solar noon there is nearest to when (as nav_fix_t.time: seconds since 2000-01-01 00:00 UTC; pass local
// noon for a day on the clock). NAV_SUN_UP: the sun stays up all that day, NAV_SUN_DOWN: it stays down; rise and set
// are set only with NAV_SUN_OK
enum { NAV_SUN_OK, NAV_SUN_UP, NAV_SUN_DOWN };
int nav_sun_times(uint32_t when, int32_t lat_e7, int32_t lon_e7, uint32_t *rise, uint32_t *set);

#endif
