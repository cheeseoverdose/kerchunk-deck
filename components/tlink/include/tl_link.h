// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The link: messages in and out, the speed header before every burst, the receiver choosing the next level in its
// acknowledgement, selective repeat. It knows nothing of the radio chip: the radio task (the PHY) asks it what to send
// and tells it what it heard, with the time in milliseconds. One task calls it (no locking inside).
//
// How a reliable message goes (docs/air-link.md):
//  1. The sender's header, on the calling level, names the level of the blocks that follow, their number and size.
//  2. The blocks follow at that level a few milliseconds later; every radio that heard the header knows how long the
//     channel is busy.
//  3. The receiver answers with an ACK header on the calling level: which blocks arrived, the signal, and the level
//     it wants next. Up one rung when the signal has margin, down after two lost blocks.
//  4. No ACK: the sender tries again a rung lower. Unknown stations are called on the calling level; a station whose
//     top level is the shared level (a DM-32UV) is only ever sent the shared level.
#ifndef TL_LINK_H
#define TL_LINK_H

#include "tl_frame.h"

#define TL_MAX_OUT	8		// messages queued
#define TL_MAX_IN	4		// messages being put together
#define TL_MAX_PEERS	24
#define TL_MAX_RANGES	24
#define TL_MAX_MSG	(256u * 1024u)
#define TL_MAX_TRIES	6		// bursts in a row with nothing acknowledged
#define TL_ACK_DELAY_MS	25		// after a burst ends, before its ACK
#define TL_MAX_BURST_MS	9000u		// one burst's blocks, at most (under the 2-minute rule with lots to spare)

enum { TL_ST_QUEUED, TL_ST_SENDING, TL_ST_SENT, TL_ST_DELIVERED, TL_ST_FAILED };

typedef struct {
	char call[TL_CALL_LEN];
	uint8_t top;		// their top level, from their headers
	uint8_t level;		// the level to send them at, from their last ACK
	int16_t rssi;		// dBm when last heard
	uint32_t heard_ms;
	uint8_t fails;
	bool used;
	bool asked;		// its ACK has named a level
} tl_peer_t;

typedef struct {
	uint32_t a, b;		// [a, b)
} tl_range_t;
typedef struct {
	tl_range_t r[TL_MAX_RANGES];
	uint8_t n;
} tl_rset_t;

typedef struct {
	char mycall[TL_CALL_LEN];
	uint8_t top;		// this radio's top level
	uint8_t calling;	// TL_L_SHARED (works with DM-32UVs) or TL_L_LORA7 (T-Decks only, farther)
	void *ctx;
	// A whole message arrived
	void (*deliver)(void *ctx, const char *src, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len,
			uint8_t level, int rssi);
	// A message of ours moved on: TL_ST_*, bytes acknowledged so far, the level in use
	void (*status)(void *ctx, int handle, int state, uint32_t done, uint32_t total, uint8_t level);
	uint32_t (*rand32)(void *ctx);
} tl_cfg_t;

// What the radio sends: the header on the calling level, then nblk blocks of blen bytes at level
typedef struct {
	uint8_t calling;
	uint8_t hdr[TL_HDR_LEN];
	uint8_t level, nblk, blen;
	uint8_t *blk[TL_MAX_BLK];
} tl_tx_t;

// What the radio listens for after a header: nblk blocks of blen at level, until until_ms
typedef struct {
	uint8_t level, nblk, blen;
	uint32_t until_ms;
} tl_rxplan_t;

typedef struct {
	bool used;
	int handle;
	char dst[TL_CALL_LEN];
	uint8_t ptype, msg;
	bool reliable;
	uint8_t *data;
	uint32_t len;
	tl_rset_t todo;		// not yet acknowledged (reliable) or not yet sent (UI)
	uint8_t tries;
	uint32_t queued_ms;
} tl_out_t;

typedef struct {
	bool used;
	char src[TL_CALL_LEN], dst[TL_CALL_LEN];
	uint8_t msg, ptype, level;
	uint32_t total;
	uint8_t *buf;
	tl_rset_t have;
	uint32_t last_ms;
	int16_t rssi;
} tl_in_t;

typedef struct {
	char src[TL_CALL_LEN];
	uint8_t msg;
	uint32_t total;
	uint32_t ms;
} tl_done_t;

typedef struct {
	tl_cfg_t cfg;
	tl_out_t out[TL_MAX_OUT];
	tl_in_t in[TL_MAX_IN];
	tl_done_t done[8];
	uint8_t done_next;
	tl_peer_t peers[TL_MAX_PEERS];
	int next_handle;
	uint8_t next_msg, next_burst;
	struct {		// our burst, waiting for its ACK
		bool active;
		int oi;		// index in out[]
		uint8_t burst, level, nblk;
		uint32_t off[TL_MAX_BLK];
		uint16_t len[TL_MAX_BLK];
		uint32_t ack_by;
	} wait;
	struct {		// a burst we're hearing
		bool active, for_us;
		tl_hdr_t h;
		uint16_t bitmap;
		int rssi_sum, rssi_n, hdr_rssi;
	} rx;
	struct {		// an ACK to send
		bool due;
		tl_hdr_t h;
		uint32_t at_ms;
	} ack;
	uint32_t busy_until, backoff_until;
	int noise_dbm;		// idle noise on the calling level (0: not measured)
	uint8_t blkbuf[TL_MAX_BLK][255];
	tl_tx_t tx;
	enum { TL_TX_NONE, TL_TX_DATA, TL_TX_UI, TL_TX_ACK } tx_what;
	int tx_oi;
	uint8_t last_level;	// the level of the last burst to or from anyone
	int16_t last_rssi;
	uint32_t stat_tx, stat_rx, stat_bad_hdr, stat_bad_blk;
} tl_link_t;

void tl_link_init(tl_link_t *L, const tl_cfg_t *cfg);
void tl_link_set_call(tl_link_t *L, const char *call);
void tl_link_set_levels(tl_link_t *L, uint8_t calling, uint8_t top);
void tl_link_set_noise(tl_link_t *L, int dbm);

// Queues a message. reliable: acknowledged, at the level the receiver asks for (to one station); otherwise sent once
// on the calling level for everyone in range (UI, like an APRS frame). Returns a handle > 0, or -1 (queue full, too
// big, or a reliable message to everyone)
int tl_link_send(tl_link_t *L, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len, bool reliable,
		 uint32_t now);
bool tl_link_cancel(tl_link_t *L, int handle);
unsigned tl_link_queued(const tl_link_t *L);

// The radio, listening on the calling level, asks whether to send now. True: send *tx, then call tl_link_tx_done
bool tl_link_poll(tl_link_t *L, uint32_t now, tl_tx_t **tx);
// The radio heard the channel busy just before sending: back off and try later
void tl_link_tx_deferred(tl_link_t *L, uint32_t now);
void tl_link_tx_done(tl_link_t *L, uint32_t now);

// A header on the calling level: decoded bytes (24) with Manchester erasure flags (or NULL). True: listen for blocks
bool tl_link_rx_header(tl_link_t *L, uint8_t *buf, const uint8_t *bad, int rssi, uint32_t now, tl_rxplan_t *plan);
void tl_link_rx_block(tl_link_t *L, uint8_t *buf, const uint8_t *bad, int rssi, uint32_t now);
// Done listening for blocks (all came, or until_ms passed)
void tl_link_rx_end(tl_link_t *L, uint32_t now);

// The milliseconds until the link wants tl_link_poll again (a timer), at most max
uint32_t tl_link_next_ms(const tl_link_t *L, uint32_t now, uint32_t max);

const tl_peer_t *tl_link_peer(const tl_link_t *L, const char *call);
// The level a reliable message to call would start at
uint8_t tl_link_level_for(const tl_link_t *L, const char *call);

// The receiver's choice. cur: the level the burst came at; cap: the highest level both ends have; rssi in dBm;
// noise_over: how far the measured noise is above the thermal floor, dB; nblk blocks sent, nok of them arrived
uint8_t tl_next_level(uint8_t cur, uint8_t cap, int rssi, int noise_over, unsigned nblk, unsigned nok);

// Range sets (shared with tests)
void tl_rset_clear(tl_rset_t *s);
bool tl_rset_add(tl_rset_t *s, uint32_t a, uint32_t b);
void tl_rset_sub(tl_rset_t *s, uint32_t a, uint32_t b);
bool tl_rset_covers(const tl_rset_t *s, uint32_t a, uint32_t b);
uint32_t tl_rset_total(const tl_rset_t *s);

#endif
