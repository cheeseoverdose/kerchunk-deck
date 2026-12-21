// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The SX1262 and the radio task. The driver is written from Semtech's SX1261/2 datasheet (command set, the TX clamp
// and IQ notes in its errata section); register numbers were checked against RadioLib (MIT). Both boards' modules
// have a TCXO on DIO3 and switch to transmit on DIO2:
//   T-Deck: CS 9, BUSY 13, RESET 17, DIO1 45, on the bus it shares with the display and the microSD.
//   T-Beam 1W: CS 15, BUSY 38, RESET 3, DIO1 1, on the bus it shares with the microSD. DIO2 switches in its 1 W
//   amplifier, which LilyGO says needs more than 800 us to settle (the ramp here is 1.7 ms) and is damaged if driven
//   before the switch is over; the board's GPIO 21 runs its LNA, on only to receive (hw_rf_mode). LilyGO's own
//   firmware drives it with the SX1262 at 22 dBm, the most this driver sets, for its 32 dBm out.
//
// The task is the link's PHY (docs/air-link.md): it listens on the calling level, hands each header to tl_link,
// switches to the level a header announces for its blocks, and sends what tl_link_poll gives it after listening
// first. Nothing stays keyed for 2 minutes: each burst is under 10 s and a guard stops any transmission at 120 s.
#include "app.h"
#include "hw_bus.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "rom/ets_sys.h"

static const char *TAG = "radio";
#if KD_TBEAM1W
#define PIN_CS 15
#define PIN_BUSY 38
#define PIN_RST 3
#define PIN_DIO1 1
#define PA_RAMP 0x06	// 1700 us: the amplifier settles before the drive is up
#else
#define PIN_CS 9
#define PIN_BUSY 13
#define PIN_RST 17
#define PIN_DIO1 45
#define PA_RAMP 0x04	// 200 us
#endif

radio_state_t R;
tl_link_t LINK;
static spi_device_handle_t sx;
static TaskHandle_t task;
static uint8_t cur_type = 0xFF;	// packet type set now

// ---- SPI ----------------------------------------------------------------------------------------------------------
static bool wait_busy(uint32_t ms)
{
	uint32_t t0 = hw_ms();
	while (gpio_get_level(PIN_BUSY)) {
		if (hw_ms() - t0 > ms)
			return false;
		ets_delay_us(20);
	}
	return true;
}

static bool xfer(const uint8_t *tx, uint8_t *rx, int n)
{
	if (!wait_busy(50))
		return false;
	spi_transaction_t t = { .length = (size_t)n * 8, .tx_buffer = tx, .rx_buffer = rx };
	return spi_device_polling_transmit(sx, &t) == ESP_OK;
}

static bool cmd(uint8_t op, const uint8_t *p, int n)
{
	uint8_t b[264];
	b[0] = op;
	if (n)
		memcpy(b + 1, p, (size_t)n);
	return xfer(b, NULL, n + 1);
}

static bool cmd_read(uint8_t op, uint8_t *out, int n)
{
	uint8_t tx[16] = { op }, rx[16];
	if (!xfer(tx, rx, n + 2))
		return false;
	memcpy(out, rx + 2, (size_t)n);
	return true;
}

static void reg_write(uint16_t a, const uint8_t *d, int n)
{
	uint8_t b[16] = { (uint8_t)(a >> 8), (uint8_t)a };
	memcpy(b + 2, d, (size_t)n);
	cmd(0x0D, b, n + 2);
}

static uint8_t reg_read(uint16_t a)
{
	uint8_t tx[5] = { 0x1D, (uint8_t)(a >> 8), (uint8_t)a, 0, 0 }, rx[5];
	xfer(tx, rx, 5);
	return rx[4];
}

static void buf_write(const uint8_t *d, int n)
{
	uint8_t b[260] = { 0x0E, 0x00 };
	memcpy(b + 2, d, (size_t)n);
	xfer(b, NULL, n + 2);
}

static void buf_read(uint8_t off, uint8_t *d, int n)
{
	static uint8_t tx[260], rx[260];
	memset(tx, 0, sizeof(tx));
	tx[0] = 0x1E;
	tx[1] = off;
	xfer(tx, rx, n + 3);
	memcpy(d, rx + 3, (size_t)n);
}

static uint16_t irq_get(void)
{
	uint8_t b[2] = { 0, 0 };
	cmd_read(0x12, b, 2);
	return (uint16_t)((b[0] << 8) | b[1]);
}

static void irq_clear(void)
{
	static const uint8_t all[2] = { 0x43, 0xFF };
	cmd(0x02, all, 2);
}

static void standby(void)
{
	static const uint8_t xosc[1] = { 0x01 };
	cmd(0x80, xosc, 1);
}

static void IRAM_ATTR dio1_isr(void *arg)
{
	(void)arg;
	BaseType_t hp = pdFALSE;
	if (task)
		vTaskNotifyGiveFromISR(task, &hp);
	portYIELD_FROM_ISR(hp);
}

// ---- Setup --------------------------------------------------------------------------------------------------------
static void set_freq(void)
{
	uint32_t f = S.freq_hz;
	int64_t corr = (int64_t)f * S.trim_cppm / 100000000LL;
	f = (uint32_t)((int64_t)f - corr);
	uint8_t img[2];
	if (f < 446000000u) { img[0] = 0x6B; img[1] = 0x6F; }
	else if (f < 520000000u) { img[0] = 0x75; img[1] = 0x81; }
	else if (f < 800000000u) { img[0] = 0xC1; img[1] = 0xC5; }
	else if (f < 890000000u) { img[0] = 0xD7; img[1] = 0xDB; }
	else { img[0] = 0xE1; img[1] = 0xE9; }
	standby();
	cmd(0x98, img, 2);
	uint32_t frf = (uint32_t)(((uint64_t)f << 25) / 32000000u);
	uint8_t b[4] = { (uint8_t)(frf >> 24), (uint8_t)(frf >> 16), (uint8_t)(frf >> 8), (uint8_t)frf };
	cmd(0x86, b, 4);
	int8_t p = app_bench() ? -9 : hw_rf_drive_dbm(S.power_dbm);
	if (p > 22)
		p = 22;
	if (p < -9)
		p = -9;
	uint8_t tp[2] = { (uint8_t)p, PA_RAMP };
	cmd(0x8E, tp, 2);
}

static bool sx_init(void)
{
	gpio_set_direction(PIN_RST, GPIO_MODE_OUTPUT);
	gpio_set_direction(PIN_BUSY, GPIO_MODE_INPUT);
	gpio_set_level(PIN_RST, 0);
	hw_delay_ms(2);
	gpio_set_level(PIN_RST, 1);
	hw_delay_ms(10);
	if (!wait_busy(100))
		return false;
	static const uint8_t rc[1] = { 0x00 };
	cmd(0x80, rc, 1);
	static const uint8_t tcxo[4] = { 0x02, 0x00, 0x01, 0x40 };	// 1.8 V, 5 ms
	cmd(0x97, tcxo, 4);
	static const uint8_t cal[1] = { 0x7F };
	cmd(0x89, cal, 1);
	hw_delay_ms(5);
	uint8_t err[2];
	cmd_read(0x17, err, 2);
	if (err[1] & 0x20) {	// XOSC start error: no TCXO answered
		ESP_LOGW(TAG, "TCXO did not start (errors %02x%02x)", err[0], err[1]);
		snprintf(R.err, sizeof(R.err), "TCXO error %02x%02x", err[0], err[1]);
	}
	static const uint8_t clr[2] = { 0, 0 };
	cmd(0x07, clr, 2);
	static const uint8_t dcdc[1] = { 0x01 }, rfsw[1] = { 0x01 }, base[2] = { 0, 0 }, pa[4] = { 0x04, 0x07, 0x00, 0x01 };
	cmd(0x96, dcdc, 1);
	cmd(0x9D, rfsw, 1);
	cmd(0x8F, base, 2);
	cmd(0x95, pa, 4);
	uint8_t clamp = reg_read(0x08D8) | 0x1E;	// datasheet errata: PA clamping with antenna mismatch
	reg_write(0x08D8, &clamp, 1);
	static const uint8_t ocp[1] = { 0x38 }, gain[1] = { 0x96 };
	reg_write(0x08E7, ocp, 1);	// 140 mA
	reg_write(0x08AC, gain, 1);	// boosted receive gain
	// DIO1: TX done, RX done, timeout, CRC error, header error
	static const uint8_t irq[8] = { 0x02, 0x63, 0x02, 0x63, 0, 0, 0, 0 };
	cmd(0x08, irq, 8);
	set_freq();
	uint8_t tx[2] = { 0xC0, 0 }, rx[2];
	xfer(tx, rx, 2);
	return rx[1] != 0x00 && rx[1] != 0xFF;
}

// One packet's settings: the level, and how long (bytes the chip moves, after Manchester); hdr: the header's sync
static void configure(uint8_t level, bool hdr, unsigned len)
{
	const tl_level_t *l = &tl_levels[level];
	standby();
	uint8_t type = l->mod == TL_MOD_LORA ? 1 : 0;
	if (type != cur_type) {
		cmd(0x8A, &type, 1);
		cur_type = type;
	}
	if (type == 1) {
		uint8_t ldro = (((1u << l->sf) * 1000u) / (l->rate / 1000u)) > 16000u ? 1 : 0;
		uint8_t mp[4] = { l->sf, 0x09 /* 20.8 kHz */, 0x01 /* 4/5 */, ldro };
		cmd(0x8B, mp, 4);
		uint16_t pre = hdr ? 8 : l->preamble;
		uint8_t pp[6] = { (uint8_t)(pre >> 8), (uint8_t)pre, 0x00 /* explicit */, (uint8_t)len, 0x01 /* CRC */, 0x00 };
		cmd(0x8C, pp, 6);
		static const uint8_t sw[2] = { 0x14, 0x24 };	// sync word 0x12
		reg_write(0x0740, sw, 2);
		uint8_t iq = reg_read(0x0736) | 0x04;	// standard IQ (datasheet errata)
		reg_write(0x0736, &iq, 1);
		return;
	}
	uint32_t br = (uint32_t)((32ull * 32000000u) / l->rate);
	uint32_t fd = (uint32_t)(((uint64_t)l->fdev << 25) / 32000000u);
	uint8_t bw;
	switch (level) {
	case TL_L_FSK4K8: bw = 0x16; break;	// 11.7 kHz
	case TL_L_FSK9K6: bw = 0x1D; break;	// 19.5 kHz
	case TL_L_FSK15K: bw = 0x15; break;	// 23.4 kHz
	default: bw = 0x0E; break;		// 14.6 kHz: the shared level (+-4 kHz at 2000 chips/s, with drift)
	}
	uint8_t mp[8] = { (uint8_t)(br >> 16), (uint8_t)(br >> 8), (uint8_t)br, 0x09 /* BT 0.5 */, bw,
			  (uint8_t)(fd >> 16), (uint8_t)(fd >> 8), (uint8_t)fd };
	cmd(0x8B, mp, 8);
	bool man = l->mod == TL_MOD_MANCH;
	uint16_t pre = man ? (hdr ? TL_HDR_PREAMBLE : TL_MANCH_GAP_CHIPS) : TL_FSK_PREAMBLE;
	uint8_t pp[9] = { (uint8_t)(pre >> 8), (uint8_t)pre, 0x05 /* detect 16 bits */, 32, 0x00, 0x00 /* fixed */,
			  (uint8_t)len, 0x01 /* no CRC: ours is inside */, man ? 0x00 : 0x01 /* whitening */ };
	cmd(0x8C, pp, 9);
	uint32_t sync = man ? tl_man_word16(hdr ? TL_SYNC_HDR_WORD : TL_SYNC_BLK_WORD) : TL_SYNC_FSK;
	uint8_t sw[4] = { (uint8_t)(sync >> 24), (uint8_t)(sync >> 16), (uint8_t)(sync >> 8), (uint8_t)sync };
	reg_write(0x06C0, sw, 4);
}

static unsigned hdr_len(void) { return tl_levels[S.calling].mod == TL_MOD_MANCH ? 2 * TL_HDR_LEN : TL_HDR_LEN; }

static void rx_start(void)
{
	hw_rf_mode(HW_RF_RX);
	irq_clear();
	static const uint8_t cont[3] = { 0xFF, 0xFF, 0xFF };
	cmd(0x82, cont, 3);
	R.state = RADIO_IDLE;
}

static void listen_calling(void)
{
	configure(S.calling, true, hdr_len());
	rx_start();
}

static bool read_packet(uint8_t *buf, unsigned *len, int *rssi)
{
	uint8_t st[2];
	cmd_read(0x13, st, 2);
	*len = st[0];
	buf_read(st[1], buf, st[0]);
	uint8_t ps[3];
	cmd_read(0x14, ps, 3);
	*rssi = cur_type == 1 ? -(int)ps[0] / 2 : -(int)ps[2] / 2;
	return true;
}

// ---- Sending ------------------------------------------------------------------------------------------------------
static bool tx_one(uint8_t level, bool hdr, const uint8_t *data, unsigned n)
{
	uint8_t chips[255];
	const uint8_t *out = data;
	unsigned len = n;
	if (tl_levels[level].mod == TL_MOD_MANCH) {
		tl_man_encode(data, n, chips);
		out = chips;
		len = 2 * n;
	}
	configure(level, hdr, len);
	buf_write(out, (int)len);
	irq_clear();
	uint32_t air = tl_airtime_us(level, n, hdr ? (tl_levels[level].mod == TL_MOD_MANCH ? TL_HDR_PREAMBLE : 8) : 0);
	uint32_t to = (air * 3 / 2 + 200000u) / 16u;	// units of 15.625 us (x 1/16 is a little longer: safe)
	if (to > 0xFFFFFF)
		to = 0xFFFFFF;
	uint8_t t[3] = { (uint8_t)(to >> 16), (uint8_t)(to >> 8), (uint8_t)to };
	ulTaskNotifyTake(pdTRUE, 0);
	hw_rf_mode(HW_RF_TX);	// the LNA off before DIO2 switches the amplifier in
	cmd(0x83, t, 3);
	R.state = RADIO_TX;
	uint32_t limit = air / 1000u + 400u;
	for (;;) {
		if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(limit)))
			break;
		uint16_t irq = irq_get();
		if (irq & 0x0001)
			return true;
		if (irq & 0x0200)
			break;
	}
	standby();
	return false;
}

static bool channel_busy(void)
{
	uint8_t r = 0;
	cmd_read(0x15, &r, 1);
	int rssi = -(int)r / 2;
	return R.noise && rssi > R.noise + 10;
}

static void do_tx(const tl_tx_t *tx)
{
	uint32_t t0 = hw_ms();
	R.keyed_ms = 0;
	bool ok = tx_one(tx->calling, true, tx->hdr, TL_HDR_LEN);
	if (ok && tx->nblk) {
		ets_delay_us(TL_GAP_US);
		for (unsigned i = 0; i < tx->nblk && ok; i++) {
			ok = tx_one(tx->level, false, tx->blk[i], tx->blen);
			R.keyed_ms = hw_ms() - t0;
			if (R.keyed_ms > 120000u) {	// the 2-minute rule, whatever happens
				standby();
				break;
			}
		}
	}
	R.tx_count++;
	R.last_level = tx->nblk ? tx->level : tx->calling;
	if (!ok)
		snprintf(R.err, sizeof(R.err), "TX timeout");
}

// ---- Receiving ----------------------------------------------------------------------------------------------------
static void rx_blocks(const tl_rxplan_t *p)
{
	bool man = tl_levels[p->level].mod == TL_MOD_MANCH;
	configure(p->level, false, man ? 2u * p->blen : p->blen);
	rx_start();
	R.state = RADIO_RX;
	unsigned got = 0;
	while (got < p->nblk) {
		int32_t left = (int32_t)(p->until_ms - hw_ms());
		if (left <= 0)
			break;
		if (!ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(left)))
			break;
		uint16_t irq = irq_get();
		irq_clear();
		if (irq & 0x0002) {
			uint8_t raw[255], data[255], bad[255];
			unsigned len;
			int rssi;
			read_packet(raw, &len, &rssi);
			got++;
			R.rx_count++;
			R.last_rssi = (int16_t)rssi;
			if (irq & 0x0040) {	// LoRa CRC error
				R.bad_count++;
				continue;
			}
			const uint8_t *b = raw, *bf = NULL;
			if (man) {
				tl_man_decode(raw, p->blen, data, bad);
				b = data;
				bf = bad;
			}
			memcpy(data, b, p->blen);
			app_lock();
			tl_link_rx_block(&LINK, data, bf, rssi, hw_ms());
			app_unlock();
		}
	}
	app_lock();
	tl_link_rx_end(&LINK, hw_ms());
	app_unlock();
	listen_calling();
}

static void on_header_irq(void)
{
	uint16_t irq = irq_get();
	irq_clear();
	if (!(irq & 0x0002))
		return;
	uint8_t raw[255], data[TL_HDR_LEN], bad[TL_HDR_LEN];
	unsigned len;
	int rssi;
	read_packet(raw, &len, &rssi);
	R.last_rssi = (int16_t)rssi;
	if (irq & 0x0040)
		return;
	const uint8_t *bf = NULL;
	if (tl_levels[S.calling].mod == TL_MOD_MANCH) {
		tl_man_decode(raw, TL_HDR_LEN, data, bad);
		bf = bad;
	} else {
		memcpy(data, raw, TL_HDR_LEN);
	}
	tl_rxplan_t plan;
	app_lock();
	bool more = tl_link_rx_header(&LINK, data, bf, rssi, hw_ms(), &plan);
	app_unlock();
	R.rx_count++;
	if (more)
		rx_blocks(&plan);
}

// ---- The task -----------------------------------------------------------------------------------------------------
static void deliver_cb(void *ctx, const char *src, const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len,
		       uint8_t level, int rssi)
{
	(void)ctx;
	aprs_on_deliver(src, dst, ptype, data, len, level, rssi);
}

static void status_cb(void *ctx, int handle, int state, uint32_t done, uint32_t total, uint8_t level)
{
	(void)ctx;
	aprs_on_status(handle, state, done, total, level);
}

static uint32_t rand_cb(void *ctx) { (void)ctx; return hw_rand(); }

void radio_reconfigure(void)
{
	char call[TL_CALL_LEN];
	app_mycall(call);
	app_lock();
	tl_link_set_call(&LINK, call[0] ? call : "NOCALL");
	tl_link_set_levels(&LINK, S.calling, S.top);
	app_unlock();
	// the radio task sees the new frequency, power and calling level itself (cfg_seen)
}

static void radio_task(void *arg)
{
	(void)arg;
	int noise_min = 0;
	uint32_t noise_t = hw_ms(), cfg_seen = 0;
	bool was_off = false;
	listen_calling();
	for (;;) {
		uint32_t now = hw_ms();
		app_lock();
		uint32_t wait = tl_link_next_ms(&LINK, now, 50);
		app_unlock();
		uint32_t bits = 0;
		BaseType_t got = xTaskNotifyWait(0, 0xFFFFFFFFu, &bits, pdMS_TO_TICKS(wait ? wait : 1));
		if (cfg_seen != S.freq_hz + (uint32_t)S.calling + (uint32_t)S.power_dbm + (uint32_t)S.trim_cppm) {
			cfg_seen = S.freq_hz + (uint32_t)S.calling + (uint32_t)S.power_dbm + (uint32_t)S.trim_cppm;
			set_freq();
			listen_calling();
		}
		if (!S.radio_on) {
			standby();
			hw_rf_mode(HW_RF_OFF);
			R.state = RADIO_OFF;
			was_off = true;
			hw_delay_ms(200);
			continue;
		}
		if (was_off) {	// turned back on: listening again
			was_off = false;
			listen_calling();
		}
		if (got == pdTRUE || gpio_get_level(PIN_DIO1))
			on_header_irq();
		// the idle noise, as the lowest reading over 5 s
		uint8_t r = 0;
		cmd_read(0x15, &r, 1);
		int rssi = -(int)r / 2;
		if (noise_min == 0 || rssi < noise_min)
			noise_min = rssi;
		if (hw_ms() - noise_t > 5000) {
			R.noise = (int16_t)noise_min;
			app_lock();
			tl_link_set_noise(&LINK, noise_min);
			app_unlock();
			noise_min = 0;
			noise_t = hw_ms();
		}
		tl_tx_t *tx = NULL;
		app_lock();
		bool go = tl_link_poll(&LINK, hw_ms(), &tx);
		app_unlock();
		if (go) {
			if (!hw_rf_tx_ok()) {	// the amplifier too hot: the link tries again later
				snprintf(R.err, sizeof(R.err), "Too hot to send");
				app_lock();
				tl_link_tx_deferred(&LINK, hw_ms());
				app_unlock();
			} else if (channel_busy()) {
				app_lock();
				tl_link_tx_deferred(&LINK, hw_ms());
				app_unlock();
			} else {
				do_tx(tx);
				app_lock();
				tl_link_tx_done(&LINK, hw_ms());
				app_unlock();
			}
			listen_calling();
		}
	}
}

int radio_send(const char *dst, uint8_t ptype, const uint8_t *data, uint32_t len, bool reliable)
{
	// No wake-up: the radio task looks at the queue at least every 50 ms, and a notification here would end a
	// transmission or a block reception that is waiting on its own (DIO1) notification
	app_lock();
	int h = tl_link_send(&LINK, dst, ptype, data, len, reliable, hw_ms());
	app_unlock();
	return h;
}

void radio_start(void)
{
	memset(&R, 0, sizeof(R));
	tl_cfg_t c = { .top = S.top, .calling = S.calling, .deliver = deliver_cb, .status = status_cb, .rand32 = rand_cb };
	char call[TL_CALL_LEN];
	app_mycall(call);
	snprintf(c.mycall, sizeof(c.mycall), "%s", call[0] ? call : "NOCALL");
	tl_link_init(&LINK, &c);
	spi_device_interface_config_t dev = { .clock_speed_hz = 8000000, .mode = 0, .spics_io_num = PIN_CS, .queue_size = 2 };
	if (spi_bus_add_device(hw_spi_host, &dev, &sx) != ESP_OK)
		return;
	gpio_config_t io = { .pin_bit_mask = 1ULL << PIN_DIO1, .mode = GPIO_MODE_INPUT, .intr_type = GPIO_INTR_POSEDGE };
	gpio_config(&io);
	R.present = sx_init();
	ESP_LOGI(TAG, "SX1262: %s", R.present ? "ready" : "not found");
	if (!R.present) {
		snprintf(R.err, sizeof(R.err), "No radio chip");
		return;
	}
	xTaskCreatePinnedToCore(radio_task, "radio", 6144, NULL, 10, &task, 1);
	gpio_isr_handler_add(PIN_DIO1, dio1_isr, NULL);
}
