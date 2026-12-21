// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Draws the T-Beam 1W's screens on a computer, with a walk from a fake GPS and a few stations and messages heard, by
// pressing its two buttons: host/build/tbeam-shots/*.ppm (make -C host tbeam-shots turns them into PNGs). Each OLED
// pixel is drawn 4 x 4, lit pixels a pale blue, as the panel looks.
#include "app.h"
#include "tb_ui.h"
#include "tb_settings.h"
#include "aprs/ax25.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

extern uint32_t sim_ms;
extern int sim_pa_c10;
void sim_key(int k);
void sim_gps(const char *line);
bool tnb_glue_init(void);

static void nmea(const char *body)
{
	unsigned cs = 0;
	for (const char *p = body; *p; p++)
		cs ^= (unsigned char)*p;
	char line[128];
	snprintf(line, sizeof(line), "$%s*%02X\r\n", body, cs);
	sim_gps(line);
}

static void fix(double lat, double lon, int t, double alt, double kn, double course)
{
	char b[120], la[16], lo[16];
	double alat = lat < 0 ? -lat : lat, alon = lon;
	snprintf(la, sizeof(la), "%02d%07.4f", (int)alat, (alat - (int)alat) * 60);
	snprintf(lo, sizeof(lo), "%03d%07.4f", (int)alon, (alon - (int)alon) * 60);
	int hh = 2 + t / 3600, mm = (10 + t / 60) % 60, ss = t % 60;
	snprintf(b, sizeof(b), "GNGGA,%02d%02d%02d.00,%s,S,%s,E,1,09,0.9,%.1f,M,0.0,M,,", hh, mm, ss, la, lo, alt);
	nmea(b);
	snprintf(b, sizeof(b), "GNRMC,%02d%02d%02d.00,A,%s,S,%s,E,%.1f,%.1f,211226,,,A", hh, mm, ss, la, lo, kn, course);
	nmea(b);
	gps_poll();
	navigate_poll(hw_ms());
}

static void heard(const char *from, const char *info, int rssi, uint8_t top)
{
	tl_hdr_t h = { .kind = TL_K_UI, .level = TL_L_SHARED, .top = top, .nblk = 1, .blen = 100, .burst = 3 };
	snprintf(h.src, sizeof(h.src), "%s", from);
	snprintf(h.dst, sizeof(h.dst), "%s", TL_CALL_ALL);
	uint8_t hb[TL_HDR_LEN];
	tl_hdr_encode(&h, hb);
	tl_rxplan_t plan;
	tl_link_rx_header(&LINK, hb, NULL, rssi, hw_ms(), &plan);
	ax25_frame_t f;
	memset(&f, 0, sizeof(f));
	ax25_addr_parse("APZTDK", 6, &f.dst);
	ax25_addr_parse(from, strlen(from), &f.src);
	f.control = 3;
	f.pid = 0xF0;
	f.info = (const uint8_t *)info;
	f.info_len = (uint16_t)strlen(info);
	uint8_t buf[300];
	size_t n = ax25_encode(&f, buf, sizeof(buf));
	aprs_on_deliver(from, TL_CALL_ALL, TL_PT_AX25, buf, (uint32_t)n, TL_L_SHARED, rssi);
	tl_link_rx_end(&LINK, hw_ms());
}

static int shots;
static bool keep_toast;
static void shot(const char *name)
{
	if (!keep_toast)
		sim_ms += 2600;	// a toast from the last press has gone, as it would have on the radio
	keep_toast = false;
	tb_wake();
	tb_dirty();
	tb_ui_run_once();
	char p[160];
	snprintf(p, sizeof(p), "build/tbeam-shots/%02d_%s.ppm", ++shots, name);
	FILE *f = fopen(p, "wb");
	const int S4 = 4, W = OLED_W * S4, H = OLED_H * S4;
	fprintf(f, "P6\n%d %d\n255\n", W, H);
	const uint8_t *fb = hw_oled_fb();
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			bool lit = fb[(y / S4) * OLED_W + x / S4];
			bool gap = (x % S4) == S4 - 1 || (y % S4) == S4 - 1;
			unsigned char c[3];
			if (lit && !gap) { c[0] = 205; c[1] = 232; c[2] = 255; }
			else if (lit) { c[0] = 90; c[1] = 110; c[2] = 130; }
			else { c[0] = 10; c[1] = 12; c[2] = 16; }
			fwrite(c, 1, 3, f);
		}
	fclose(f);
	printf("shot %s\n", p);
}

static void press(const int *k, int n)
{
	for (int i = 0; i < n; i++) {
		sim_key(k[i]);
		tb_ui_run_once();
	}
}
#define KEYS(...) press((int[]){ __VA_ARGS__ }, (int)(sizeof((int[]){ __VA_ARGS__ }) / sizeof(int)))

static void splash(void)
{
	o_noclip();
	o_clear();
	o_text_c(&O8, OLED_W / 2, 6, "Kerchunk", C_ON);
	o_text_c(&O5, OLED_W / 2, 26, "for the T-Beam 1W", C_ON);
	o_text_c(&O5, OLED_W / 2, 40, "Starting", C_ON);
	o_text_c(&O5, OLED_W / 2, 55, "v" APP_VERSION, C_ON);
}

int main(void)
{
	mkdir("build", 0755);
	mkdir("build/tbeam-shots", 0755);
	remove("/tmp/tdeck_msgs.bin");
	remove("/tmp/messages.bin");
	hw_init();
	settings_load();
	tb_settings_load();
	tnb_glue_init();
	navigate_init(hw_ms());
	weather_init();
	app_wx_sources();
	gps_start();
	aprs_start();
	radio_start();

	// the splash, as the firmware draws it at start-up
	splash();
	{
		char p[] = "build/tbeam-shots/00_splash.ppm";
		FILE *f = fopen(p, "wb");
		fprintf(f, "P6\n%d %d\n255\n", OLED_W * 4, OLED_H * 4);
		for (int y = 0; y < OLED_H * 4; y++)
			for (int x = 0; x < OLED_W * 4; x++) {
				bool lit = hw_oled_fb()[(y / 4) * OLED_W + x / 4], gap = x % 4 == 3 || y % 4 == 3;
				unsigned char c[3] = { 10, 12, 16 };
				if (lit) {
					c[0] = gap ? 90 : 205;
					c[1] = gap ? 110 : 232;
					c[2] = gap ? 130 : 255;
				}
				fwrite(c, 1, 3, f);
			}
		fclose(f);
	}

	tb_screens_start();
	tb_screens_poll();
	shot("home_no_call");

	// set the callsign with the buttons: Menu > Radio > Callsign, Z L 0 T S T, OK
	KEYS(K_OK);			// Home: the menu
	shot("menu");
	for (int i = 0; i < 6; i++)
		KEYS(K_NEXT);		// down to Radio
	KEYS(K_OK);
	shot("radio");
	KEYS(K_NEXT, K_OK);		// Callsign
	// the strip: OK, DEL, A..Z, 0..9; it starts on A (index 2)
	const char *want = "ZL0TST";
	int sel = 2;
	for (const char *c = want; *c; c++) {
		int idx = *c >= 'A' && *c <= 'Z' ? 2 + (*c - 'A') : 2 + 26 + (*c - '0');
		int n = 2 + 36, fwd = (idx - sel + n) % n, back = (sel - idx + n) % n;
		for (int i = 0; i < (fwd <= back ? fwd : back); i++)
			KEYS(fwd <= back ? K_NEXT : K_PREV);
		sel = idx;
		if (c - want == 3)
			shot("callsign_editor");
		KEYS(K_OK);
	}
	// to OK and use it
	{
		int n = 2 + 36, fwd = (0 - sel + n) % n, back = (sel - 0 + n) % n;
		for (int i = 0; i < (fwd <= back ? fwd : back); i++)
			KEYS(fwd <= back ? K_NEXT : K_PREV);
		KEYS(K_OK);
	}
	shot("radio_with_call");
	KEYS(K_NEXT, K_OK);		// SSID: 0 -> 7 on the second digit
	KEYS(K_OK);			// past the tens
	for (int i = 0; i < 7; i++)
		KEYS(K_NEXT);
	shot("ssid_editor");
	KEYS(K_OK);
	KEYS(K_NEXT, K_OK);		// Frequency
	shot("frequency_editor");
	KEYS(K_BACK);			// leave it as it was
	KEYS(K_NEXT, K_OK);		// Power
	shot("power_pick");
	KEYS(K_BACK);
	tb_home();

	// a walk: standing a minute for the lock, then about 15 m a second north-east
	double lat = -39.2000, lon = 175.5600;
	for (int t = 0; t < 240; t++) {
		sim_ms += 1000;
		bool moving = t > 60;
		if (moving) {
			lat += 0.000085;
			lon += 0.00012;
		}
		fix(lat, lon, t, 1150 + t * 0.8, moving ? 29.0 : 0.0, moving ? 48.0 : 0.0);
		if (t == 70)
			navigate_mark_at(-392003000, 1755598000, "CAR");
	}
	navigate_poll(hw_ms());
	navigate_mark_at(-391870000, 1755905000, "HUT");
	navigate_poll(hw_ms());
	navigate_mark_at(-391795000, 1756010000, "SADDLE");
	navigate_poll(hw_ms());
	heard("ZL1DMR-7", "=3911.40S/17535.70E[DM-32UV on the tops", -98, TL_L_SHARED);
	sim_ms += 4000;
	heard("ZL2TDK", "=3912.90S/17533.10E[T-Deck in the valley", -86, TL_L_FSK15K);
	sim_ms += 20000;
	heard("ZL1WX-13", "@201930z3910.50S/17534.50E_090/005g010t059r000p000h65b10132", -104, TL_L_SHARED);
	sim_ms += 3000;
	msg_send("ZL1DMR-7", "On my way");
	sim_ms += 9000;
	heard("ZL1DMR-7", ":ZL0TST-7 :At the hut, all good. Tea is on, see you soon{12", -97, TL_L_SHARED);
	tb_screens_poll();
	keep_toast = true;
	shot("message_came");
	sim_ms += 3000;
	tb_ui_run_once();
	tb_home();
	shot("home");

	KEYS(K_NEXT);			// Map
	shot("map_auto");
	KEYS(K_OK, K_OK, K_OK);		// 100, 200, 500 m across
	keep_toast = true;
	shot("map_500m");
	for (int i = 0; i < 4; i++)
		KEYS(K_OK);		// 1, 2, 5, 10 km
	shot("map_10km");
	for (int i = 0; i < 3; i++)
		KEYS(K_OK);		// 20, 50 km, auto
	KEYS(K_NEXT);			// Pointer: not going anywhere yet
	shot("pointer_trip");
	KEYS(K_OK);			// Go to
	shot("goto");
	KEYS(K_NEXT, K_NEXT, K_OK);	// A waypoint
	shot("waypoints");
	KEYS(K_NEXT);			// the next nearest
	KEYS(K_OK);
	shot("waypoint_actions");
	KEYS(K_OK);			// Go to: back on the Pointer page
	sim_ms += 1000;
	fix(lat, lon, 241, 1340, 29.0, 48.0);
	shot("pointer");
	KEYS(K_PREV);			// back to the Map: the way to it
	shot("map_target");
	KEYS(K_NEXT, K_NEXT);		// Messages
	shot("messages_page");
	KEYS(K_OK);
	shot("messages_list");
	KEYS(K_OK);			// the newest
	shot("message");
	KEYS(K_OK);			// reply
	shot("reply_pick");
	KEYS(K_NEXT, K_NEXT, K_NEXT, K_NEXT, K_NEXT, K_NEXT, K_NEXT, K_NEXT);	// Type a message...
	KEYS(K_OK);
	for (int i = 0; i < 3; i++)
		KEYS(K_NEXT);
	KEYS(K_OK, K_OK);
	shot("text_editor");
	KEYS(K_BACK);
	tb_show_page(4);		// Stations
	shot("stations_page");
	KEYS(K_OK);
	shot("stations_list");
	KEYS(K_OK);
	shot("station_actions");
	KEYS(K_NEXT, K_NEXT, K_OK);	// Details
	shot("station_details");
	tb_home();
	KEYS(K_OK);			// the menu, scrolled to the end
	for (int i = 0; i < 11; i++)
		KEYS(K_NEXT);
	shot("menu_end");
	KEYS(K_PREV, K_PREV, K_PREV, K_PREV, K_PREV, K_PREV);	// Wi-Fi settings
	KEYS(K_OK);
	shot("wifi_on");
	sim_ms += 45000;
	shot("wifi_phone");
	KEYS(K_BACK);			// leave: the Wi-Fi goes off
	KEYS(K_NEXT, K_NEXT, K_OK);	// Screen
	shot("screen_settings");
	KEYS(K_BACK, K_NEXT, K_OK);	// Replies
	shot("replies");
	KEYS(K_BACK, K_NEXT, K_OK);	// Track
	shot("track");
	KEYS(K_NEXT, K_NEXT, K_OK);	// Clear the track: the question
	shot("confirm");
	KEYS(K_BACK, K_BACK, K_NEXT, K_OK);	// Trip computer
	shot("trip");
	KEYS(K_BACK, K_NEXT, K_OK);	// About
	shot("about");
	tb_home();
	sim_pa_c10 = 735;		// the amplifier too hot: HOT in the bar
	shot("too_hot");
	sim_pa_c10 = 312;
	printf("%d screens\n", shots + 1);
	return 0;
}
