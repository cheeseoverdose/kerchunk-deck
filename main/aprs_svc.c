// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// APRS over the link, the way the DM-32UV's firmware does it on its T-Deck channel: AX.25 UI frames (no FCS: the
// link's CRC and Reed-Solomon cover them) carried as TL_PT_AX25 on the calling level. Messages with numbers, acks and
// three retries; positions into the heard list and the heard map; weather reports into the ballistics weather.
#include "app.h"
#include "aprs/ax25.h"
#include "aprs/aprs_fmt.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define TOCALL "APZTDK"		// APZ: experimental software
static EXT_BSS msg_t msgs[MSG_MAX];	// newest first
static int nmsg;
static station_t sta[STA_MAX];	// most recent first
static int nsta;
static uint16_t msgno_next = 1;
static uint32_t beacon_ms;
static bool dirty_msgs;

int msg_count(void) { return nmsg; }
const msg_t *msg_at(int i) { return i >= 0 && i < nmsg ? &msgs[i] : NULL; }
int sta_count(void) { return nsta; }
const station_t *sta_at(int i) { return i >= 0 && i < nsta ? &sta[i] : NULL; }

int msg_unread(void)
{
	int n = 0;
	for (int i = 0; i < nmsg; i++)
		n += (msgs[i].flags & MSG_IN) && !(msgs[i].flags & MSG_READ);
	return n;
}

void msg_mark_read(const char *peer)
{
	app_lock();
	for (int i = 0; i < nmsg; i++)
		if ((msgs[i].flags & MSG_IN) && tl_call_equal(msgs[i].peer, peer) && !(msgs[i].flags & MSG_READ)) {
			msgs[i].flags |= MSG_READ;
			dirty_msgs = true;
		}
	app_unlock();
}

static void store_path(char *p, size_t n)
{
	const char *root = hw_sd_ok() ? hw_sd_root() : hw_flash_root();
	snprintf(p, n, "%s/tdeck_msgs.bin", root ? root : ".");
}

static void msgs_save(void)
{
	char p[64];
	store_path(p, sizeof(p));
	FILE *f = fopen(p, "wb");
	if (!f)
		return;
	fwrite(&msgno_next, sizeof(msgno_next), 1, f);
	fwrite(&nmsg, sizeof(nmsg), 1, f);
	fwrite(msgs, sizeof(msg_t), (size_t)nmsg, f);
	fclose(f);
}

static void msgs_load(void)
{
	char p[64];
	store_path(p, sizeof(p));
	FILE *f = fopen(p, "rb");
	if (!f)
		return;
	int n = 0;
	if (fread(&msgno_next, sizeof(msgno_next), 1, f) == 1 && fread(&n, sizeof(n), 1, f) == 1 && n >= 0 && n <= MSG_MAX)
		nmsg = (int)fread(msgs, sizeof(msg_t), (size_t)n, f);
	fclose(f);
	for (int i = 0; i < nmsg; i++)
		msgs[i].ms = 0;
}

void msg_delete_all(void)
{
	app_lock();
	nmsg = 0;
	dirty_msgs = true;
	app_unlock();
}

static msg_t *msg_new(void)
{
	if (nmsg < MSG_MAX)
		nmsg++;
	memmove(&msgs[1], &msgs[0], sizeof(msg_t) * (size_t)(nmsg - 1));
	memset(&msgs[0], 0, sizeof(msg_t));
	msgs[0].time = app_time();
	msgs[0].ms = hw_ms();
	dirty_msgs = true;
	return &msgs[0];
}

static void send_info(const char *info, size_t n)
{
	char me[TL_CALL_LEN];
	app_mycall(me);
	if (!me[0])
		return;
	ax25_frame_t f;
	memset(&f, 0, sizeof(f));
	ax25_addr_parse(TOCALL, strlen(TOCALL), &f.dst);
	ax25_addr_parse(me, strlen(me), &f.src);
	f.control = 0x03;
	f.pid = 0xF0;
	f.info = (const uint8_t *)info;
	f.info_len = (uint16_t)n;
	uint8_t buf[300];
	size_t len = ax25_encode(&f, buf, sizeof(buf));
	if (len)
		radio_send(TL_CALL_ALL, TL_PT_AX25, buf, (uint32_t)len, false);
}

static void tx_message(msg_t *m)
{
	char info[120];
	size_t n = aprs_build_message(m->peer, m->text, m->msgno, info, sizeof(info));
	if (n)
		send_info(info, n);
	m->tries++;
	m->flags |= MSG_SENT;
	m->next_ms = hw_ms() + (30000u << (m->tries - 1));	// again after 30, 60, 120 s
}

bool msg_send(const char *to, const char *text)
{
	if (!S.call[0] || !to[0] || !text[0])
		return false;
	app_lock();
	msg_t *m = msg_new();
	snprintf(m->peer, sizeof(m->peer), "%s", to);
	for (char *p = m->peer; *p; p++)
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 32);
	snprintf(m->text, sizeof(m->text), "%s", text);
	snprintf(m->msgno, sizeof(m->msgno), "%u", msgno_next);
	msgno_next = (uint16_t)(msgno_next % 99999 + 1);
	m->flags = MSG_READ;
	tx_message(m);
	app_unlock();
	return true;
}

static void send_ack(const char *to, const char *msgno)
{
	char info[40];
	size_t n = aprs_build_ack(to, msgno, false, info, sizeof(info));
	if (n)
		send_info(info, n);
}

// ---- Stations -----------------------------------------------------------------------------------------------------
static station_t *sta_get(const char *call)
{
	for (int i = 0; i < nsta; i++)
		if (tl_call_equal(sta[i].call, call)) {
			station_t keep = sta[i];
			memmove(&sta[1], &sta[0], sizeof(station_t) * (size_t)i);
			sta[0] = keep;
			return &sta[0];
		}
	if (nsta < STA_MAX)
		nsta++;
	memmove(&sta[1], &sta[0], sizeof(station_t) * (size_t)(nsta - 1));
	memset(&sta[0], 0, sizeof(station_t));
	snprintf(sta[0].call, sizeof(sta[0].call), "%s", call);
	return &sta[0];
}

// ---- From the link ------------------------------------------------------------------------------------------------
void aprs_on_deliver(const char *src, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len,
		     uint8_t level, int rssi)
{
	(void)dst;
	(void)level;
	app_lock();
	const tl_peer_t *peer = tl_link_peer(&LINK, src);
	if (ptype != TL_PT_AX25) {
		app_unlock();
		return;	// files and mail: not yet
	}
	ax25_frame_t f;
	aprs_parsed_t p;
	if (!ax25_decode(data, len, &f) || !aprs_parse(&f.dst, f.info, f.info_len, &p)) {
		app_unlock();
		return;
	}
	char from[TL_CALL_LEN];
	ax25_addr_format(&f.src, false, from);
	station_t *s = sta_get(from);
	s->ms = hw_ms();
	s->time = app_time();
	s->rssi = (int16_t)rssi;
	s->top = peer ? peer->top : TL_L_SHARED;
	char me[TL_CALL_LEN];
	app_mycall(me);

	if (p.has_pos) {
		s->pos = true;
		s->lat = p.pos.lat;
		s->lon = p.pos.lon;
		s->course = p.pos.course;
		s->speed_kmh = p.pos.speed_kn == APRS_SPEED_NONE ? 0 : (uint16_t)(p.pos.speed_kn * 1852u / 1000u);
		s->sym[0] = p.pos.sym_table;
		s->sym[1] = p.pos.sym_code;
		uint16_t crs = p.pos.course == APRS_COURSE_NONE ? NAV_COURSE_NONE : (uint16_t)(p.pos.course % 360);
		navigate_aprs_heard(from, p.pos.lat, p.pos.lon, crs, true, hw_ms());
	}
	if (p.type == APRS_T_POSITION || p.type == APRS_T_STATUS || p.type == APRS_T_MICE) {
		if (p.text && p.text_len) {
			size_t n = p.text_len < sizeof(s->comment) - 1 ? p.text_len : sizeof(s->comment) - 1;
			memcpy(s->comment, p.text, n);
			s->comment[n] = 0;
		}
	}
	if (p.type == APRS_T_WEATHER || p.type == APRS_T_POSITION) {
		aprs_wx_report_t w;
		if (aprs_parse_weather(&p, &w) && (w.temp_c10 != INT16_MIN || w.baro_hpa10)) {
			s->wx = true;
			s->temp_c10 = w.temp_c10;
			s->rh10 = w.rh10;
			s->baro_hpa10 = w.baro_hpa10;
			weather_report_t r;
			memset(&r, 0, sizeof(r));
			snprintf(r.call, sizeof(r.call), "%s", from);
			r.pos = p.has_pos || s->pos;
			r.lat = p.has_pos ? p.pos.lat : s->lat;
			r.lon = p.has_pos ? p.pos.lon : s->lon;
			r.alt_m = p.has_pos && p.pos.alt_m != APRS_ALT_NONE ? p.pos.alt_m : WEATHER_ALT_NONE;
			r.temp_c10 = w.temp_c10;
			r.rh10 = w.rh10;
			r.baro_hpa10 = w.baro_hpa10;
			r.wind_from = w.wind_from == APRS_COURSE_NONE ? WEATHER_U16_NONE : w.wind_from;
			r.wind_dms = w.wind_mph == APRS_SPEED_NONE ? WEATHER_U16_NONE : (uint16_t)(w.wind_mph * 4470u / 1000u);
			weather_aprs(&r, hw_ms());
		}
	}
	if (p.type == APRS_T_MESSAGE && me[0] && tl_call_equal(p.addressee, me)) {
		if (p.ack || p.rej) {
			for (int i = 0; i < nmsg; i++) {
				msg_t *m = &msgs[i];
				if (!(m->flags & MSG_IN) && tl_call_equal(m->peer, from) && strcmp(m->msgno, p.msgno) == 0) {
					m->flags |= p.ack ? MSG_ACKED : (MSG_REJ | MSG_FAILED);
					m->next_ms = 0;
					dirty_msgs = true;
					break;
				}
			}
		} else {
			// a duplicate (our ack was lost): ack again, store once
			bool dup = false;
			for (int i = 0; i < nmsg && i < 30; i++)
				if ((msgs[i].flags & MSG_IN) && tl_call_equal(msgs[i].peer, from) && p.msgno[0] &&
				    strcmp(msgs[i].msgno, p.msgno) == 0)
					dup = true;
			if (!dup) {
				msg_t *m = msg_new();
				snprintf(m->peer, sizeof(m->peer), "%s", from);
				size_t n = p.text_len < MSG_TEXT ? p.text_len : MSG_TEXT;
				memcpy(m->text, p.text, n);
				m->text[n] = 0;
				snprintf(m->msgno, sizeof(m->msgno), "%s", p.msgno);
				m->flags = MSG_IN;
				if (S.beep_msg)
					hw_beep(1200, 120);
			}
			if (p.msgno[0])
				send_ack(from, p.msgno);
		}
	}
	app_unlock();
	ui_dirty_from_task();
}

void aprs_on_status(int handle, int state, uint32_t done, uint32_t total, uint8_t level)
{
	(void)handle; (void)state; (void)done; (void)total; (void)level;
}

// ---- Position beacons ---------------------------------------------------------------------------------------------
void aprs_beacon_now(void)
{
	nav_view_t v;
	app_lock();
	navigate_view(&v);
	app_unlock();
	if (!v.fix) {
		return;
	}
	aprs_report_t r;
	memset(&r, 0, sizeof(r));
	r.pos.lat = v.pos.lat;
	r.pos.lon = v.pos.lon;
	r.pos.course = v.pos.course == NAV_COURSE_NONE ? APRS_COURSE_NONE : (uint16_t)(v.pos.course ? v.pos.course : 360);
	r.pos.speed_kn = v.pos.speed_kmh == NAV_SPEED_NONE ? APRS_SPEED_NONE : (uint16_t)(v.pos.speed_kmh * 1000u / 1852u);
	r.pos.alt_m = v.pos.alt_m == NAV_ALT_NONE ? APRS_ALT_NONE : v.pos.alt_m;
	r.pos.sym_table = '/';
	r.pos.sym_code = '[';	// a person walking
	r.compressed = true;
	r.messaging = true;
	r.comment = S.beacon_text;
	char info[120];
	size_t n = aprs_build_position(&r, info, sizeof(info));
	if (n)
		send_info(info, n);
	beacon_ms = hw_ms();
}

void aprs_start(void)
{
	nmsg = 0;
	nsta = 0;
	msgs_load();
	beacon_ms = hw_ms();
}

void aprs_poll(void)
{
	uint32_t now = hw_ms();
	app_lock();
	for (int i = 0; i < nmsg && i < 40; i++) {
		msg_t *m = &msgs[i];
		if ((m->flags & (MSG_IN | MSG_ACKED | MSG_FAILED)) || !m->next_ms || (int32_t)(now - m->next_ms) < 0)
			continue;
		if (m->tries >= 4) {	// the first try and three more, as the DM-32UV
			m->flags |= MSG_FAILED;
			m->next_ms = 0;
			dirty_msgs = true;
		} else {
			tx_message(m);
		}
	}
	bool save = dirty_msgs;
	dirty_msgs = false;
	app_unlock();
	if (save)
		msgs_save();
	if (S.beacon_min && now - beacon_ms > S.beacon_min * 60000u)
		aprs_beacon_now();
}
