// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// LilyGO T-Beam 1W, 433 MHz (ESP32-S3, 8 MB PSRAM; 8 MB of its flash used). Pins from LilyGO's board definition
// (LilyGo-LoRa-Series utilities.h, T_BEAM_1W_SX1262) and wiki, as Meshtastic's t-beam-1w variant has them too:
//   SPI (SCK 13, MOSI 11, MISO 12): the SX1262 module (CS 15, radio.c) and the microSD (CS 10, held high: unused)
//   the radio module's power (its LDO) on 40, high from start-up; its LNA on 21, high only to receive (hw_rf_mode)
//   I2C (SDA 8, SCL 9): the SH1106 OLED at 0x3C (132 columns of RAM, the panel's 128 from column 2)
//   the L76K GPS on UART1 (TX 6, RX 5) at 9600, awake while 16 is high; its PPS on 7 is left alone
//   buttons to ground: BOOT on 0, the IO17 button on 17 (RST resets the ESP32). No power button: a slide switch in the
//   battery's lead; USB powers the board whichever way that is set
//   the battery (7.4 V, two cells; nothing on the board charges it) on 4 through 300k over 150k, after a drop LilyGO's
//   firmware puts at 0.25 V; the amplifier's 10k NTC (Murata NCP18XH103F03RB, B 3380: LilyGO's firmware has 3950, which
//   reads low once it's warm), from 3.3 V over 10k to ground, on 14 (ADC2)
//   the fan on 41; the LED on 18 (lit high)
#include "hw.h"
#include "hw_bus.h"
#include <string.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_sleep.h"

static const char *TAG = "hw";

#define PIN_SCK		13
#define PIN_MOSI	11
#define PIN_MISO	12
#define PIN_SD_CS	10
#define PIN_LORA_CS	15
#define PIN_LDO		40
#define PIN_LNA		21
#define PIN_SDA		8
#define PIN_SCL		9
#define PIN_GPS_TX	6	// the ESP32's TX, into the L76K
#define PIN_GPS_RX	5
#define PIN_GPS_EN	16
#define PIN_BTN_A	17	// IO17: next, held OK
#define PIN_BTN_B	0	// BOOT: previous, held back
#define PIN_BAT		4	// ADC1 channel 3
#define PIN_NTC		14	// ADC2 channel 3
#define PIN_FAN		41
#define PIN_LED		18
#define OLED_ADDR	0x3C

#define LONG_MS		600	// a press this long is a hold
#define FAN_RUN_MS	30000u	// the fan keeps going this long after a transmission
#define FAN_ON_C10	450	// and whenever the amplifier is this warm (0.1 C),
#define FAN_OFF_C10	400	// until it cools to this
#define HOT_C10		700	// no transmitting from this hot (0.1 C) ...
#define COOL_C10	600	// ... until it is back down to this

spi_host_device_t hw_spi_host = SPI2_HOST;
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t oled;
static bool oled_ok, oled_awake = true;
static uint8_t fb[OLED_W * OLED_H];
static adc_oneshot_unit_handle_t adc1, adc2;
static adc_cali_handle_t cal1, cal2;
static bool flash_ok, gps_ok;
static SemaphoreHandle_t app_mutex;
static QueueHandle_t keyq;
static nvs_handle_t nvs;
static esp_timer_handle_t led_timer;
static volatile bool tx_now, fan_on, too_hot;
static volatile uint32_t last_tx_ms;
static volatile int bat_mv = -1, pa_c10 = INT16_MIN;

uint32_t hw_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
uint32_t hw_rand(void) { return esp_random(); }
void hw_delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }
void app_lock(void) { xSemaphoreTakeRecursive(app_mutex, portMAX_DELAY); }
void app_unlock(void) { xSemaphoreGiveRecursive(app_mutex); }

// ---- OLED ---------------------------------------------------------------------------------------------------------
static void oled_cmd(const uint8_t *c, int n)
{
	uint8_t b[32];
	b[0] = 0x00;	// commands follow
	memcpy(b + 1, c, (size_t)n);
	i2c_master_transmit(oled, b, (size_t)n + 1, 50);
}

static void oled_init(void)
{
	i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = OLED_ADDR,
				   .scl_speed_hz = 400000 };
	oled_ok = i2c_master_probe(i2c_bus, OLED_ADDR, 50) == ESP_OK &&
		  i2c_master_bus_add_device(i2c_bus, &dc, &oled) == ESP_OK;
	ESP_LOGI(TAG, "OLED: %s", oled_ok ? "found" : "none");
	if (!oled_ok)
		return;
	// display off; clock; 64 rows; no offset; start line 0; its DC-DC on; segments and rows the panel's way round;
	// the row wiring; contrast; precharge; VCOM; show the RAM; not inverted
	static const uint8_t init[] = { 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0xAD, 0x8B, 0xA1, 0xC8, 0xDA, 0x12,
					0x81, 0x60, 0xD9, 0x22, 0xDB, 0x35, 0xA4, 0xA6 };
	oled_cmd(init, sizeof(init));
	memset(fb, 0, sizeof(fb));
	hw_oled_flush();
	static const uint8_t disp_on[] = { 0xAF };
	oled_cmd(disp_on, 1);
}

uint8_t *hw_oled_fb(void) { return fb; }
bool hw_oled_is_on(void) { return oled_awake; }

void hw_oled_flush(void)
{
	if (!oled_ok || !oled_awake)
		return;
	uint8_t buf[1 + OLED_W];
	for (int p = 0; p < OLED_H / 8; p++) {
		const uint8_t c[3] = { (uint8_t)(0xB0 | p), 0x02, 0x10 };	// page p, column 2
		oled_cmd(c, 3);
		buf[0] = 0x40;	// data follows
		const uint8_t *row = fb + p * 8 * OLED_W;
		for (int x = 0; x < OLED_W; x++) {
			uint8_t v = 0;
			for (int b = 0; b < 8; b++)
				if (row[b * OLED_W + x])
					v |= (uint8_t)(1u << b);
			buf[1 + x] = v;
		}
		i2c_master_transmit(oled, buf, sizeof(buf), 50);
	}
}

void hw_oled_on(bool on)
{
	if (!oled_ok)
		return;
	oled_awake = on;
	const uint8_t c[1] = { (uint8_t)(on ? 0xAF : 0xAE) };
	if (on)
		hw_oled_flush();	// what was drawn while it slept
	oled_cmd(c, 1);
}

void hw_oled_contrast(uint8_t level)
{
	if (!oled_ok)
		return;
	const uint8_t c[2] = { 0x81, level };
	oled_cmd(c, 2);
}

void hw_oled_flip(bool flip)
{
	if (!oled_ok)
		return;
	const uint8_t c[2] = { (uint8_t)(flip ? 0xA0 : 0xA1), (uint8_t)(flip ? 0xC0 : 0xC8) };
	oled_cmd(c, 2);
	hw_oled_flush();
}

// ---- Buttons ------------------------------------------------------------------------------------------------------
static void input_task(void *arg)
{
	(void)arg;
	static const int pins[2] = { PIN_BTN_A, PIN_BTN_B };
	static const int short_k[2] = { K_NEXT, K_PREV }, long_k[2] = { K_OK, K_BACK };
	bool down[2] = { false, false }, long_sent[2] = { false, false };
	int same[2] = { 0, 0 };
	uint32_t t0[2] = { 0, 0 };
	for (;;) {
		uint32_t now = hw_ms();
		for (int i = 0; i < 2; i++) {
			bool p = gpio_get_level(pins[i]) == 0;
			// three readings 10 ms apart that agree change the state: contact bounce stays out
			same[i] = p != down[i] ? same[i] + 1 : 0;
			if (same[i] >= 3) {
				same[i] = 0;
				down[i] = p;
				if (p) {
					t0[i] = now;
					long_sent[i] = false;
				} else if (!long_sent[i]) {
					xQueueSend(keyq, &short_k[i], 0);
				}
			}
			if (down[i] && !long_sent[i] && now - t0[i] >= LONG_MS) {
				long_sent[i] = true;
				xQueueSend(keyq, &long_k[i], 0);
			}
		}
		vTaskDelay(pdMS_TO_TICKS(10));
	}
}

int hw_key(void)
{
	int k;
	return xQueueReceive(keyq, &k, 0) == pdTRUE ? k : K_NONE;
}

// ---- LED (the T-Beam's stand-in for a speaker) ---------------------------------------------------------------------
void hw_led(bool on) { gpio_set_level(PIN_LED, on ? 1 : 0); }
static void led_off(void *arg) { (void)arg; hw_led(false); }

void hw_beep(int hz, int ms)
{
	(void)hz;
	if (!led_timer)
		return;
	hw_led(true);
	esp_timer_stop(led_timer);
	esp_timer_start_once(led_timer, (uint64_t)(ms > 0 ? ms : 60) * 1000u);
}

// ---- Battery, the amplifier's temperature, the fan ----------------------------------------------------------------
static int adc_mv(adc_oneshot_unit_handle_t u, adc_cali_handle_t c, adc_channel_t ch, int *mv)
{
	int raw = 0;
	if (adc_oneshot_read(u, ch, &raw) != ESP_OK)
		return -1;	// ADC2 can be busy with the Wi-Fi
	if (!c || adc_cali_raw_to_voltage(c, raw, mv) != ESP_OK)
		*mv = raw * 3100 / 4095;
	return 0;
}

static int read_battery(void)
{
	int sum = 0, n = 0, mv;
	for (int i = 0; i < 8; i++)
		if (adc_mv(adc1, cal1, ADC_CHANNEL_3, &mv) == 0) {
			sum += mv;
			n++;
		}
	if (!n)
		return -1;
	int v = sum / n * 3;
	return v < 2000 ? 0 : v + 250;	// none fitted: on USB
}

static int read_ntc(void)
{
	int mv;
	if (adc_mv(adc2, cal2, ADC_CHANNEL_3, &mv) != 0)
		return pa_c10;	// keep the last reading
	if (mv < 30 || mv > 3270)
		return INT16_MIN;	// open or shorted: no sensor
	float r = 10000.0f * (3300.0f / (float)mv - 1.0f);
	float t = 1.0f / (logf(r / 10000.0f) / 3380.0f + 1.0f / 298.15f) - 273.15f;	// B 3380 (its datasheet)
	return (int)lroundf(t * 10.0f);
}

static void set_fan(bool on)
{
	fan_on = on;
	gpio_set_level(PIN_FAN, on ? 1 : 0);
}

// Once a second: the battery (smoothed, and not while the amplifier pulls it down), the temperature, the fan, and
// whether it may transmit
static void monitor_task(void *arg)
{
	(void)arg;
	for (;;) {
		uint32_t now = hw_ms();
		if (!tx_now && (!last_tx_ms || now - last_tx_ms > 2000)) {
			int v = read_battery();
			if (v >= 0)
				bat_mv = bat_mv <= 0 || v == 0 ? v : (bat_mv * 3 + v) / 4;
		}
		int t = read_ntc();
		pa_c10 = t;
		if (t != INT16_MIN) {
			if (t >= HOT_C10)
				too_hot = true;
			else if (t <= COOL_C10)
				too_hot = false;
		} else {
			too_hot = false;
		}
		bool recent = last_tx_ms && now - last_tx_ms < FAN_RUN_MS;
		bool want = tx_now || recent || too_hot;
		if (t != INT16_MIN) {
			if (t >= FAN_ON_C10)
				want = true;
			else if (fan_on && t > FAN_OFF_C10)
				want = true;	// still cooling
		}
		if (want != fan_on)
			set_fan(want);
		vTaskDelay(pdMS_TO_TICKS(1000));
	}
}

int hw_battery_mv(void) { return bat_mv < 0 ? read_battery() : bat_mv; }

int hw_battery_pct(void)
{
	int mv = hw_battery_mv();
	if (mv < 3000)
		return -1;	// no battery: on USB
	// two Li-ion cells at rest, roughly
	static const int pts[][2] = { { 6600, 0 }, { 7000, 5 }, { 7200, 10 }, { 7400, 30 }, { 7600, 50 }, { 7800, 65 },
				      { 8000, 80 }, { 8200, 92 }, { 8400, 100 } };
	if (mv <= pts[0][0])
		return 0;
	for (int i = 1; i < 9; i++)
		if (mv <= pts[i][0])
			return pts[i - 1][1] + (mv - pts[i - 1][0]) * (pts[i][1] - pts[i - 1][1]) / (pts[i][0] - pts[i - 1][0]);
	return 100;
}

int hw_pa_temp_c10(void) { return pa_c10; }
bool hw_fan_on(void) { return fan_on; }

// ---- Radio front end ----------------------------------------------------------------------------------------------
void hw_rf_mode(int mode)
{
	if (mode == HW_RF_TX) {
		gpio_set_level(PIN_LNA, 0);	// the LNA off before the amplifier comes in
		tx_now = true;
		last_tx_ms = hw_ms();
		if (!fan_on)
			set_fan(true);
	} else {
		if (tx_now)
			last_tx_ms = hw_ms();
		tx_now = false;
		gpio_set_level(PIN_LNA, mode == HW_RF_RX ? 1 : 0);
	}
}

int8_t hw_rf_drive_dbm(int8_t out_dbm) { return (int8_t)(out_dbm - 10); }	// the amplifier: about 10 dB
int8_t hw_rf_min_dbm(void) { return 1; }	// the SX1262 at -9 dBm
int8_t hw_rf_max_dbm(void) { return 32; }	// at 22 dBm, as LilyGO's firmware drives it
bool hw_rf_tx_ok(void) { return !too_hot; }

// ---- Power off ----------------------------------------------------------------------------------------------------
void hw_power_off(void)
{
	hw_oled_on(false);
	gpio_set_level(PIN_LNA, 0);
	set_fan(false);
	hw_led(false);
	gpio_set_level(PIN_GPS_EN, 0);	// the GPS to standby
	gpio_hold_en(PIN_GPS_EN);
	gpio_set_level(PIN_LDO, 0);	// the radio module unpowered
	gpio_hold_en(PIN_LDO);
	gpio_deep_sleep_hold_en();
	esp_sleep_enable_ext0_wakeup(PIN_BTN_A, 0);
	esp_deep_sleep_start();
}

// ---- Storage ------------------------------------------------------------------------------------------------------
bool hw_sd_ok(void) { return false; }	// the slot is there, but nothing needs a card
const char *hw_sd_root(void) { return "/sd"; }
const char *hw_flash_root(void) { return flash_ok ? "/data" : NULL; }
uint64_t hw_sd_free(void) { return 0; }

static void flash_mount(void)
{
	static wl_handle_t wl;
	esp_vfs_fat_mount_config_t mc = { .format_if_mount_failed = true, .max_files = 6, .allocation_unit_size = 4096 };
	flash_ok = esp_vfs_fat_spiflash_mount_rw_wl("/data", "store", &mc, &wl) == ESP_OK;
}

bool hw_kv_get(const char *key, void *buf, size_t len)
{
	size_t n = len;
	return nvs_get_blob(nvs, key, buf, &n) == ESP_OK && n == len;
}

bool hw_kv_set(const char *key, const void *buf, size_t len)
{
	return nvs_set_blob(nvs, key, buf, len) == ESP_OK && nvs_commit(nvs) == ESP_OK;
}

// ---- GPS ----------------------------------------------------------------------------------------------------------
bool hw_gps_present(void) { return gps_ok; }

int hw_gps_read(char *buf, int max)
{
	int n = uart_read_bytes(UART_NUM_1, buf, (uint32_t)max, 0);
	return n < 0 ? 0 : n;
}

void hw_gps_write(const char *s) { uart_write_bytes(UART_NUM_1, s, strlen(s)); }

static void gps_init(void)
{
	gpio_hold_dis(PIN_GPS_EN);
	gpio_set_level(PIN_GPS_EN, 1);	// awake
	uart_config_t c = { .baud_rate = 9600, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
			    .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT };
	uart_driver_install(UART_NUM_1, 4096, 0, 0, NULL, 0);
	uart_param_config(UART_NUM_1, &c);
	uart_set_pin(UART_NUM_1, PIN_GPS_TX, PIN_GPS_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
	// it talks from power-up, fix or not: two sentences in two seconds say it's there
	char b[256];
	int dollars = 0;
	uint32_t t0 = hw_ms();
	while (hw_ms() - t0 < 2000 && dollars < 2) {
		int n = uart_read_bytes(UART_NUM_1, b, sizeof(b), pdMS_TO_TICKS(100));
		for (int i = 0; i + 1 < n; i++)
			if (b[i] == '$' && b[i + 1] == 'G')
				dollars++;
	}
	gps_ok = dollars >= 2;
	ESP_LOGI(TAG, "GPS: %s", gps_ok ? "found" : "not heard yet");
}

// ---- Bring-up -----------------------------------------------------------------------------------------------------
static void adc_init(void)
{
	adc_oneshot_unit_init_cfg_t u1 = { .unit_id = ADC_UNIT_1 }, u2 = { .unit_id = ADC_UNIT_2 };
	adc_oneshot_chan_cfg_t ch = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
	if (adc_oneshot_new_unit(&u1, &adc1) == ESP_OK) {
		adc_oneshot_config_channel(adc1, ADC_CHANNEL_3, &ch);
		adc_cali_curve_fitting_config_t cf = { .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_3, .atten = ADC_ATTEN_DB_12,
						      .bitwidth = ADC_BITWIDTH_DEFAULT };
		if (adc_cali_create_scheme_curve_fitting(&cf, &cal1) != ESP_OK)
			cal1 = NULL;
	}
	if (adc_oneshot_new_unit(&u2, &adc2) == ESP_OK) {
		adc_oneshot_config_channel(adc2, ADC_CHANNEL_3, &ch);
		adc_cali_curve_fitting_config_t cf = { .unit_id = ADC_UNIT_2, .chan = ADC_CHANNEL_3, .atten = ADC_ATTEN_DB_12,
						      .bitwidth = ADC_BITWIDTH_DEFAULT };
		if (adc_cali_create_scheme_curve_fitting(&cf, &cal2) != ESP_OK)
			cal2 = NULL;
	}
}

void hw_init(void)
{
	app_mutex = xSemaphoreCreateRecursiveMutex();
	keyq = xQueueCreate(16, sizeof(int));
	// outputs: the radio's power on, its LNA off, both chip selects high (the card stays off the bus), fan and LED off
	gpio_hold_dis(PIN_LDO);
	gpio_config_t out = { .pin_bit_mask = (1ULL << PIN_LDO) | (1ULL << PIN_LNA) | (1ULL << PIN_SD_CS) |
					      (1ULL << PIN_LORA_CS) | (1ULL << PIN_FAN) | (1ULL << PIN_LED) | (1ULL << PIN_GPS_EN),
			      .mode = GPIO_MODE_OUTPUT };
	gpio_config(&out);
	gpio_set_level(PIN_LNA, 0);
	gpio_set_level(PIN_SD_CS, 1);
	gpio_set_level(PIN_LORA_CS, 1);
	gpio_set_level(PIN_FAN, 0);
	gpio_set_level(PIN_LED, 0);
	gpio_set_level(PIN_LDO, 1);
	gpio_config_t in = { .pin_bit_mask = (1ULL << PIN_BTN_A) | (1ULL << PIN_BTN_B), .mode = GPIO_MODE_INPUT,
			     .pull_up_en = GPIO_PULLUP_ENABLE };
	gpio_config(&in);
	gpio_install_isr_service(0);	// radio.c adds DIO1's
	hw_delay_ms(20);	// the radio module's supply settles

	spi_bus_config_t bus = { .mosi_io_num = PIN_MOSI, .miso_io_num = PIN_MISO, .sclk_io_num = PIN_SCK,
				 .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = 512 };
	ESP_ERROR_CHECK(spi_bus_initialize(hw_spi_host, &bus, SPI_DMA_CH_AUTO));

	i2c_master_bus_config_t ic = { .i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
				       .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
				       .flags.enable_internal_pullup = true };
	if (i2c_new_master_bus(&ic, &i2c_bus) == ESP_OK)
		oled_init();

	esp_err_t e = nvs_flash_init();
	if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		nvs_flash_erase();
		nvs_flash_init();
	}
	nvs_open("tbeam", NVS_READWRITE, &nvs);

	esp_timer_create_args_t ta = { .callback = led_off, .name = "led" };
	esp_timer_create(&ta, &led_timer);
	adc_init();
	flash_mount();
	xTaskCreatePinnedToCore(input_task, "input", 3072, NULL, 6, NULL, 0);
	xTaskCreatePinnedToCore(monitor_task, "monitor", 3072, NULL, 3, NULL, 0);
	gps_init();
}
