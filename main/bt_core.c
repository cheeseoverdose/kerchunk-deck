// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The Bluetooth devices' side that needs no Bluetooth stack (bt.h): what the user set, what the devices gave, the
// chronograph's string, the rangefinder's decoding and its explorer, and the hand-off of pairing codes. The stack's
// task calls the btc_ functions, the UI task the bt_ ones; one lock between them, never held while calling into the
// weather module or the calculator (they have their own).
#include "bt.h"
#include "app.h"
#include "weather/weather.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>

#ifdef ESP_PLATFORM
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
static SemaphoreHandle_t mx;
static void lock(void) { xSemaphoreTakeRecursive(mx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGiveRecursive(mx); }
#define BIG_ALLOC(n) heap_caps_calloc(1, (n), MALLOC_CAP_SPIRAM)
#else
static void lock(void) {}
static void unlock(void) {}
#define BIG_ALLOC(n) calloc(1, (n))
#endif

const char *const bt_role_name[BT_ROLES] = { "Kestrel DROP", "Chronograph", "Rangefinder" };

// ---- What the user set (NVS "bt") -------------------------------------------------------------------------------
#define BT_VERSION 1
typedef struct {
	uint8_t version;
	bt_dev_t dev[BT_ROLES];
	uint8_t take_ranges;	// the rangefinder's ranges into the calculator
	uint8_t yards;		// it shows yards
	uint8_t have_rk, have_ak, rk_level, rk_adv, ak_adv;	// what the explorer found: where the range and angle are
	rfx_key_t rk, ak;
	bl_uuid_t rk_src, ak_src;	// their characteristics
} bt_store_t;
static bt_store_t cfg;

static void save_cfg(void)
{
	cfg.version = BT_VERSION;
	hw_kv_set("bt", &cfg, sizeof(cfg));
}

// ---- What the devices gave ----------------------------------------------------------------------------------------
static bool stack_ok;
static bt_status_t st[BT_ROLES];
static bt_found_t found[BT_FOUND];
static int nfound;
static bool find_on;
static bt_kestrel_t kes;
static bool forget_req[BT_ROLES];

// Pairing
static bt_pair_t pair;
static bool answered, pair_ok;
static uint32_t answer_code;
static bool typed;
static uint32_t typed_code, typed_ms;

// The chronograph
static bl_shot_t shots[BT_SHOTS];
static int nshots;
static uint32_t shots_serial;
static bool shots_dirty;
static bool listening;
static uint32_t listen_from;
static bl_fx_counter_t fxc;
static uint8_t fxc_addr[6];
static int new_shots;
static uint16_t new_fps10;
#define CSVQ 16
static bl_shot_t csvq[CSVQ];
static int ncsv;

// The rangefinder: its characteristics as the stack found them (0: the advert), where the range and angle are
#define SRCS 48
static struct {
	bl_uuid_t uuid;
	uint8_t props;
} srcs[SRCS];
static int nsrc = 1;
static int rk_idx = -1, ak_idx = -1;
static uint8_t lastp[2][RF_PAYLOAD];	// the last payload of the range's and the angle's source: repeats are left
static uint8_t lastn[2];
static bool range_new, range_has_deg;
static double range_m, range_deg;
static uint32_t range_ms, angle_ms;
static double angle_last;

// The explorer
static rfx_explorer_t *ex;
static bool exploring, mark_wait, reads_req, reads_done;
static uint32_t mark_ms;
static char mark_r[16], mark_a[16];
static uint8_t adv_last[31], adv_lastn;
#define LOGQ 40
#define LOGW 320
static char (*logq)[LOGW];
static int logh, logn;
static char logpath[64];
static int report_n;
static char report[1200];

static uint32_t now(void) { return hw_ms(); }

static const char *root(void)
{
	const char *r = hw_sd_ok() ? hw_sd_root() : hw_flash_root();
	return r ? r : ".";
}

// ---- Start-up -----------------------------------------------------------------------------------------------------
static void load_shots(void)
{
	char p[96];
	snprintf(p, sizeof(p), "%s/kerchunk_shots.bin", root());
	FILE *f = fopen(p, "rb");
	if (!f)
		return;
	uint32_t magic = 0, n = 0;
	if (fread(&magic, 4, 1, f) == 1 && magic == 0x4b534854u && fread(&n, 4, 1, f) == 1 && n <= BT_SHOTS)
		nshots = (int)fread(shots, sizeof(bl_shot_t), n, f);
	fclose(f);
}

static void save_shots(const bl_shot_t *s, int n)
{
	char p[96];
	snprintf(p, sizeof(p), "%s/kerchunk_shots.bin", root());
	FILE *f = fopen(p, "wb");
	if (!f)
		return;
	uint32_t magic = 0x4b534854u, k = (uint32_t)n;
	fwrite(&magic, 4, 1, f);
	fwrite(&k, 4, 1, f);
	fwrite(s, sizeof(bl_shot_t), k, f);
	fclose(f);
}

static void idle_text(int role)
{
	bt_status_t *s = &st[role];
	if (!cfg.dev[role].on) {
		s->state = BS_OFF;
		snprintf(s->text, sizeof(s->text), "Off");
	} else if (!cfg.dev[role].known) {
		s->state = BS_NONE;
		snprintf(s->text, sizeof(s->text), role == BT_RANGE ? "Pick it in Find devices" : "Looking for one");
	} else if (!stack_ok) {
		s->state = BS_NONE;
		snprintf(s->text, sizeof(s->text), "Bluetooth isn't running");
	} else if (role == BT_CHRONO && !listening) {
		s->state = BS_NONE;
		snprintf(s->text, sizeof(s->text), "Not listening");
	} else {
		s->state = BS_LOOKING;
		snprintf(s->text, sizeof(s->text), "Looking for it");
	}
}

void bt_init(void)
{
#ifdef ESP_PLATFORM
	mx = xSemaphoreCreateRecursiveMutex();
#endif
	memset(&cfg, 0, sizeof(cfg));
	if (!hw_kv_get("bt", &cfg, sizeof(cfg)) || cfg.version != BT_VERSION) {
		memset(&cfg, 0, sizeof(cfg));
		cfg.take_ranges = 1;
	}
	load_shots();
	stack_ok = bt_stack_start();
	for (int r = 0; r < BT_ROLES; r++)
		idle_text(r);
}

bool bt_available(void) { return stack_ok; }

void bt_dev(int role, bt_dev_t *out)
{
	lock();
	*out = cfg.dev[role];
	unlock();
}

void bt_status(int role, bt_status_t *out)
{
	lock();
	*out = st[role];
	unlock();
}

void bt_set_on(int role, bool on)
{
	lock();
	cfg.dev[role].on = on;
	save_cfg();
	idle_text(role);
	unlock();
	if (role == BT_KESTREL)
		app_wx_sources();
}

void bt_forget(int role)
{
	lock();
	if (cfg.dev[role].known)
		forget_req[role] = true;
	bool on = cfg.dev[role].on;
	memset(&cfg.dev[role], 0, sizeof(cfg.dev[role]));
	cfg.dev[role].on = on;
	if (role == BT_RANGE) {
		cfg.have_rk = cfg.have_ak = 0;
		rk_idx = ak_idx = -1;
	}
	save_cfg();
	idle_text(role);
	unlock();
}

void bt_find(bool on)
{
	lock();
	find_on = on;	// the list keeps what was heard: bt_found gives the last half minute's
	unlock();
}

static int rssi_cmp(const void *a, const void *b)
{
	const bt_found_t *x = a, *y = b;
	return y->rssi - x->rssi;
}

int bt_found(bt_found_t *out, int max)
{
	lock();
	int n = 0;
	for (int i = 0; i < nfound && n < max; i++)
		if (now() - found[i].ms < 30000)	// heard in the last half minute
			out[n++] = found[i];
	unlock();
	qsort(out, (size_t)n, sizeof(*out), rssi_cmp);
	return n;
}

static void take(int role, const uint8_t addr[6], uint8_t type, const char *name, uint8_t kind)
{
	bt_dev_t *d = &cfg.dev[role];
	if (d->known && memcmp(d->addr, addr, 6) != 0)
		forget_req[role] = true;	// the one before: its pairing and connection go
	memcpy(d->addr, addr, 6);
	d->addr_type = type;
	d->known = true;
	d->kind = kind;
	snprintf(d->name, sizeof(d->name), "%s", name[0] ? name : bl_kind_name[kind][0] ? bl_kind_name[kind] : "Device");
	if (role == BT_RANGE) {
		cfg.have_rk = cfg.have_ak = 0;	// another rangefinder: learn it again
		rk_idx = ak_idx = -1;
	}
	if (role == BT_CHRONO)
		fxc.have = false;
	save_cfg();
	idle_text(role);
}

void bt_take(int role, const bt_found_t *f)
{
	lock();
	cfg.dev[role].on = true;
	take(role, f->addr, f->addr_type, f->name, f->kind);
	unlock();
	if (role == BT_KESTREL)
		app_wx_sources();
}

bool bt_kestrel(bt_kestrel_t *out)
{
	lock();
	*out = kes;
	unlock();
	return out->ms != 0;
}

// ---- Pairing ------------------------------------------------------------------------------------------------------
bool bt_pair_wanted(bt_pair_t *out)
{
	lock();
	*out = pair;
	unlock();
	return out->want;
}

void bt_pair_answer(bool ok, uint32_t code)
{
	lock();
	pair.want = false;
	answered = true;
	pair_ok = ok;
	answer_code = code;
	unlock();
}

void bt_pair_code(uint32_t code)
{
	lock();
	typed = true;
	typed_code = code;
	typed_ms = now();
	unlock();
}

bool btc_pair_ask(int role, uint8_t action, uint32_t num, uint32_t *code)
{
	lock();
	bool have = action == 2 && typed && now() - typed_ms < 600000u;
	if (have) {
		*code = typed_code;
		typed = false;
	} else {
		pair.want = true;
		pair.role = (uint8_t)role;
		pair.action = action;
		pair.num = num;
		snprintf(pair.who, sizeof(pair.who), "%s", cfg.dev[role].name);
		answered = false;
	}
	unlock();
	return have;
}

void btc_pair_end(void)
{
	lock();
	pair.want = false;
	unlock();
}

// ---- The chronograph ----------------------------------------------------------------------------------------------
void bt_listen(bool on)
{
	lock();
	listening = on;
	listen_from = now();
	fxc.have = false;	// the first count heard again isn't a shot
	idle_text(BT_CHRONO);
	unlock();
}

bool bt_listening(uint32_t *left_s)
{
	lock();
	if (listening && now() - listen_from > BT_LISTEN_S * 1000u) {
		listening = false;
		idle_text(BT_CHRONO);
	}
	bool l = listening;
	uint32_t left = l ? BT_LISTEN_S - (now() - listen_from) / 1000u : 0;
	unlock();
	if (left_s)
		*left_s = left;
	return l;
}

static void add_shot(uint16_t fps10, uint8_t model)
{
	if (nshots == BT_SHOTS) {
		memmove(shots, shots + 1, sizeof(shots[0]) * (BT_SHOTS - 1));
		nshots--;
	}
	bl_shot_t s = { app_time(), fps10, 0, model };
	shots[nshots++] = s;
	if (ncsv < CSVQ)
		csvq[ncsv++] = s;
	shots_serial++;
	shots_dirty = true;
	new_shots++;
	new_fps10 = fps10;
	st[BT_CHRONO].ms = now();
}

int bt_shots(bl_shot_t *out, int max)
{
	lock();
	int n = nshots < max ? nshots : max;
	memcpy(out, shots + (nshots - n), sizeof(bl_shot_t) * (size_t)n);
	unlock();
	return n;
}

void bt_shot_drop(int i)
{
	lock();
	if (i >= 0 && i < nshots) {
		shots[i].dropped = !shots[i].dropped;
		shots_serial++;
		shots_dirty = true;
	}
	unlock();
}

void bt_shots_new(void)
{
	lock();
	nshots = 0;
	shots_serial++;
	shots_dirty = true;
	unlock();
}

uint32_t bt_shots_serial(void)
{
	lock();
	uint32_t s = shots_serial;
	unlock();
	return s;
}

void btc_pro_data(const uint8_t *d, size_t n)
{
	bl_fx_shot_t s;
	if (!bl_fx_pro(d, n, &s))
		return;
	lock();
	if (listening)
		add_shot((uint16_t)lroundf(s.fps * 10 > 65535 ? 65535 : s.fps * 10), FX_PRO);
	unlock();
	ui_dirty_from_task();
}

// ---- The rangefinder ----------------------------------------------------------------------------------------------
bool bt_take_ranges(void) { return cfg.take_ranges; }

void bt_set_take_ranges(bool on)
{
	lock();
	cfg.take_ranges = on;
	save_cfg();
	unlock();
}

static void src_name(int i, char *out, size_t n)
{
	if (i <= 0 || i >= nsrc) {
		snprintf(out, n, "advert");
		return;
	}
	char u[40];
	bl_uuid_text(&srcs[i].uuid, u, sizeof(u));
	if (strlen(u) > 8)
		u[8] = 0;	// a 128-bit UUID by its first group
	snprintf(out, n, "%s %s", srcs[i].props & 0x30 ? "notify" : "read", u);
}

static void key_text(const rfx_key_t *k, bool adv, const bl_uuid_t *uuid, char *out, size_t n)
{
	char where[48], what[48], u[40];
	if (adv)
		snprintf(where, sizeof(where), "advert");
	else {
		bl_uuid_text(uuid, u, sizeof(u));
		if (strlen(u) > 8)
			u[8] = 0;
		snprintf(where, sizeof(where), "%s", u);
	}
	rfx_describe(k, what, sizeof(what));
	if (k->enc == RE_ASCII)
		snprintf(out, n, "%s, number %d: %s", where, k->at + 1, what);
	else
		snprintf(out, n, "%s, byte %d: %s", where, k->at, what);
}

bool bt_decoder(char *range, char *angle, size_t n)
{
	lock();
	bool have = cfg.have_rk;
	if (have) {
		key_text(&cfg.rk, cfg.rk_adv, &cfg.rk_src, range, n);
		if (cfg.rk_level && n > 30)
			strncat(range, " (level)", n - strlen(range) - 1);
		if (cfg.have_ak)
			key_text(&cfg.ak, cfg.ak_adv, &cfg.ak_src, angle, n);
		else
			snprintf(angle, n, "none");
	}
	unlock();
	return have;
}

void bt_forget_decoder(void)
{
	lock();
	cfg.have_rk = cfg.have_ak = 0;
	rk_idx = ak_idx = -1;
	save_cfg();
	unlock();
}

bool bt_range_last(double *m, double *deg, bool *has_deg, uint32_t *ms)
{
	lock();
	bool have = range_ms != 0;
	*m = range_m;
	*deg = range_deg;
	*has_deg = range_has_deg;
	*ms = range_ms;
	unlock();
	return have;
}

static void resolve(void)
{
	rk_idx = ak_idx = -1;
	for (int i = 1; i < nsrc; i++) {
		if (cfg.have_rk && !cfg.rk_adv && bl_uuid_eq(&srcs[i].uuid, &cfg.rk_src))
			rk_idx = i;
		if (cfg.have_ak && !cfg.ak_adv && bl_uuid_eq(&srcs[i].uuid, &cfg.ak_src))
			ak_idx = i;
	}
	if (cfg.have_rk && cfg.rk_adv)
		rk_idx = 0;
	if (cfg.have_ak && cfg.ak_adv)
		ak_idx = 0;
}

void btc_rf_sources_clear(void)
{
	lock();
	nsrc = 1;
	rk_idx = ak_idx = -1;
	unlock();
}

int btc_rf_source(const bl_uuid_t *uuid, uint8_t props)
{
	lock();
	int i = -1;
	if (nsrc < SRCS) {
		i = nsrc++;
		srcs[i].uuid = *uuid;
		srcs[i].props = props;
		resolve();
	}
	unlock();
	return i;
}

// The explorer's file: a line for each thing that came in, as Kerchunk's rangefinder_explorer.py writes them
static void xlog(const char *kind, const char *text, const uint8_t *d, size_t n)
{
	if (!logq)
		return;
	char *l = logq[(logh + logn) % LOGQ];
	if (logn < LOGQ)
		logn++;
	else
		logh = (logh + 1) % LOGQ;
	uint32_t t = app_time();
	int p;
	if (t) {
		int h, m;
		app_local(t, &h, &m);
		p = snprintf(l, LOGW, "%02d:%02d:%02lu.%03lu %-7s %s", h, m, (unsigned long)(t % 60),
			     (unsigned long)(now() % 1000), kind, text);
	} else {
		p = snprintf(l, LOGW, "+%lu.%03lu %-7s %s", (unsigned long)(now() / 1000), (unsigned long)(now() % 1000),
			     kind, text);
	}
	if (d && p > 0 && p < LOGW - 16) {
		p += snprintf(l + p, (size_t)(LOGW - p), " (%u) |", (unsigned)n);
		size_t fit = (size_t)(LOGW - p - 8) / 4, k = n < fit ? n : fit;	// 3 for the hex, 1 for the text
		for (size_t j = 0; j < k; j++)
			p += snprintf(l + p, (size_t)(LOGW - p), " %02x", d[j]);
		p += snprintf(l + p, (size_t)(LOGW - p), " | ");
		for (size_t j = 0; j < k && p < LOGW - 1; j++)
			l[p++] = (char)(d[j] >= 32 && d[j] < 127 ? d[j] : '.');
		l[p] = 0;
	}
}

static double decoded(const rfx_key_t *k, const uint8_t *d, size_t n, bool *ok)
{
	double v = 0;
	*ok = rfx_decode(k, d, n, &v) && isfinite(v);
	return v;
}

// A payload from the source the range or the angle is in: a new range for the calculator when it makes sense
static void decode(int src, const uint8_t *d, size_t n)
{
	bool is_r = cfg.have_rk && src == rk_idx, is_a = cfg.have_ak && src == ak_idx;
	if (!is_r && !is_a)
		return;
	int slot = is_r ? 0 : 1;
	size_t keep = n < RF_PAYLOAD ? n : RF_PAYLOAD;
	if (lastn[slot] == keep && memcmp(lastp[slot], d, keep) == 0)
		return;	// the same as before: sent again, nothing new
	lastn[slot] = (uint8_t)keep;
	memcpy(lastp[slot], d, keep);
	bool ok_a = false;
	double a = 0;
	if (is_a) {
		a = rfx_degrees(&cfg.ak, decoded(&cfg.ak, d, n, &ok_a));
		if (ok_a && fabs(a) <= 75) {
			angle_last = a;
			angle_ms = now();
			if (!is_r && range_new && now() - range_ms < 1500) {	// the range came first, on its own
				range_deg = a;
				range_has_deg = true;
			}
		}
	}
	if (!is_r)
		return;
	bool ok_r;
	double r = rfx_meters(&cfg.rk, decoded(&cfg.rk, d, n, &ok_r));
	bool has_a = cfg.have_ak && now() - angle_ms < 2000;
	if (ok_r && cfg.rk_level && has_a) {
		double c = cos(angle_last * 3.14159265358979323846 / 180);
		r = c > 0.2 ? r / c : 0;	// the horizontal distance back to the line of sight
	}
	if (!ok_r || r < 1 || r > 4000)
		return;
	range_m = r;
	range_has_deg = has_a;
	range_deg = has_a ? angle_last : 0;
	range_ms = now();
	range_new = true;
	st[BT_RANGE].ms = now();
}

void btc_rf_data(int src, const uint8_t *d, size_t n, bool read)
{
	lock();
	if (exploring && ex && src >= 0) {
		rfx_payload(ex, (uint8_t)src, d, n);
		char name[48];
		src_name(src, name, sizeof(name));
		xlog(read ? "READ" : "NOTIFY", name, d, n);
	}
	if (!read)
		decode(src, d, n);
	unlock();
	ui_dirty_from_task();
}

void btc_rf_reads_done(void)
{
	lock();
	reads_done = true;
	unlock();
}

// ---- The explorer -------------------------------------------------------------------------------------------------
static void civil(uint32_t t, int *y, int *mo, int *d)
{
	int32_t z = (int32_t)(t / 86400) + 10957 + 719468;	// days since 1970, then since 0000-03-01
	int32_t era = z / 146097, doe = z - era * 146097;
	int32_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	int32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
	*d = (int)(doy - (153 * mp + 2) / 5 + 1);
	*mo = (int)(mp < 10 ? mp + 3 : mp - 9);
	*y = (int)(yoe + era * 400 + (*mo <= 2));
}

void bt_explore(bool on, bool yards)
{
	lock();
	if (on && !ex) {
		ex = BIG_ALLOC(sizeof(rfx_explorer_t));
		logq = BIG_ALLOC(sizeof(char[LOGQ][LOGW]));
	}
	exploring = on && ex && logq;
	if (exploring) {
		rfx_init(ex, yards);
		cfg.yards = yards;
		mark_wait = false;
		logh = logn = 0;
		report[0] = 0;
		report_n = 0;
		adv_lastn = 0;
		uint32_t t = app_time();
		if (t) {
			int y, mo, d, h, m;
			civil(t, &y, &mo, &d);
			app_local(t, &h, &m);
			snprintf(logpath, sizeof(logpath), "%s/rangefinder-%04d%02d%02d-%02d%02d.txt", root(), y, mo, d, h, m);
		} else {
			snprintf(logpath, sizeof(logpath), "%s/rangefinder-%lu.txt", root(), (unsigned long)(now() / 1000));
		}
		char line[96];
		snprintf(line, sizeof(line), "Kerchunk Deck explorer, the rangefinder %s, showing %s", cfg.dev[BT_RANGE].name,
			 yards ? "yards" : "meters");
		xlog("INFO", line, NULL, 0);
	}
	unlock();
}

bool bt_exploring(void) { return exploring; }

uint32_t bt_explore_seen(void)
{
	lock();
	uint32_t s = ex && exploring ? ex->seen : 0;
	unlock();
	return s;
}

int bt_explore_marks(void)
{
	lock();
	int m = ex && exploring ? ex->marks : 0;
	unlock();
	return m;
}

static bool is_number(const char *s)
{
	char *e;
	while (*s == ' ')
		s++;
	if (!*s)
		return false;
	strtod(s, &e);
	while (*e == ' ')
		e++;
	return e != s && !*e;
}

bool bt_explore_mark(const char *range, const char *angle)
{
	if (!is_number(range))
		return false;
	lock();
	if (exploring) {
		snprintf(mark_r, sizeof(mark_r), "%s", range);
		snprintf(mark_a, sizeof(mark_a), "%s", angle && is_number(angle) ? angle : "");
		mark_wait = true;
		reads_req = true;
		reads_done = false;
		mark_ms = now();
	}
	unlock();
	return true;
}

bool bt_explore_busy(void) { return mark_wait; }

static void make_report(void)
{
	static const char *const names[RK_N] = { "Range", "Angle", "Horizontal distance" };
	int p = 0;
	report[0] = 0;
	for (int k = 0; k < RK_N && p < (int)sizeof(report) - 100; k++) {
		if (!ex->nk[k])
			continue;
		rfx_key_t best[RF_CAND];
		int n = rfx_best(ex, k, best, RF_CAND);
		int marks = ex->nk[k];
		if (!n) {
			if (k != RK_LEVEL)
				p += snprintf(report + p, sizeof(report) - (size_t)p, "%s: %s\n", names[k],
					      marks == 1 ? "not found in what came in" : "not in the same place every time");
			continue;
		}
		p += snprintf(report + p, sizeof(report) - (size_t)p, "%s: %s at %d place%s%s\n", names[k],
			      marks == 1 ? "in this target" : "in every target", n, n == 1 ? "" : "s",
			      n > 3 || marks < 3 ? " (range a few more to narrow it)" : "");
		for (int i = 0; i < n && i < 3 && p < (int)sizeof(report) - 100; i++) {
			char where[48], what[48];
			src_name(best[i].src, where, sizeof(where));
			rfx_describe(&best[i], what, sizeof(what));
			if (best[i].enc == RE_ASCII)
				p += snprintf(report + p, sizeof(report) - (size_t)p, "  %s, number %d: %s\n", where,
					      best[i].at + 1, what);
			else
				p += snprintf(report + p, sizeof(report) - (size_t)p, "  %s, byte %d: %s\n", where,
					      best[i].at, what);
		}
	}
	report_n = p;
}

// The mark, once what can be read has been (or three seconds have gone): from the UI task
static void finish_mark(void)
{
	int found[RK_N];
	char line[64];
	if (!rfx_mark(ex, mark_r, mark_a, found))
		return;
	snprintf(line, sizeof(line), "target %d: range %s, angle %s", ex->marks, mark_r, mark_a[0] ? mark_a : "-");
	xlog("MARK", line, NULL, 0);
	make_report();
	char *s = report;
	while (*s) {	// the report so far into the file too
		char *e = strchr(s, '\n');
		size_t len = e ? (size_t)(e - s) : strlen(s);
		char l[120];
		snprintf(l, sizeof(l), "%.*s", (int)(len < sizeof(l) - 1 ? len : sizeof(l) - 1), s);
		xlog("SO FAR", l, NULL, 0);
		s += len + (e ? 1 : 0);
	}
}

int bt_explore_report(char *out, size_t n)
{
	lock();
	snprintf(out, n, "%s", report);
	int r = report_n;
	unlock();
	return r;
}

bool bt_explore_can_use(void)
{
	lock();
	bool ok = exploring && ex && ex->nk[RK_RANGE] >= 2 && (ex->ncand[RK_RANGE] > 0 ||
							     (ex->ncand[RK_LEVEL] > 0 && ex->ncand[RK_ANGLE] > 0));
	unlock();
	return ok;
}

void bt_explore_use(void)
{
	lock();
	if (exploring && ex) {
		rfx_key_t b;
		bool level = false;
		int n = rfx_best(ex, RK_RANGE, &b, 1);
		if (!n && ex->ncand[RK_ANGLE] > 0) {
			n = rfx_best(ex, RK_LEVEL, &b, 1);
			level = n > 0;
		}
		if (n) {
			cfg.have_rk = 1;
			cfg.rk = b;
			cfg.rk_level = level;
			cfg.rk_adv = b.src == 0;
			if (b.src > 0 && b.src < nsrc)
				cfg.rk_src = srcs[b.src].uuid;
			cfg.have_ak = rfx_best(ex, RK_ANGLE, &b, 1) > 0;
			if (cfg.have_ak) {
				cfg.ak = b;
				cfg.ak_adv = b.src == 0;
				if (b.src > 0 && b.src < nsrc)
					cfg.ak_src = srcs[b.src].uuid;
			}
			lastn[0] = lastn[1] = 0;
			save_cfg();
			resolve();
			char r[96], a[96], line[200];
			bt_decoder(r, a, sizeof(r));
			snprintf(line, sizeof(line), "using range %s; angle %s", r, a);
			xlog("FOUND", line, NULL, 0);
		}
	}
	unlock();
}

void bt_explore_undo(void)
{
	lock();
	if (exploring && ex && ex->can_undo) {
		rfx_undo(ex);
		make_report();
		xlog("UNDO", "the last target taken back", NULL, 0);
	}
	unlock();
}

const char *bt_explore_log(void) { return exploring ? logpath : ""; }

// ---- The stack's side ---------------------------------------------------------------------------------------------
void btc_wants(btc_wants_t *w)
{
	lock();
	memset(w, 0, sizeof(*w));
	w->find = find_on;
	w->listen = listening;
	w->explore = exploring;
	memcpy(w->dev, cfg.dev, sizeof(w->dev));
	w->reads = reads_req;
	reads_req = false;
	memcpy(w->forget, forget_req, sizeof(w->forget));
	memset(forget_req, 0, sizeof(forget_req));
	w->answered = answered;
	w->pair_ok = pair_ok;
	w->pair_code = answer_code;
	answered = false;
	unlock();
}

void btc_state(int role, uint8_t state, const char *text)
{
	lock();
	st[role].state = state;
	snprintf(st[role].text, sizeof(st[role].text), "%s", text);
	unlock();
	ui_dirty_from_task();
}

void btc_rssi(int role, int8_t rssi)
{
	lock();
	st[role].rssi = rssi;
	unlock();
}

void btc_heard(const uint8_t addr[6], uint8_t type, int8_t rssi, const bl_adv_t *adv)
{
	uint8_t kind = bl_kind(adv);
	bool dirty = false;
	lock();
	// the Find list
	int i;
	for (i = 0; i < nfound; i++)
		if (memcmp(found[i].addr, addr, 6) == 0)
			break;
	if (i == nfound) {
		if (nfound < BT_FOUND) {
			nfound++;
		} else {	// full: the one heard longest ago goes
			i = 0;
			for (int j = 1; j < nfound; j++)
				if (now() - found[j].ms > now() - found[i].ms)
					i = j;
		}
		memset(&found[i], 0, sizeof(found[i]));
		memcpy(found[i].addr, addr, 6);
		dirty = find_on;
	}
	found[i].addr_type = type;
	found[i].rssi = rssi;
	found[i].ms = now();
	if (adv->name[0])
		snprintf(found[i].name, sizeof(found[i].name), "%s", adv->name);
	if (kind != BL_K_OTHER)
		found[i].kind = kind;
	kind = found[i].kind;	// what it was seen to be, a name in one report and the service in another
	// the devices in use
	for (int r = 0; r < BT_ROLES; r++) {
		bt_dev_t *d = &cfg.dev[r];
		if (d->known && memcmp(d->addr, addr, 6) == 0)
			st[r].rssi = rssi;
		else if (d->on && !d->known &&
			 ((r == BT_KESTREL && kind == BL_K_KESTREL) ||
			  (r == BT_CHRONO && (kind == BL_K_FX_PRO || kind == BL_K_FX_POCKET))))
			take(r, addr, type, found[i].name, kind);
	}
	// an FX Pocket's shots
	bt_dev_t *c = &cfg.dev[BT_CHRONO];
	bl_fx_adv_t fx;
	if (c->on && c->known && memcmp(c->addr, addr, 6) == 0 && bl_fx_adv(adv->mfr, adv->mfr_len, &fx)) {
		st[BT_CHRONO].ms = now();
		if (listening) {
			if (memcmp(fxc_addr, addr, 6) != 0) {
				fxc.have = false;
				memcpy(fxc_addr, addr, 6);
			}
			int missed;
			if (bl_fx_count(&fxc, fx.counter, &missed)) {
				add_shot((uint16_t)(fx.fps * 10u > 65535u ? 65535u : fx.fps * 10u), fx.model);
				dirty = true;
			}
			if (st[BT_CHRONO].state != BS_HEARING || dirty) {
				st[BT_CHRONO].state = BS_HEARING;
				snprintf(st[BT_CHRONO].text, sizeof(st[BT_CHRONO].text), "Hearing it, battery %u%%",
					 fx.battery);
			}
		}
	}
	// the rangefinder's advert, while exploring: its changes
	bt_dev_t *rd = &cfg.dev[BT_RANGE];
	if (rd->known && memcmp(rd->addr, addr, 6) == 0 && adv->mfr_len) {
		bool changed = adv_lastn != adv->mfr_len || memcmp(adv_last, adv->mfr, adv->mfr_len) != 0;
		if (changed) {
			adv_lastn = adv->mfr_len;
			memcpy(adv_last, adv->mfr, adv->mfr_len);
			if (exploring && ex) {
				rfx_payload(ex, 0, adv->mfr, adv->mfr_len);
				xlog("ADVERT", "mfr", adv->mfr, adv->mfr_len);
			}
			decode(0, adv->mfr, adv->mfr_len);
			dirty = true;
		}
	}
	unlock();
	if (dirty)
		ui_dirty_from_task();
}

void btc_kestrel(const bl_kestrel_t *k)
{
	char s[160];
	lock();
	kes.k = *k;
	kes.ms = now();
	st[BT_KESTREL].ms = now();
	bl_kestrel_mda(k, s, sizeof(s));
	unlock();
	weather_nmea(s, strlen(s), hw_ms());	// as a Kestrel bridge on the DM-32UV's cable: the same sentence
	ui_dirty_from_task();
}

// ---- From the UI loop ---------------------------------------------------------------------------------------------
static void write_csv(const bl_shot_t *s, int n)
{
	char p[96];
	snprintf(p, sizeof(p), "%s/chrono_log.csv", root());
	FILE *f = fopen(p, "a");
	if (!f)
		return;
	if (ftell(f) == 0)
		fprintf(f, "time,fps,chronograph\n");
	for (int i = 0; i < n; i++) {
		uint32_t t = s[i].t;
		if (t) {
			int y, mo, d;
			civil(t, &y, &mo, &d);
			fprintf(f, "%04d-%02d-%02dT%02lu:%02lu:%02luZ,", y, mo, d, (unsigned long)(t / 3600 % 24),
				(unsigned long)(t / 60 % 60), (unsigned long)(t % 60));
		} else {
			fprintf(f, ",");
		}
		fprintf(f, "%u.%u,%s\n", s[i].fps10 / 10, s[i].fps10 % 10, bl_fx_name[s[i].model < 5 ? s[i].model : 0]);
	}
	fclose(f);
}

bool bt_ui_poll(bt_news_t *news)
{
	memset(news, 0, sizeof(*news));
	static bl_shot_t q[CSVQ], keep[BT_SHOTS];
	int nq, nkeep = -1;
	lock();
	if (exploring && mark_wait && (reads_done || now() - mark_ms > 3000)) {
		finish_mark();
		mark_wait = false;
	}
	if (range_new && now() - range_ms > 300) {	// a moment for an angle sent after the range
		range_new = false;
		news->range = true;
		news->m = range_m;
		news->deg = range_deg;
		news->has_deg = range_has_deg;
	}
	news->shots = new_shots;
	news->fps10 = new_fps10;
	new_shots = 0;
	if (shots_dirty) {	// copied out, written with the lock free
		shots_dirty = false;
		nkeep = nshots;
		memcpy(keep, shots, sizeof(keep[0]) * (size_t)nshots);
	}
	nq = ncsv;
	memcpy(q, csvq, sizeof(q[0]) * (size_t)ncsv);
	ncsv = 0;
	unlock();
	if (nkeep >= 0)
		save_shots(keep, nkeep);
	if (nq)
		write_csv(q, nq);
	if (logq && logpath[0]) {	// the explorer's lines, one at a time
		FILE *f = NULL;
		char l[LOGW];
		for (;;) {
			lock();
			bool have = logn > 0;
			if (have) {
				memcpy(l, logq[logh], LOGW);
				logh = (logh + 1) % LOGQ;
				logn--;
			}
			unlock();
			if (!have)
				break;
			if (!f)
				f = fopen(logpath, "a");
			if (f)
				fprintf(f, "%s\n", l);
		}
		if (f)
			fclose(f);
	}
	return news->range || news->shots;
}
