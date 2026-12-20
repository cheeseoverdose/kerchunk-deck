// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
#include "tl_link.h"
#include <string.h>
#include <stdlib.h>

static inline bool at_or_after(uint32_t a, uint32_t b) { return (int32_t)(a - b) >= 0; }
static inline uint32_t ms_of_us(uint32_t us) { return (us + 999u) / 1000u; }

static void cpy(char *d, const char *s)
{
	size_t n = 0;
	while (s[n] && n < TL_CALL_LEN - 1) {
		d[n] = s[n];
		n++;
	}
	d[n] = 0;
}

// ---- Range sets ---------------------------------------------------------------------------------------------------
void tl_rset_clear(tl_rset_t *s) { s->n = 0; }

bool tl_rset_add(tl_rset_t *s, uint32_t a, uint32_t b)
{
	if (a >= b)
		return true;
	tl_rset_t o;
	o.n = 0;
	bool placed = false;
#define PUSH(x) do { if (o.n >= TL_MAX_RANGES) return false; o.r[o.n++] = (x); } while (0)
	for (unsigned i = 0; i < s->n; i++) {
		tl_range_t r = s->r[i];
		if (r.b < a) {
			PUSH(r);
		} else if (r.a > b) {
			if (!placed) {
				PUSH(((tl_range_t){ a, b }));
				placed = true;
			}
			PUSH(r);
		} else {
			if (r.a < a)
				a = r.a;
			if (r.b > b)
				b = r.b;
		}
	}
	if (!placed)
		PUSH(((tl_range_t){ a, b }));
#undef PUSH
	*s = o;
	return true;
}

void tl_rset_sub(tl_rset_t *s, uint32_t a, uint32_t b)
{
	if (a >= b)
		return;
	tl_rset_t o;
	o.n = 0;
	for (unsigned i = 0; i < s->n; i++) {
		tl_range_t r = s->r[i];
		if (r.b <= a || r.a >= b) {
			o.r[o.n++] = r;
			continue;
		}
		unsigned need = (r.a < a) + (r.b > b);
		if (o.n + need > TL_MAX_RANGES) {
			o.r[o.n++] = r;		// no room to split: keep it whole (it is sent again, harmless)
			continue;
		}
		if (r.a < a)
			o.r[o.n++] = (tl_range_t){ r.a, a };
		if (r.b > b)
			o.r[o.n++] = (tl_range_t){ b, r.b };
	}
	*s = o;
}

bool tl_rset_covers(const tl_rset_t *s, uint32_t a, uint32_t b)
{
	for (unsigned i = 0; i < s->n; i++)
		if (s->r[i].a <= a && s->r[i].b >= b)
			return true;
	return a >= b;
}

uint32_t tl_rset_total(const tl_rset_t *s)
{
	uint32_t t = 0;
	for (unsigned i = 0; i < s->n; i++)
		t += s->r[i].b - s->r[i].a;
	return t;
}

// ---- Levels -------------------------------------------------------------------------------------------------------
static int thermal_dbm(uint8_t calling)
{
	// -174 dBm/Hz + 6 dB noise figure + 10 log10(receive bandwidth)
	return tl_levels[calling].mod == TL_MOD_LORA ? -125 : -126;
}

static uint8_t cap_of(uint8_t a, uint8_t b)
{
	if (a == TL_L_SHARED || b == TL_L_SHARED)
		return TL_L_SHARED;
	return tl_rung(a) <= tl_rung(b) ? a : b;
}

uint8_t tl_next_level(uint8_t cur, uint8_t cap, int rssi, int noise_over, unsigned nblk, unsigned nok)
{
	if (cap == TL_L_SHARED)
		return TL_L_SHARED;
	int capr = tl_rung(cap);
	int r = tl_rung(cur);
	if (r > capr)
		r = capr;
	unsigned lost = nblk > nok ? nblk - nok : 0;
	if (nblk > 0 && (lost >= 2 || nok == 0))
		return tl_ladder[r > 0 ? r - 1 : 0];
	int eff = rssi - (noise_over > 0 ? noise_over : 0);
	int up = -1, hold = -1;
	for (int i = 0; i <= capr; i++) {
		int s = tl_levels[tl_ladder[i]].sens_dbm;
		if (eff >= s + 8)
			up = i;
		if (eff >= s + 3)
			hold = i;
	}
	if (cur == TL_L_SHARED) {
		// First contact: no history on the ladder, so go where the signal says (with the climbing margin)
		return tl_ladder[up >= 0 ? up : (hold >= 0 ? hold : 0)];
	}
	if (up > r && lost == 0)
		return tl_ladder[r + 1];
	if (hold < r)
		return tl_ladder[hold >= 0 ? hold : 0];
	return tl_ladder[r];
}

// ---- Peers --------------------------------------------------------------------------------------------------------
static tl_peer_t *peer_find(tl_link_t *L, const char *call)
{
	for (unsigned i = 0; i < TL_MAX_PEERS; i++)
		if (L->peers[i].used && tl_call_equal(L->peers[i].call, call))
			return &L->peers[i];
	return NULL;
}

static tl_peer_t *peer_get(tl_link_t *L, const char *call, uint32_t now)
{
	tl_peer_t *p = peer_find(L, call);
	if (p)
		return p;
	unsigned pick = 0;
	uint32_t oldest = 0;
	for (unsigned i = 0; i < TL_MAX_PEERS; i++) {
		if (!L->peers[i].used) {
			pick = i;
			break;
		}
		uint32_t age = now - L->peers[i].heard_ms;
		if (age >= oldest) {
			oldest = age;
			pick = i;
		}
	}
	p = &L->peers[pick];
	memset(p, 0, sizeof(*p));
	p->used = true;
	cpy(p->call, call);
	p->top = TL_L_SHARED;
	p->level = L->cfg.calling;
	p->heard_ms = 0;	// not heard yet: tl_link_rx_header sets it
	(void)now;
	return p;
}

const tl_peer_t *tl_link_peer(const tl_link_t *L, const char *call)
{
	return peer_find((tl_link_t *)L, call);
}

uint8_t tl_link_level_for(const tl_link_t *L, const char *call)
{
	const tl_peer_t *p = tl_link_peer(L, call);
	if (!p || p->heard_ms == 0)
		return L->cfg.calling;
	uint8_t cap = cap_of(p->top, L->cfg.top);
	if (cap == TL_L_SHARED)
		return TL_L_SHARED;
	uint8_t lv = p->level;
	if (lv == TL_L_SHARED)
		return L->cfg.calling;	// not asked for a level yet
	if (tl_rung(lv) > tl_rung(cap))
		lv = cap;
	return lv;
}

// ---- Setup --------------------------------------------------------------------------------------------------------
void tl_link_init(tl_link_t *L, const tl_cfg_t *cfg)
{
	memset(L, 0, sizeof(*L));
	L->cfg = *cfg;
	if (L->cfg.calling != TL_L_SHARED && L->cfg.calling != TL_L_LORA7)
		L->cfg.calling = TL_L_SHARED;
	L->last_level = L->cfg.calling;
	L->next_msg = (uint8_t)(cfg->rand32 ? cfg->rand32(cfg->ctx) : 1);
	L->next_burst = (uint8_t)(L->next_msg * 7u);
}

void tl_link_set_call(tl_link_t *L, const char *call)
{
	cpy(L->cfg.mycall, call);
	L->cfg.mycall[TL_CALL_LEN - 1] = 0;
}

void tl_link_set_levels(tl_link_t *L, uint8_t calling, uint8_t top)
{
	L->cfg.calling = (calling == TL_L_LORA7) ? TL_L_LORA7 : TL_L_SHARED;
	L->cfg.top = top < TL_L_COUNT ? top : TL_L_FSK15K;
}

void tl_link_set_noise(tl_link_t *L, int dbm) { L->noise_dbm = dbm; }

static uint32_t rnd(tl_link_t *L, uint32_t lo, uint32_t hi)
{
	uint32_t r = L->cfg.rand32 ? L->cfg.rand32(L->cfg.ctx) : 12345u;
	return lo + (hi > lo ? r % (hi - lo) : 0);
}

static void status(tl_link_t *L, tl_out_t *o, int st, uint32_t done, uint8_t level)
{
	if (L->cfg.status)
		L->cfg.status(L->cfg.ctx, o->handle, st, done, o->len, level);
}

static void out_free(tl_out_t *o)
{
	free(o->data);
	memset(o, 0, sizeof(*o));
}

int tl_link_send(tl_link_t *L, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len, bool reliable,
		 uint32_t now)
{
	if (len == 0 || len > TL_MAX_MSG || dst == NULL || dst[0] == 0)
		return -1;
	if (reliable && tl_call_equal(dst, TL_CALL_ALL))
		return -1;
	uint8_t pk[5];
	if (!tl_call_pack(dst, pk))
		return -1;
	for (unsigned i = 0; i < TL_MAX_OUT; i++) {
		tl_out_t *o = &L->out[i];
		if (o->used)
			continue;
		o->data = malloc(len);
		if (!o->data)
			return -1;
		memcpy(o->data, data, len);
		o->used = true;
		o->handle = ++L->next_handle;
		cpy(o->dst, dst);
		o->ptype = ptype;
		o->msg = L->next_msg++;
		o->reliable = reliable;
		o->len = len;
		tl_rset_clear(&o->todo);
		tl_rset_add(&o->todo, 0, len);
		o->tries = 0;
		o->queued_ms = now;
		status(L, o, TL_ST_QUEUED, 0, reliable ? tl_link_level_for(L, dst) : L->cfg.calling);
		return o->handle;
	}
	return -1;
}

bool tl_link_cancel(tl_link_t *L, int handle)
{
	for (unsigned i = 0; i < TL_MAX_OUT; i++) {
		tl_out_t *o = &L->out[i];
		if (!o->used || o->handle != handle)
			continue;
		if ((L->wait.active && L->wait.oi == (int)i) || (L->tx_what != TL_TX_NONE && L->tx_oi == (int)i))
			return false;	// on the air: let this burst finish
		status(L, o, TL_ST_FAILED, o->len - tl_rset_total(&o->todo), 0);
		out_free(o);
		return true;
	}
	return false;
}

unsigned tl_link_queued(const tl_link_t *L)
{
	unsigned n = 0;
	for (unsigned i = 0; i < TL_MAX_OUT; i++)
		n += L->out[i].used;
	return n;
}

// ---- Sending ------------------------------------------------------------------------------------------------------
static void build_burst(tl_link_t *L, int oi, uint32_t now)
{
	tl_out_t *o = &L->out[oi];
	uint8_t level = o->reliable ? tl_link_level_for(L, o->dst) : L->cfg.calling;
	unsigned maxb = tl_levels[level].max_blen;
	unsigned over = TL_BLK_HEAD + 2 + tl_blk_par(level);
	uint32_t left = tl_rset_total(&o->todo);
	unsigned blen = maxb;
	if (left + over < maxb)
		blen = left + over;
	if (blen < over + 1)
		blen = over + 1;
	uint16_t cap = tl_blk_cap(level, (uint8_t)blen);
	unsigned per = tl_airtime_us(level, blen, 0) + 600u;
	unsigned nmax = (TL_MAX_BURST_MS * 1000u) / per;
	if (nmax < 1)
		nmax = 1;
	if (nmax > TL_MAX_BLK)
		nmax = TL_MAX_BLK;
	// A reliable message to a station not yet asked for a level: a short first burst finds it out
	if (o->reliable) {
		const tl_peer_t *p = tl_link_peer(L, o->dst);
		if ((!p || !p->asked) && nmax > 2)
			nmax = 2;
	}

	uint8_t burst = L->next_burst++;
	unsigned n = 0;
	for (unsigned ri = 0; ri < o->todo.n && n < nmax; ri++) {
		uint32_t off = o->todo.r[ri].a;
		while (off < o->todo.r[ri].b && n < nmax) {
			uint32_t dl = o->len - off;
			if (dl > cap)
				dl = cap;
			tl_blk_t b = { (uint8_t)n, (uint8_t)(burst & 15u), o->msg, o->ptype, 0, off, o->len,
				       o->data + off, (uint16_t)dl };
			tl_blk_encode(&b, level, (uint8_t)blen, L->blkbuf[n]);
			L->wait.off[n] = off;
			L->wait.len[n] = (uint16_t)dl;
			L->tx.blk[n] = L->blkbuf[n];
			n++;
			off += dl;
		}
	}

	tl_hdr_t h;
	memset(&h, 0, sizeof(h));
	h.kind = o->reliable ? TL_K_DATA : TL_K_UI;
	cpy(h.src, L->cfg.mycall);
	cpy(h.dst, o->dst);
	h.level = level;
	h.top = L->cfg.top;
	h.nblk = (uint8_t)n;
	h.blen = (uint8_t)blen;
	h.burst = burst;
	h.flags = o->tries ? TL_HF_RETRY : 0;
	tl_hdr_encode(&h, L->tx.hdr);
	L->tx.calling = L->cfg.calling;
	L->tx.level = level;
	L->tx.nblk = (uint8_t)n;
	L->tx.blen = (uint8_t)blen;
	L->wait.oi = oi;
	L->wait.burst = burst;
	L->wait.level = level;
	L->wait.nblk = (uint8_t)n;
	L->tx_what = o->reliable ? TL_TX_DATA : TL_TX_UI;
	L->tx_oi = oi;
	L->last_level = level;
	status(L, o, TL_ST_SENDING, o->len - left, level);
	(void)now;
}

static void ack_timeout(tl_link_t *L, uint32_t now)
{
	tl_out_t *o = &L->out[L->wait.oi];
	L->wait.active = false;
	if (!o->used)
		return;
	o->tries++;
	tl_peer_t *p = peer_get(L, o->dst, now);
	p->fails++;
	if (p->top != TL_L_SHARED && L->cfg.top != TL_L_SHARED && p->level != TL_L_SHARED) {
		int r = tl_rung(p->level);
		if (r > 0)
			p->level = tl_ladder[r - 1];	// no answer: a rung lower
	}
	if (o->tries >= TL_MAX_TRIES) {
		status(L, o, TL_ST_FAILED, o->len - tl_rset_total(&o->todo), p->level);
		out_free(o);
	}
	L->backoff_until = now + rnd(L, 100, 400) * (1u + (o->used ? o->tries : 0));
}

static void handle_ack(tl_link_t *L, const tl_hdr_t *h, uint32_t now)
{
	tl_out_t *o = &L->out[L->wait.oi];
	L->wait.active = false;
	if (!o->used)
		return;
	uint32_t before = tl_rset_total(&o->todo);
	for (unsigned i = 0; i < L->wait.nblk; i++)
		if (h->bitmap & (1u << i))
			tl_rset_sub(&o->todo, L->wait.off[i], L->wait.off[i] + L->wait.len[i]);
	uint32_t after = tl_rset_total(&o->todo);
	tl_peer_t *p = peer_get(L, o->dst, now);
	p->top = h->top;
	uint8_t cap = cap_of(h->top, L->cfg.top);
	uint8_t lv = h->level;
	if (cap == TL_L_SHARED)
		lv = TL_L_SHARED;
	else if (lv == TL_L_SHARED || tl_rung(lv) > tl_rung(cap))
		lv = lv == TL_L_SHARED ? tl_ladder[3] : cap;
	p->level = lv;
	p->asked = true;
	p->fails = 0;
	L->last_level = lv;
	o->tries = after < before ? 0 : (uint8_t)(o->tries + 1);
	if (after == 0) {
		status(L, o, TL_ST_DELIVERED, o->len, lv);
		out_free(o);
	} else if (o->tries >= TL_MAX_TRIES) {
		status(L, o, TL_ST_FAILED, o->len - after, lv);
		out_free(o);
	} else {
		status(L, o, TL_ST_SENDING, o->len - after, lv);
	}
	// The exchange goes on at once: the next burst may follow straight away
	L->busy_until = now;
	L->backoff_until = now + 5;
}

bool tl_link_poll(tl_link_t *L, uint32_t now, tl_tx_t **tx)
{
	if (L->tx_what != TL_TX_NONE || L->rx.active)
		return false;
	if (L->ack.due) {
		if (!at_or_after(now, L->ack.at_ms))
			return false;
		tl_hdr_encode(&L->ack.h, L->tx.hdr);
		L->tx.calling = L->cfg.calling;
		L->tx.level = L->cfg.calling;
		L->tx.nblk = 0;
		L->tx.blen = 0;
		L->ack.due = false;
		L->tx_what = TL_TX_ACK;
		*tx = &L->tx;
		return true;
	}
	if (L->wait.active) {
		if (!at_or_after(now, L->wait.ack_by))
			return false;
		ack_timeout(L, now);
	}
	if (!at_or_after(now, L->busy_until) || !at_or_after(now, L->backoff_until))
		return false;
	// Oldest message first
	int pick = -1;
	for (unsigned i = 0; i < TL_MAX_OUT; i++) {
		if (!L->out[i].used)
			continue;
		if (pick < 0 || (int32_t)(L->out[i].handle - L->out[pick].handle) < 0)
			pick = (int)i;
	}
	if (pick < 0)
		return false;
	build_burst(L, pick, now);
	*tx = &L->tx;
	return true;
}

void tl_link_tx_deferred(tl_link_t *L, uint32_t now)
{
	if (L->tx_what == TL_TX_ACK) {
		L->ack.due = true;	// an ACK keeps its turn
		L->ack.at_ms = now + 10;
	} else {
		L->backoff_until = now + rnd(L, 60, 300);
	}
	L->tx_what = TL_TX_NONE;
}

void tl_link_tx_done(tl_link_t *L, uint32_t now)
{
	L->stat_tx++;
	switch (L->tx_what) {
	case TL_TX_ACK:
		// Give the sender the floor for its next burst
		L->backoff_until = now + 250 + rnd(L, 0, 250);
		break;
	case TL_TX_UI: {
		tl_out_t *o = &L->out[L->tx_oi];
		if (o->used) {
			for (unsigned i = 0; i < L->tx.nblk; i++)
				tl_rset_sub(&o->todo, L->wait.off[i], L->wait.off[i] + L->wait.len[i]);
			if (tl_rset_total(&o->todo) == 0) {
				status(L, o, TL_ST_SENT, o->len, L->cfg.calling);
				out_free(o);
			}
		}
		L->backoff_until = now + rnd(L, 50, 250);
		break;
	}
	case TL_TX_DATA:
		L->wait.active = true;
		L->wait.ack_by = now + TL_ACK_DELAY_MS + ms_of_us(tl_hdr_airtime_us(L->cfg.calling)) + 450;
		break;
	default:
		break;
	}
	L->tx_what = TL_TX_NONE;
}

// ---- Receiving ----------------------------------------------------------------------------------------------------
static bool done_has(tl_link_t *L, const char *src, uint8_t msg, uint32_t total, uint32_t now)
{
	for (unsigned i = 0; i < 8; i++) {
		tl_done_t *d = &L->done[i];
		if (d->src[0] && d->msg == msg && d->total == total && now - d->ms < 600000u && tl_call_equal(d->src, src))
			return true;
	}
	return false;
}

static void done_add(tl_link_t *L, const char *src, uint8_t msg, uint32_t total, uint32_t now)
{
	tl_done_t *d = &L->done[L->done_next++ & 7u];
	cpy(d->src, src);
	d->msg = msg;
	d->total = total;
	d->ms = now;
}

static void accept(tl_link_t *L, const tl_hdr_t *h, const tl_blk_t *b, int rssi, uint32_t now)
{
	if (b->total == 0 || done_has(L, h->src, b->msg, b->total, now))
		return;
	if (b->offset == 0 && b->dlen == b->total) {
		done_add(L, h->src, b->msg, b->total, now);
		if (L->cfg.deliver)
			L->cfg.deliver(L->cfg.ctx, h->src, h->dst, b->ptype, b->data, b->total, h->level, rssi);
		return;
	}
	if (b->total > TL_MAX_MSG)
		return;
	tl_in_t *in = NULL;
	for (unsigned i = 0; i < TL_MAX_IN; i++) {
		tl_in_t *c = &L->in[i];
		if (c->used && c->msg == b->msg && tl_call_equal(c->src, h->src)) {
			if (c->total == b->total) {
				in = c;
			} else {
				free(c->buf);	// a new message under an old number
				memset(c, 0, sizeof(*c));
			}
			break;
		}
	}
	if (!in) {
		unsigned pick = 0;
		uint32_t oldest = 0;
		for (unsigned i = 0; i < TL_MAX_IN; i++) {
			if (!L->in[i].used) {
				pick = i;
				break;
			}
			if (now - L->in[i].last_ms >= oldest) {
				oldest = now - L->in[i].last_ms;
				pick = i;
			}
		}
		in = &L->in[pick];
		free(in->buf);
		memset(in, 0, sizeof(*in));
		in->buf = malloc(b->total);
		if (!in->buf)
			return;
		in->used = true;
		cpy(in->src, h->src);
		cpy(in->dst, h->dst);
		in->msg = b->msg;
		in->ptype = b->ptype;
		in->total = b->total;
	}
	memcpy(in->buf + b->offset, b->data, b->dlen);
	tl_rset_add(&in->have, b->offset, b->offset + b->dlen);
	in->last_ms = now;
	in->rssi = (int16_t)rssi;
	in->level = h->level;
	if (tl_rset_covers(&in->have, 0, in->total)) {
		done_add(L, in->src, in->msg, in->total, now);
		if (L->cfg.deliver)
			L->cfg.deliver(L->cfg.ctx, in->src, in->dst, in->ptype, in->buf, in->total, in->level, in->rssi);
		free(in->buf);
		memset(in, 0, sizeof(*in));
	}
}

static bool can_hear(const tl_link_t *L, uint8_t level)
{
	return L->cfg.top == TL_L_SHARED ? level == TL_L_SHARED : level < TL_L_COUNT;
}

bool tl_link_rx_header(tl_link_t *L, uint8_t *buf, const uint8_t *bad, int rssi, uint32_t now, tl_rxplan_t *plan)
{
	tl_hdr_t h;
	if (!tl_hdr_decode(buf, bad, &h)) {
		L->stat_bad_hdr++;
		return false;
	}
	if (tl_call_equal(h.src, L->cfg.mycall))
		return false;
	L->stat_rx++;
	tl_peer_t *p = peer_get(L, h.src, now);
	p->top = h.top;
	p->heard_ms = now ? now : 1;
	p->rssi = (int16_t)rssi;
	if (p->top == TL_L_SHARED)
		p->level = TL_L_SHARED;
	L->last_rssi = (int16_t)rssi;
	bool for_us = tl_call_equal(h.dst, L->cfg.mycall);

	if (h.kind == TL_K_ACK) {
		if (for_us && L->wait.active && h.burst == L->wait.burst &&
		    tl_call_equal(h.src, L->out[L->wait.oi].dst)) {
			handle_ack(L, &h, now);
		} else {
			uint32_t nav = now + 150;	// its sender's next burst may follow
			if (at_or_after(nav, L->busy_until))
				L->busy_until = nav;
		}
		return false;
	}

	uint32_t blocks_ms = ms_of_us(tl_blocks_airtime_us(h.level, h.nblk, h.blen));
	uint32_t end = now + blocks_ms;
	uint32_t nav = end + (h.kind == TL_K_DATA ? TL_ACK_DELAY_MS + ms_of_us(tl_hdr_airtime_us(L->cfg.calling)) + 60 : 30);
	if (at_or_after(nav, L->busy_until))
		L->busy_until = nav;
	if (!(L->wait.active && for_us))
		L->backoff_until = L->busy_until + rnd(L, 20, 220);
	if (h.nblk == 0 || !can_hear(L, h.level))
		return false;
	if (h.kind == TL_K_DATA && !for_us)
		return false;
	L->rx.active = true;
	L->rx.for_us = for_us;
	L->rx.h = h;
	L->rx.bitmap = 0;
	L->rx.rssi_sum = 0;
	L->rx.rssi_n = 0;
	L->rx.hdr_rssi = rssi;
	L->last_level = h.level;
	plan->level = h.level;
	plan->nblk = h.nblk;
	plan->blen = h.blen;
	plan->until_ms = end + 150;
	return true;
}

void tl_link_rx_block(tl_link_t *L, uint8_t *buf, const uint8_t *bad, int rssi, uint32_t now)
{
	if (!L->rx.active)
		return;
	tl_blk_t b;
	if (!tl_blk_decode(buf, L->rx.h.level, L->rx.h.blen, bad, &b) || b.burst4 != (L->rx.h.burst & 15u) ||
	    b.idx >= L->rx.h.nblk) {
		L->stat_bad_blk++;
		return;
	}
	L->rx.bitmap |= (uint16_t)(1u << b.idx);
	L->rx.rssi_sum += rssi;
	L->rx.rssi_n++;
	L->last_rssi = (int16_t)rssi;
	accept(L, &L->rx.h, &b, rssi, now);
}

void tl_link_rx_end(tl_link_t *L, uint32_t now)
{
	if (!L->rx.active)
		return;
	L->rx.active = false;
	if (L->rx.h.kind != TL_K_DATA || !L->rx.for_us)
		return;
	int rssi = L->rx.rssi_n ? L->rx.rssi_sum / L->rx.rssi_n : L->rx.hdr_rssi;
	unsigned nok = 0;
	for (unsigned i = 0; i < 16; i++)
		nok += (L->rx.bitmap >> i) & 1u;
	uint8_t cap = cap_of(L->cfg.top, L->rx.h.top);
	int over = L->noise_dbm ? L->noise_dbm - thermal_dbm(L->cfg.calling) : 0;
	uint8_t next = tl_next_level(L->rx.h.level, cap, rssi, over, L->rx.h.nblk, nok);
	tl_hdr_t *a = &L->ack.h;
	memset(a, 0, sizeof(*a));
	a->kind = TL_K_ACK;
	cpy(a->src, L->cfg.mycall);
	cpy(a->dst, L->rx.h.src);
	a->level = next;
	a->top = L->cfg.top;
	a->burst = L->rx.h.burst;
	a->bitmap = L->rx.bitmap;
	a->rssi = (uint8_t)(rssi < -255 ? 255 : (rssi > 0 ? 0 : -rssi));
	L->ack.due = true;
	L->ack.at_ms = now + TL_ACK_DELAY_MS;
	L->last_level = next;
	// Our own queued traffic waits for this exchange
	if (at_or_after(L->ack.at_ms + 400, L->busy_until))
		L->busy_until = L->ack.at_ms + 400;
}

uint32_t tl_link_next_ms(const tl_link_t *L, uint32_t now, uint32_t max)
{
	uint32_t best = max;
	if (L->ack.due) {
		uint32_t d = at_or_after(now, L->ack.at_ms) ? 0 : L->ack.at_ms - now;
		if (d < best)
			best = d;
	}
	if (L->wait.active) {
		uint32_t d = at_or_after(now, L->wait.ack_by) ? 0 : L->wait.ack_by - now;
		if (d < best)
			best = d;
	} else if (tl_link_queued(L)) {
		uint32_t t = L->busy_until;
		if (at_or_after(L->backoff_until, t))
			t = L->backoff_until;
		uint32_t d = at_or_after(now, t) ? 0 : t - now;
		if (d < best)
			best = d;
	}
	return best;
}
