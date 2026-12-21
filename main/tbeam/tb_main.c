// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// The T-Beam 1W's start-up: the hardware, the stored settings and data, the services, then the screens on this task.
// The same services as the T-Deck (the link, APRS messages and stations, navigation), without the ballistics, the
// Bluetooth devices or the topo maps.
#include "app.h"
#include "tb_ui.h"
#include "tb_settings.h"
#include "tb_web.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

bool tnb_glue_init(void);

static void gps_task(void *arg)
{
	(void)arg;
	for (;;) {
		gps_poll();
		app_lock();
		navigate_poll(hw_ms());
		app_unlock();
		vTaskDelay(pdMS_TO_TICKS(50));
	}
}

static void splash(const char *line)
{
	o_noclip();
	o_clear();
	o_text_c(&O8, OLED_W / 2, 6, "Kerchunk", C_ON);
	o_text_c(&O5, OLED_W / 2, 26, "for the T-Beam 1W", C_ON);
	o_text_c(&O5, OLED_W / 2, 40, line, C_ON);
	o_text_c(&O5, OLED_W / 2, 55, "v" APP_VERSION, C_ON);
	hw_oled_flush();
}

void app_main(void)
{
	hw_init();
	settings_load();
	tb_settings_load();
	tb_settings_apply();
	splash("Starting");
	tnb_glue_init();
	navigate_set_lock(app_lock, app_unlock);
	navigate_init(hw_ms());
	weather_set_lock(app_lock, app_unlock);
	weather_init();
	app_wx_sources();
	gps_start();
	aprs_start();
	radio_start();
	xTaskCreatePinnedToCore(gps_task, "gps", 6144, NULL, 5, NULL, 0);
	tb_screens_start();
	uint32_t last = 0;
	for (;;) {
		tb_ui_run_once();
		tb_screens_poll();
		if (hw_ms() - last > 500) {
			last = hw_ms();
			aprs_poll();
		}
		vTaskDelay(pdMS_TO_TICKS(15));
	}
}
