// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// What the Bluetooth devices send (bt_parse.h)
#include "bt_parse.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define YARD 0.9144

// ---- UUIDs ---------------------------------------------------------------------------------------------------------
// The Bluetooth base, 00000000-0000-1000-8000-00805f9b34fb, in the air's order
static const uint8_t base[16] = { 0xfb, 0x34, 0x9b, 0x5f, 0x80, 0x00, 0x00, 0x80, 0x00, 0x10, 0x00, 0x00,
				  0x00, 0x00, 0x00, 0x00 };

static int hexv(char c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	c = (char)(c | 0x20);
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	return -1;
}

bool bl_uuid_parse(const char *s, bl_uuid_t *u)
{
	uint8_t big[16];
	int n = 0;
	size_t len = strlen(s);
	if (len == 4) {
		int v = 0;
		for (int i = 0; i < 4; i++) {
			int h = hexv(s[i]);
			if (h < 0)
				return false;
			v = v << 4 | h;
		}
		bl_uuid16((uint16_t)v, u);
		return true;
	}
	for (size_t i = 0; i < len; i++) {
		if (s[i] == '-')
			continue;
		int h = hexv(s[i]), l = i + 1 < len ? hexv(s[i + 1]) : -1;
		if (h < 0 || l < 0 || n >= 16)
			return false;
		big[n++] = (uint8_t)(h << 4 | l);
		i++;
	}
	if (n != 16)
		return false;
	for (int i = 0; i < 16; i++)
		u->b[i] = big[15 - i];
	return true;
}

void bl_uuid16(uint16_t v, bl_uuid_t *u)
{
	memcpy(u->b, base, 16);
	u->b[12] = (uint8_t)v;
	u->b[13] = (uint8_t)(v >> 8);
}

bool bl_uuid_is16(const bl_uuid_t *u, uint16_t *v)
{
	if (memcmp(u->b, base, 12) != 0 || u->b[14] || u->b[15])
		return false;
	if (v)
		*v = (uint16_t)(u->b[12] | u->b[13] << 8);
	return true;
}

bool bl_uuid_eq(const bl_uuid_t *a, const bl_uuid_t *b)
{
	return memcmp(a->b, b->b, 16) == 0;
}

void bl_uuid_text(const bl_uuid_t *u, char *out, size_t n)
{
	uint16_t v;
	if (bl_uuid_is16(u, &v)) {
		snprintf(out, n, "%04x", v);
		return;
	}
	char t[40];
	int p = 0;
	for (int i = 15; i >= 0; i--) {
		p += snprintf(t + p, sizeof(t) - (size_t)p, "%02x", u->b[i]);
		if (i == 12 || i == 10 || i == 8 || i == 6)
			t[p++] = '-';
	}
	t[p] = 0;
	snprintf(out, n, "%s", t);
}

// ---- Advertising data ----------------------------------------------------------------------------------------------
static void add_svc(bl_adv_t *a, const bl_uuid_t *u)
{
	for (int i = 0; i < a->nsvc; i++)
		if (bl_uuid_eq(&a->svc[i], u))
			return;
	if (a->nsvc < BL_ADV_SVCS)
		a->svc[a->nsvc++] = *u;
}

void bl_adv_parse(const uint8_t *d, size_t n, bl_adv_t *a)
{
	size_t i = 0;
	while (i + 1 < n) {
		uint8_t len = d[i];
		if (len == 0 || i + 1 + len > n)
			break;
		uint8_t type = d[i + 1];
		const uint8_t *v = d + i + 2;
		size_t vn = (size_t)len - 1;
		switch (type) {
		case 0x08:	// shortened name: a complete one wins
		case 0x09:
			if (type == 0x09 || !a->name[0]) {
				size_t m = vn < sizeof(a->name) - 1 ? vn : sizeof(a->name) - 1;
				for (size_t k = 0; k < m; k++)
					a->name[k] = (char)(v[k] >= 32 && v[k] < 127 ? v[k] : '?');
				a->name[m] = 0;
			}
			break;
		case 0x02:	// 16-bit service UUIDs
		case 0x03:
			for (size_t k = 0; k + 1 < vn; k += 2) {
				bl_uuid_t u;
				bl_uuid16((uint16_t)(v[k] | v[k + 1] << 8), &u);
				add_svc(a, &u);
			}
			break;
		case 0x06:	// 128-bit service UUIDs
		case 0x07:
			for (size_t k = 0; k + 15 < vn; k += 16) {
				bl_uuid_t u;
				memcpy(u.b, v + k, 16);
				add_svc(a, &u);
			}
			break;
		case 0xFF:
			if (!a->mfr_len && vn >= 2) {
				a->mfr_len = (uint8_t)(vn < sizeof(a->mfr) ? vn : sizeof(a->mfr));
				memcpy(a->mfr, v, a->mfr_len);
			}
			break;
		default:
			break;
		}
		i += 1 + (size_t)len;
	}
}

const char *const bl_kind_name[BL_K_N] = { "", "Kestrel DROP", "FX Pocket Pro", "FX Pocket", "Rangefinder?" };

static bool name_has(const char *name, const char *word)
{
	size_t wn = strlen(word);
	for (const char *p = name; *p; p++) {
		size_t k = 0;
		while (k < wn && p[k] && tolower((unsigned char)p[k]) == tolower((unsigned char)word[k]))
			k++;
		if (k == wn)
			return true;
	}
	return false;
}

uint8_t bl_kind(const bl_adv_t *a)
{
	bl_uuid_t k, pro;
	bl_kestrel_uuid(-1, &k);
	bl_fx_pro_uuid(false, &pro);
	for (int i = 0; i < a->nsvc; i++) {
		if (bl_uuid_eq(&a->svc[i], &k))
			return BL_K_KESTREL;
		if (bl_uuid_eq(&a->svc[i], &pro))
			return BL_K_FX_PRO;
	}
	bl_fx_adv_t fx;
	if (bl_fx_adv(a->mfr, a->mfr_len, &fx))
		return BL_K_FX_POCKET;
	if (strncmp(a->name, KD_NAME_HINT, strlen(KD_NAME_HINT)) == 0)
		return BL_K_KESTREL;
	if (name_has(a->name, "FX Pocket Pro"))
		return BL_K_FX_PRO;
	static const char *const hints[] = { "titan", "element", "lrf", "range" };
	for (size_t i = 0; i < sizeof(hints) / sizeof(hints[0]); i++)
		if (name_has(a->name, hints[i]))
			return BL_K_RANGE;
	return BL_K_OTHER;
}

// ---- Kestrel DROP --------------------------------------------------------------------------------------------------
const kd_field_t kd_fields[KD_N] = {
	{ 0x0001, 2, true, "Temperature" },
	{ 0x0002, 2, false, "Humidity" },
	{ 0x0003, 3, true, "Heat index" },
	{ 0x0004, 2, true, "Dew point" },
	{ 0x0007, 2, false, "Station pressure" },
	{ 0x000A, 3, true, "Density altitude" },
};

void bl_kestrel_uuid(int field, bl_uuid_t *u)
{
	bl_uuid_parse("12630000-cc25-497d-9854-9b6c02c77054", u);
	uint16_t id = field >= 0 && field < KD_N ? kd_fields[field].id : 0;
	u->b[12] = (uint8_t)id;	// 1263xxxx: the low half of the first group
	u->b[13] = (uint8_t)(id >> 8);
}

bool bl_kestrel_value(const uint8_t *d, size_t n, int field, int32_t *out)
{
	const kd_field_t *f = &kd_fields[field];
	if (n < 1u + f->nbytes || d[0] == 0)
		return false;
	uint32_t v = 0;
	for (int i = f->nbytes - 1; i >= 0; i--)
		v = v << 8 | d[1 + i];
	int32_t s = (int32_t)v;
	if (f->sign && (v & (1u << (8 * f->nbytes - 1))))
		s = (int32_t)(v | ~((1u << (8 * f->nbytes)) - 1u));
	*out = s;
	return true;
}

// v in 10^-places units, exactly: fixed(-345, 2) "-3.45"; nothing when unknown
static void fixed(char *out, size_t n, bool have, int32_t v, int places)
{
	if (!have) {
		out[0] = 0;
		return;
	}
	int32_t d = 1;
	for (int i = 0; i < places; i++)
		d *= 10;
	uint32_t a = (uint32_t)(v < 0 ? -(int64_t)v : v);
	snprintf(out, n, "%s%lu.%0*lu", v < 0 ? "-" : "", (unsigned long)(a / (uint32_t)d), places,
		 (unsigned long)(a % (uint32_t)d));
}

int bl_kestrel_mda(const bl_kestrel_t *k, char *out, size_t n)
{
	char f[20][16];
	memset(f, 0, sizeof(f));
	if (k->have[KD_PRESS]) {
		int32_t p = k->v[KD_PRESS];	// 0.1 hPa
		fixed(f[0], sizeof(f[0]), true, (p * 2953 + 500) / 1000, 3);	// inHg x 1000
		fixed(f[2], sizeof(f[2]), true, p, 4);	// bar: 0.1 hPa is 0.0001 bar
	}
	strcpy(f[1], "I");
	strcpy(f[3], "B");
	fixed(f[4], sizeof(f[4]), k->have[KD_TEMP], k->v[KD_TEMP], 2);
	strcpy(f[5], "C");
	strcpy(f[7], "C");	// water temperature: none
	fixed(f[8], sizeof(f[8]), k->have[KD_RH], k->v[KD_RH], 2);
	fixed(f[10], sizeof(f[10]), k->have[KD_DEW], k->v[KD_DEW], 2);
	strcpy(f[11], "C");
	strcpy(f[13], "T");
	strcpy(f[15], "M");
	strcpy(f[17], "N");
	strcpy(f[19], "M");	// no wind on a D3
	char body[200];
	int p = snprintf(body, sizeof(body), "WIMDA");
	for (int i = 0; i < 20; i++)
		p += snprintf(body + p, sizeof(body) - (size_t)p, ",%s", f[i]);
	uint8_t cs = 0;
	for (int i = 0; body[i]; i++)
		cs ^= (uint8_t)body[i];
	return snprintf(out, n, "$%s*%02X\r\n", body, cs);
}

// ---- FX chronographs -----------------------------------------------------------------------------------------------
const char *const bl_fx_name[5] = { "", "FX Pocket V2", "FX Pocket D1", "FX Pocket", "FX Pocket Pro" };

bool bl_fx_adv(const uint8_t *mfr, size_t n, bl_fx_adv_t *out)
{
	if (n < 2 || mfr[0] != 0x59 || mfr[1] != 0x00)
		return false;	// company 0x0059
	const uint8_t *b = mfr + 2;
	n -= 2;
	if (n < 15 || b[0] != 0x30)
		return false;
	static const uint8_t fam[3] = { 0x57, 0x65, 0xfd };
	if (memcmp(b + 6, fam, 3) != 0)
		return false;
	out->model = b[9] == 0xce ? FX_V2 : b[9] == 0xcd ? FX_D1 : FX_POCKET;
	snprintf(out->fw, sizeof(out->fw), "%u.%u", (unsigned)(b[2] | b[3] << 8), b[4]);
	out->battery = b[10];
	out->counter = (uint16_t)(b[11] << 8 | b[12]);
	out->fps = (uint16_t)(b[13] << 8 | b[14]);
	return true;
}

static bool blank(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

// "fps,angle,bc,drag" (more fields after these are left)
bool bl_fx_pro(const uint8_t *d, size_t n, bl_fx_shot_t *out)
{
	char t[64];
	while (n && d[n - 1] == 0)
		n--;
	if (n == 0 || n >= sizeof(t))
		return false;
	for (size_t i = 0; i < n; i++) {
		if (d[i] > 126 || (d[i] < 32 && !blank((char)d[i])))
			return false;
		t[i] = (char)d[i];
	}
	t[n] = 0;
	char *p = t, *e;
	double v[3];
	for (int i = 0; i < 3; i++) {
		while (blank(*p))
			p++;
		v[i] = strtod(p, &e);
		if (e == p)
			return false;
		while (blank(*e))
			e++;
		if (*e != ',')
			return false;
		p = e + 1;
	}
	while (blank(*p))
		p++;
	long dm = strtol(p, &e, 10);
	if (e == p)
		return false;
	while (blank(*e))
		e++;
	if (*e && *e != ',')
		return false;
	if (!isfinite(v[0]) || v[0] <= 0 || v[0] > 10000 || !isfinite(v[1]) || !isfinite(v[2]) || v[2] < 0)
		return false;
	out->fps = (float)v[0];
	out->angle = (float)v[1];
	out->bc = (float)v[2];
	static const char *const drag[5] = { "", "G1", "G7", "RA4", "GA" };
	snprintf(out->drag, sizeof(out->drag), "%s", dm >= 0 && dm <= 4 ? drag[dm] : "");
	return true;
}

void bl_fx_pro_uuid(bool shot_char, bl_uuid_t *u)
{
	bl_uuid_parse(shot_char ? "5445883a-3cab-42e5-b625-ca4e243f5a2d" : "5445883a-3cab-42e5-b625-ca4e243f5a2c", u);
}

bool bl_fx_count(bl_fx_counter_t *c, uint16_t counter, int *missed)
{
	*missed = 0;
	bool had = c->have;
	uint16_t prev = c->last;
	c->have = true;
	c->last = counter;
	if (!had)
		return false;
	uint16_t step = (uint16_t)(counter - prev);
	if (step > 0 && step <= 1000) {
		*missed = step - 1;
		return true;
	}
	return false;
}

// ---- A shot string -------------------------------------------------------------------------------------------------
bool bl_stats(const bl_shot_t *s, int n, bl_stats_t *out)
{
	memset(out, 0, sizeof(*out));
	double sum = 0;
	int lo = 0, hi = 0, k = 0;
	for (int i = 0; i < n; i++) {
		if (s[i].dropped)
			continue;
		int v = s[i].fps10;
		if (k == 0 || v < lo)
			lo = v;
		if (k == 0 || v > hi)
			hi = v;
		sum += v;
		k++;
	}
	if (!k)
		return false;
	double avg = sum / k;
	out->n = k;
	out->avg10 = (int32_t)lround(avg);
	out->lo10 = lo;
	out->hi10 = hi;
	out->es10 = hi - lo;
	if (k > 1) {
		double ss = 0;
		for (int i = 0; i < n; i++)
			if (!s[i].dropped)
				ss += (s[i].fps10 - avg) * (s[i].fps10 - avg);
		out->sd10 = (int32_t)lround(sqrt(ss / (k - 1)));
		out->sd = true;
	}
	return true;
}

// ---- The rangefinder explorer ----------------------------------------------------------------------------------------
const char *const rfx_enc_name[RE_N] = { "u8", "i8", "u16le", "i16le", "u16be", "i16be", "u24le", "i24le", "u24be",
					"i24be", "u32le", "i32le", "u32be", "i32be", "bcd16", "bcd24", "bcd32", "f32le",
					"f32be", "f64le", "f64be", "text" };
static const double pow10t[6] = { 1, 10, 100, 1000, 10000, 100000 };

double rfx_tolerance(int decimals)
{
	return 0.5 * pow(10, -decimals) + 0.05;	// half the shown last digit and a little: it may round otherwise
}

typedef struct {
	uint8_t label;
	double want, tol;
	uint8_t scales[4];	// indices into pow10t
	uint8_t nscales;
} target_t;

// What a number may be sent as: a distance in the unit shown or the other; an angle in degrees (or + 90, or
// without its sign), its cosine or radians
static int targets(int kind, double value, double tol, bool yards, target_t *t)
{
	if (kind == RK_RANGE || kind == RK_LEVEL) {
		double k = yards ? YARD : 1 / YARD;
		t[0] = (target_t){ yards ? RL_YD : RL_M, value, tol, { 0, 1, 2, 3 }, 4 };
		t[1] = (target_t){ yards ? RL_M : RL_YD, value * k, tol * k, { 0, 1, 2, 3 }, 4 };
		return 2;
	}
	double rad = value * M_PI / 180, tr = tol * M_PI / 180;
	t[0] = (target_t){ RL_DEG, value, tol, { 0, 1, 2, 3 }, 4 };
	t[1] = (target_t){ RL_DEG90, value + 90, tol, { 0, 1, 2, 3 }, 4 };
	t[2] = (target_t){ RL_ABSDEG, fabs(value), tol, { 0, 1, 2, 3 }, 4 };
	t[3] = (target_t){ RL_COS, cos(rad), fabs(sin(rad)) * tr + 2e-5, { 0, 3, 4, 5 }, 4 };
	t[4] = (target_t){ RL_RAD, rad, tr, { 0, 3, 4 }, 3 };
	return 5;
}

// The integers at d[at]: 8 to 32 bits, both byte orders, signed and not; then packed BCD of 2 to 4 bytes
static int ints_at(const uint8_t *d, size_t n, size_t at, uint8_t *enc, int64_t *raw)
{
	int k = 0;
	for (int w = 1; w <= 4; w++) {
		if (at + (size_t)w > n)
			break;
		uint32_t le = 0, be = 0;
		for (int i = 0; i < w; i++) {
			le |= (uint32_t)d[at + i] << (8 * i);
			be = be << 8 | d[at + i];
		}
		uint32_t sign = 1u << (8 * w - 1);
		uint64_t span = 1ull << (8 * w);
		static const uint8_t ule[5] = { 0, RE_U8, RE_U16LE, RE_U24LE, RE_U32LE };
		static const uint8_t ube[5] = { 0, RE_U8, RE_U16BE, RE_U24BE, RE_U32BE };
		enc[k] = ule[w];
		raw[k++] = le;
		enc[k] = (uint8_t)(ule[w] + 1);
		raw[k++] = (le & sign) ? (int64_t)le - (int64_t)span : (int64_t)le;
		if (w > 1) {
			enc[k] = ube[w];
			raw[k++] = be;
			enc[k] = (uint8_t)(ube[w] + 1);
			raw[k++] = (be & sign) ? (int64_t)be - (int64_t)span : (int64_t)be;
		}
	}
	int64_t digits = 0;
	for (int w = 1; w <= 4 && at + (size_t)w <= n; w++) {
		uint8_t x = d[at + (size_t)w - 1];
		if (x >> 4 > 9 || (x & 15) > 9)
			break;
		digits = digits * 100 + (x >> 4) * 10 + (x & 15);
		if (w >= 2) {
			enc[k] = (uint8_t)(RE_BCD16 + w - 2);
			raw[k++] = digits;
		}
	}
	return k;
}

static int floats_at(const uint8_t *d, size_t n, size_t at, uint8_t *enc, double *v)
{
	int k = 0;
	for (int w = 4; w <= 8; w += 4) {
		if (at + (size_t)w > n)
			break;
		for (int big = 0; big < 2; big++) {
			uint8_t b[8];
			for (int i = 0; i < w; i++)
				b[i] = d[at + (size_t)(big ? w - 1 - i : i)];	// little endian in b
			double x;
			if (w == 4) {
				float f;
				memcpy(&f, b, 4);
				x = f;
			} else {
				memcpy(&x, b, 8);
			}
			if (isfinite(x) && fabs(x) < 1e7) {
				enc[k] = (uint8_t)(w == 4 ? RE_F32LE + big : RE_F64LE + big);
				v[k++] = x;
			}
		}
	}
	return k;
}

// The numbers in text ("[-+]?digits(.digits)?", the bytes read as Latin-1): their values, up to max
static int text_numbers(const uint8_t *d, size_t n, double *v, int max)
{
	int k = 0;
	size_t i = 0;
	while (i < n && k < max) {
		size_t s = i;
		if ((d[i] == '-' || d[i] == '+') && i + 1 < n && isdigit(d[i + 1]))
			i++;
		else if (!isdigit(d[i])) {
			i++;
			continue;
		}
		char t[32];
		size_t m = 0;
		while (i < n && isdigit(d[i]))
			i++;
		if (i + 1 < n && d[i] == '.' && isdigit(d[i + 1])) {
			i++;
			while (i < n && isdigit(d[i]))
				i++;
		}
		for (size_t j = s; j < i && m < sizeof(t) - 1; j++)
			t[m++] = (char)d[j];
		t[m] = 0;
		v[k++] = strtod(t, NULL);
	}
	return k;
}

static int add_key(rfx_key_t *out, int k, int max, rfx_key_t key)
{
	for (int i = 0; i < k; i++)
		if (memcmp(&out[i], &key, sizeof(key)) == 0)
			return k;
	if (k < max)
		out[k++] = key;
	return k;
}

int rfx_hits(const uint8_t *d, size_t n, uint8_t src, int kind, double value, double tol, bool yards, rfx_key_t *out,
	    int max)
{
	target_t ts[5];
	int nt = targets(kind, value, tol, yards, ts), k = 0;
	for (size_t at = 0; at < n; at++) {
		uint8_t enc[24];
		int64_t raw[24];
		int ni = ints_at(d, n, at, enc, raw);
		for (int i = 0; i < ni; i++) {
			if (raw[i] == 0)
				continue;
			for (int t = 0; t < nt; t++)
				for (int s = 0; s < ts[t].nscales; s++) {
					uint8_t sc = ts[t].scales[s];
					if (sc == 0 && (ts[t].label == RL_COS || ts[t].label == RL_RAD))
						continue;	// whole numbers: no cosine or radians
					if (fabs((double)raw[i] / pow10t[sc] - ts[t].want) <= ts[t].tol)
						k = add_key(out, k, max, (rfx_key_t){ src, enc[i], ts[t].label, sc,
										   (int16_t)at });
				}
		}
		double fv[4];
		int nf = floats_at(d, n, at, enc, fv);
		for (int i = 0; i < nf; i++)
			for (int t = 0; t < nt; t++)
				if (fv[i] != 0 && fabs(fv[i] - ts[t].want) <= ts[t].tol)
					k = add_key(out, k, max, (rfx_key_t){ src, enc[i], ts[t].label, 0, (int16_t)at });
	}
	double tv[16];
	int nn = text_numbers(d, n, tv, 16);
	for (int i = 0; i < nn; i++)
		for (int t = 0; t < nt; t++)
			for (uint8_t sc = 0; sc < 3; sc++)
				if (tv[i] != 0 && fabs(tv[i] / pow10t[sc] - ts[t].want) <= ts[t].tol)
					k = add_key(out, k, max, (rfx_key_t){ src, RE_ASCII, ts[t].label, sc, (int16_t)i });
	return k;
}

void rfx_init(rfx_explorer_t *x, bool yards)
{
	memset(x, 0, sizeof(*x));
	x->yards = yards;
}

void rfx_payload(rfx_explorer_t *x, uint8_t src, const uint8_t *d, size_t n)
{
	int slot;
	if (x->npend < RF_PEND) {
		slot = (x->pend_head + x->npend) % RF_PEND;
		x->npend++;
	} else {	// full: the oldest goes
		slot = x->pend_head;
		x->pend_head = (x->pend_head + 1) % RF_PEND;
	}
	x->pend[slot].src = src;
	x->pend[slot].n = (uint8_t)(n < RF_PAYLOAD ? n : RF_PAYLOAD);
	memcpy(x->pend[slot].d, d, x->pend[slot].n);
	x->seen++;
}

// A number as typed, and its decimals ("412.5", "-8", "1,5"): false when it isn't one
static bool typed_number(const char *s, double *v, int *decimals)
{
	char t[24];
	size_t m = 0;
	while (*s == ' ')
		s++;
	for (; *s && *s != ' ' && m < sizeof(t) - 1; s++)
		t[m++] = *s == ',' ? '.' : *s;
	t[m] = 0;
	if (!m)
		return false;
	char *e;
	*v = strtod(t, &e);
	if (e == t || *e)
		return false;
	const char *dot = strchr(t, '.');
	*decimals = dot ? (int)strlen(dot + 1) : 0;
	return isfinite(*v);
}

static bool key_in(const rfx_key_t *set, int n, const rfx_key_t *k)
{
	for (int i = 0; i < n; i++)
		if (memcmp(&set[i], k, sizeof(*k)) == 0)
			return true;
	return false;
}

bool rfx_mark(rfx_explorer_t *x, const char *range, const char *angle, int found[RK_N])
{
	double r, a = 0;
	int rd, ad = 0;
	if (!typed_number(range, &r, &rd) || r <= 0)
		return false;
	bool have_a = angle && typed_number(angle, &a, &ad);
	double want[RK_N], tol[RK_N];
	bool use[RK_N] = { true, have_a, have_a };
	want[RK_RANGE] = r;
	tol[RK_RANGE] = rfx_tolerance(rd);
	want[RK_ANGLE] = a;
	tol[RK_ANGLE] = rfx_tolerance(ad);
	double ar = a * M_PI / 180;
	want[RK_LEVEL] = r * cos(ar);
	tol[RK_LEVEL] = tol[RK_RANGE] + r * fabs(sin(ar)) * tol[RK_ANGLE] * M_PI / 180;
	if (have_a && fabs(a) < 1)
		use[RK_ANGLE] = use[RK_LEVEL] = false;	// a level target's angle finds nothing
	memcpy(x->prev, x->cand, sizeof(x->prev));
	memcpy(x->nprev, x->ncand, sizeof(x->nprev));
	memcpy(x->nkprev, x->nk, sizeof(x->nkprev));
	x->can_undo = true;
	static rfx_key_t got[RF_CAND * 2];
	for (int kind = 0; kind < RK_N; kind++) {
		found[kind] = -1;
		if (!use[kind])
			continue;
		int ng = 0;
		for (int i = 0; i < x->npend; i++) {
			int s = (x->pend_head + i) % RF_PEND;
			rfx_key_t h[RF_CAND];
			int nh = rfx_hits(x->pend[s].d, x->pend[s].n, x->pend[s].src, kind, want[kind], tol[kind], x->yards,
					 h, RF_CAND);
			for (int j = 0; j < nh; j++)
				ng = add_key(got, ng, RF_CAND * 2, h[j]);
		}
		if (ng > RF_CAND)
			x->full[kind] = true;
		found[kind] = ng;
		if (x->nk[kind] == 0) {
			x->ncand[kind] = ng < RF_CAND ? ng : RF_CAND;
			memcpy(x->cand[kind], got, (size_t)x->ncand[kind] * sizeof(rfx_key_t));
		} else {
			int k = 0;
			for (int i = 0; i < x->ncand[kind]; i++)
				if (key_in(got, ng, &x->cand[kind][i]))
					x->cand[kind][k++] = x->cand[kind][i];
			x->ncand[kind] = k;
		}
		x->nk[kind]++;
	}
	x->marks++;
	x->npend = 0;
	x->pend_head = 0;
	x->seen = 0;
	return true;
}

void rfx_undo(rfx_explorer_t *x)
{
	if (!x->can_undo)
		return;
	memcpy(x->cand, x->prev, sizeof(x->cand));
	memcpy(x->ncand, x->nprev, sizeof(x->ncand));
	memcpy(x->nk, x->nkprev, sizeof(x->nk));
	x->marks--;
	x->can_undo = false;
}

static int enc_class(uint8_t enc)
{
	if (enc == RE_ASCII)
		return 3;
	if (enc >= RE_BCD16 && enc <= RE_BCD32)
		return 4;
	if (enc >= RE_F32LE)
		return 2;
	return (enc - RE_U8) % 2;	// u 0, i 1
}

static int key_cmp(const void *pa, const void *pb)
{
	const rfx_key_t *a = pa, *b = pb;
	int d = enc_class(a->enc) - enc_class(b->enc);
	if (d)
		return d;
	if (a->src != b->src)
		return a->src - b->src;
	if (a->at != b->at)
		return a->at - b->at;
	if (a->label != b->label)
		return a->label - b->label;
	if (a->enc != b->enc)
		return a->enc - b->enc;
	return a->scale - b->scale;
}

int rfx_best(const rfx_explorer_t *x, int kind, rfx_key_t *out, int max)
{
	int n = x->ncand[kind] < max ? x->ncand[kind] : max;
	rfx_key_t all[RF_CAND];
	memcpy(all, x->cand[kind], (size_t)x->ncand[kind] * sizeof(rfx_key_t));
	qsort(all, (size_t)x->ncand[kind], sizeof(rfx_key_t), key_cmp);
	memcpy(out, all, (size_t)n * sizeof(rfx_key_t));
	return n;
}

void rfx_describe(const rfx_key_t *k, char *out, size_t n)
{
	static const char *const what[RL_N] = { "meters", "yards", "degrees", "degrees + 90", "degrees, no sign",
						"its cosine", "radians" };
	unsigned long s = (unsigned long)pow10t[k->scale];
	if (k->enc == RE_ASCII && k->scale)
		snprintf(out, n, "%s as text in 1/%lu", what[k->label], s);
	else if (k->enc == RE_ASCII)
		snprintf(out, n, "%s as text", what[k->label]);
	else if (k->scale && k->enc < RE_F32LE)
		snprintf(out, n, "%s in 1/%lu, %s", what[k->label], s, rfx_enc_name[k->enc]);
	else
		snprintf(out, n, "%s, %s", what[k->label], rfx_enc_name[k->enc]);
}

bool rfx_decode(const rfx_key_t *k, const uint8_t *d, size_t n, double *out)
{
	if (k->enc == RE_ASCII) {
		double v[16];
		int nn = text_numbers(d, n, v, 16);
		if (k->at >= nn)
			return false;
		*out = v[k->at] / pow10t[k->scale];
		return true;
	}
	if (k->at < 0 || (size_t)k->at >= n)
		return false;
	if (k->enc >= RE_F32LE) {
		uint8_t enc[4];
		double v[4];
		int nf = floats_at(d, n, (size_t)k->at, enc, v);
		for (int i = 0; i < nf; i++)
			if (enc[i] == k->enc) {
				*out = v[i];
				return true;
			}
		return false;
	}
	uint8_t enc[24];
	int64_t raw[24];
	int ni = ints_at(d, n, (size_t)k->at, enc, raw);
	for (int i = 0; i < ni; i++)
		if (enc[i] == k->enc) {
			*out = (double)raw[i] / pow10t[k->scale];
			return true;
		}
	return false;
}

double rfx_meters(const rfx_key_t *k, double v)
{
	return k->label == RL_YD ? v * YARD : v;
}

double rfx_degrees(const rfx_key_t *k, double v)
{
	switch (k->label) {
	case RL_DEG90:
		return v - 90;
	case RL_COS:
		return acos(v < -1 ? -1 : v > 1 ? 1 : v) * 180 / M_PI;
	case RL_RAD:
		return v * 180 / M_PI;
	default:
		return v;
	}
}
