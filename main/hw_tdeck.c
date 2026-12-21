// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// LilyGO T-Deck / T-Deck Plus (ESP32-S3, 16 MB flash, 8 MB PSRAM). Pins from LilyGO's published board definition:
// one SPI bus (SCK 40, MOSI 41, MISO 38) for the ST7789 (CS 12, DC 11), the microSD (CS 39) and the SX1262 (CS 9);
// I2C (SDA 18, SCL 8) for the keyboard's ESP32-C3 (0x55) and the touch panel; the trackball on 3 (up), 15 (down),
// 1 (left), 2 (right), 0 (press); peripheral power on 10; backlight on 42 (16-step pulse dimming); battery on 4
// through a halving divider; the speaker's MAX98357A on I2S (BCLK 7, WS 5, DATA 6); the Plus's GPS on UART (RX 44,
// TX 43). The console is on USB, so 43/44 are free.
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
#include "driver/i2s_std.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdspi_host.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_sleep.h"
#include "rom/ets_sys.h"

static const char *TAG = "hw";

#define PIN_POWER	10
#define PIN_SCK		40
#define PIN_MOSI	41
#define PIN_MISO	38
#define PIN_LCD_CS	12
#define PIN_LCD_DC	11
#define PIN_LCD_BL	42
#define PIN_SD_CS	39
#define PIN_SDA		18
#define PIN_SCL		8
#define PIN_TB_UP	3
#define PIN_TB_DOWN	15
#define PIN_TB_LEFT	1
#define PIN_TB_RIGHT	2
#define PIN_TB_PRESS	0
#define PIN_BAT		4	// ADC1 channel 3
#define PIN_I2S_BCK	7
#define PIN_I2S_WS	5
#define PIN_I2S_DOUT	6
#define PIN_GPS_RX	44
#define PIN_GPS_TX	43
#define KB_ADDR		0x55

spi_host_device_t hw_spi_host = SPI2_HOST;
static spi_device_handle_t lcd;
static uint16_t *fb;
static uint16_t *dma_buf;
#define DMA_LINES 20
static i2c_master_bus_handle_t i2c_bus;
static i2c_master_dev_handle_t kb_dev;
static bool kb_ok;
static adc_oneshot_unit_handle_t adc;
static adc_cali_handle_t adc_cal;
static i2s_chan_handle_t i2s_tx;
static bool sd_ok, flash_ok;
static sdmmc_card_t *sd_card;
static bool gps_ok;
static SemaphoreHandle_t app_mutex;
static QueueHandle_t keyq;
static nvs_handle_t nvs;

uint32_t hw_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }
uint32_t hw_rand(void) { return esp_random(); }
void hw_delay_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }
void app_lock(void) { xSemaphoreTakeRecursive(app_mutex, portMAX_DELAY); }
void app_unlock(void) { xSemaphoreGiveRecursive(app_mutex); }

// ---- Display ------------------------------------------------------------------------------------------------------
static void IRAM_ATTR lcd_pre(spi_transaction_t *t)
{
	gpio_set_level(PIN_LCD_DC, (int)(intptr_t)t->user);
}

static void lcd_cmd(uint8_t c, const uint8_t *d, int n)
{
	spi_transaction_t t = { .length = 8, .tx_buffer = &c, .user = (void *)0 };
	spi_device_polling_transmit(lcd, &t);
	if (n) {
		spi_transaction_t u = { .length = 8 * n, .tx_buffer = d, .user = (void *)1 };
		spi_device_polling_transmit(lcd, &u);
	}
}

static void lcd_init(void)
{
	spi_device_interface_config_t dev = {
		.clock_speed_hz = 40 * 1000 * 1000, .mode = 0, .spics_io_num = PIN_LCD_CS, .queue_size = 4,
		.pre_cb = lcd_pre,
	};
	ESP_ERROR_CHECK(spi_bus_add_device(hw_spi_host, &dev, &lcd));
	gpio_set_direction(PIN_LCD_DC, GPIO_MODE_OUTPUT);
	lcd_cmd(0x01, NULL, 0);		// software reset
	hw_delay_ms(120);
	lcd_cmd(0x11, NULL, 0);		// sleep out
	hw_delay_ms(120);
	static const uint8_t colmod[] = { 0x55 }, madctl[] = { 0x60 };	// 16 bit; landscape (MX | MV), RGB
	lcd_cmd(0x3A, colmod, 1);
	lcd_cmd(0x36, madctl, 1);
	static const uint8_t b2[] = { 0x0C, 0x0C, 0x00, 0x33, 0x33 }, b7[] = { 0x75 }, bb[] = { 0x1A }, c0[] = { 0x2C },
			     c2[] = { 0x01 }, c3[] = { 0x13 }, c4[] = { 0x20 }, c6[] = { 0x0F }, d0[] = { 0xA4, 0xA1 },
			     e0[] = { 0xD0, 0x0D, 0x14, 0x0D, 0x0D, 0x09, 0x38, 0x44, 0x4E, 0x3A, 0x17, 0x18, 0x2F, 0x30 },
			     e1[] = { 0xD0, 0x09, 0x0F, 0x08, 0x07, 0x14, 0x37, 0x44, 0x4D, 0x38, 0x15, 0x16, 0x2C, 0x3E };
	lcd_cmd(0xB2, b2, 5);
	lcd_cmd(0xB7, b7, 1);
	lcd_cmd(0xBB, bb, 1);
	lcd_cmd(0xC0, c0, 1);
	lcd_cmd(0xC2, c2, 1);
	lcd_cmd(0xC3, c3, 1);
	lcd_cmd(0xC4, c4, 1);
	lcd_cmd(0xC6, c6, 1);
	lcd_cmd(0xD0, d0, 2);
	lcd_cmd(0xE0, e0, 14);
	lcd_cmd(0xE1, e1, 14);
	lcd_cmd(0x21, NULL, 0);		// inversion on (this panel's colors need it)
	lcd_cmd(0x29, NULL, 0);		// display on
	fb = heap_caps_malloc(LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM);
	dma_buf = heap_caps_malloc(LCD_W * DMA_LINES * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
	memset(fb, 0, LCD_W * LCD_H * 2);
}

uint16_t *hw_fb(void) { return fb; }

void hw_flush(void)
{
	static const uint8_t ca[] = { 0, 0, (LCD_W - 1) >> 8, (LCD_W - 1) & 0xFF };
	static const uint8_t ra[] = { 0, 0, (LCD_H - 1) >> 8, (LCD_H - 1) & 0xFF };
	lcd_cmd(0x2A, ca, 4);
	lcd_cmd(0x2B, ra, 4);
	lcd_cmd(0x2C, NULL, 0);
	for (int y = 0; y < LCD_H; y += DMA_LINES) {
		int lines = LCD_H - y < DMA_LINES ? LCD_H - y : DMA_LINES;
		const uint16_t *s = fb + y * LCD_W;
		for (int i = 0; i < lines * LCD_W; i++)
			dma_buf[i] = (uint16_t)((s[i] >> 8) | (s[i] << 8));	// the panel takes big-endian
		spi_transaction_t t = { .length = (size_t)lines * LCD_W * 16, .tx_buffer = dma_buf, .user = (void *)1 };
		spi_device_polling_transmit(lcd, &t);	// a chunk at a time: the radio and SD card get the bus between
	}
}

void hw_backlight(uint8_t value)
{
	// The backlight driver counts pulses: 16 steps, each falling edge one step dimmer (LilyGO's sequence)
	static uint8_t level;
	const uint8_t steps = 16;
	if (value > steps)
		value = steps;
	if (value == 0) {
		gpio_set_level(PIN_LCD_BL, 0);
		hw_delay_ms(3);
		level = 0;
		return;
	}
	if (level == 0) {
		gpio_set_level(PIN_LCD_BL, 1);
		level = steps;
		ets_delay_us(30);
	}
	int from = steps - level, to = steps - value;
	int num = (steps + to - from) % steps;
	for (int i = 0; i < num; i++) {
		gpio_set_level(PIN_LCD_BL, 0);
		gpio_set_level(PIN_LCD_BL, 1);
	}
	level = value;
}

// ---- Keyboard and trackball ---------------------------------------------------------------------------------------
static volatile int tb_count[4];
static void IRAM_ATTR tb_isr(void *arg)
{
	tb_count[(int)(intptr_t)arg]++;
}

void hw_kb_light(uint8_t level)
{
	if (!kb_ok)
		return;
	uint8_t c[2] = { 0x01, level };
	i2c_master_transmit(kb_dev, c, 2, 20);
}

static void input_task(void *arg)
{
	(void)arg;
	int last[4] = { 0 };
	uint32_t press_t = 0;
	bool pressed = false, long_sent = false;
	for (;;) {
		// trackball: each edge of a direction pin is a step; two edges make one move
		static const int map[4] = { K_UP, K_DOWN, K_LEFT, K_RIGHT };
		for (int i = 0; i < 4; i++) {
			int c = tb_count[i];
			while (c - last[i] >= 2) {
				last[i] += 2;
				int k = map[i];
				xQueueSend(keyq, &k, 0);
			}
		}
		bool p = gpio_get_level(PIN_TB_PRESS) == 0;
		uint32_t now = hw_ms();
		if (p && !pressed) {
			pressed = true;
			press_t = now;
			long_sent = false;
		} else if (p && pressed && !long_sent && now - press_t > 600) {
			int k = K_MENU;
			xQueueSend(keyq, &k, 0);
			long_sent = true;
		} else if (!p && pressed) {
			pressed = false;
			if (!long_sent && now - press_t > 20) {
				int k = K_OK;
				xQueueSend(keyq, &k, 0);
			}
		}
		if (kb_ok) {
			uint8_t ch = 0;
			if (i2c_master_receive(kb_dev, &ch, 1, 20) == ESP_OK && ch) {
				int k = ch;
				if (ch == '$')
					k = K_MENU;
				xQueueSend(keyq, &k, 0);
			}
		}
		vTaskDelay(pdMS_TO_TICKS(15));
	}
}

int hw_key(void)
{
	int k;
	if (xQueueReceive(keyq, &k, 0) == pdTRUE)
		return k;
	return K_NONE;
}

// ---- Battery ------------------------------------------------------------------------------------------------------
int hw_battery_mv(void)
{
	int raw = 0, mv = 0, sum = 0;
	for (int i = 0; i < 8; i++) {
		adc_oneshot_read(adc, ADC_CHANNEL_3, &raw);
		if (adc_cal)
			adc_cali_raw_to_voltage(adc_cal, raw, &mv);
		else
			mv = raw * 3300 / 4095;
		sum += mv;
	}
	return sum / 8 * 2;
}

int hw_battery_pct(void)
{
	int mv = hw_battery_mv();
	if (mv < 2500)
		return -1;	// no battery: running on USB
	// a LiPo's rest curve, roughly
	static const int pts[][2] = { { 3300, 0 }, { 3500, 5 }, { 3600, 10 }, { 3700, 30 }, { 3800, 50 }, { 3900, 65 },
				      { 4000, 80 }, { 4100, 92 }, { 4200, 100 } };
	if (mv <= pts[0][0])
		return 0;
	for (int i = 1; i < 9; i++)
		if (mv <= pts[i][0])
			return pts[i - 1][1] + (mv - pts[i - 1][0]) * (pts[i][1] - pts[i - 1][1]) / (pts[i][0] - pts[i - 1][0]);
	return 100;
}

void hw_power_off(void)
{
	hw_backlight(0);
	gpio_set_level(PIN_POWER, 0);
	esp_sleep_enable_ext0_wakeup(PIN_TB_PRESS, 0);
	esp_deep_sleep_start();
}

// ---- Storage ------------------------------------------------------------------------------------------------------
bool hw_sd_ok(void) { return sd_ok; }
const char *hw_sd_root(void) { return "/sd"; }
const char *hw_flash_root(void) { return flash_ok ? "/data" : NULL; }

uint64_t hw_sd_free(void)
{
	uint64_t total = 0, free_b = 0;
	if (!sd_ok || esp_vfs_fat_info("/sd", &total, &free_b) != ESP_OK)
		return 0;
	return free_b;
}

static void sd_mount(void)
{
	sdmmc_host_t host = SDSPI_HOST_DEFAULT();
	host.slot = hw_spi_host;
	host.max_freq_khz = 20000;
	sdspi_device_config_t slot = SDSPI_DEVICE_CONFIG_DEFAULT();
	slot.gpio_cs = PIN_SD_CS;
	slot.host_id = hw_spi_host;
	esp_vfs_fat_sdmmc_mount_config_t mc = { .format_if_mount_failed = false, .max_files = 8,
						.allocation_unit_size = 16 * 1024 };
	esp_err_t e = esp_vfs_fat_sdspi_mount("/sd", &host, &slot, &mc, &sd_card);
	sd_ok = e == ESP_OK;
	ESP_LOGI(TAG, "microSD: %s", sd_ok ? "mounted" : esp_err_to_name(e));
}

static void flash_mount(void)
{
	static wl_handle_t wl;
	esp_vfs_fat_mount_config_t mc = { .format_if_mount_failed = true, .max_files = 6,
					  .allocation_unit_size = 4096 };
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

static bool gps_sees_nmea(int baud)
{
	uart_set_baudrate(UART_NUM_1, (uint32_t)baud);
	uart_flush_input(UART_NUM_1);
	char b[256];
	uint32_t t0 = hw_ms();
	int dollars = 0;
	while (hw_ms() - t0 < 1500) {
		int n = uart_read_bytes(UART_NUM_1, b, sizeof(b), pdMS_TO_TICKS(100));
		for (int i = 0; i < n; i++)
			if (b[i] == '$' && i + 2 < n && b[i + 1] == 'G')
				dollars++;
		if (dollars >= 2)
			return true;
	}
	return false;
}

static void gps_init(void)
{
	uart_config_t c = { .baud_rate = 38400, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
			    .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT };
	uart_driver_install(UART_NUM_1, 4096, 0, 0, NULL, 0);
	uart_param_config(UART_NUM_1, &c);
	uart_set_pin(UART_NUM_1, PIN_GPS_TX, PIN_GPS_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
	// The Plus has shipped with a u-blox M10 (38400) and a Quectel L76K (9600)
	static const int bauds[] = { 38400, 9600, 115200 };
	for (unsigned i = 0; i < 3 && !gps_ok; i++)
		gps_ok = gps_sees_nmea(bauds[i]);
	ESP_LOGI(TAG, "GPS: %s", gps_ok ? "found" : "none");
}

// ---- Speaker ------------------------------------------------------------------------------------------------------
static QueueHandle_t beepq;
typedef struct {
	int hz, ms;
} beep_t;

static void beep_task(void *arg)
{
	(void)arg;
	static int16_t buf[2 * 256];
	beep_t b;
	for (;;) {
		if (xQueueReceive(beepq, &b, portMAX_DELAY) != pdTRUE)
			continue;
		i2s_channel_enable(i2s_tx);
		int total = 16000 * b.ms / 1000;
		float ph = 0, step = 2 * (float)M_PI * (float)b.hz / 16000.0f;
		for (int done = 0; done < total;) {
			int n = total - done < 256 ? total - done : 256;
			for (int i = 0; i < n; i++) {
				int env = done + i < 160 ? (done + i) * 100 / 160 : (total - done - i < 160 ? (total - done - i) * 100 / 160 : 100);
				int16_t v = (int16_t)(sinf(ph) * 6000.0f * (float)env / 100.0f);
				ph += step;
				buf[2 * i] = v;
				buf[2 * i + 1] = v;
			}
			size_t w;
			i2s_channel_write(i2s_tx, buf, (size_t)n * 4, &w, portMAX_DELAY);
			done += n;
		}
		i2s_channel_disable(i2s_tx);
	}
}

void hw_beep(int hz, int ms)
{
	if (!beepq)
		return;
	beep_t b = { hz, ms };
	xQueueSend(beepq, &b, 0);
}

static void speaker_init(void)
{
	i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
	if (i2s_new_channel(&cc, &i2s_tx, NULL) != ESP_OK)
		return;
	i2s_std_config_t sc = {
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000),
		.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
		.gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = PIN_I2S_BCK, .ws = PIN_I2S_WS, .dout = PIN_I2S_DOUT,
			      .din = I2S_GPIO_UNUSED },
	};
	if (i2s_channel_init_std_mode(i2s_tx, &sc) != ESP_OK)
		return;
	beepq = xQueueCreate(4, sizeof(beep_t));
	xTaskCreate(beep_task, "beep", 3072, NULL, 3, NULL);
}

// ---- Radio front end ----------------------------------------------------------------------------------------------
// The T-Deck's SX1262 module switches its own antenna on DIO2 and has no amplifier after it
void hw_rf_mode(int mode) { (void)mode; }
int8_t hw_rf_drive_dbm(int8_t out_dbm) { return out_dbm; }
int8_t hw_rf_min_dbm(void) { return -9; }
int8_t hw_rf_max_dbm(void) { return 22; }
bool hw_rf_tx_ok(void) { return true; }

// ---- Bring-up -----------------------------------------------------------------------------------------------------
void hw_init(void)
{
	app_mutex = xSemaphoreCreateRecursiveMutex();
	keyq = xQueueCreate(32, sizeof(int));
	gpio_config_t out = { .pin_bit_mask = (1ULL << PIN_POWER) | (1ULL << PIN_LCD_BL), .mode = GPIO_MODE_OUTPUT };
	gpio_config(&out);
	gpio_set_level(PIN_POWER, 1);	// the display, radio, keyboard and SD card
	hw_delay_ms(100);
	// every chip select high before the bus starts
	gpio_config_t cs = { .pin_bit_mask = (1ULL << PIN_LCD_CS) | (1ULL << PIN_SD_CS) | (1ULL << 9), .mode = GPIO_MODE_OUTPUT };
	gpio_config(&cs);
	gpio_set_level(PIN_LCD_CS, 1);
	gpio_set_level(PIN_SD_CS, 1);
	gpio_set_level(9, 1);
	spi_bus_config_t bus = { .mosi_io_num = PIN_MOSI, .miso_io_num = PIN_MISO, .sclk_io_num = PIN_SCK,
				 .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = LCD_W * DMA_LINES * 2 + 64 };
	ESP_ERROR_CHECK(spi_bus_initialize(hw_spi_host, &bus, SPI_DMA_CH_AUTO));
	lcd_init();
	hw_flush();
	hw_backlight(12);

	esp_err_t e = nvs_flash_init();
	if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		nvs_flash_erase();
		nvs_flash_init();
	}
	nvs_open("tdeck", NVS_READWRITE, &nvs);

	i2c_master_bus_config_t ic = { .i2c_port = I2C_NUM_0, .sda_io_num = PIN_SDA, .scl_io_num = PIN_SCL,
				       .clk_source = I2C_CLK_SRC_DEFAULT, .glitch_ignore_cnt = 7,
				       .flags.enable_internal_pullup = true };
	if (i2c_new_master_bus(&ic, &i2c_bus) == ESP_OK) {
		i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = KB_ADDR,
					   .scl_speed_hz = 100000 };
		kb_ok = i2c_master_probe(i2c_bus, KB_ADDR, 50) == ESP_OK &&
			i2c_master_bus_add_device(i2c_bus, &dc, &kb_dev) == ESP_OK;
	}
	ESP_LOGI(TAG, "keyboard: %s", kb_ok ? "found" : "none");

	gpio_config_t tb = { .pin_bit_mask = (1ULL << PIN_TB_UP) | (1ULL << PIN_TB_DOWN) | (1ULL << PIN_TB_LEFT) |
					     (1ULL << PIN_TB_RIGHT),
			     .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE, .intr_type = GPIO_INTR_ANYEDGE };
	gpio_config(&tb);
	gpio_config_t pr = { .pin_bit_mask = 1ULL << PIN_TB_PRESS, .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_ENABLE };
	gpio_config(&pr);
	gpio_install_isr_service(0);
	gpio_isr_handler_add(PIN_TB_UP, tb_isr, (void *)0);
	gpio_isr_handler_add(PIN_TB_DOWN, tb_isr, (void *)1);
	gpio_isr_handler_add(PIN_TB_LEFT, tb_isr, (void *)2);
	gpio_isr_handler_add(PIN_TB_RIGHT, tb_isr, (void *)3);
	xTaskCreatePinnedToCore(input_task, "input", 3072, NULL, 6, NULL, 0);

	adc_oneshot_unit_init_cfg_t ac = { .unit_id = ADC_UNIT_1 };
	adc_oneshot_new_unit(&ac, &adc);
	adc_oneshot_chan_cfg_t ch = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
	adc_oneshot_config_channel(adc, ADC_CHANNEL_3, &ch);
	adc_cali_curve_fitting_config_t cf = { .unit_id = ADC_UNIT_1, .chan = ADC_CHANNEL_3, .atten = ADC_ATTEN_DB_12,
					      .bitwidth = ADC_BITWIDTH_DEFAULT };
	if (adc_cali_create_scheme_curve_fitting(&cf, &adc_cal) != ESP_OK)
		adc_cal = NULL;

	sd_mount();
	flash_mount();
	speaker_init();
	gps_init();
}
