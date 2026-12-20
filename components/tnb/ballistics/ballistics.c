// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Tramper Nav Basic Authors
// Exterior ballistics (ballistics.h, docs/spec/ballistics.md): the trajectory in the line of sight's frame (x along it,
// y up from it, z right), meters and meters a second as Q32 in 64 bits, a step of 1/1024 s by Heun's method (the drag
// at the step's start and at its Euler end, averaged): within a millimeter of a double-precision Runge-Kutta solution
// at 1200 m (tests/host/ballisticsTest.c). The earth's turn is an acceleration in the same equations, -2 Omega x v,
// so the drag slows the sideways and upward speed it gives the bullet as it slows the bullet: the flat-fire formulas
// (Omega X t sin latitude, Omega X t cos latitude sin bearing) hold for a bullet that keeps its speed, and say 12 to
// 22 % too much at 1000 m for a rifle bullet that loses half of it (docs/spec/ballistics.md 2.1)
#include <string.h>
#include "ballistics.h"
#include "navigate/nav_geo.h"

#define DT_SHIFT	10			// a step of 1/1024 s
#define STEPS_MAX	(8u << DT_SHIFT)	// 8 s of flight
#define BATCH		16			// ranges a flight records: more take another flight from the muzzle
#define Q32		4294967296LL
#define G_Q32		42119241033LL		// 9.80665 m/s^2
#define W_Q40		80177652LL		// the earth's turn, 7.292115e-5 rad/s (a sidereal day): rad/s, Q40
#define K_Q40		752311120LL		// pi / 8 * 1.225 kg/m^3 / 703.0696 (BC lb/in^2 to kg/m^2): 1/m, Q40

typedef struct {
	uint16_t mach;		// thousandths
	uint16_t cd;		// 1/65536
} ball_cd_t;

// The standard drag functions: drag coefficient against Mach number of the G1 (flat base, two-caliber ogive) and the
// G7 (boat tail, long ogive) projectiles. US Army Ballistic Research Laboratory data (public domain), as published in
// E. D. Lowry, "Exterior Ballistic Tables Based on Numerical Integration" (Winchester-Western, 1965) and R. L. McCoy,
// ARBRL-TR-02293 (1981)
static const ball_cd_t drag_g1[] = {
	{ 0, 17229 }, { 50, 16764 }, { 100, 16299 }, { 150, 15814 }, { 200, 15362 }, { 250, 14929 }, { 300, 14510 },
	{ 350, 14123 }, { 400, 13789 }, { 450, 13507 }, { 500, 13317 }, { 550, 13238 }, { 600, 13330 }, { 700, 14189 },
	{ 725, 14615 }, { 750, 15158 }, { 775, 15840 }, { 800, 16685 }, { 825, 17734 }, { 850, 19012 }, { 875, 20552 },
	{ 900, 22381 }, { 925, 24471 }, { 950, 26765 }, { 975, 29150 }, { 1000, 31490 }, { 1025, 33659 }, { 1050, 35566 },
	{ 1075, 37205 }, { 1100, 38555 }, { 1125, 39669 }, { 1150, 40573 }, { 1200, 41897 }, { 1250, 42716 },
	{ 1300, 43182 }, { 1350, 43391 }, { 1400, 43418 }, { 1450, 43300 }, { 1500, 43077 }, { 1550, 42782 },
	{ 1600, 42428 }, { 1650, 42028 }, { 1700, 41596 }, { 1750, 41157 }, { 1800, 40698 }, { 1850, 40246 },
	{ 1900, 39793 }, { 1950, 39341 }, { 2000, 38889 }, { 2050, 38450 }, { 2100, 38037 }, { 2150, 37637 },
	{ 2200, 37257 }, { 2250, 36897 }, { 2300, 36549 }, { 2350, 36222 }, { 2400, 35920 }, { 2450, 35638 },
	{ 2500, 35370 }, { 2600, 34898 }, { 2700, 34498 }, { 2800, 34151 }, { 2900, 33869 }, { 3000, 33640 },
	{ 3100, 33456 }, { 3200, 33319 }, { 3300, 33207 }, { 3400, 33122 }, { 3500, 33030 }, { 3600, 32965 },
	{ 3700, 32912 }, { 3800, 32873 }, { 3900, 32834 }, { 4000, 32807 }, { 4200, 32755 }, { 4400, 32735 },
	{ 4600, 32716 }, { 4800, 32702 }, { 5000, 32689 },
};
static const ball_cd_t drag_g7[] = {
	{ 0, 7851 }, { 50, 7845 }, { 100, 7838 }, { 150, 7825 }, { 200, 7818 }, { 250, 7825 }, { 300, 7825 }, { 350, 7825 },
	{ 400, 7818 }, { 450, 7818 }, { 500, 7825 }, { 550, 7818 }, { 600, 7825 }, { 650, 7845 }, { 700, 7877 },
	{ 725, 7910 }, { 750, 7963 }, { 775, 8035 }, { 800, 8140 }, { 825, 8297 }, { 850, 8559 }, { 875, 8965 },
	{ 900, 9594 }, { 925, 10879 }, { 950, 13461 }, { 975, 19615 }, { 1000, 24923 }, { 1025, 26313 }, { 1050, 26496 },
	{ 1075, 26437 }, { 1100, 26306 }, { 1125, 26129 }, { 1150, 25919 }, { 1200, 25454 }, { 1250, 24969 },
	{ 1300, 24458 }, { 1350, 23967 }, { 1400, 23462 }, { 1500, 22544 }, { 1550, 22125 }, { 1600, 21725 },
	{ 1650, 21365 }, { 1700, 21031 }, { 1750, 20709 }, { 1800, 20428 }, { 1850, 20172 }, { 1900, 19936 },
	{ 1950, 19726 }, { 2000, 19530 }, { 2050, 19340 }, { 2100, 19150 }, { 2150, 18953 }, { 2200, 18770 },
	{ 2250, 18579 }, { 2300, 18396 }, { 2350, 18212 }, { 2400, 18036 }, { 2450, 17859 }, { 2500, 17675 },
	{ 2550, 17498 }, { 2600, 17321 }, { 2650, 17138 }, { 2700, 16961 }, { 2750, 16784 }, { 2800, 16600 },
	{ 2850, 16423 }, { 2900, 16246 }, { 2950, 16063 }, { 3000, 15886 }, { 3100, 15519 }, { 3200, 15158 },
	{ 3300, 14798 }, { 3400, 14451 }, { 3500, 14116 }, { 3600, 13802 }, { 3700, 13500 }, { 3800, 13219 },
	{ 3900, 12943 }, { 4000, 12681 }, { 4200, 12196 }, { 4400, 11751 }, { 4600, 11338 }, { 4800, 10958 },
	{ 5000, 10604 },
};

// A sphere (shot, buckshot): its drag coefficient against Mach number, 0.47 at low speed rising through the
// transonic range to about 0.9; the rise set so a lead pellet slows as published shotshell tables have it (E. D.
// Lowry's: #4 lead from 1330 fps keeps about 870 fps at 30 yards), which is gentler than a smooth sphere's in a
// tunnel. With it a ball's BC is its sectional density
static const ball_cd_t drag_sphere[] = {
	{ 0, 30802 }, { 500, 30802 }, { 600, 31457 }, { 700, 32113 }, { 800, 32768 }, { 900, 36045 }, { 1000, 44564 },
	{ 1100, 52429 }, { 1200, 55706 }, { 1400, 57672 }, { 1600, 58982 }, { 3000, 58982 } };

static const struct {
	const ball_cd_t *t;
	uint8_t n;
} drags[BALL_DRAGS] = {
	[BALL_SPHERE] = { drag_sphere, sizeof drag_sphere / sizeof drag_sphere[0] },
	[BALL_G1] = { drag_g1, sizeof drag_g1 / sizeof drag_g1[0] },
	[BALL_G7] = { drag_g7, sizeof drag_g7 / sizeof drag_g7[0] },
};

// Water's saturation vapor pressure, Pa, from -40 C in steps of 5 C to +60 C (Buck)
static const uint16_t psat_pa[21] = { 19, 31, 51, 81, 126, 191, 287, 422, 611, 872, 1228, 1705, 2338, 3169, 4245,
	5627, 7382, 9592, 12349, 15760, 19945 };

// t^1.83 (Litz's spin drift) at t = 0, 0.25 ... 6 s, x 4096
static const uint32_t pow183[25] = { 0, 324, 1152, 2419, 4096, 6162, 8602, 11406, 14563, 18066, 21907, 26082, 30584,
	35408, 40551, 46008, 51776, 57851, 64230, 70910, 77889, 85163, 92731, 100589, 108737 };

typedef struct {
	int64_t x, y, z, vx, vy, vz;	// m, m/s, Q32
} state_t;

typedef struct {
	const ball_cd_t *cd;
	uint8_t ncd, hint;		// the table, and where the last lookup was (the Mach number falls step by step)
	int64_t k;			// pi/8 rho / BC: 1/m, Q40
	uint64_t inv_c;			// Mach in 1/256000 = |v| (m/s, Q16) * inv_c >> 32
	int64_t ga, gc;			// gravity along and across the line of sight, m/s^2 Q32
	uint8_t zones;
	int64_t until[BALL_ZONES];	// where each wind zone ends, m Q32
	int64_t wx[BALL_ZONES], wy[BALL_ZONES], wz[BALL_ZONES];	// the air's motion in it, m/s Q32
	bool turn;			// the earth's turn counts
	int64_t ox, oy, oz;		// ... it in the line of sight's frame, rad/s Q40
} fly_t;

static int32_t zero_urad;
static uint16_t sg100;

// sin of an angle in tenths of a degree, x 16384: whole degrees from nav_geo, in between on a straight line
static int32_t sin_d10(int32_t d10)
{
	int32_t d = d10 >= 0 ? d10 / 10 : -((-d10 + 9) / 10), f = d10 - d * 10;
	int32_t a = nav_sin_q14(d), b = nav_sin_q14(d + 1);
	return a + (b - a) * f / 10;
}

static int32_t cos_d10(int32_t d10)
{
	return sin_d10(900 - d10);
}

// The drag coefficient at Mach m8 (1/256000), 1/65536: the table's line between its points
static int32_t cd_at(fly_t *f, uint32_t m8)
{
	const ball_cd_t *t = f->cd;
	uint8_t i = f->hint;
	if (m8 <= (uint32_t)t[0].mach << 8)
		return t[0].cd;
	if (m8 >= (uint32_t)t[f->ncd - 1].mach << 8)
		return t[f->ncd - 1].cd;
	while (i > 0 && (uint32_t)t[i].mach << 8 > m8)
		i--;
	while (i + 2 < f->ncd && (uint32_t)t[i + 1].mach << 8 <= m8)
		i++;
	f->hint = i;
	int32_t d = ((int32_t)t[i + 1].cd - t[i].cd) * (int32_t)(m8 - ((uint32_t)t[i].mach << 8));
	return t[i].cd + d / ((int32_t)(t[i + 1].mach - t[i].mach) << 8);
}

// The acceleration at x with velocity v (m/s^2, Q32): drag against the air's motion in x's zone, and gravity
static void accel(fly_t *f, int64_t x, int64_t vx, int64_t vy, int64_t vz, int64_t *a)
{
	uint8_t z = 0;
	while (z + 1u < f->zones && x >= f->until[z])
		z++;
	int64_t rx = vx, ry = vy, rz = vz;
	if (f->zones != 0) {
		rx -= f->wx[z];
		ry -= f->wy[z];
		rz -= f->wz[z];
	}
	rx >>= 16;	// m/s, Q16
	ry >>= 16;
	rz >>= 16;
	uint32_t v = nav_isqrt64((uint64_t)(rx * rx + ry * ry + rz * rz));
	int32_t cd = cd_at(f, (uint32_t)(((uint64_t)v * f->inv_c) >> 32));
	int64_t d = (((f->k * cd) >> 24) * v) >> 20;	// the drag over the speed, 1/s Q28: an air rifle's pellet (BC
							// 0.01) at 1500 m/s still fits the products below
	a[0] = -((d * rx) >> 12) + f->ga;
	a[1] = -((d * ry) >> 12) + f->gc;
	a[2] = -((d * rz) >> 12);
	if (f->turn) {
		// The earth's turn: -2 Omega x v, with the speed over the ground (m/s Q16) times Omega (rad/s Q40), Q56
		int64_t ux = vx >> 16, uy = vy >> 16, uz = vz >> 16;
		a[0] -= (f->oy * uz - f->oz * uy) >> 23;
		a[1] -= (f->oz * ux - f->ox * uz) >> 23;
		a[2] -= (f->ox * uy - f->oy * ux) >> 23;
	}
}

// Heun's step. Its accelerations static, as the flights' state: the UI task's stack is small
static void step(fly_t *f, state_t *s)
{
	static int64_t a[3], b[3];
	accel(f, s->x, s->vx, s->vy, s->vz, a);
	accel(f, s->x + (s->vx >> DT_SHIFT), s->vx + (a[0] >> DT_SHIFT), s->vy + (a[1] >> DT_SHIFT),
	      s->vz + (a[2] >> DT_SHIFT), b);
	int64_t vx = s->vx + ((a[0] + b[0]) >> (DT_SHIFT + 1));
	int64_t vy = s->vy + ((a[1] + b[1]) >> (DT_SHIFT + 1));
	int64_t vz = s->vz + ((a[2] + b[2]) >> (DT_SHIFT + 1));
	s->x += (s->vx + vx) >> (DT_SHIFT + 1);
	s->y += (s->vy + vy) >> (DT_SHIFT + 1);
	s->z += (s->vz + vz) >> (DT_SHIFT + 1);
	s->vx = vx;
	s->vy = vy;
	s->vz = vz;
}

// Flies from the muzzle (the bore's angle over the line of sight theta, rad Q32) to each of n ranges (m Q32,
// ascending): there the state and the step count (Q16: the part of a step where it crossed). Returns how many it
// reached
static uint8_t fly(fly_t *f, int64_t mv, int64_t sight, int64_t theta, const int64_t *range, uint8_t n, state_t *at,
		   uint32_t *steps_q16)
{
	static state_t s, p;
	memset(&s, 0, sizeof s);
	// sin theta and cos theta to the second order: the angle is a few hundredths of a radian at most. Q24 factors
	// keep the angle to 0.06 microradians
	int64_t t24 = theta >> 8, t2 = (t24 * t24) >> 16;	// Q32
	s.vx = mv - ((((mv >> 8) * (t2 >> 8)) >> 16) >> 1);
	s.vy = ((mv >> 8) * t24) >> 16;
	s.y = -sight;
	f->hint = (uint8_t)(f->ncd - 2u);
	uint8_t i = 0;
	for (uint32_t k = 1; k <= STEPS_MAX && i < n; k++) {
		p = s;
		step(f, &s);
		while (i < n && s.x >= range[i]) {
			// the crossing between the step's ends, on a straight line
			int64_t dx = s.x - p.x;
			int64_t q = dx > 0 ? ((range[i] - p.x) << 16) / dx : 65536;	// Q16
			at[i].x = range[i];
			at[i].y = p.y + (((s.y - p.y) * q) >> 16);
			at[i].z = p.z + (((s.z - p.z) * q) >> 16);
			at[i].vx = p.vx + (((s.vx - p.vx) >> 16) * q);
			at[i].vy = p.vy + (((s.vy - p.vy) >> 16) * q);
			at[i].vz = p.vz + (((s.vz - p.vz) >> 16) * q);
			steps_q16[i] = ((k - 1u) << 16) + (uint32_t)q;
			i++;
		}
		if (s.vx < (50LL << 32))
			break;	// down to 50 m/s along the line: it won't get further
	}
	return i;
}

void ball_air(const ball_env_t *e, uint32_t *rho_q16, uint32_t *sound_mms)
{
	// The vapor's pressure from the humidity, then the virtual temperature (moist air as dry air of that temperature):
	// density P / (287.058 Tv), the speed of sound sqrt(1.4 * 287.058 Tv)
	int32_t t = e->temp_c10 + 400, i = t / 50, fr = t % 50;		// from -40 C, 5 C steps
	if (i < 0) {
		i = 0;
		fr = 0;
	} else if (i >= 20) {
		i = 19;
		fr = 50;
	}
	int64_t ps = psat_pa[i] + ((int32_t)psat_pa[i + 1] - psat_pa[i]) * fr / 50;
	int64_t ev = ps * e->rh / 100;					// Pa
	int64_t p = (int64_t)e->press_hpa10 * 10;			// Pa
	int64_t tk = ((int64_t)e->temp_c10 + 2731) * 100 + 50;	// 0.001 K
	int64_t tv = tk * p / (p - ev * 378 / 1000);			// 0.001 K
	// rho / 1.225 = P / (287.058 * 1.225 * Tv) = P / (351.646 Tv)
	*rho_q16 = (uint32_t)(((p << 16) * 1000000) / (351646 * tv));
	*sound_mms = nav_isqrt64((uint64_t)(401874 * tv));
}

int32_t ball_urad(int32_t mm, uint32_t range_m)
{
	if (range_m == 0)
		return 0;
	int64_t u = -(int64_t)mm * 1000 / (int64_t)range_m;
	return (int32_t)u;
}

int32_t ball_zero_urad(void)
{
	return zero_urad;
}

uint16_t ball_sg100(void)
{
	return sg100;
}

// The stability factor (Miller's rule), x 65536: 30 m / (t^2 d^3 l (1 + l^2)) with the twist t and the length l in
// calibers, which is 30 m / (twist^2 length (1 + l^2)) in inches; times (v / 2800 fps)^(1/3), and the air against the
// standard's (59 F, 29.92 inHg)
static int64_t stability(const ball_rifle_t *r, const ball_env_t *e, int64_t mv_dms)
{
	int64_t len = r->length_in1000, d = r->diam_in1000, tw = r->twist_in100;
	int64_t l2 = ((len * len) << 16) / (d * d);			// (length / diameter)^2, Q16
	int64_t den = tw * tw * len * (65536 + l2);			// twist^2 length (1 + l^2): 1e-7 in^3, Q16
	int64_t sg = (((int64_t)r->weight_dgr * 30 * 1000000) << 16) / (den >> 16);	// Q16
	// (v / 2800)^(1/3) as 1 + e/3 - e^2/9: within 0.3 % from 1900 to 3900 fps
	int64_t fps10 = mv_dms * 32808 / 10000;			// 0.1 fps
	int64_t ev = ((fps10 - 28000) << 16) / 28000;			// Q16
	int64_t cube = 65536 + ev / 3 - ((ev * ev) >> 16) / 9;
	sg = (sg * cube) >> 16;
	// (T_F + 460) / 519 * 29.92 / P_inHg, with T_F = T * 9/5 + 32 and P_inHg = hPa / 33.8639
	int64_t tf10 = (int64_t)e->temp_c10 * 9 / 5 + 320;		// 0.1 F
	sg = sg * (tf10 + 4600) / 5190;
	sg = sg * 1013250 / ((int64_t)e->press_hpa10 * 100);
	return sg;
}

bool ball_solve(const ball_rifle_t *r, const ball_env_t *e, const uint16_t *range_m, uint8_t n, ball_point_t *out)
{
	if (r->drag >= BALL_DRAGS || r->bc < 100 || r->bc > 20000 || r->zero_m < 10 || r->zero_m > 1000 ||
	    e->temp_c10 < -400 || e->temp_c10 > 600 || e->press_hpa10 < 3000 || e->press_hpa10 > 11000 || e->rh > 100 ||
	    e->incline_d10 < -750 || e->incline_d10 > 750 || e->zones > BALL_ZONES)
		return false;
	for (uint8_t i = 0; i < n; i++) {
		if (range_m[i] >= 4000 || (i && range_m[i] < range_m[i - 1]))
			return false;
	}
	// The muzzle velocity at this temperature
	int64_t mvd = (int64_t)r->mv_dms + (int64_t)r->mv_per_10c * (e->temp_c10 - r->mv_temp_c10) / 100;
	if (mvd < 1000 || mvd > 15000)
		return false;
	memset(out, 0, sizeof *out * n);
	uint32_t rho, c;
	ball_air(e, &rho, &c);
	// Static, as the batch below: 1 KB is more than the UI task's stack has to spare
	static fly_t f;
	memset(&f, 0, sizeof f);
	f.cd = drags[r->drag].t;
	f.ncd = drags[r->drag].n;
	f.k = (K_Q40 * rho / r->bc * 10000) >> 16;
	f.inv_c = (256000ULL << 32) / ((uint64_t)c * 65536 / 1000);
	f.ga = 0;
	f.gc = -G_Q32;
	int64_t mv = (mvd << 32) / 10, sight = ((int64_t)r->sight_mm10 << 32) / 10000;

	// The zero, level and in still air: the angle whose trajectory meets the line of sight at the zero range
	int64_t zr = (int64_t)r->zero_m << 32, theta = sight / r->zero_m;
	static state_t at;
	uint32_t st;
	for (int k = 0; k < 10; k++) {
		if (fly(&f, mv, sight, theta, &zr, 1, &at, &st) != 1)
			return false;
		theta -= at.y / r->zero_m;
		if (at.y < (1LL << 16) && at.y > -(1LL << 16))
			break;	// within 0.02 mm: a millimeter at the zero is a centimeter ten times as far
	}
	zero_urad = (int32_t)((theta * 1000000) >> 32);

	// The shot: gravity along and across the inclined line of sight, the wind turned into its frame
	int32_t si = sin_d10(e->incline_d10), ci = cos_d10(e->incline_d10);
	f.ga = -((G_Q32 * si) >> 14);
	f.gc = -((G_Q32 * ci) >> 14);
	// The earth's turn in it (the line of sight up th from level, its bearing A clockwise from true north, the
	// latitude L): its part about the local vertical, w sin L (sin th, cos th, 0), with Coriolis; its part about the
	// local north, w cos L (cos A cos th, -cos A sin th, -sin A), with Eötvös. The zero above is found without it
	f.turn = e->coriolis || e->eotvos;
	if (f.turn) {
		int32_t lat10 = (int32_t)((e->lat_e7 + (e->lat_e7 < 0 ? -500000 : 500000)) / 1000000);
		int64_t up = (W_Q40 * sin_d10(lat10)) >> 14, north = (W_Q40 * cos_d10(lat10)) >> 14;
		if (e->coriolis) {
			f.ox += (up * si) >> 14;
			f.oy += (up * ci) >> 14;
		}
		if (e->eotvos) {
			int64_t along = (north * cos_d10(e->azimuth_d10)) >> 14;
			f.ox += (along * ci) >> 14;
			f.oy -= (along * si) >> 14;
			f.oz -= (north * sin_d10(e->azimuth_d10)) >> 14;
		}
	}
	f.zones = e->zones;
	for (uint8_t z = 0; z < e->zones; z++) {
		const ball_wind_t *w = &e->wind[z];
		int64_t s = ((int64_t)w->speed_dms << 32) / 10;
		int64_t head = -((s * nav_cos_q14(w->from_deg)) >> 14);	// along the line of fire, level
		f.wz[z] = -((s * nav_sin_q14(w->from_deg)) >> 14);		// from the right: to the left
		f.wx[z] = (head * ci) >> 14;
		f.wy[z] = -((head * si) >> 14);
		f.until[z] = (int64_t)w->until_m << 32;
	}
	static int64_t ranges[BATCH];
	static state_t pts[BATCH];
	static uint32_t steps[BATCH];
	int64_t sg = r->twist_in100 && r->length_in1000 && r->diam_in1000 ? stability(r, e, mvd) : 0;
	sg100 = (uint16_t)(sg > 0 ? (sg * 100) >> 16 : 0);
	for (uint8_t base = 0; base < n; base += BATCH) {
		uint8_t m = (uint8_t)(n - base > BATCH ? BATCH : n - base);
		for (uint8_t i = 0; i < m; i++)
			ranges[i] = (int64_t)range_m[base + i] << 32;
		// A batch past the first starts again from the muzzle: no state is kept between them
		uint8_t got = fly(&f, mv, sight, theta, ranges, m, pts, steps);
		for (uint8_t i = 0; i < got; i++) {
			ball_point_t *o = &out[base + i];
			const state_t *p = &pts[i];
			o->ok = true;
			// to the nearest mm: a shift alone floors, a millimeter low and left at worst, so that a small effect
			// (the earth's turn's, 2.1) read as the difference of two solutions came out larger one way than the other
			o->drop_mm = (int32_t)((p->y * 1000 + (1LL << 31)) >> 32);
			o->drift_mm = (int32_t)((p->z * 1000 + (1LL << 31)) >> 32);
			o->tof_us = (uint32_t)(((uint64_t)steps[i] * 1000000) >> (16 + DT_SHIFT));
			int64_t vx = p->vx >> 16, vy = p->vy >> 16, vz = p->vz >> 16;
			uint32_t v = nav_isqrt64((uint64_t)(vx * vx + vy * vy + vz * vz));	// Q16
			o->vel_mms = (uint32_t)(((uint64_t)v * 1000) >> 16);
			o->mach_1000 = (uint16_t)(((uint64_t)v * f.inv_c) >> 40);
			int64_t vc = o->vel_mms / 10;
			o->energy_j = (uint32_t)((int64_t)r->weight_dgr * vc * vc / 100000 * 32399 / 1000000000);
			// Spin drift (Litz): 1.25 (SG + 1.2) t^1.83 inches, the way the rifling turns
			if (sg > 0) {
				uint32_t t4 = o->tof_us / 250000, tf = o->tof_us % 250000;	// quarter seconds
				uint32_t tp = t4 >= 24 ? pow183[24] : pow183[t4] +
					(uint32_t)((uint64_t)(pow183[t4 + 1] - pow183[t4]) * tf / 250000);	// x 4096
				int64_t sd = (int64_t)tp * (sg + 78643) * 25400 / 4 * 5 / 65536 / 4096 / 1000;	// mm
				o->drift_mm += (int32_t)(r->twist_left ? -sd : sd);
			}
		}
	}
	return true;
}
