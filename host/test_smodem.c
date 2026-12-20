// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The shared level end to end, both ways, through models of the two radios:
//  T-Deck -> DM-32UV: the SX1262's GFSK (BT 0.5, +-4 kHz, a frequency offset), an FM receiver's audio (optional
//    de-emphasis, 300 Hz - 3 kHz band, mains-like hum at 350 Hz, noise), 8 kHz PCM into tl_smod_rx.
//  DM-32UV -> T-Deck: tl_smod_tx's PCM through a transmitter's audio (pre-emphasis about 4 dB from 1.2 to 2.2 kHz,
//    a limiter at 5.2 kHz deviation, a 3 kHz splatter filter) into an SX1262-like demodulator: bit timing, hard
//    decisions, the sync matched exactly as the chip does, Manchester and Reed-Solomon.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "tl_smodem.h"
#include "tl_frame.h"

#define FS_HI 48000
#define UP (FS_HI / TL_SMOD_RATE)

static unsigned long long rng = 0x9E3779B97F4A7C15ull;
static double gauss(void)
{
	double u1, u2;
	rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
	u1 = ((rng >> 11) + 1.0) / 9007199254740993.0;
	rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17;
	u2 = (rng >> 11) / 9007199254740992.0;
	return sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}

typedef struct { double b0, b1, b2, a1, a2, x1, x2, y1, y2; } bq_t;
static void bq_lp(bq_t *f, double fc, double fs, double q)
{
	double K = tan(M_PI * fc / fs), n = 1 / (1 + K / q + K * K);
	f->b0 = K * K * n; f->b1 = 2 * f->b0; f->b2 = f->b0;
	f->a1 = 2 * (K * K - 1) * n; f->a2 = (1 - K / q + K * K) * n;
	f->x1 = f->x2 = f->y1 = f->y2 = 0;
}
static void bq_hp(bq_t *f, double fc, double fs, double q)
{
	double K = tan(M_PI * fc / fs), n = 1 / (1 + K / q + K * K);
	f->b0 = n; f->b1 = -2 * n; f->b2 = n;
	f->a1 = 2 * (K * K - 1) * n; f->a2 = (1 - K / q + K * K) * n;
	f->x1 = f->x2 = f->y1 = f->y2 = 0;
}
static double bq(bq_t *f, double x)
{
	double y = f->b0 * x + f->b1 * f->x1 + f->b2 * f->x2 - f->a1 * f->y1 - f->a2 * f->y2;
	f->x2 = f->x1; f->x1 = x; f->y2 = f->y1; f->y1 = y;
	return y;
}

// ---- Frames to send ------------------------------------------------------------------------------------------------
static uint8_t hdr[TL_HDR_LEN], blk[2][127], blk_plain[2][127];
static const unsigned BLEN = 100;
static uint8_t payload[2][73];

static void make_frames(void)
{
	tl_hdr_t h = { .kind = TL_K_UI, .level = TL_L_SHARED, .top = TL_L_SHARED, .nblk = 2, .blen = BLEN, .burst = 7 };
	strcpy(h.src, "ZL1DMR-7");
	strcpy(h.dst, TL_CALL_ALL);
	tl_hdr_encode(&h, hdr);
	for (int b = 0; b < 2; b++) {
		for (unsigned i = 0; i < sizeof(payload[b]); i++)
			payload[b][i] = (uint8_t)(i * 37 + b * 11 + 5);
		tl_blk_t k = { (uint8_t)b, 7, 42, TL_PT_AX25, 0, (uint32_t)(b * 73), 146, payload[b], 73 };
		tl_blk_encode(&k, TL_L_SHARED, BLEN, blk[b]);
		memcpy(blk_plain[b], blk[b], BLEN);
	}
}

// The chips a T-Deck sends (what its SX1262 is given, Manchester done in software)
static int tdeck_chips(int8_t *c, int max)
{
	int n = 0;
	for (int i = 0; i < TL_HDR_PREAMBLE && n < max; i++) c[n++] = (i & 1) ? -1 : 1;
	uint32_t s = tl_man_word16(TL_SYNC_HDR_WORD);
	for (int i = 31; i >= 0; i--) c[n++] = ((s >> i) & 1) ? 1 : -1;
	uint8_t ch[2 * 127];
	tl_man_encode(hdr, TL_HDR_LEN, ch);
	for (int i = 0; i < 2 * TL_HDR_LEN * 8; i++) c[n++] = ((ch[i / 8] >> (7 - i % 8)) & 1) ? 1 : -1;
	for (int b = 0; b < 2; b++) {
		for (int i = 0; i < TL_MANCH_GAP_CHIPS; i++) c[n++] = (i & 1) ? -1 : 1;
		s = tl_man_word16(TL_SYNC_BLK_WORD);
		for (int i = 31; i >= 0; i--) c[n++] = ((s >> i) & 1) ? 1 : -1;
		tl_man_encode(blk[b], BLEN, ch);
		for (unsigned i = 0; i < 2 * BLEN * 8; i++) c[n++] = ((ch[i / 8] >> (7 - i % 8)) & 1) ? 1 : -1;
	}
	return n;
}

// ---- T-Deck -> DM-32UV -----------------------------------------------------------------------------------------------
typedef struct { int hdr_ok, blk_ok; } rxres_t;

static int rx_cb(void *ctx, const tl_smod_ev_t *ev, uint8_t *blen)
{
	rxres_t *res = ctx;
	uint8_t buf[255];
	memcpy(buf, ev->buf, ev->len);
	if (ev->kind == TL_SMOD_EV_HEADER) {
		tl_hdr_t h;
		if (!tl_hdr_decode(buf, ev->bad, &h))
			return -1;
		res->hdr_ok++;
		*blen = h.blen;
		return h.nblk;
	}
	tl_blk_t b;
	if (!tl_blk_decode(buf, TL_L_SHARED, BLEN, ev->bad, &b))
		return -1;
	if (b.dlen == 73 && memcmp(b.data, payload[b.idx & 1], 73) == 0)
		res->blk_ok++;
	return 0;
}

static rxres_t tdeck_to_dm32(double snr_db, double offset_hz, double hum, bool deemph)
{
	static int8_t chips[20000];
	int nc = tdeck_chips(chips, 20000);
	int nhi = nc * (FS_HI / 2000) + FS_HI / 10;
	double *f = calloc((size_t)nhi, sizeof(double));
	// Gaussian pulse shaping, BT 0.5 at 2000 chips/s: sigma 0.1325 ms
	double sig = 0.1325e-3 * FS_HI;
	int kl = (int)(4 * sig);
	double *k = calloc((size_t)(2 * kl + 1), sizeof(double)), ks = 0;
	for (int i = -kl; i <= kl; i++) ks += k[i + kl] = exp(-0.5 * (i / sig) * (i / sig));
	int spc_hi = FS_HI / 2000;
	for (int n = 0; n < nhi; n++) {
		double acc = 0;
		for (int i = -kl; i <= kl; i++) {
			int m = n + i - FS_HI / 20;	// 50 ms of carrier first
			int ci = m / spc_hi;
			double v = (m >= 0 && ci < nc) ? chips[ci] : 0;
			acc += v * k[i + kl];
		}
		f[n] = 4000.0 * acc / ks + offset_hz;
	}
	// receiver audio: optional de-emphasis (6 dB/octave from 300 Hz), 300-3000 Hz, hum, noise; to 8 kHz PCM
	bq_t hp, lp1, lp2;
	bq_hp(&hp, 300, FS_HI, 0.707);
	bq_lp(&lp1, 3000, FS_HI, 0.541);
	bq_lp(&lp2, 3000, FS_HI, 1.307);
	double de = 0, a_de = 1 - exp(-2 * M_PI * 300.0 / FS_HI);
	int n8 = nhi / UP;
	int16_t *pcm = calloc((size_t)n8, sizeof(int16_t));
	double nsd = 4000.0 / pow(10, snr_db / 20);	// noise against the deviation
	for (int n = 0; n < nhi; n++) {
		double x = f[n] + nsd * gauss() * sqrt((double)UP);
		if (deemph) {
			de += a_de * (x - de);
			x = de * 3.3;	// back to about the same level at 1 kHz
		}
		x = bq(&hp, x);
		x = bq(&lp2, bq(&lp1, x));
		x += hum * 4000.0 * sin(2 * M_PI * 350.0 * n / FS_HI);
		if (n % UP == 0) {
			double v = x * 2.0;	// 4 kHz -> 8000 PCM
			pcm[n / UP] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
		}
	}
	tl_smod_rx_t rx;
	tl_smod_rx_init(&rx);
	tl_smod_rx_set_preemph(&rx, deemph);
	rxres_t res = { 0, 0 };
	for (int i = 0; i < n8; i += 160)
		tl_smod_rx_push(&rx, pcm + i, (size_t)(n8 - i < 160 ? n8 - i : 160), rx_cb, &res);
	free(f); free(k); free(pcm);
	return res;
}

// ---- DM-32UV -> T-Deck -----------------------------------------------------------------------------------------------
// An SX1262-like FSK receiver at 2000 bit/s: the frequency, low-passed to the bit rate, bit timing from transitions,
// hard decisions; the 32-bit sync must match exactly, then fixed-length packets as the T-Deck configures them
typedef struct { int hdr_ok, blk_ok, chip_err, chips; } txres_t;

static txres_t dm32_to_tdeck(double snr_db, double offset_hz, bool tx_preemph, bool comp, int amp)
{
	tl_smod_tx_t *tx = calloc(1, sizeof(*tx));
	tl_smod_tx_cfg_t cfg = { .amp = (int16_t)amp, .deemph = comp, .invert = false, .leadin = 600 };
	const uint8_t *bl[2] = { blk[0], blk[1] };
	tl_smod_tx_begin(tx, &cfg, hdr, bl, 2, BLEN);
	int n8 = (int)tl_smod_tx_samples(tx);
	int16_t *pcm = calloc((size_t)n8, sizeof(int16_t));
	tl_smod_tx_read(tx, pcm, (size_t)n8);
	// transmitter audio: pre-emphasis (y = x + 1.8 (x - x[-1]) at 8 kHz: about +4 dB 1.2 -> 2.2 kHz), limiter, 3 kHz
	int nhi = n8 * UP;
	double *f = calloc((size_t)nhi, sizeof(double));
	bq_t lp1, lp2;
	bq_lp(&lp1, 3000, FS_HI, 0.541);
	bq_lp(&lp2, 3000, FS_HI, 1.307);
	double prev = 0;
	for (int n = 0; n < nhi; n++) {
		double x = pcm[n / UP] * (4000.0 / 560.0);	// PCM 560 = 4 kHz
		if (tx_preemph) {
			double y = x + 1.8 * (x - prev) * (n % UP == 0);
			if (n % UP == 0) prev = x;
			x = y;
		}
		if (x > 5200) x = 5200;
		if (x < -5200) x = -5200;
		f[n] = bq(&lp2, bq(&lp1, x)) + offset_hz;
	}
	// receiver: noise on the frequency, a low-pass at the bit rate, bit timing from zero crossings
	bq_t rl1, rl2;
	bq_lp(&rl1, 1500, FS_HI, 0.541);
	bq_lp(&rl2, 1500, FS_HI, 1.307);
	double nsd = 4000.0 / pow(10, snr_db / 20);
	int spb = FS_HI / 2000;
	double ph = 0, acc = 0, pv = 0;
	static uint8_t bits[400000];
	int nb = 0;
	for (int n = 0; n < nhi; n++) {
		double x = bq(&rl2, bq(&rl1, f[n] + nsd * gauss() * sqrt((double)UP)));
		if ((x >= 0) != (pv >= 0)) {
			double p = ph;
			if (p < spb / 2.0) ph -= p / 8; else ph += (spb - p) / 8;
		}
		pv = x;
		acc += x;
		ph += 1;
		if (ph >= spb) {
			ph -= spb;
			if (nb < 400000) bits[nb++] = acc > 0;
			acc = 0;
		}
	}
	txres_t res = { 0, 0, 0, 0 };
	// the expected chips, to count errors after the header sync
	static int8_t want[20000];
	int nw = 0;
	{
		uint32_t s = tl_man_word16(TL_SYNC_HDR_WORD);
		for (int i = 31; i >= 0; i--) want[nw++] = (s >> i) & 1;
		uint8_t ch[254];
		tl_man_encode(hdr, TL_HDR_LEN, ch);
		for (int i = 0; i < 2 * TL_HDR_LEN * 8; i++) want[nw++] = (ch[i / 8] >> (7 - i % 8)) & 1;
	}
	uint32_t hs = tl_man_word16(TL_SYNC_HDR_WORD), bs = tl_man_word16(TL_SYNC_BLK_WORD), sh = 0;
	int expect_blocks = 0;
	for (int i = 0; i < nb; i++) {
		sh = (sh << 1) | bits[i];
		bool hsync = sh == hs, bsync = expect_blocks > 0 && sh == bs;
		if (!hsync && !bsync)
			continue;
		int len = hsync ? TL_HDR_LEN : (int)BLEN;
		if (i + 1 + 16 * len > nb)
			break;
		uint8_t chipbytes[254], data[127], bad[127];
		memset(chipbytes, 0, sizeof(chipbytes));
		for (int j = 0; j < 16 * len; j++)
			chipbytes[j / 8] |= (uint8_t)(bits[i + 1 + j] << (7 - j % 8));
		if (hsync) {
			for (int j = 0; j < 16 * len; j++) {
				res.chips++;
				res.chip_err += bits[i + 1 + j] != want[32 + j];
			}
		}
		tl_man_decode(chipbytes, (size_t)len, data, bad);
		if (hsync) {
			tl_hdr_t h;
			if (tl_hdr_decode(data, bad, &h)) {
				res.hdr_ok++;
				expect_blocks = h.nblk;
			}
		} else {
			tl_blk_t b;
			if (tl_blk_decode(data, TL_L_SHARED, BLEN, bad, &b) && memcmp(b.data, payload[b.idx & 1], 73) == 0)
				res.blk_ok++;
			expect_blocks--;
		}
		i += 16 * len;
		sh = 0;
	}
	free(tx); free(pcm); free(f);
	return res;
}

int main(void)
{
	int fails = 0;
	make_frames();
	printf("T-Deck -> DM-32UV (software receive at 8 kHz): header + 2 blocks, 20 tries each\n");
	struct { double snr, off, hum; bool de; int min_ok; } rc[] = {
		{ 30, 0, 0.0, false, 20 }, { 20, 500, 0.3, false, 19 }, { 15, 800, 0.3, false, 17 },
		{ 25, 300, 0.9, false, 17 }, { 20, 500, 0.3, true, 19 }, { 12, 300, 0.2, true, 10 },
		{ 8, 300, 0.2, false, 0 },
	};
	for (unsigned t = 0; t < sizeof(rc) / sizeof(rc[0]); t++) {
		int all = 0, h = 0, b = 0;
		for (int k = 0; k < 20; k++) {
			rxres_t r = tdeck_to_dm32(rc[t].snr, rc[t].off, rc[t].hum, rc[t].de);
			h += r.hdr_ok; b += r.blk_ok;
			all += r.hdr_ok == 1 && r.blk_ok == 2;
		}
		bool ok = all >= rc[t].min_ok;
		fails += !ok;
		printf("  %s SNR %2.0f dB, offset %3.0f Hz, hum %.1f, %s: %2d/20 complete (headers %d, blocks %d/40)\n",
		       ok ? "ok  " : "FAIL", rc[t].snr, rc[t].off, rc[t].hum, rc[t].de ? "de-emphasized" : "flat audio   ",
		       all, h, b);
	}
	printf("DM-32UV -> T-Deck (SX1262-like receiver): 20 tries each\n");
	struct { double snr, off; bool pre, comp; int amp, min_ok; } tc[] = {
		{ 30, 0, false, false, 560, 20 }, { 20, 500, false, false, 560, 19 }, { 20, 500, true, false, 560, -1 },
		{ 20, 500, true, true, 560, 19 }, { 14, 300, true, true, 560, 15 },
	};
	for (unsigned t = 0; t < sizeof(tc) / sizeof(tc[0]); t++) {
		int all = 0, ce = 0, cn = 0;
		for (int k = 0; k < 20; k++) {
			txres_t r = dm32_to_tdeck(tc[t].snr, tc[t].off, tc[t].pre, tc[t].comp, tc[t].amp);
			all += r.hdr_ok == 1 && r.blk_ok == 2;
			ce += r.chip_err; cn += r.chips;
		}
		bool ok = tc[t].min_ok < 0 || all >= tc[t].min_ok;
		fails += !ok;
		printf("  %s SNR %2.0f dB, offset %3.0f Hz, %s, %s: %2d/20 complete, header chip errors %.2f%%\n",
		       ok ? "ok  " : "FAIL", tc[t].snr, tc[t].off, tc[t].pre ? "pre-emphasis" : "flat TX     ",
		       tc[t].comp ? "compensated  " : "uncompensated", all, cn ? 100.0 * ce / cn : 100.0);
	}
	printf("%s\n", fails ? "SOME CHECKS FAILED" : "all soft modem checks passed");
	return fails ? 1 : 0;
}
