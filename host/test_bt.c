// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Host test of what the Bluetooth devices send (main/bt_parse.c). The Kestrel sentences are the ones Kerchunk's
// kestrel_bridge.py makes for the same readings; the explorer's matches were checked against rangefinder_explorer.py
// on 400 random payloads (the same sets of places, every one)
#include "bt_parse.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static int fails;
#define CHECK(c)                                                                \
	do {                                                                    \
		if (!(c)) {                                                     \
			printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
			fails++;                                                \
		}                                                               \
	} while (0)

static void uuids(void)
{
	bl_uuid_t u, v;
	char t[40];
	CHECK(bl_uuid_parse("12630000-CC25-497D-9854-9B6C02C77054", &u));
	bl_uuid_text(&u, t, sizeof(t));
	CHECK(strcmp(t, "12630000-cc25-497d-9854-9b6c02c77054") == 0);
	CHECK(u.b[0] == 0x54 && u.b[15] == 0x12);	// the air's order
	bl_kestrel_uuid(KD_DA, &v);
	bl_uuid_text(&v, t, sizeof(t));
	CHECK(strcmp(t, "1263000a-cc25-497d-9854-9b6c02c77054") == 0);
	CHECK(bl_uuid_parse("2902", &u));
	uint16_t s;
	CHECK(bl_uuid_is16(&u, &s) && s == 0x2902);
	bl_uuid_text(&u, t, sizeof(t));
	CHECK(strcmp(t, "2902") == 0);
	CHECK(!bl_uuid_parse("1263000-cc25", &u));
	bl_fx_pro_uuid(true, &u);
	bl_uuid_text(&u, t, sizeof(t));
	CHECK(strcmp(t, "5445883a-3cab-42e5-b625-ca4e243f5a2d") == 0);
}

static void adverts(void)
{
	// flags, a complete name, the DROP's service
	uint8_t d[40] = { 2, 0x01, 0x06, 9, 0x09, 'D', '3', ' ', '-', ' ', '2', '4', '1', 17, 0x07 };
	bl_uuid_t k;
	bl_kestrel_uuid(-1, &k);
	memcpy(d + 15, k.b, 16);
	bl_adv_t a;
	memset(&a, 0, sizeof(a));
	bl_adv_parse(d, 31, &a);
	CHECK(strcmp(a.name, "D3 - 241") == 0);
	CHECK(a.nsvc == 1 && bl_uuid_eq(&a.svc[0], &k));
	CHECK(bl_kind(&a) == BL_K_KESTREL);
	memset(&a, 0, sizeof(a));
	bl_adv_parse(d, 13, &a);	// the name alone says so too
	CHECK(bl_kind(&a) == BL_K_KESTREL);
	// an FX Pocket V2's broadcast
	uint8_t fx[] = { 20, 0xFF, 0x59, 0x00, 0x30, 0x0F, 0x02, 0x00, 0x05, 0x00, 0x57, 0x65, 0xFD, 0xCE, 0x64, 0x00,
			 0x07, 0x0A, 0xE3, 0x00, 0x00 };
	memset(&a, 0, sizeof(a));
	bl_adv_parse(fx, sizeof(fx), &a);
	CHECK(a.mfr_len == 19 && bl_kind(&a) == BL_K_FX_POCKET);
	bl_fx_adv_t f;
	CHECK(bl_fx_adv(a.mfr, a.mfr_len, &f));
	CHECK(f.model == FX_V2 && f.battery == 100 && f.counter == 7 && f.fps == 2787);
	CHECK(strcmp(f.fw, "2.5") == 0);
	fx[13] = 0xCD;
	memset(&a, 0, sizeof(a));
	bl_adv_parse(fx, sizeof(fx), &a);
	CHECK(bl_fx_adv(a.mfr, a.mfr_len, &f) && f.model == FX_D1);
	fx[13] = 0xC0;	// another of the family: read the same way
	memset(&a, 0, sizeof(a));
	bl_adv_parse(fx, sizeof(fx), &a);
	CHECK(bl_fx_adv(a.mfr, a.mfr_len, &f) && f.model == FX_POCKET);
	fx[12] = 0x00;	// not the family
	memset(&a, 0, sizeof(a));
	bl_adv_parse(fx, sizeof(fx), &a);
	CHECK(!bl_fx_adv(a.mfr, a.mfr_len, &f) && bl_kind(&a) == BL_K_OTHER);
	// names
	uint8_t pro[] = { 14, 0x09, 'F', 'X', ' ', 'P', 'o', 'c', 'k', 'e', 't', ' ', 'P', 'r', 'o' };
	memset(&a, 0, sizeof(a));
	bl_adv_parse(pro, sizeof(pro), &a);
	CHECK(bl_kind(&a) == BL_K_FX_PRO);
	uint8_t titan[] = { 10, 0x09, 'T', 'I', 'T', 'A', 'N', ' ', '3', 'K', 'x' };
	memset(&a, 0, sizeof(a));
	bl_adv_parse(titan, sizeof(titan), &a);
	CHECK(bl_kind(&a) == BL_K_RANGE);
	// a broken length stops the parse, nothing read past the end
	uint8_t bad[] = { 5, 0x09, 'a', 'b' };
	memset(&a, 0, sizeof(a));
	bl_adv_parse(bad, sizeof(bad), &a);
	CHECK(a.name[0] == 0);
}

static void kestrel(void)
{
	int32_t v;
	uint8_t t[] = { 0x07, 0xFE, 0x05 };	// 15.34 C
	CHECK(bl_kestrel_value(t, 3, KD_TEMP, &v) && v == 1534);
	uint8_t neg[] = { 0x07, 0xA7, 0xFE };	// -3.45 C
	CHECK(bl_kestrel_value(neg, 3, KD_TEMP, &v) && v == -345);
	uint8_t none[] = { 0x00, 0x12, 0x34 };
	CHECK(!bl_kestrel_value(none, 3, KD_TEMP, &v));
	CHECK(!bl_kestrel_value(t, 2, KD_TEMP, &v));
	uint8_t da[] = { 0x07, 0x18, 0xFC, 0xFF };	// -100.0 m
	CHECK(bl_kestrel_value(da, 4, KD_DA, &v) && v == -1000);
	uint8_t p[] = { 0x07, 0x94, 0x26 };	// 987.6 hPa
	CHECK(bl_kestrel_value(p, 3, KD_PRESS, &v) && v == 9876);
	bl_kestrel_t k;
	memset(&k, 0, sizeof(k));
	k.have[KD_TEMP] = k.have[KD_RH] = k.have[KD_DEW] = k.have[KD_PRESS] = true;
	k.v[KD_TEMP] = 1534;
	k.v[KD_RH] = 6240;
	k.v[KD_DEW] = 821;
	k.v[KD_PRESS] = 9876;
	char s[160];
	bl_kestrel_mda(&k, s, sizeof(s));
	CHECK(strcmp(s, "$WIMDA,29.164,I,0.9876,B,15.34,C,,C,62.40,,8.21,C,,T,,M,,N,,M*1A\r\n") == 0);
	memset(&k, 0, sizeof(k));
	k.have[KD_TEMP] = k.have[KD_DEW] = true;
	k.v[KD_TEMP] = -345;
	k.v[KD_DEW] = -1205;
	bl_kestrel_mda(&k, s, sizeof(s));
	CHECK(strcmp(s, "$WIMDA,,I,,B,-3.45,C,,C,,,-12.05,C,,T,,M,,N,,M*30\r\n") == 0);
}

static void chrono(void)
{
	bl_fx_shot_t s;
	const char *a = "2787.4,1.5,0.000,0";
	CHECK(bl_fx_pro((const uint8_t *)a, strlen(a), &s) && fabsf(s.fps - 2787.4f) < 0.01f && s.drag[0] == 0);
	const uint8_t z[] = "1012.5,-0.5,0.031,1\0\0";
	CHECK(bl_fx_pro(z, sizeof(z), &s) && fabsf(s.bc - 0.031f) < 1e-6f && strcmp(s.drag, "G1") == 0);
	const char *more = "2800, 1, 0.2, 2, 99\r\n";
	CHECK(bl_fx_pro((const uint8_t *)more, strlen(more), &s) && strcmp(s.drag, "G7") == 0);
	const char *bad[] = { "abc", "-5,1,0,0", "2800,1,0", "2800,1,-1,0", "2800,1,0,0.5", "", "nan,1,0,0" };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		CHECK(!bl_fx_pro((const uint8_t *)bad[i], strlen(bad[i]), &s));
	bl_fx_counter_t c = { 0 };
	int missed;
	CHECK(!bl_fx_count(&c, 7, &missed));	// the first count: the shot came before we listened
	CHECK(bl_fx_count(&c, 8, &missed) && missed == 0);
	CHECK(bl_fx_count(&c, 10, &missed) && missed == 1);
	CHECK(!bl_fx_count(&c, 10, &missed));	// the same advert again
	CHECK(!bl_fx_count(&c, 2, &missed));	// started again
	CHECK(bl_fx_count(&c, 3, &missed));
	c.last = 65535;
	CHECK(bl_fx_count(&c, 0, &missed) && missed == 0);	// through 65535 to 0
	bl_shot_t sh[5] = { { 0, 28000, 0, FX_V2 }, { 0, 28100, 0, FX_V2 }, { 0, 25000, 1, FX_V2 },
			    { 0, 27900, 0, FX_V2 }, { 0, 0, 1, FX_V2 } };
	bl_stats_t st;
	CHECK(bl_stats(sh, 5, &st));
	CHECK(st.n == 3 && st.avg10 == 28000 && st.sd && st.sd10 == 100 && st.es10 == 200 && st.lo10 == 27900);
	CHECK(bl_stats(sh, 1, &st) && !st.sd);
	sh[0].dropped = 1;
	CHECK(!bl_stats(sh, 1, &st));
}

// A made-up rangefinder: a status notification that keeps coming, and after each ranging one with a counter, the range
// in 1/10 m (u16le) and the angle in 1/10 degree (i16le), the battery and a flags byte
static void ranging(uint8_t *b, int seq, double r, double a)
{
	int rv = (int)lround(r * 10), av = (int)lround(a * 10);
	uint8_t p[] = { 0xA5, (uint8_t)seq, (uint8_t)rv, (uint8_t)(rv >> 8), (uint8_t)av, (uint8_t)(av >> 8), 87, 0x11 };
	memcpy(b, p, sizeof(p));
}

static void explorer(void)
{
	static rfx_explorer_t x;
	rfx_init(&x, false);
	static const struct {
		const char *r, *a;
		double rv, av;
	} t[] = { { "412.5", "-8.0", 412.5, -8.0 }, { "153.0", "3.5", 153.0, 3.5 }, { "875.2", "-12.4", 875.2, -12.4 },
		  { "233.7", "0.6", 233.7, 0.6 }, { "601.9", "21.0", 601.9, 21.0 } };
	int found[RK_N];
	uint8_t status[6] = { 0x01, 0x00, 0x10, 0x27, 0x00, 0x00 };
	for (int i = 0; i < 5; i++) {
		for (int j = 0; j < 3; j++) {	// some status chatter
			status[1] = (uint8_t)(i * 3 + j);
			rfx_payload(&x, 0, status, sizeof(status));
		}
		uint8_t b[8];
		ranging(b, i, t[i].rv, t[i].av);
		rfx_payload(&x, 1, b, sizeof(b));
		CHECK(rfx_mark(&x, t[i].r, t[i].a, found));
		CHECK(found[RK_RANGE] > 0);
	}
	CHECK(found[RK_ANGLE] > 0);
	rfx_key_t best[8];
	int n = rfx_best(&x, RK_RANGE, best, 8);
	CHECK(n >= 1);
	CHECK(best[0].src == 1 && best[0].at == 2 && best[0].enc == RE_U16LE && best[0].label == RL_M &&
	      best[0].scale == 1);
	char d[64];
	rfx_describe(&best[0], d, sizeof(d));
	CHECK(strcmp(d, "meters in 1/10, u16le") == 0);
	rfx_key_t rk = best[0];
	n = rfx_best(&x, RK_ANGLE, best, 8);
	CHECK(n == 1 && best[0].src == 1 && best[0].at == 4 && best[0].enc == RE_I16LE && best[0].label == RL_DEG);
	rfx_key_t ak = best[0];
	// read from there from now on
	uint8_t b[8];
	ranging(b, 9, 512.3, -4.1);
	double v;
	CHECK(rfx_decode(&rk, b, 8, &v) && fabs(rfx_meters(&rk, v) - 512.3) < 1e-9);
	CHECK(rfx_decode(&ak, b, 8, &v) && fabs(rfx_degrees(&ak, v) + 4.1) < 1e-9);
	CHECK(!rfx_decode(&rk, b, 3, &v));
	// a typo empties the places; undo takes them back
	ranging(b, 10, 300.0, 5.0);
	rfx_payload(&x, 1, b, 8);
	CHECK(rfx_mark(&x, "399.9", "5.0", found));
	CHECK(x.ncand[RK_RANGE] == 0);
	rfx_undo(&x);
	CHECK(x.ncand[RK_RANGE] > 0 && x.marks == 5);
	CHECK(!rfx_mark(&x, "abc", "", found));

	// one that sends text, showing yards, sending meters
	rfx_init(&x, true);
	static const struct {
		const char *r, *a;
		double rm, av;
	} y[] = { { "451", "-8", 412.4, -8.0 }, { "167", "4", 152.7, 3.6 }, { "957", "-12", 875.1, -12.4 } };
	for (int i = 0; i < 3; i++) {
		char s[40];
		int len = snprintf(s, sizeof(s), "R%06.1fM A%+05.1f", y[i].rm, y[i].av);
		rfx_payload(&x, 3, (const uint8_t *)s, (size_t)len);
		CHECK(rfx_mark(&x, y[i].r, y[i].a, found));
	}
	n = rfx_best(&x, RK_RANGE, best, 8);
	CHECK(n >= 1 && best[0].enc == RE_ASCII && best[0].at == 0 && best[0].label == RL_M && best[0].scale == 0);
	rfx_describe(&best[0], d, sizeof(d));
	CHECK(strcmp(d, "meters as text") == 0);
	n = rfx_best(&x, RK_ANGLE, best, 8);
	CHECK(n >= 1 && best[0].enc == RE_ASCII && best[0].at == 1 && best[0].label == RL_DEG);
}

int main(void)
{
	uuids();
	adverts();
	kestrel();
	chrono();
	explorer();
	if (fails) {
		printf("%d Bluetooth checks failed\n", fails);
		return 1;
	}
	printf("all Bluetooth checks passed\n");
	return 0;
}
