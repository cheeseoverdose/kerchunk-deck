// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The Bluetooth stack's side on the T-Deck (bt.h): NimBLE as a central and observer. Everything here runs on
// NimBLE's host task: its events, the GATT procedures' callbacks, and a tick every 100 ms that compares what the user
// wants (btc_wants) with what is connected, scans while something is to be found, and connects one device at a time.
//   Kestrel DROP: connected while on; its measurement characteristics read every 15 s (never written)
//   FX Pocket Pro: connected while listening; the link encrypted (paired once with the code it shows), its shot
//     characteristic's notifications on
//   FX Pocket V2 / D1: never connected; their broadcasts read while listening (bt_core)
//   Rangefinder: connected while on; every characteristic that notifies or indicates subscribed, the readable ones
//     read when the explorer marks a target. Nothing else is ever written to a device.
#include "bt.h"
#include "hw.h"
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include "esp_log.h"
#include "esp_random.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/util/util.h"

void ble_store_config_init(void);

static const char *TAG = "bt";
#define NONE BLE_HS_CONN_HANDLE_NONE
#define TICK_MS 100u
#define KESTREL_EVERY_MS 15000u	// one reading this often, as Kerchunk's bridge
#define HEARD_MS 3000u		// a device is about if heard this recently
#define POCKET_GONE_MS 5000u
#define SETUP_MS 20000u		// connecting and looking it over: given up after this
#define PAIR_MS 45000u		// the same while the user types a code

enum { P_IDLE, P_CONNECTING, P_MTU, P_SEC, P_DISC, P_SUB, P_RUN };

#define MAX_SVC 16
#define MAX_CHR 40
typedef struct {
	uint16_t def, val, end, cccd;
	uint8_t props, svc;
	int src;
	bl_uuid_t uuid;
} chr_t;

typedef struct {
	uint16_t conn;
	uint8_t phase;
	ble_addr_t addr;
	uint32_t next_try, heard, phase_ms;
	bool sec_tried, failed;
	struct {
		uint16_t start, end;
	} svc[MAX_SVC];
	int nsvc, isvc;
	chr_t chr[MAX_CHR];
	int nchr, ichr;
	uint16_t kh[KD_N];	// the Kestrel's value handles
	int kread;		// the field being read, -1 none
	uint32_t next_read;
	bl_kestrel_t kv;
	bool reading;		// the rangefinder's readable characteristics, for the explorer
	int iread;
	uint8_t said_state;
	char said[48];
} conn_t;

static EXT_BSS conn_t C[BT_ROLES];
static uint8_t own_type;
static bool synced, connecting;
static struct ble_npl_callout tick_co;
static btc_wants_t want;
static bt_dev_t prev[BT_ROLES];
static uint16_t pk_conn = NONE;
static uint8_t pk_action;
static bl_uuid_t u_kes_svc, u_kes[KD_N], u_pro_svc, u_pro_shot, u_cccd;

static uint32_t now(void) { return hw_ms(); }

// What a device's connection is doing, told the core only when it changes
static void say(int r, uint8_t state, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void say(int r, uint8_t state, const char *fmt, ...)
{
	char t[48];
	va_list a;
	va_start(a, fmt);
	vsnprintf(t, sizeof(t), fmt, a);
	va_end(a);
	if (C[r].said_state == state && strcmp(C[r].said, t) == 0)
		return;
	C[r].said_state = state;
	snprintf(C[r].said, sizeof(C[r].said), "%s", t);
	btc_state(r, state, t);
}

static void to_bl(const ble_uuid_any_t *u, bl_uuid_t *out)
{
	switch (u->u.type) {
	case BLE_UUID_TYPE_16:
		bl_uuid16(u->u16.value, out);
		break;
	case BLE_UUID_TYPE_32:
		bl_uuid16(0, out);
		for (int i = 0; i < 4; i++)
			out->b[12 + i] = (uint8_t)(u->u32.value >> (8 * i));
		break;
	default:
		memcpy(out->b, u->u128.value, 16);
		break;
	}
}

static void to_ble(const bl_uuid_t *b, ble_uuid128_t *u)
{
	u->u.type = BLE_UUID_TYPE_128;
	memcpy(u->value, b->b, 16);
}

static size_t flat(const struct os_mbuf *om, uint8_t *buf, size_t max)
{
	size_t n = OS_MBUF_PKTLEN(om);
	if (n > max)
		n = max;
	if (os_mbuf_copydata(om, 0, (int)n, buf) != 0)
		return 0;
	return n;
}

static int role_of(uint16_t conn)
{
	for (int r = 0; r < BT_ROLES; r++)
		if (C[r].conn == conn)
			return r;
	return -1;
}

static void phase(int r, uint8_t p)
{
	C[r].phase = p;
	C[r].phase_ms = now();
}

// Given up on this connection: say why, drop it, try again in a while
static void fail(int r, const char *why)
{
	conn_t *c = &C[r];
	c->failed = true;
	say(r, BS_LOOKING, "%s", why);
	c->next_try = now() + 10000;
	if (c->conn != NONE)
		ble_gap_terminate(c->conn, BLE_ERR_REM_USER_CONN_TERM);
}

static int conn_cb(struct ble_gap_event *ev, void *arg);

// ---- The Kestrel DROP ----------------------------------------------------------------------------------------------
static void kes_read_next(int r);

static int kes_read_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *attr, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn || c->kread < 0)
		return 0;
	if (e->status == 0 && attr) {
		uint8_t b[16];
		size_t n = flat(attr->om, b, sizeof(b));
		int32_t v;
		if (bl_kestrel_value(b, n, c->kread, &v)) {
			c->kv.have[c->kread] = true;
			c->kv.v[c->kread] = v;
		}
	} else if (e->status == BLE_HS_ENOTCONN) {
		c->kread = -1;
		return 0;
	}
	c->kread++;
	kes_read_next(r);
	return 0;
}

static void kes_read_next(int r)
{
	conn_t *c = &C[r];
	while (c->kread < KD_N && !c->kh[c->kread])
		c->kread++;
	if (c->kread >= KD_N) {
		c->kread = -1;
		c->next_read = now() + KESTREL_EVERY_MS;
		if (c->kv.have[KD_TEMP] || c->kv.have[KD_PRESS]) {
			btc_kestrel(&c->kv);
			say(r, BS_READY, "Reading it every 15 s");
		} else {
			say(r, BS_READY, "Connected: no reading yet");
		}
		return;
	}
	if (ble_gattc_read(c->conn, c->kh[c->kread], kes_read_cb, (void *)(intptr_t)r) != 0) {
		c->kread++;	// that one later
		kes_read_next(r);
	}
}

static int kes_chr_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *ch, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn)
		return 0;
	if (e->status == 0) {
		bl_uuid_t u;
		to_bl(&ch->uuid, &u);
		for (int f = 0; f < KD_N; f++)
			if (bl_uuid_eq(&u, &u_kes[f]))
				c->kh[f] = ch->val_handle;
		return 0;
	}
	if (e->status == BLE_HS_EDONE) {
		phase(r, P_RUN);
		c->kread = -1;
		c->next_read = now();
		say(r, BS_READY, "Connected");
		return 0;
	}
	fail(r, "Couldn't look it over");
	return 0;
}

static int kes_svc_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_svc *s, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn)
		return 0;
	if (e->status == 0) {
		c->svc[0].start = s->start_handle;
		c->svc[0].end = s->end_handle;
		c->nsvc = 1;
		return 0;
	}
	if (e->status == BLE_HS_EDONE) {
		if (!c->nsvc) {
			fail(r, "It has no weather service");
			return 0;
		}
		memset(c->kh, 0, sizeof(c->kh));
		if (ble_gattc_disc_all_chrs(conn, c->svc[0].start, c->svc[0].end, kes_chr_cb, arg) != 0)
			fail(r, "Couldn't look it over");
		return 0;
	}
	fail(r, "Couldn't look it over");
	return 0;
}

// ---- Characteristics and their notifications (the Pro's shot, the rangefinder's everything) ------------------------
static void ends(conn_t *c)
{
	for (int i = 0; i < c->nchr; i++) {
		chr_t *h = &c->chr[i];
		h->end = c->svc[h->svc].end;
		if (i + 1 < c->nchr && c->chr[i + 1].svc == h->svc)
			h->end = (uint16_t)(c->chr[i + 1].def - 1);
	}
}

static void add_chr(conn_t *c, const struct ble_gatt_chr *ch, int svc)
{
	if (c->nchr >= MAX_CHR)
		return;
	chr_t *h = &c->chr[c->nchr++];
	memset(h, 0, sizeof(*h));
	h->def = ch->def_handle;
	h->val = ch->val_handle;
	h->props = ch->properties;
	h->svc = (uint8_t)svc;
	h->src = -1;
	to_bl(&ch->uuid, &h->uuid);
}

static void sub_next(int r);

static bool needs_security(int status)
{
	return status == BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_AUTHEN) ||
	       status == BLE_HS_ATT_ERR(BLE_ATT_ERR_INSUFFICIENT_ENC);
}

static void secure(int r)
{
	conn_t *c = &C[r];
	c->sec_tried = true;
	phase(r, P_SEC);
	say(r, BS_PAIRING, "Pairing");
	int rc = ble_gap_security_initiate(c->conn);
	if (rc != 0 && rc != BLE_HS_EALREADY)
		fail(r, "Couldn't pair with it");
}

static int sub_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *attr, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn)
		return 0;
	if (e->status != 0 && needs_security(e->status) && !c->sec_tried) {
		secure(r);	// then on from this characteristic
		return 0;
	}
	if (e->status != 0 && r == BT_CHRONO) {
		fail(r, "It wouldn't send its shots");
		return 0;
	}
	c->ichr++;
	sub_next(r);
	return 0;
}

static int dsc_cb(uint16_t conn, const struct ble_gatt_error *e, uint16_t chr_val, const struct ble_gatt_dsc *d,
		  void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn || c->ichr >= c->nchr)
		return 0;
	chr_t *h = &c->chr[c->ichr];
	if (e->status == 0) {
		bl_uuid_t u;
		to_bl(&d->uuid, &u);
		if (bl_uuid_eq(&u, &u_cccd))
			h->cccd = d->handle;
		return 0;
	}
	if (e->status == BLE_HS_EDONE && h->cccd) {
		uint8_t v[2] = { (h->props & BLE_GATT_CHR_PROP_NOTIFY) ? 1 : 2, 0 };	// notifications, else indications
		if (ble_gattc_write_flat(conn, h->cccd, v, 2, sub_cb, arg) == 0)
			return 0;
	}
	c->ichr++;	// no way to ask for it: the next
	sub_next(r);
	return 0;
}

// Subscribe to the next characteristic that notifies or indicates (the rangefinder: all of them; the Pro: its shot)
static void sub_next(int r)
{
	conn_t *c = &C[r];
	phase(r, P_SUB);
	while (c->ichr < c->nchr) {
		chr_t *h = &c->chr[c->ichr];
		bool want_it = (h->props & (BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE)) &&
			       (r != BT_CHRONO || bl_uuid_eq(&h->uuid, &u_pro_shot));
		if (want_it && h->val < h->end) {
			h->cccd = 0;
			if (ble_gattc_disc_all_dscs(c->conn, (uint16_t)(h->val + 1), h->end, dsc_cb,
						    (void *)(intptr_t)r) == 0)
				return;
		}
		c->ichr++;
	}
	phase(r, P_RUN);
	if (r == BT_CHRONO) {
		bool ok = false;
		for (int i = 0; i < c->nchr; i++)
			ok |= bl_uuid_eq(&c->chr[i].uuid, &u_pro_shot) && c->chr[i].cccd;
		if (ok)
			say(r, BS_READY, "Listening for shots");
		else
			fail(r, "It wouldn't send its shots");
		return;
	}
	int subs = 0;
	for (int i = 0; i < c->nchr; i++)
		subs += c->chr[i].cccd != 0;
	say(r, BS_READY, "Connected, %d to listen to", subs);
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *ch, void *arg);

// The next service's characteristics; after the last, the subscriptions
static void chr_next(int r)
{
	conn_t *c = &C[r];
	if (c->isvc >= c->nsvc) {
		ends(c);
		if (r == BT_RANGE)
			for (int i = 0; i < c->nchr; i++)
				if (c->chr[i].props & (BLE_GATT_CHR_PROP_NOTIFY | BLE_GATT_CHR_PROP_INDICATE |
						       BLE_GATT_CHR_PROP_READ))
					c->chr[i].src = btc_rf_source(&c->chr[i].uuid, c->chr[i].props);
		c->ichr = 0;
		sub_next(r);
		return;
	}
	if (ble_gattc_disc_all_chrs(c->conn, c->svc[c->isvc].start, c->svc[c->isvc].end, chr_cb,
				    (void *)(intptr_t)r) != 0)
		fail(r, "Couldn't look it over");
}

static int chr_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *ch, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn)
		return 0;
	if (e->status == 0) {
		add_chr(c, ch, c->isvc);
		return 0;
	}
	if (e->status == BLE_HS_EDONE) {
		c->isvc++;
		chr_next(r);
		return 0;
	}
	fail(r, "Couldn't look it over");
	return 0;
}

static int svc_cb(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_svc *s, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn)
		return 0;
	if (e->status == 0) {
		if (c->nsvc < MAX_SVC) {
			c->svc[c->nsvc].start = s->start_handle;
			c->svc[c->nsvc].end = s->end_handle;
			c->nsvc++;
		}
		return 0;
	}
	if (e->status == BLE_HS_EDONE) {
		if (!c->nsvc) {
			fail(r, r == BT_CHRONO ? "It isn't an FX Pocket Pro" : "It has no services");
			return 0;
		}
		c->isvc = 0;
		c->nchr = 0;
		chr_next(r);
		return 0;
	}
	fail(r, "Couldn't look it over");
	return 0;
}

// Looking the device over, once connected (and for the Pro, encrypted)
static void discover(int r)
{
	conn_t *c = &C[r];
	static ble_uuid128_t u;
	int rc;
	phase(r, P_DISC);
	say(r, BS_SETUP, "Looking it over");
	c->nsvc = 0;
	c->nchr = 0;
	if (r == BT_KESTREL) {
		to_ble(&u_kes_svc, &u);
		rc = ble_gattc_disc_svc_by_uuid(c->conn, &u.u, kes_svc_cb, (void *)(intptr_t)r);
	} else if (r == BT_CHRONO) {
		to_ble(&u_pro_svc, &u);
		rc = ble_gattc_disc_svc_by_uuid(c->conn, &u.u, svc_cb, (void *)(intptr_t)r);
	} else {
		btc_rf_sources_clear();
		rc = ble_gattc_disc_all_svcs(c->conn, svc_cb, (void *)(intptr_t)r);
	}
	if (rc != 0)
		fail(r, "Couldn't look it over");
}

static void after_mtu(int r)
{
	conn_t *c = &C[r];
	struct ble_gap_conn_desc d;
	if (r == BT_CHRONO && ble_gap_conn_find(c->conn, &d) == 0 && !d.sec_state.encrypted) {
		secure(r);	// the Pro sends its shots only on a paired link
		return;
	}
	discover(r);
}

static int mtu_cb(uint16_t conn, const struct ble_gatt_error *e, uint16_t mtu, void *arg)
{
	int r = (int)(intptr_t)arg;
	if (C[r].conn == conn && C[r].phase == P_MTU)
		after_mtu(r);
	return 0;
}

// ---- The rangefinder's readable characteristics, for the explorer --------------------------------------------------
static void read_next(int r);

static int read_cb(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *attr, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	if (c->conn != conn || !c->reading)
		return 0;
	if (e->status == 0 && attr) {
		uint8_t b[RF_PAYLOAD];
		size_t n = flat(attr->om, b, sizeof(b));
		if (c->chr[c->iread].src >= 0)
			btc_rf_data(c->chr[c->iread].src, b, n, true);
	}
	c->iread++;
	read_next(r);
	return 0;
}

static void read_next(int r)
{
	conn_t *c = &C[r];
	while (c->iread < c->nchr) {
		chr_t *h = &c->chr[c->iread];
		if ((h->props & BLE_GATT_CHR_PROP_READ) &&
		    ble_gattc_read(c->conn, h->val, read_cb, (void *)(intptr_t)r) == 0)
			return;
		c->iread++;
	}
	c->reading = false;
	btc_rf_reads_done();
}

// ---- Events --------------------------------------------------------------------------------------------------------
static void pairing(int r, uint16_t conn, uint8_t action, uint32_t num)
{
	struct ble_sm_io io;
	memset(&io, 0, sizeof(io));
	io.action = action;
	uint32_t code;
	switch (action) {
	case BLE_SM_IOACT_INPUT:	// type the code the device shows (the Pro's About screen)
		if (btc_pair_ask(r, 2, 0, &code)) {
			io.passkey = code;
			ble_sm_inject_io(conn, &io);
			return;
		}
		say(r, BS_PAIRING, "Pairing: type its code");
		break;
	case BLE_SM_IOACT_DISP:	// show a code for the device's keys
		io.passkey = esp_random() % 1000000u;
		ble_sm_inject_io(conn, &io);
		btc_pair_ask(r, 3, io.passkey, &code);
		say(r, BS_PAIRING, "Pairing: type our code on it");
		return;
	case BLE_SM_IOACT_NUMCMP:
		btc_pair_ask(r, 4, num, &code);
		say(r, BS_PAIRING, "Pairing: the numbers the same?");
		break;
	default:
		return;
	}
	pk_conn = conn;
	pk_action = action;
	phase(r, P_SEC);
}

static int conn_cb(struct ble_gap_event *ev, void *arg)
{
	int r = (int)(intptr_t)arg;
	conn_t *c = &C[r];
	struct ble_gap_conn_desc d;
	switch (ev->type) {
	case BLE_GAP_EVENT_CONNECT:
		connecting = false;
		if (ev->connect.status != 0) {
			phase(r, P_IDLE);
			c->next_try = now() + 5000;
			say(r, BS_LOOKING, "Couldn't connect: trying again");
			return 0;
		}
		c->conn = ev->connect.conn_handle;
		c->sec_tried = c->failed = false;
		c->kread = -1;
		c->reading = false;
		phase(r, P_MTU);
		say(r, BS_SETUP, "Connected");
		if (ble_gattc_exchange_mtu(c->conn, mtu_cb, arg) != 0)
			after_mtu(r);
		return 0;
	case BLE_GAP_EVENT_DISCONNECT:
		if (c->conn != ev->disconnect.conn.conn_handle)
			return 0;
		c->conn = NONE;
		c->kread = -1;
		if (c->reading) {
			c->reading = false;
			btc_rf_reads_done();
		}
		phase(r, P_IDLE);
		if (pk_conn == ev->disconnect.conn.conn_handle) {
			pk_conn = NONE;
			btc_pair_end();
		}
		if (!want.dev[r].on || !want.dev[r].known || (r == BT_CHRONO && !want.listen)) {
			c->said[0] = 0;	// let go of on purpose: the core's words stand
		} else if (!c->failed) {
			c->next_try = now() + 2000;
			say(r, BS_LOOKING, "Lost it: looking again");
		}
		return 0;
	case BLE_GAP_EVENT_ENC_CHANGE:
		if (c->conn != ev->enc_change.conn_handle)
			return 0;
		if (pk_conn == c->conn) {
			pk_conn = NONE;
			btc_pair_end();
		}
		if (ev->enc_change.status == 0) {
			if (c->phase == P_SEC) {
				if (r == BT_RANGE && c->nchr)
					sub_next(r);	// on from the characteristic that wanted it
				else
					discover(r);
			}
			return 0;
		}
		if (ev->enc_change.status == BLE_HS_HCI_ERR(BLE_ERR_PINKEY_MISSING) &&
		    ble_gap_conn_find(c->conn, &d) == 0) {
			ble_store_util_delete_peer(&d.peer_id_addr);	// it forgot us: pair afresh
			if (ble_gap_security_initiate(c->conn) == 0)
				return 0;
		}
		fail(r, "Pairing failed: the code?");
		return 0;
	case BLE_GAP_EVENT_PASSKEY_ACTION:
		pairing(r, ev->passkey.conn_handle, ev->passkey.params.action, ev->passkey.params.numcmp);
		return 0;
	case BLE_GAP_EVENT_REPEAT_PAIRING:
		if (ble_gap_conn_find(ev->repeat_pairing.conn_handle, &d) == 0)
			ble_store_util_delete_peer(&d.peer_id_addr);
		return BLE_GAP_REPEAT_PAIRING_RETRY;
	case BLE_GAP_EVENT_NOTIFY_RX: {
		int k = role_of(ev->notify_rx.conn_handle);
		if (k < 0)
			return 0;
		uint8_t b[RF_PAYLOAD];
		size_t n = flat(ev->notify_rx.om, b, sizeof(b));
		for (int i = 0; i < C[k].nchr; i++) {
			if (C[k].chr[i].val != ev->notify_rx.attr_handle)
				continue;
			if (k == BT_CHRONO && bl_uuid_eq(&C[k].chr[i].uuid, &u_pro_shot))
				btc_pro_data(b, n);
			else if (k == BT_RANGE && C[k].chr[i].src >= 0)
				btc_rf_data(C[k].chr[i].src, b, n, false);
		}
		return 0;
	}
	default:
		return 0;
	}
}

static int scan_cb(struct ble_gap_event *ev, void *arg)
{
	if (ev->type != BLE_GAP_EVENT_DISC)
		return 0;
	const struct ble_gap_disc_desc *d = &ev->disc;
	bl_adv_t a;
	memset(&a, 0, sizeof(a));
	bl_adv_parse(d->data, d->length_data, &a);
	for (int r = 0; r < BT_ROLES; r++) {
		if (!want.dev[r].known || memcmp(want.dev[r].addr, d->addr.val, 6) != 0)
			continue;
		C[r].heard = now();
		if (r == BT_CHRONO && want.dev[r].kind == BL_K_FX_POCKET)
			C[r].said[0] = 0;	// the core says Hearing it: whatever comes next is news
	}
	btc_heard(d->addr.val, d->addr.type, d->rssi, &a);
	return 0;
}

// ---- The tick ------------------------------------------------------------------------------------------------------
static void connect(int r)
{
	conn_t *c = &C[r];
	if (ble_gap_disc_active())
		ble_gap_disc_cancel();
	memset(&c->addr, 0, sizeof(c->addr));
	c->addr.type = want.dev[r].addr_type;
	memcpy(c->addr.val, want.dev[r].addr, 6);
	int rc = ble_gap_connect(own_type, &c->addr, 10000, NULL, conn_cb, (void *)(intptr_t)r);
	if (rc == 0) {
		connecting = true;
		c->failed = false;
		phase(r, P_CONNECTING);
		say(r, BS_CONNECTING, "Connecting");
	} else {
		c->next_try = now() + 5000;
		say(r, BS_LOOKING, "Couldn't connect (%d)", rc);
	}
}

static void step(void)
{
	btc_wants(&want);
	uint32_t t = now();
	for (int r = 0; r < BT_ROLES; r++) {
		if (!want.forget[r])
			continue;
		ble_addr_t a = { .type = prev[r].addr_type };
		memcpy(a.val, prev[r].addr, 6);
		if (C[r].conn != NONE)
			ble_gap_terminate(C[r].conn, BLE_ERR_REM_USER_CONN_TERM);
		ble_store_util_delete_peer(&a);
	}
	memcpy(prev, want.dev, sizeof(prev));
	if (want.answered && pk_conn != NONE) {
		struct ble_sm_io io;
		memset(&io, 0, sizeof(io));
		io.action = pk_action;
		if (pk_action == BLE_SM_IOACT_NUMCMP)
			io.numcmp_accept = want.pair_ok;
		else
			io.passkey = want.pair_code;
		if (want.pair_ok || pk_action == BLE_SM_IOACT_NUMCMP)
			ble_sm_inject_io(pk_conn, &io);
		else
			ble_gap_terminate(pk_conn, BLE_ERR_REM_USER_CONN_TERM);	// refused
		pk_conn = NONE;
	}
	bool scan = want.find;
	for (int r = 0; r < BT_ROLES; r++) {
		conn_t *c = &C[r];
		const bt_dev_t *d = &want.dev[r];
		bool active = d->on && d->known && (r != BT_CHRONO || want.listen);
		bool linked = !(r == BT_CHRONO && d->kind == BL_K_FX_POCKET);
		if (d->on && !d->known && r != BT_RANGE)
			scan = true;	// the first one heard is taken
		if (c->conn != NONE &&
		    (!active || !linked || memcmp(c->addr.val, d->addr, 6) != 0 || want.forget[r])) {
			ble_gap_terminate(c->conn, BLE_ERR_REM_USER_CONN_TERM);
			continue;
		}
		if (!active)
			continue;
		if (!linked) {	// an FX Pocket: heard only
			scan = true;
			if (c->heard && t - c->heard > POCKET_GONE_MS)
				say(r, BS_LOOKING, "Not hearing it: is it on?");
			else if (!c->heard)
				say(r, BS_LOOKING, "Looking for it");
			continue;
		}
		if (c->conn == NONE) {
			if (c->phase == P_CONNECTING)
				continue;
			scan = true;
			if (!connecting && (int32_t)(t - c->next_try) >= 0 && c->heard && t - c->heard < HEARD_MS)
				connect(r);
			else if (!c->failed && (!c->heard || t - c->heard >= HEARD_MS))
				say(r, BS_LOOKING, r == BT_KESTREL ? "Looking for it (LiNK app off?)" : "Looking for it");
			continue;
		}
		if (c->phase == P_RUN) {
			if (r == BT_KESTREL && c->kread < 0 && (int32_t)(t - c->next_read) >= 0) {
				memset(&c->kv, 0, sizeof(c->kv));
				c->kread = 0;
				kes_read_next(r);
			}
			if (r == BT_RANGE && want.reads && !c->reading) {
				c->reading = true;
				c->iread = 0;
				read_next(r);
				want.reads = false;
			}
		} else if (t - c->phase_ms > (c->phase == P_SEC ? PAIR_MS : SETUP_MS)) {
			fail(r, c->phase == P_SEC ? "Pairing timed out" : "It didn't answer");
		}
	}
	if (want.reads)	// the rangefinder isn't connected: nothing to read
		btc_rf_reads_done();
	if (connecting)
		scan = false;	// one thing at a time
	if (scan && !ble_gap_disc_active()) {
		struct ble_gap_disc_params p;
		memset(&p, 0, sizeof(p));
		p.itvl = 0x60;	// 60 ms, listening half of it: room for the connections
		p.window = 0x30;
		p.passive = 0;	// names come in the scan responses
		p.filter_duplicates = 0;	// an FX Pocket's every broadcast
		int rc = ble_gap_disc(own_type, BLE_HS_FOREVER, &p, scan_cb, NULL);
		if (rc != 0 && rc != BLE_HS_EALREADY && rc != BLE_HS_EBUSY)
			ESP_LOGW(TAG, "scan: %d", rc);
	} else if (!scan && ble_gap_disc_active()) {
		ble_gap_disc_cancel();
	}
}

static void tick(struct ble_npl_event *ev)
{
	if (synced)
		step();
	ble_npl_callout_reset(&tick_co, ble_npl_time_ms_to_ticks32(TICK_MS));
}

static void on_sync(void)
{
	ble_hs_util_ensure_addr(0);
	ble_hs_id_infer_auto(0, &own_type);
	synced = true;
	ble_npl_callout_reset(&tick_co, ble_npl_time_ms_to_ticks32(TICK_MS));
	ESP_LOGI(TAG, "ready");
}

static void on_reset(int reason)
{
	synced = false;
	connecting = false;
	for (int r = 0; r < BT_ROLES; r++) {
		C[r].conn = NONE;
		C[r].phase = P_IDLE;
	}
	ESP_LOGW(TAG, "reset: %d", reason);
}

static void host_task(void *arg)
{
	nimble_port_run();
	nimble_port_freertos_deinit();
}

bool bt_stack_start(void)
{
	bl_kestrel_uuid(-1, &u_kes_svc);
	for (int f = 0; f < KD_N; f++)
		bl_kestrel_uuid(f, &u_kes[f]);
	bl_fx_pro_uuid(false, &u_pro_svc);
	bl_fx_pro_uuid(true, &u_pro_shot);
	bl_uuid16(0x2902, &u_cccd);
	for (int r = 0; r < BT_ROLES; r++) {
		C[r].conn = NONE;
		C[r].kread = -1;
	}
	esp_err_t e = nimble_port_init();
	if (e != ESP_OK) {
		ESP_LOGE(TAG, "nimble_port_init: %d", e);
		return false;
	}
	ble_hs_cfg.reset_cb = on_reset;
	ble_hs_cfg.sync_cb = on_sync;
	ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
	ble_hs_cfg.sm_io_cap = BLE_HS_IO_KEYBOARD_DISPLAY;	// a keyboard for the Pro's code, a screen for ours
	ble_hs_cfg.sm_bonding = 1;
	ble_hs_cfg.sm_mitm = 1;
	ble_hs_cfg.sm_sc = 1;
	ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
	ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
	ble_store_config_init();
	ble_npl_callout_init(&tick_co, nimble_port_get_dflt_eventq(), tick, NULL);
	nimble_port_freertos_init(host_task);
	return true;
}
