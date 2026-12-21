// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam's Wi-Fi on a computer: on and off, nothing on the air, so the Wi-Fi screen can be drawn
#include "tb_web.h"
#include "tb_settings.h"
#include "app.h"
#include <stdio.h>

static bool on;
static uint32_t since;
static char ssid[33];

bool tb_web_start(void)
{
	tb_wifi_pw_make(hw_ms());
	snprintf(ssid, sizeof(ssid), "Kerchunk-%s", S.call[0] ? S.call : "1A2B");
	on = true;
	since = hw_ms();
	return true;
}
void tb_web_stop(void) { on = false; }
bool tb_web_on(void) { return on; }
const char *tb_web_ssid(void) { return ssid; }
int tb_web_clients(void) { return on && hw_ms() - since > 30000 ? 1 : 0; }
uint32_t tb_web_left_s(void)
{
	uint32_t idle = (hw_ms() - since) / 1000u;
	return !on || idle >= TB_WIFI_MIN * 60u ? 0 : TB_WIFI_MIN * 60u - idle;
}
