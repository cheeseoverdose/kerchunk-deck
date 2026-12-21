// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam's settings and status as JSON, for the Wi-Fi page (tb_web.c)
#ifndef TB_JSON_H
#define TB_JSON_H

#include <stdint.h>
#include "cJSON.h"

cJSON *tb_json_settings(void);		// every setting the page shows
// The settings in j that differ from now, each through its tb_set_*; what is refused goes into refused (an array of
// {field, why})
void tb_json_apply(const cJSON *j, cJSON *refused);
cJSON *tb_json_status(void);		// battery, GPS, the amplifier, the radio
uint32_t tb_parse_mhz(const char *s);	// "432.65" -> 432650000; 0 when it isn't a frequency

#endif
