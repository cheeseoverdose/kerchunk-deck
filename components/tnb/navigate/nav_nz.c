// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// New Zealand's clock and map grid (nav_nz.h, docs/spec/navigate.md 8).
#include "config.h"
#if CONFIG_NAV_NZ
#include "navigate/nav_nz.h"
#include "navigate/nav_geo.h"

// --- The clock ---

#define DAY_S	86400u

int8_t nav_nz_utc_q(uint32_t t)
{
	// The year: four years are 1461 days from 2000-01-01, the leap year first (no century is skipped before 2100)
	uint32_t n = t / DAY_S * 4u / 1461u;
	uint32_t jan1 = 365u * n + (n + 3u) / 4u, leap = n % 4u == 0 ? 1u : 0u;
	// A day's weekday is (day + 6) % 7 with Sunday 0: 2000-01-01 was a Saturday. Daylight saving ends on the first
	// Sunday on or after 1 April and starts on the last one on or before 30 September
	uint32_t apr1 = jan1 + 90u + leap, sep30 = jan1 + 272u + leap;
	uint32_t ends = apr1 + (7u - (apr1 + 6u) % 7u) % 7u, starts = sep30 - (sep30 + 6u) % 7u;
	// Both clocks change at 14:00 UTC the Saturday before: 3:00 daylight time back to 2:00, 2:00 standard time on to
	// 3:00
	return t < ends * DAY_S - 36000u || t >= starts * DAY_S - 36000u ? 52 : 48;
}

// --- The grid ---
// The transverse Mercator projection as LINZ publishes it for NZTM2000 (LINZG25700; Redfearn's series): the meridian
// arc to the latitude, then powers of the longitude's distance from the central meridian, to the fifth in the easting
// and the sixth in the northing (the next terms are under 5 cm within 8 degrees). Angles, their sines and the series'
// factors are fractions of 2^30 in 64 bits; lengths are millimeters. No product passes 2^63: the largest is the
// radius of curvature (under 6.4e9 mm) by a fraction's 2^30

#define Q		30
#define ONE		(1LL << Q)
#define E2_Q		7188036LL		// GRS80: e^2 = 0.00669438002290
#define ONE_E2_Q	1066553788LL		// 1 - e^2
#define A_MM		6378137000LL		// the semi-major axis
#define KRAD		125764227LL		// 1e-7 degree in radians x 2^56
#define ARC_MM		2983202479LL		// the arc's first term: millimeters of meridian in 1e-7 degree x 2^28
#define ARC2		256616135LL		// ... and its sin 2, 4 and 6 latitude terms, 1/16 mm
#define ARC4		269315LL
#define ARC6		349LL
#define LON0_E7		1730000000LL
#define FALSE_E_MM	1600000000LL
#define FALSE_N_MM	10000000000LL
#define TURN_E7		3600000000LL

// v / 2^n, toward zero (a negative value's >> is the compiler's to define)
static int64_t shr(int64_t v, int n)
{
	return v >= 0 ? v >> n : -((-v) >> n);
}

static int64_t mul(int64_t a, int64_t b)
{
	return shr(a * b, Q);
}

// sin and cos of an angle within a quarter turn: Taylor's series nested, to x^15 and x^16
static void sin_cos(int64_t x, int64_t *s, int64_t *c)
{
	int64_t x2 = mul(x, x), p = ONE;
	for (int k = 7; k >= 1; k--)
		p = ONE - mul(x2, p) / (2 * k * (2 * k + 1));
	*s = mul(x, p);
	p = ONE;
	for (int k = 8; k >= 1; k--)
		p = ONE - mul(x2, p) / ((2 * k - 1) * 2 * k);
	*c = p;
}

// Its own frame (some thirty 64-bit values), given back before the caller draws anything
__attribute__((noinline)) bool nav_nztm_mm(int32_t lat_e7, int32_t lon_e7, int64_t *east_mm, int64_t *north_mm)
{
	int64_t dlon = (int64_t)lon_e7 - LON0_E7;
	if (dlon < -TURN_E7 / 2)
		dlon += TURN_E7;	// east of the date line: 179 W is 8 degrees from the meridian
	if (lat_e7 > -250000000 || lat_e7 < -550000000 || dlon > 80000000 || dlon < -80000000)
		return false;
	int64_t w = shr(dlon * KRAD, 26), s, c;
	sin_cos(shr((int64_t)lat_e7 * KRAD, 26), &s, &c);
	int64_t s2 = mul(s, s), c2 = mul(c, c);
	// The radii of curvature: nu across the meridian, and psi, its ratio to the one along it
	int64_t den = ONE - mul(E2_Q, s2);
	int64_t nu = (A_MM << Q) / (int64_t)nav_isqrt64((uint64_t)den << Q);
	int64_t psi = (den << Q) / ONE_E2_Q;
	// The meridian's arc from the equator
	int64_t sin2 = 2 * mul(s, c), cos2 = ONE - 2 * s2;
	int64_t sin4 = 2 * mul(sin2, cos2), sin6 = mul(sin2, 4 * mul(cos2, cos2) - ONE);
	int64_t m = shr((int64_t)lat_e7 * ARC_MM, 28) + shr(-ARC2 * sin2 + ARC4 * sin4 - ARC6 * sin6, Q + 4);
	// The series' brackets with the tangent's powers taken into the cosine's: cos^2 tan^2 is sin^2
	int64_t w2 = mul(w, w), w4 = mul(w2, w2);
	int64_t cc = mul(c2, c2), cs = mul(c2, s2), ss = mul(s2, s2);
	int64_t p2 = mul(psi, psi), p3 = mul(p2, psi), p4 = mul(p2, p2);
	int64_t e1 = mul(mul(nu, c), w);
	int64_t e3 = mul(psi, c2) - s2;
	int64_t e5 = 4 * (mul(p3, cc) - 6 * mul(p3, cs)) + mul(p2, cc) + 8 * mul(p2, cs) - 2 * mul(psi, cs) + ss;
	int64_t e = e1 + mul(e1, mul(w2, e3)) / 6 + mul(e1, mul(w4, e5)) / 120;
	int64_t n2 = mul(mul(nu, mul(s, c)), w2);
	int64_t n4 = 4 * mul(c2, p2) + mul(c2, psi) - s2;
	int64_t n6 = 8 * (11 * mul(p4, cc) - 24 * mul(p4, cs)) - 28 * (mul(p3, cc) - 6 * mul(p3, cs)) + mul(p2, cc) -
		     32 * mul(p2, cs) - 2 * mul(psi, cs) + ss;
	int64_t n = m + n2 / 2 + mul(n2, mul(w2, n4)) / 24 + mul(n2, mul(w4, n6)) / 720;
	// The grid's scale on the meridian, 0.9996, and its false origin
	*east_mm = FALSE_E_MM + e * 9996 / 10000;
	*north_mm = FALSE_N_MM + n * 9996 / 10000;
	return true;
}

bool nav_nztm(int32_t lat_e7, int32_t lon_e7, int32_t *east_m, int32_t *north_m)
{
	int64_t e, n;
	if (!nav_nztm_mm(lat_e7, lon_e7, &e, &n))
		return false;
	*east_m = (int32_t)((e + 500) / 1000);	// both are positive in the grid's country
	*north_m = (int32_t)((n + 500) / 1000);
	return true;
}

#endif
