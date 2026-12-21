// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The hardware as the rest of the firmware sees it. hw_tdeck.c is the LilyGO T-Deck and T-Deck Plus,
// tbeam/hw_tbeam1w.c the LilyGO T-Beam 1W (built with KD_TBEAM1W=1); host/hw_host.c stands in for either so the
// screens can be drawn and tested on a computer.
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

#ifndef KD_TBEAM1W
#define KD_TBEAM1W 0			// the board: main/CMakeLists.txt sets it from main/Kconfig.projbuild
#endif

#if KD_TBEAM1W
#define OLED_W 128
#define OLED_H 64
#else
#define LCD_W 320
#define LCD_H 240
#endif

// Keys: printable characters as themselves, the rest from 0x100
enum {
	K_NONE = 0,
	K_ENTER = 0x0D,			// keyboard Enter (also OK)
	K_BKSP = 0x08,			// keyboard Backspace (also Back)
	K_UP = 0x100, K_DOWN, K_LEFT, K_RIGHT,
	K_OK,				// trackball press; the T-Beam's IO17 button held
	K_MENU,				// trackball held, or the $ key
	K_BACK,				// Backspace outside a text field; the T-Beam's BOOT button held
	K_NEXT,				// the T-Beam's IO17 button pressed: next, down, more
	K_PREV,				// the T-Beam's BOOT button pressed: previous, up, less
};

void hw_init(void);
uint32_t hw_ms(void);
uint32_t hw_rand(void);
void hw_delay_ms(uint32_t ms);

#if KD_TBEAM1W
// Display: the 128 x 64 SH1106 OLED, a byte a pixel (0 dark, 1 lit), pushed whole
uint8_t *hw_oled_fb(void);
void hw_oled_flush(void);
void hw_oled_on(bool on);		// off: the panel sleeps (its contents kept)
bool hw_oled_is_on(void);
void hw_oled_contrast(uint8_t level);	// 0 .. 255
void hw_oled_flip(bool flip);		// turned 180 degrees
#else
// Display: a 320 x 240 RGB565 frame (native byte order) pushed whole
uint16_t *hw_fb(void);
void hw_flush(void);
void hw_backlight(uint8_t level);	// 0 off .. 16 brightest
void hw_kb_light(uint8_t level);	// keyboard backlight, 0 off .. 255
#endif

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

// GPS (built into the T-Deck Plus and the T-Beam, or on the T-Deck's Grove port): bytes as they come
bool hw_gps_present(void);
int hw_gps_read(char *buf, int max);
void hw_gps_write(const char *s);

// Speaker (the T-Beam has none: its LED blinks instead)
void hw_beep(int hz, int ms);

// The radio's front end, around what radio.c does with the SX1262. HW_RF_RX before it listens, HW_RF_TX before it
// keys, HW_RF_OFF when the radio is turned off: the T-Beam 1W switches its LNA (on only to receive) and runs its fan.
enum { HW_RF_OFF, HW_RF_RX, HW_RF_TX };
void hw_rf_mode(int mode);
// The SX1262's power setting for an output power the user chose (the T-Beam 1W's amplifier adds about 10 dB)
int8_t hw_rf_drive_dbm(int8_t out_dbm);
// The output powers the user may choose, dBm
int8_t hw_rf_min_dbm(void);
int8_t hw_rf_max_dbm(void);
// False while the transmitter is too hot to key (the T-Beam 1W's amplifier, by its temperature sensor)
bool hw_rf_tx_ok(void);

#if KD_TBEAM1W
int hw_pa_temp_c10(void);		// the amplifier's temperature, 0.1 degree C; INT16_MIN unknown
bool hw_fan_on(void);
void hw_led(bool on);
#endif

// One lock for the shared state (navigation, weather, messages, settings) between the UI, GPS and radio tasks
void app_lock(void);
void app_unlock(void);

// Settings store (NVS on the radio, a file on the host): a blob by key
bool hw_kv_get(const char *key, void *buf, size_t len);
bool hw_kv_set(const char *key, const void *buf, size_t len);

#endif
