// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The link over a simulated channel: stations with a signal level between each pair, packets with their real air
// time, half duplex, collisions (6 dB capture), a success chance that falls off around each level's sensitivity and
// a few corrupted bytes for Reed-Solomon to fix. Each station runs the same PHY loop as the T-Deck's radio task.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "tl_link.h"

#define NST 4
#define MAXAIR 64

typedef struct {
	int from;
	uint8_t level;
	bool hdr;
	uint8_t buf[255];
	uint16_t len;
	uint64_t t0, t1;	// microseconds
} air_t;

typedef struct {
	tl_link_t L;
	char call[10];
	enum { P_IDLE, P_TX, P_RXBLK } st;
	uint64_t tx_end;
	tl_rxplan_t plan;
	unsigned got;
	uint64_t rx_since;
	// results
	unsigned delivered;
	uint32_t delivered_bytes, last_len;
	uint8_t last_data[300000];
	int last_state, last_handle;
	uint32_t level_ms[TL_L_COUNT];
} st_t;

static st_t S[NST];
static int nst;
static air_t air[MAXAIR];
static int nair;
static double rssi_tab[NST][NST];
static double (*rssi_fn)(int a, int b, uint64_t t);
static uint64_t now_us;
static unsigned long long rng = 88172645463325252ull;

static uint32_t xr(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (uint32_t)rng;
}
static double ur(void) { return (xr() >> 8) / 16777216.0; }
static uint32_t rand_cb(void *ctx) { (void)ctx; return xr(); }

static double rssi_of(int a, int b) { return rssi_fn ? rssi_fn(a, b, now_us) : rssi_tab[a][b]; }

static void deliver_cb(void *ctx, const char *src, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len,
		       uint8_t level, int rssi)
{
	st_t *s = ctx;
	(void)src; (void)dst; (void)ptype; (void)level; (void)rssi;
	s->delivered++;
	s->delivered_bytes += len;
	s->last_len = len;
	if (len <= sizeof(s->last_data))
		memcpy(s->last_data, data, len);
}

static void status_cb(void *ctx, int handle, int state, uint32_t done, uint32_t total, uint8_t level)
{
	st_t *s = ctx;
	(void)done; (void)total; (void)level;
	s->last_state = state;
	s->last_handle = handle;
}

static void add_air(int from, uint8_t level, bool hdr, const uint8_t *buf, uint16_t len, uint64_t t0, uint64_t dur)
{
	if (nair >= MAXAIR)
		return;
	air_t *a = &air[nair++];
	a->from = from;
	a->level = level;
	a->hdr = hdr;
	memcpy(a->buf, buf, len);
	a->len = len;
	a->t0 = t0;
	a->t1 = t0 + dur;
}

static bool audible(int to, const air_t *a) { return rssi_of(a->from, to) > tl_levels[a->level].sens_dbm - 8; }

static void phy_start_tx(int i, tl_tx_t *tx)
{
	st_t *s = &S[i];
	uint64_t t = now_us;
	uint64_t d = tl_hdr_airtime_us(tx->calling);
	add_air(i, tx->calling, true, tx->hdr, TL_HDR_LEN, t, d);
	t += d;
	if (tx->nblk) {
		t += TL_GAP_US;
		for (unsigned k = 0; k < tx->nblk; k++) {
			uint64_t bd = tl_airtime_us(tx->level, tx->blen, 0);
			add_air(i, tx->level, false, tx->blk[k], tx->blen, t, bd);
			t += bd + 600;
		}
	}
	s->st = P_TX;
	s->tx_end = t;
	s->level_ms[tx->level] += (uint32_t)((t - now_us) / 1000);
}

// A packet ended: does station j get it?
static void phy_air_end(const air_t *a)
{
	for (int j = 0; j < nst; j++) {
		if (j == a->from)
			continue;
		st_t *s = &S[j];
		bool listening;
		if (a->hdr)
			listening = s->st == P_IDLE && a->level == s->L.cfg.calling;
		else
			listening = s->st == P_RXBLK && s->plan.level == a->level && s->rx_since <= a->t0;
		if (!listening)
			continue;
		double r = rssi_of(a->from, j);
		bool col = false;
		for (int k = 0; k < nair; k++) {
			const air_t *b = &air[k];
			if (b == a || b->from == a->from || b->t1 <= a->t0 || b->t0 >= a->t1)
				continue;
			if (b->from == j || rssi_of(b->from, j) > r - 6)
				col = true;	// we were sending, or a strong one on top
		}
		if (col)
			continue;
		double m = r - tl_levels[a->level].sens_dbm;
		double p = 1.0 / (1.0 + exp(-m / 1.0));
		if (ur() > p)
			continue;
		uint8_t buf[255];
		memcpy(buf, a->buf, a->len);
		// a few bad bytes near the edge, for the Reed-Solomon (it fixes up to 4 in a header, 8 in a block)
		if (m < 6 && tl_levels[a->level].mod != TL_MOD_LORA) {	// LoRa's own CRC throws out bad packets
			int nbad = (int)(ur() * (a->hdr ? 3 : 6));
			for (int q = 0; q < nbad; q++)
				buf[xr() % a->len] ^= (uint8_t)(1 + xr() % 255);
		}
		int irssi = (int)lround(r);
		uint32_t ms = (uint32_t)(now_us / 1000);
		if (a->hdr) {
			tl_rxplan_t plan;
			if (tl_link_rx_header(&s->L, buf, NULL, irssi, ms, &plan)) {
				s->st = P_RXBLK;
				s->plan = plan;
				s->got = 0;
				s->rx_since = now_us;
			}
		} else {
			tl_link_rx_block(&s->L, buf, NULL, irssi, ms);
			if (++s->got >= s->plan.nblk) {
				tl_link_rx_end(&s->L, ms);
				s->st = P_IDLE;
			}
		}
	}
}

static void step(void)
{
	uint32_t ms = (uint32_t)(now_us / 1000);
	// packets ending now
	for (int k = 0; k < nair; k++)
		if (air[k].t1 <= now_us && air[k].t1 > now_us - 1000)
			phy_air_end(&air[k]);
	// drop old ones
	int w = 0;
	for (int k = 0; k < nair; k++)
		if (air[k].t1 + 2000000 > now_us)
			air[w++] = air[k];
	nair = w;
	for (int i = 0; i < nst; i++) {
		st_t *s = &S[i];
		if (s->st == P_TX && now_us >= s->tx_end) {
			s->st = P_IDLE;
			tl_link_tx_done(&s->L, ms);
		}
		if (s->st == P_RXBLK && (int32_t)(ms - s->plan.until_ms) >= 0) {
			tl_link_rx_end(&s->L, ms);
			s->st = P_IDLE;
		}
		if (s->st == P_IDLE) {
			tl_tx_t *tx;
			if (tl_link_poll(&s->L, ms, &tx)) {
				// listen before talk: anything strong on the calling level right now?
				bool busy = false;
				for (int k = 0; k < nair; k++)
					if (air[k].t0 <= now_us && air[k].t1 > now_us && air[k].from != i && audible(i, &air[k]))
						busy = true;
				if (busy)
					tl_link_tx_deferred(&s->L, ms);
				else
					phy_start_tx(i, tx);
			}
		}
	}
	now_us += 1000;
}

static void setup(int n, uint8_t calling, const uint8_t *tops)
{
	memset(S, 0, sizeof(S));
	nst = n;
	nair = 0;
	now_us = 1000000;
	rssi_fn = NULL;
	for (int i = 0; i < n; i++) {
		snprintf(S[i].call, sizeof(S[i].call), "ZL%dTST", i + 1);
		tl_cfg_t c = { .top = tops ? tops[i] : TL_L_FSK15K, .calling = calling, .ctx = &S[i], .deliver = deliver_cb,
			       .status = status_cb, .rand32 = rand_cb };
		strcpy(c.mycall, S[i].call);
		tl_link_init(&S[i].L, &c);
		tl_link_set_noise(&S[i].L, -126);
	}
}

static void set_all(double dbm)
{
	for (int a = 0; a < NST; a++)
		for (int b = 0; b < NST; b++)
			rssi_tab[a][b] = dbm;
}

static int fails;
static void check(bool ok, const char *what)
{
	printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		fails++;
}

static uint8_t big[200000];

// Sends len bytes reliably from 0 to 1; returns seconds taken, or -1
static double transfer(uint32_t len, double max_s)
{
	for (uint32_t i = 0; i < len; i++)
		big[i] = (uint8_t)(xr());
	uint64_t t0 = now_us;
	int h = tl_link_send(&S[0].L, S[1].call, TL_PT_FILE, big, len, true, (uint32_t)(now_us / 1000));
	if (h < 0)
		return -1;
	unsigned before = S[1].delivered;
	while (now_us - t0 < (uint64_t)(max_s * 1e6)) {
		step();
		if (S[0].last_handle == h && (S[0].last_state == TL_ST_DELIVERED || S[0].last_state == TL_ST_FAILED))
			break;
	}
	bool ok = S[1].delivered > before && S[1].last_len == len && memcmp(S[1].last_data, big, len) == 0 &&
		  S[0].last_state == TL_ST_DELIVERED;
	return ok ? (now_us - t0) / 1e6 : -1;
}

static void levels_used(const char *who, const st_t *s)
{
	printf("    %s on the air:", who);
	for (int l = 0; l < TL_L_COUNT; l++)
		if (s->level_ms[l])
			printf(" %s %.1fs", tl_levels[l].name, s->level_ms[l] / 1000.0);
	printf("\n");
}

static double fade_fn(int a, int b, uint64_t t)
{
	(void)a; (void)b;
	double s = (double)(t - 1000000) / 1e6;
	// strong for 20 s, then down to -114 dBm over 40 s, back up after 120 s
	if (s < 20) return -95;
	if (s < 60) return -95 - (s - 20) / 40.0 * 19.0;
	if (s < 120) return -114;
	return -100;
}

int main(void)
{
	uint8_t tops4[NST] = { TL_L_FSK15K, TL_L_FSK15K, TL_L_FSK15K, TL_L_SHARED };

	printf("Strong link (-95 dBm), shared calling level, 30 KB\n");
	setup(2, TL_L_SHARED, NULL);
	set_all(-95);
	double t = transfer(30000, 300);
	check(t > 0, "delivered intact");
	printf("    %.1f s, %.1f kbit/s of data; level now %s\n", t, t > 0 ? 30000 * 8 / t / 1000 : 0,
	       tl_levels[tl_link_level_for(&S[0].L, S[1].call)].name);
	check(tl_link_level_for(&S[0].L, S[1].call) == TL_L_FSK15K, "climbed to 15k");
	levels_used("sender", &S[0]);

	printf("Middling link (-112 dBm), 8 KB\n");
	setup(2, TL_L_SHARED, NULL);
	set_all(-112);
	t = transfer(8000, 300);
	check(t > 0, "delivered intact");
	printf("    %.1f s, level %s\n", t, tl_levels[tl_link_level_for(&S[0].L, S[1].call)].name);
	check(tl_rung(tl_link_level_for(&S[0].L, S[1].call)) <= tl_rung(TL_L_FSK4K8), "kept to a robust level");
	levels_used("sender", &S[0]);

	printf("Weak link (-125 dBm) with the LoRa calling level, 2 KB\n");
	setup(2, TL_L_LORA7, NULL);
	set_all(-125);
	t = transfer(2000, 600);
	check(t > 0, "delivered intact");
	printf("    %.1f s, level %s\n", t, tl_levels[tl_link_level_for(&S[0].L, S[1].call)].name);
	levels_used("sender", &S[0]);

	printf("Same weak link with the shared calling level: no header gets through\n");
	setup(2, TL_L_SHARED, NULL);
	set_all(-125);
	t = transfer(500, 120);
	check(t < 0 && S[0].last_state == TL_ST_FAILED, "fails cleanly");

	printf("Fading link during a 120 KB transfer (-95 down to -114 dBm and back)\n");
	setup(2, TL_L_SHARED, NULL);
	rssi_fn = fade_fn;
	t = transfer(120000, 900);
	check(t > 0, "delivered intact");
	printf("    %.1f s; level at the end %s\n", t, tl_levels[tl_link_level_for(&S[0].L, S[1].call)].name);
	levels_used("sender", &S[0]);

	printf("DM-32UV-like station (top level: shared) among T-Decks\n");
	setup(4, TL_L_SHARED, tops4);
	set_all(-100);
	{
		const char aprs[] = ":ZL4TST   :hello from the T-Deck{01";
		tl_link_send(&S[0].L, TL_CALL_ALL, TL_PT_AX25, (const uint8_t *)aprs, sizeof(aprs) - 1, false, 1000);
		for (int k = 0; k < 3000; k++)
			step();
		check(S[3].delivered == 1 && S[1].delivered == 1 && S[2].delivered == 1, "everyone hears a UI frame");
		const char reply[] = ":ZL1TST   :ack01";
		tl_link_send(&S[3].L, TL_CALL_ALL, TL_PT_AX25, (const uint8_t *)reply, sizeof(reply) - 1, false,
			     (uint32_t)(now_us / 1000));
		for (int k = 0; k < 3000; k++)
			step();
		check(S[0].delivered == 1, "the T-Deck hears the DM-32UV's frame");
		check(tl_link_level_for(&S[0].L, S[3].call) == TL_L_SHARED, "a DM-32UV is only ever sent the shared level");
		check(tl_link_level_for(&S[3].L, S[0].call) == TL_L_SHARED, "and it sends only the shared level");
		check(S[3].level_ms[TL_L_SHARED] > 0 && S[3].level_ms[TL_L_FSK15K] == 0, "the DM-32UV never left it");
	}

	printf("Three stations: 1 sends 40 KB to 2 while 3 sends 2 KB to 2\n");
	setup(3, TL_L_SHARED, NULL);
	set_all(-98);
	{
		for (uint32_t i = 0; i < 2000; i++)
			big[150000 + i] = (uint8_t)i;
		tl_link_send(&S[2].L, S[1].call, TL_PT_TEXT, big + 150000, 2000, true, (uint32_t)(now_us / 1000));
		t = transfer(40000, 600);
		for (int k = 0; k < 60000 && S[1].delivered < 2; k++)
			step();
		check(t > 0, "the big one delivered");
		check(S[1].delivered == 2, "the small one delivered too");
		printf("    big one %.1f s; collisions seen: bad headers %u, bad blocks %u\n", t, S[1].L.stat_bad_hdr,
		       S[1].L.stat_bad_blk);
	}

	printf("%s\n", fails ? "SOME CHECKS FAILED" : "all link checks passed");
	return fails ? 1 : 0;
}
