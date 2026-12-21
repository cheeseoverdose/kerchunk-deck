// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Draws the T-Deck's screens on a computer, with a walk from a fake GPS, a few stations and messages heard, and the
// test map pack: host/build/shots/*.ppm (make -C host shots turns them into PNGs)
#include "app.h"
#include "bt.h"
#include "ui/ui.h"
#include "tiles.h"
#include "aprs/ax25.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>

extern uint32_t sim_ms;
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

static void fix(double lat, double lon, int t, double alt)
{
	char b[120], la[16], lo[16];
	double alat = lat < 0 ? -lat : lat, alon = lon;
	snprintf(la, sizeof(la), "%02d%07.4f", (int)alat, (alat - (int)alat) * 60);
	snprintf(lo, sizeof(lo), "%03d%07.4f", (int)alon, (alon - (int)alon) * 60);
	int hh = 21 + t / 3600, mm = (30 + t / 60) % 60, ss = t % 60;
	snprintf(b, sizeof(b), "GNGGA,%02d%02d%02d.00,%s,S,%s,E,1,09,0.9,%.1f,M,0.0,M,,", hh, mm, ss, la, lo, alt);
	nmea(b);
	snprintf(b, sizeof(b), "GNRMC,%02d%02d%02d.00,A,%s,S,%s,E,2.1,62.0,201226,,,A", hh, mm, ss, la, lo);
	nmea(b);
	gps_poll();
	navigate_poll(hw_ms());
}

static void heard(const char *from, const char *info, int rssi, uint8_t top)
{
	// the header first, as the radio would hand it over (so the link learns the station's top level)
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

void bt_host_devices(void);
void bt_host_shots(void);
void bt_host_range_take(void);
void bt_host_range_marks(void);
void bt_host_range_use(void);

static void shot(const char *name)
{
	ui_dirty();
	ui_run_once();
	char p[128];
	snprintf(p, sizeof(p), "build/shots/%s.ppm", name);
	FILE *f = fopen(p, "wb");
	fprintf(f, "P6\n%d %d\n255\n", LCD_W, LCD_H);
	const uint16_t *fb = hw_fb();
	for (int i = 0; i < LCD_W * LCD_H; i++) {
		uint16_t c = fb[i];
		unsigned char rgb[3] = { (unsigned char)((c >> 11) << 3), (unsigned char)(((c >> 5) & 63) << 2), (unsigned char)((c & 31) << 3) };
		fwrite(rgb, 1, 3, f);
	}
	fclose(f);
	printf("shot %s\n", name);
}

static void keys(const int *k, int n)
{
	for (int i = 0; i < n; i++)
		sim_key(k[i]);
	ui_run_once();
}

int main(void)
{
	mkdir("build", 0755);
	mkdir("build/shots", 0755);
	remove("/tmp/tdeck_msgs.bin");
	hw_init();
	{	// what an earlier run kept on the card
		char p[160];
		snprintf(p, sizeof(p), "%s/kerchunk_shots.bin", hw_sd_root());
		remove(p);
		snprintf(p, sizeof(p), "%s/chrono_log.csv", hw_sd_root());
		remove(p);
	}
	settings_load();
	snprintf(S.call, sizeof(S.call), "ZL0TST");
	S.ssid = 7;
	gfx_theme(false);
	tnb_glue_init();
	navigate_init(hw_ms());
	weather_init();
	bal_load();
	bt_init();
	app_wx_sources();
	tiles_open(hw_sd_root());
	gps_start();
	aprs_start();
	radio_start();
	ui_init();
	screens_start();

	// a walk: about 15 m a second north-east, after a minute of standing still for the lock
	double lat = -39.2000, lon = 175.5600;
	for (int t = 0; t < 240; t++) {
		sim_ms += 1000;
		if (t > 60) {
			lat += 0.000085;
			lon += 0.00012;
		}
		fix(lat, lon, t, 1150 + t * 0.8);
		if (t == 70)
			navigate_mark_at(-392003000, 1755598000, "CAR");
	}
	navigate_poll(hw_ms());
	uint16_t n1 = navigate_mark_at(-391870000, 1755905000, "HUT");
	navigate_poll(hw_ms());
	uint16_t n2 = navigate_mark_at(-391795000, 1756010000, "SADDLE");
	navigate_poll(hw_ms());
	printf("HUT %u SADDLE %u\n", n1, n2);
	heard("ZL1DMR-7", "=3911.40S/17535.70E[DM-32UV on the tops", -98, TL_L_SHARED);
	sim_ms += 4000;
	heard("ZL1DMR-7", ":ZL0TST-7 :At the hut, all good. Tea on{12", -97, TL_L_SHARED);
	sim_ms += 9000;
	heard("ZL2TDK", "=3912.90S/17533.10E[T-Deck in the valley", -86, TL_L_FSK15K);
	sim_ms += 20000;
	heard("ZL1WX-13", "@201930z3910.50S/17534.50E_090/005g010t059r000p000h65b10132", -104, TL_L_SHARED);
	msg_send("ZL1DMR-7", "Great, see you in 20 min");
	{
		weather_t w;
		nav_view_t v;
		navigate_view(&v);
		weather_here_t here = { .pos = true, .lat = v.pos.lat, .lon = v.pos.lon, .alt_m = 1300 };
		printf("weather: %d, stations with wx: %d\n", weather_get(&w, hw_ms(), &here), sta_at(0)->wx);
	}
	sim_ms += 2000;
	ui_run_once();

	shot("01_home");
	scr_map_open(false);
	shot("02_map_z14");
	keys((int[]){ 'i' }, 1);
	shot("03_map_z15");
	keys((int[]){ K_RIGHT, K_RIGHT, K_UP, K_UP, K_UP }, 5);
	shot("04_map_crosshair");
	keys((int[]){ 'c', 'o', 'o', 'o' }, 4);
	shot("05_map_z11");
	ui_home();
	scr_map_open(true);
	keys((int[]){ 'c', 'o' }, 2);
	shot("06_heard_map");
	ui_home();
	nav_wpt_t w;
	(void)w;
	navigate_goto_wpt(3);
	navigate_poll(hw_ms());
	scr_pointer_open();
	sim_ms += 1000;
	fix(lat, lon, 241, 1340);
	shot("07_pointer");
	ui_home();
	scr_nav_menu();
	shot("08_nav_menu");
	ui_home();
	scr_messages_open();
	shot("09_messages");
	keys((int[]){ K_DOWN, K_OK }, 2);
	shot("10_thread");
	keys((int[]){ K_OK, 'O', 'n', ' ', 'm', 'y', ' ', 'w', 'a', 'y' }, 10);
	shot("11_compose");
	ui_home();
	scr_stations_open();
	shot("12_stations");
	ui_home();
	scr_ballistics_open();
	shot("13_ballistics");
	keys((int[]){ K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN }, 11);
	shot("14_ballistics_rows");
	ui_home();
	scr_ballistics_open();
	keys((int[]){ K_UP, K_OK, K_OK }, 3);
	shot("15_dope");
	ui_home();
	scr_radio_open();
	shot("16_radio");
	ui_home();
	scr_weather_open();
	shot("17_weather");
	ui_home();
	scr_waypoints_open();
	shot("18_waypoints");
	ui_home();
	// the trip computer is on the navigation menu
	scr_nav_menu();
	keys((int[]){ K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_OK }, 9);
	shot("19_trip");
	ui_home();
	scr_radio_open();
	keys((int[]){ K_DOWN, K_DOWN, K_DOWN, K_OK }, 4);
	shot("20_edit_freq");
	ui_home();
	S.night = true;
	gfx_theme(true);
	scr_ballistics_open();
	shot("21_night");
	// Bluetooth: a Kestrel DROP, an FX Pocket Pro and a rangefinder learned with the explorer
	S.night = false;
	gfx_theme(false);
	ui_home();
	bt_host_devices();
	scr_bt_open();
	keys((int[]){ K_DOWN, K_DOWN, K_DOWN, K_OK }, 4);
	shot("22_bt_find");
	ui_home();
	bt_host_range_take();
	bt_host_shots();
	scr_bt_open();
	shot("23_bluetooth");
	keys((int[]){ K_OK }, 1);
	shot("24_kestrel");
	keys((int[]){ K_BACK, K_DOWN, K_OK }, 3);
	shot("25_chronograph");
	keys((int[]){ K_BACK, K_DOWN, K_OK, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_OK }, 11);
	bt_host_range_marks();
	shot("26_learn");
	bt_host_range_use();
	scr_bt_poll();
	ui_home();
	scr_bt_open();
	keys((int[]){ K_DOWN, K_DOWN, K_OK }, 3);
	shot("27_rangefinder");
	ui_home();
	scr_ballistics_open();
	shot("28_ballistics_bt");
	{
		uint32_t code;
		btc_pair_ask(BT_CHRONO, 2, 0, &code);
		scr_bt_poll();
		shot("29_pairing");
	}
	// The aerial photos: A on the map switches (and back, for what comes after); Settings shows both packs
	ui_home();
	scr_map_open(false);
	keys((int[]){ 'a', 'c', 'i', 'i', 'i' }, 5);
	shot("30_map_aerial");
	keys((int[]){ 'a' }, 1);
	ui_home();
	scr_settings_open();
	keys((int[]){ K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN, K_DOWN }, 9);
	shot("31_settings_maps");
	// the link queue: the message and its retries went to the link as UI frames on the calling level
	printf("queued on the link: %u\n", tl_link_queued(&LINK));
	return 0;
}
