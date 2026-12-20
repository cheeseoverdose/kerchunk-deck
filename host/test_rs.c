// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tl_rs.h"
int main(void)
{
	srand(1);
	int fails = 0, runs = 0;
	for (unsigned nroots = 2; nroots <= 32; nroots += 2) {
		for (int trial = 0; trial < 300; trial++) {
			size_t k = 1 + rand() % (255 - nroots);
			uint8_t cw[255], orig[255];
			for (size_t i = 0; i < k; i++) cw[i] = rand();
			tl_rs_encode(cw, k, cw + k, nroots);
			size_t n = k + nroots;
			memcpy(orig, cw, n);
			// e errors and f erasures with 2e + f <= nroots
			unsigned f = rand() % (nroots + 1);
			unsigned e = (nroots - f) / 2;
			e = e ? rand() % (e + 1) : 0;
			if (e + f > n) { f = 0; e = 0; }
			uint16_t eras[32]; unsigned ne = 0;
			unsigned char used[255] = {0};
			for (unsigned i = 0; i < f; i++) { unsigned p; do p = rand() % n; while (used[p]); used[p] = 1; eras[ne++] = p; cw[p] ^= (rand() % 2) ? (1 + rand() % 255) : 0; }
			for (unsigned i = 0; i < e; i++) { unsigned p; do p = rand() % n; while (used[p]); used[p] = 1; cw[p] ^= 1 + rand() % 255; }
			int r = tl_rs_decode(cw, n, nroots, eras, ne);
			runs++;
			if (r < 0 || memcmp(cw, orig, n)) { fails++; if (fails < 5) printf("FAIL nroots=%u k=%zu e=%u f=%u r=%d\n", nroots, k, e, f, r); }
		}
	}
	// too many errors must not "correct" silently into garbage often
	int miscorrect = 0, detected = 0;
	for (int trial = 0; trial < 2000; trial++) {
		uint8_t cw[48], orig[48]; size_t k = 32; unsigned nroots = 16;
		for (size_t i = 0; i < k; i++) cw[i] = rand();
		tl_rs_encode(cw, k, cw + k, nroots); memcpy(orig, cw, 48);
		for (int i = 0; i < 12; i++) cw[rand() % 48] ^= 1 + rand() % 255;
		int r = tl_rs_decode(cw, 48, nroots, NULL, 0);
		if (r < 0) detected++; else if (memcmp(cw, orig, 48)) miscorrect++;
	}
	printf("rs: %d/%d correctable cases failed; beyond capacity: %d detected, %d miscorrected of 2000\n", fails, runs, detected, miscorrect);
	return fails ? 1 : 0;
}
