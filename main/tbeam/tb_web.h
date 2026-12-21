// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam's settings page over its own Wi-Fi: on only while the Wi-Fi screen is open, and off by itself
// TB_WIFI_MIN minutes after the phone's last request. An access point named after the callsign, WPA2 with the eight
// digits shown on the screen; the phone's captive-portal check opens the page by itself (any name it looks up is
// answered with the T-Beam's address).
#ifndef TB_WEB_H
#define TB_WEB_H

#include <stdint.h>
#include <stdbool.h>

#define TB_WEB_IP "192.168.4.1"

bool tb_web_start(void);		// false: the Wi-Fi didn't start
void tb_web_stop(void);
bool tb_web_on(void);
const char *tb_web_ssid(void);
int tb_web_clients(void);		// phones joined now
uint32_t tb_web_left_s(void);		// until it turns itself off; 0: it should be off now

#endif
