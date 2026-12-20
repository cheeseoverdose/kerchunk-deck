// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Exterior ballistics for the hunter's calculator (docs/spec/ballistics.md): a point-mass trajectory through the
// standard drag functions G1 and G7, scaled by the bullet's ballistic coefficient and the air's density, in integers
// only (no core here has a double-precision FPU and the C-SKY one has none: docs/spec/gotchas.md 13.12). Gravity along
// and across an inclined line of sight, wind in up to three zones along the way, the muzzle velocity's change with the
// powder's temperature, spin drift where the bullet and the twist are known, and the earth's turn in the equations of
// motion: the Coriolis effect where the latitude is known, the Eötvös effect where the shot's bearing is too. The
// zero is found level, in the same air.
#ifndef BALLISTICS_H
#define BALLISTICS_H

#include <stdint.h>
#include <stdbool.h>

#define BALL_ZONES	3	// wind zones along the way
enum { BALL_G1, BALL_G7, BALL_SPHERE, BALL_DRAGS };	// BALL_SPHERE: shot and buckshot (BC = the ball's SD)

typedef struct {
	uint8_t drag;		// BALL_G1, BALL_G7
	bool twist_left;	// the rifling turns left: spin drift goes left
	uint16_t bc;		// ballistic coefficient against the drag function, lb/in^2 in ten-thousandths (0.243: 2430)
	uint16_t mv_dms;	// muzzle velocity, 0.1 m/s
	uint16_t weight_dgr;	// bullet weight, 0.1 grain
	uint16_t sight_mm10;	// the sight's height over the bore's line, 0.1 mm
	uint16_t zero_m;	// zero range, m
	uint16_t twist_in100;	// one turn of the rifling in this many 0.01 inch; 0 unknown: no spin drift
	uint16_t length_in1000;	// bullet length, 0.001 inch; 0 unknown: no spin drift
	uint16_t diam_in1000;	// bullet diameter, 0.001 inch; 0 unknown: no spin drift
	int16_t mv_per_10c;	// the muzzle velocity's change per 10 C of the powder's temperature, 0.1 m/s; 0: none
	int16_t mv_temp_c10;	// the temperature mv_dms was measured at, 0.1 C
} ball_rifle_t;

typedef struct {
	uint16_t until_m;	// the zone reaches this far from the muzzle (the last one: as far as the bullet goes)
	uint16_t speed_dms;	// 0.1 m/s
	uint16_t from_deg;	// where the wind comes from, clockwise from the line of fire: 0 the target, 90 the right
} ball_wind_t;

typedef struct {
	int16_t temp_c10;	// the air's temperature, and the powder's, 0.1 C
	uint16_t press_hpa10;	// station pressure (as measured there, not reduced to sea level), 0.1 hPa
	uint8_t rh;		// relative humidity, %
	uint8_t zones;		// wind zones in wind[] (0: still air)
	int16_t incline_d10;	// the line of sight above level, 0.1 degree (downhill negative)
	ball_wind_t wind[BALL_ZONES];
	// The earth's turn (7.292115e-5 rad/s), in two parts that add up to all of it. Its part about the local vertical
	// (w sin latitude): the Coriolis effect, the shot moved right of its line (left south of the equator) whatever
	// its bearing. Its part about the local north (w cos latitude): the Eötvös effect, up when the shot goes east and
	// down west, none north or south, which needs the bearing
	bool coriolis;		// the latitude below is known
	bool eotvos;		// the bearing below and the latitude are known
	uint16_t azimuth_d10;	// the shot's bearing, 0.1 degree clockwise from true north
	int32_t lat_e7;		// latitude, 1e-7 degree (south negative)
} ball_env_t;

typedef struct {
	bool ok;		// the bullet got this far
	int32_t drop_mm;	// over (+) or under (-) the line of sight
	int32_t drift_mm;	// right (+) or left (-) of it: wind, spin drift and the earth's turn
	uint32_t tof_us;	// time of flight
	uint32_t vel_mms;	// speed
	uint32_t energy_j;
	uint16_t mach_1000;	// speed over the speed of sound, thousandths
} ball_point_t;

// The air's density as a share of the standard's (1.225 kg/m^3), x 65536, and the speed of sound, mm/s
void ball_air(const ball_env_t *e, uint32_t *rho_q16, uint32_t *sound_mms);
// The trajectory at each of range_m[0..n) (meters along the line of sight, ascending). One caller at a time (its
// working state is static: the UI task's stack is small); each 16 ranges take a flight from the muzzle. False for input out of its
// range (nothing solved then): BC 0.01 to 2 (air rifle pellets from 0.016), muzzle velocity 100 to 1500 m/s, zero range 10 to 1000 m, a range under
// 4000 m, -40 to +60 C, 300 to 1100 hPa, incline within 75 degrees. A range the bullet doesn't reach in 8 s is not ok
bool ball_solve(const ball_rifle_t *r, const ball_env_t *e, const uint16_t *range_m, uint8_t n, ball_point_t *out);
// The zero found for the last ball_solve: the bore's angle over the line of sight, microradians
int32_t ball_zero_urad(void);
// Spin drift's stability factor (Miller) for the last ball_solve, x 100; 0 without spin drift
uint16_t ball_sg100(void);
// The angle that brings an offset of mm at range_m back to the line of sight, microradians (-mm / range)
int32_t ball_urad(int32_t mm, uint32_t range_m);

#endif
