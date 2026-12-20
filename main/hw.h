// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The hardware as the rest of the firmware sees it. hw_tdeck.c is the LilyGO T-Deck and T-Deck Plus; host/hw_host.c
// stands in for it so the screens can be drawn and tested on a computer.
#ifndef HW_H
#define HW_H

#include <stdint.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define EXT_BSS EXT_RAM_BSS_ATTR	// a big buffer only tasks use: in PSRAM, internal RAM kept for DMA and stacks
#else
#define EXT_BSS
#endif
#include <stdbool.h>
#include <stddef.h>

#define LCD_W 320
#define LCD_H 240

// Keys: printable characters as themselves, the rest from 0x100
enum {
	K_NONE = 0,
	K_ENTER = 0x0D,			// keyboard Enter (also OK)
	K_BKSP = 0x08,			// keyboard Backspace (also Back)
	K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT,
	K_OK,				// trackball press
	K_MENU,				// trackball held, or the $ key
	K_BACK,				// Backspace outside a text field
};

void hw_init(void);
uint32_t hw_ms(void);
uint32_t hw_rand(void);
void hw_delay_ms(uint32_t ms);

// Display: a 320 x 240 RGB565 frame (native byte order) pushed whole
uint16_t *hw_fb(void);
void hw_flush(void);
void hw_backlight(uint8_t level);	// 0 off .. 16 brightest
void hw_kb_light(uint8_t level);	// keyboard backlight, 0 off .. 255

// Input: the next key, or K_NONE
int hw_key(void);

// Power
int hw_battery_mv(void);
int hw_battery_pct(void);		// -1 unknown
void hw_power_off(void);

// Storage: the microSD card mounted at hw_sd_root(), and a FAT partition in flash at hw_flash_root()
bool hw_sd_ok(void);
const char *hw_sd_root(void);
const char *hw_flash_root(void);
uint64_t hw_sd_free(void);

// GPS (built into the T-Deck Plus, or on the Grove port): bytes as they come
bool hw_gps_present(void);
int hw_gps_read(char *buf, int max);
void hw_gps_write(const char *s);

// Speaker
void hw_beep(int hz, int ms);

// One lock for the shared state (navigation, weather, messages, settings) between the UI, GPS and radio tasks
void app_lock(void);
void app_unlock(void);

// Settings store (NVS on the T-Deck, a file on the host): a blob by key
bool hw_kv_get(const char *key, void *buf, size_t len);
bool hw_kv_set(const char *key, const void *buf, size_t len);

#endif
