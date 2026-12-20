// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The Bluetooth stack's stand-in on the computer: no stack, and for the screenshots what the devices would have sent
// through it (a Kestrel DROP's reading, an FX Pocket Pro's shots, a rangefinder learned with the explorer)
#include "bt.h"
#include "hw.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

extern uint32_t sim_ms;

bool bt_stack_start(void) { return true; }

static void heard(const uint8_t a[6], const uint8_t *adv, size_t n, int rssi)
{
	bl_adv_t p;
	memset(&p, 0, sizeof(p));
	bl_adv_parse(adv, n, &p);
	btc_heard(a, 0, (int8_t)rssi, &p);
}

static void named(const uint8_t a[6], const char *name, int rssi)
{
	uint8_t adv[40];
	size_t len = strlen(name);
	adv[0] = (uint8_t)(len + 1);
	adv[1] = 0x09;
	memcpy(adv + 2, name, len);
	heard(a, adv, len + 2, rssi);
}

// A made-up rangefinder's notification: a counter, the range in 1/10 m, the angle in 1/10 degree, the battery
static void ranging(int src, int seq, double r, double a)
{
	int rv = (int)lround(r * 10), av = (int)lround(a * 10);
	uint8_t p[] = { 0xA5, (uint8_t)seq, (uint8_t)rv, (uint8_t)(rv >> 8), (uint8_t)av, (uint8_t)(av >> 8), 87, 0x11 };
	btc_rf_data(src, p, sizeof(p), false);
}

void bt_host_devices(void)
{
	static const uint8_t kes[6] = { 0x91, 0x30, 0x41, 0x2a, 0x7c, 0xd4 }, pro[6] = { 0x10, 0x22, 0x33, 0x44, 0x55, 0xe8 },
			     rng[6] = { 0x05, 0x06, 0x07, 0x08, 0x09, 0xc3 }, tv[6] = { 1, 2, 3, 4, 5, 0x66 },
			     anon[6] = { 9, 8, 7, 6, 5, 0x44 };
	bt_set_on(BT_KESTREL, true);
	named(kes, "D3 - 2413091", -61);	// taken: the first DROP heard
	named(pro, "FX Pocket Pro", -55);
	named(rng, "TITAN 3K", -70);
	named(tv, "[TV] Lounge", -84);
	uint8_t a[] = { 2, 0x01, 0x06 };
	heard(anon, a, sizeof(a), -91);
	btc_state(BT_KESTREL, BS_READY, "Reading it every 15 s");
	btc_rssi(BT_KESTREL, -61);
	bl_kestrel_t k;
	memset(&k, 0, sizeof(k));
	for (int f = 0; f < KD_N; f++)
		k.have[f] = true;
	k.v[KD_TEMP] = 1534;
	k.v[KD_RH] = 6240;
	k.v[KD_HEAT] = 1534;
	k.v[KD_DEW] = 821;
	k.v[KD_PRESS] = 9876;
	k.v[KD_DA] = 3612;
	btc_kestrel(&k);
}

void bt_host_shots(void)
{
	bt_found_t f[BT_FOUND];
	int n = bt_found(f, BT_FOUND);
	for (int i = 0; i < n; i++)
		if (f[i].kind == BL_K_FX_PRO)
			bt_take(BT_CHRONO, &f[i]);
	bt_listen(true);
	btc_state(BT_CHRONO, BS_READY, "Listening for shots");
	btc_rssi(BT_CHRONO, -55);
	static const char *const s[] = { "2791.6,0.3,0.000,0", "2803.1,0.2,0.000,0", "2795.0,0.4,0.000,0",
					 "2711.9,0.3,0.000,0", "2798.4,0.3,0.000,0", "2789.2,0.5,0.000,0" };
	for (size_t i = 0; i < sizeof(s) / sizeof(s[0]); i++) {
		sim_ms += 40000;
		btc_pro_data((const uint8_t *)s[i], strlen(s[i]));
	}
	bt_shot_drop(3);	// the cold-bore flyer
}

// The rangefinder taken (heard again: the Find list keeps the last half minute)
static int s1, s2;
void bt_host_range_take(void)
{
	static const uint8_t rng[6] = { 0x05, 0x06, 0x07, 0x08, 0x09, 0xc3 };
	named(rng, "TITAN 3K", -70);
	bt_found_t f[BT_FOUND];
	int n = bt_found(f, BT_FOUND);
	for (int i = 0; i < n; i++)
		if (strcmp(f[i].name, "TITAN 3K") == 0)
			bt_take(BT_RANGE, &f[i]);
	btc_state(BT_RANGE, BS_READY, "Connected, 2 to listen to");
	btc_rssi(BT_RANGE, -70);
	btc_rf_sources_clear();
	bl_uuid_t u;
	bl_uuid16(0xfff1, &u);
	s1 = btc_rf_source(&u, 0x10);
	bl_uuid16(0xfff2, &u);
	s2 = btc_rf_source(&u, 0x12);
}

// Four targets marked in the explorer (open on the Learn screen)
void bt_host_range_marks(void)
{
	static const struct {
		const char *r, *a;
		double rv, av;
	} t[] = { { "412.5", "-8.0", 412.5, -8.0 }, { "153.0", "3.5", 153.0, 3.5 }, { "875.2", "-12.4", 875.2, -12.4 },
		  { "601.9", "21.0", 601.9, 21.0 } };
	bt_news_t news;
	for (int i = 0; i < 4; i++) {
		uint8_t st[6] = { 0x01, (uint8_t)i, 0x10, 0x27, 0, 0 };
		btc_rf_data(s2, st, sizeof(st), false);
		ranging(s1, i, t[i].rv, t[i].av);
		bt_explore_mark(t[i].r, t[i].a);
		btc_rf_reads_done();
		bt_ui_poll(&news);
	}
	uint8_t st[6] = { 0x01, 9, 0x10, 0x27, 0, 0 };
	btc_rf_data(s2, st, sizeof(st), false);
}

// What was found used, and a range off it
void bt_host_range_use(void)
{
	bt_explore_use();
	bt_explore(false, false);
	sim_ms += 5000;
	ranging(s1, 9, 386.4, -6.2);
	sim_ms += 400;
}
