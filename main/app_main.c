// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
// Start-up: the hardware, the stored settings and data, the services, then the UI loop on this task
#include "app.h"
#include "ui/ui.h"
#include "tiles.h"
#include "bt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"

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
	g_noclip();
	g_fill(0, 0, LCD_W, LCD_H, th.bar);
	g_text_c(&F16, LCD_W / 2, 70, APP_NAME, th.barfg);
	g_text_c(&F8, LCD_W / 2, 110, "for the LilyGO T-Deck", th.barfg);
	g_text_c(&F6, LCD_W / 2, 150, line, th.barfg);
	g_text_c(&F6, LCD_W / 2, LCD_H - 20, "v" APP_VERSION, th.barfg);
	hw_flush();
}

void app_main(void)
{
	hw_init();
	settings_load();
	gfx_theme(S.night);
	hw_backlight(S.brightness);
	hw_kb_light(S.kb_light);
	splash("Starting");
	tnb_glue_init();
	navigate_set_lock(app_lock, app_unlock);
	navigate_init(hw_ms());
	weather_set_lock(app_lock, app_unlock);
	weather_init();
	bal_load();
	bt_init();
	app_wx_sources();
	if (hw_sd_ok()) {
		splash("Opening the map");
		tiles_open(hw_sd_root());
	}
	gps_start();
	aprs_start();
	radio_start();
	xTaskCreatePinnedToCore(gps_task, "gps", 6144, NULL, 5, NULL, 0);
	ui_init();
	screens_start();
	uint32_t last = 0;
	for (;;) {
		ui_run_once();
		scr_bt_poll();
		if (hw_ms() - last > 500) {
			last = hw_ms();
			aprs_poll();
		}
		vTaskDelay(pdMS_TO_TICKS(15));
	}
}
