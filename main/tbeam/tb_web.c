// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Kerchunk Deck Authors
//
// The Wi-Fi settings page. An access point (WPA2, channel 6, two phones at most), a DNS answer of 192.168.4.1 for
// every name (so the phone's captive-portal check finds the page and opens it), and a small HTTP server:
//   GET  /               the page (tbeam/settings.html, built into the firmware)
//   GET  /api/settings   every setting the page shows, as JSON
//   POST /api/settings   the ones that changed (JSON; the header X-Kerchunk: 1), through the same checks the buttons
//                        use (tb_set_*); the answer is every setting again, with what was refused
//   GET  /api/status     battery, GPS, the amplifier's temperature, the radio
//   anything else        a redirect to the page
// Every request keeps it on for TB_WIFI_MIN more minutes. All of it stops, the radio included, when the screen
// closes (tb_web_stop).
#include "tb_web.h"
#include "tb_json.h"
#include "tb_settings.h"
#include "app.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "cJSON.h"

static const char *TAG = "web";
extern const char page_start[] asm("_binary_settings_html_start");
extern const char page_end[] asm("_binary_settings_html_end");

static bool on, inited;
static httpd_handle_t httpd;
static esp_netif_t *netif;
static volatile bool dns_run, dns_alive;
static char ssid[33];
static volatile uint32_t last_ms;
static volatile int clients;

bool tb_web_on(void) { return on; }
const char *tb_web_ssid(void) { return ssid; }
int tb_web_clients(void) { return clients; }

uint32_t tb_web_left_s(void)
{
	if (!on)
		return 0;
	uint32_t idle = (hw_ms() - last_ms) / 1000u, max = TB_WIFI_MIN * 60u;
	return idle >= max ? 0 : max - idle;
}

static void wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
	(void)arg;
	(void)base;
	(void)data;
	if (id == WIFI_EVENT_AP_STACONNECTED)
		clients++;
	else if (id == WIFI_EVENT_AP_STADISCONNECTED && clients > 0)
		clients--;
	last_ms = hw_ms();
	ui_dirty_from_task();
}

// ---- DNS: every name is the T-Beam --------------------------------------------------------------------------------
static void dns_task(void *arg)
{
	(void)arg;
	int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_ANY) };
	struct timeval tv = { .tv_sec = 0, .tv_usec = 500000 };
	if (s >= 0) {
		setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
		if (bind(s, (struct sockaddr *)&a, sizeof(a)) != 0) {
			close(s);
			s = -1;
		}
	}
	uint8_t q[512];
	while (dns_run && s >= 0) {
		struct sockaddr_in from;
		socklen_t fl = sizeof(from);
		int n = recvfrom(s, q, sizeof(q) - 16, 0, (struct sockaddr *)&from, &fl);
		if (n < 12 || (q[2] & 0x80) || q[4] != 0 || q[5] != 1)
			continue;	// not one question
		int i = 12;
		while (i < n && q[i])
			i += q[i] + 1;
		if (i + 5 > n)
			continue;
		uint16_t qtype = (uint16_t)((q[i + 1] << 8) | q[i + 2]);
		int end = i + 5;	// past the name's end, QTYPE and QCLASS
		q[2] = 0x84 | (q[2] & 0x01);	// a response, authoritative, the RD bit kept
		q[3] = 0x00;
		q[6] = 0;
		q[7] = 0;
		q[8] = q[9] = q[10] = q[11] = 0;
		int len = end;
		if (qtype == 1) {	// an A record: 192.168.4.1; other types get none
			static const uint8_t ans[16] = { 0xC0, 0x0C, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 192, 168, 4, 1 };
			memcpy(q + end, ans, sizeof(ans));
			q[7] = 1;
			len += (int)sizeof(ans);
		}
		sendto(s, q, (size_t)len, 0, (struct sockaddr *)&from, fl);
	}
	if (s >= 0)
		close(s);
	dns_alive = false;
	vTaskDelete(NULL);
}

// ---- JSON ---------------------------------------------------------------------------------------------------------
static void hit(void) { last_ms = hw_ms(); }

static esp_err_t send_json(httpd_req_t *r, cJSON *j)
{
	char *s = cJSON_PrintUnformatted(j);
	cJSON_Delete(j);
	httpd_resp_set_type(r, "application/json");
	httpd_resp_set_hdr(r, "Cache-Control", "no-store");
	esp_err_t e = httpd_resp_sendstr(r, s ? s : "{}");
	free(s);
	return e;
}

// ---- HTTP ---------------------------------------------------------------------------------------------------------
static esp_err_t h_page(httpd_req_t *r)
{
	hit();
	httpd_resp_set_type(r, "text/html; charset=utf-8");
	httpd_resp_set_hdr(r, "Cache-Control", "no-store");
	return httpd_resp_send(r, page_start, page_end - page_start - 1);	// EMBED_TXTFILES adds a 0 at the end
}

static esp_err_t h_get_settings(httpd_req_t *r)
{
	hit();
	return send_json(r, tb_json_settings());
}

static esp_err_t h_post_settings(httpd_req_t *r)
{
	hit();
	char hv[8] = "";
	if (httpd_req_get_hdr_value_str(r, "X-Kerchunk", hv, sizeof(hv)) != ESP_OK || strcmp(hv, "1") != 0) {
		httpd_resp_send_err(r, HTTPD_403_FORBIDDEN, "From the settings page only");
		return ESP_FAIL;
	}
	if (r->content_len <= 0 || r->content_len > 4096) {
		httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "No settings, or too much");
		return ESP_FAIL;
	}
	char *body = malloc((size_t)r->content_len + 1);
	if (!body)
		return httpd_resp_send_500(r);
	int got = 0;
	while (got < r->content_len) {
		int n = httpd_req_recv(r, body + got, (size_t)(r->content_len - got));
		if (n <= 0) {
			free(body);
			return ESP_FAIL;
		}
		got += n;
	}
	body[got] = 0;
	cJSON *j = cJSON_Parse(body);
	free(body);
	if (!j) {
		httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Not JSON");
		return ESP_FAIL;
	}
	cJSON *errs = cJSON_CreateArray();
	tb_json_apply(j, errs);
	cJSON_Delete(j);
	ui_dirty_from_task();
	cJSON *out = tb_json_settings();
	cJSON_AddItemToObject(out, "refused", errs);
	return send_json(r, out);
}

static esp_err_t h_status(httpd_req_t *r)
{
	hit();
	cJSON *j = tb_json_status();
	cJSON_AddNumberToObject(j, "left_s", tb_web_left_s());
	return send_json(r, j);
}

static esp_err_t h_other(httpd_req_t *r)
{
	// a phone's captive-portal check, or any other address: to the page
	hit();
	httpd_resp_set_status(r, "302 Found");
	httpd_resp_set_hdr(r, "Location", "http://" TB_WEB_IP "/");
	httpd_resp_set_hdr(r, "Cache-Control", "no-store");
	return httpd_resp_send(r, NULL, 0);
}

// ---- On and off ---------------------------------------------------------------------------------------------------
bool tb_web_start(void)
{
	if (on)
		return true;
	if (!inited) {
		esp_netif_init();
		esp_event_loop_create_default();
		esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event, NULL);
		inited = true;
	}
	tb_wifi_pw_make((uint32_t)esp_timer_get_time());
	if (S.call[0]) {
		snprintf(ssid, sizeof(ssid), "Kerchunk-%s", S.call);
	} else {
		uint8_t mac[6] = { 0 };
		esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
		snprintf(ssid, sizeof(ssid), "Kerchunk-%02X%02X", mac[4], mac[5]);
	}
	netif = esp_netif_create_default_wifi_ap();
	wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
	if (!netif || esp_wifi_init(&cfg) != ESP_OK) {
		ESP_LOGW(TAG, "Wi-Fi didn't start");
		if (netif)
			esp_netif_destroy_default_wifi(netif);
		netif = NULL;
		return false;
	}
	esp_wifi_set_storage(WIFI_STORAGE_RAM);
	wifi_config_t wc;
	memset(&wc, 0, sizeof(wc));
	snprintf((char *)wc.ap.ssid, sizeof(wc.ap.ssid), "%s", ssid);
	wc.ap.ssid_len = (uint8_t)strlen(ssid);
	snprintf((char *)wc.ap.password, sizeof(wc.ap.password), "%s", T.wifi_pw);
	wc.ap.channel = 6;
	wc.ap.max_connection = 2;
	wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
	esp_wifi_set_mode(WIFI_MODE_AP);
	esp_wifi_set_config(WIFI_IF_AP, &wc);
	if (esp_wifi_start() != ESP_OK) {
		esp_wifi_deinit();
		esp_netif_destroy_default_wifi(netif);
		netif = NULL;
		return false;
	}
	httpd_config_t hc = HTTPD_DEFAULT_CONFIG();
	hc.uri_match_fn = httpd_uri_match_wildcard;
	hc.max_uri_handlers = 8;
	hc.stack_size = 8192;
	hc.lru_purge_enable = true;
	if (httpd_start(&httpd, &hc) == ESP_OK) {
		static const httpd_uri_t u[] = {
			{ .uri = "/", .method = HTTP_GET, .handler = h_page },
			{ .uri = "/api/settings", .method = HTTP_GET, .handler = h_get_settings },
			{ .uri = "/api/settings", .method = HTTP_POST, .handler = h_post_settings },
			{ .uri = "/api/status", .method = HTTP_GET, .handler = h_status },
			{ .uri = "/*", .method = HTTP_GET, .handler = h_other },
		};
		for (unsigned i = 0; i < sizeof(u) / sizeof(u[0]); i++)
			httpd_register_uri_handler(httpd, &u[i]);
	}
	dns_run = true;
	dns_alive = true;
	if (xTaskCreate(dns_task, "dns", 3072, NULL, 4, NULL) != pdPASS)
		dns_alive = false;
	clients = 0;
	last_ms = hw_ms();
	on = true;
	ESP_LOGI(TAG, "on: %s", ssid);
	return true;
}

void tb_web_stop(void)
{
	if (!on)
		return;
	on = false;
	dns_run = false;
	for (int i = 0; i < 20 && dns_alive; i++)
		hw_delay_ms(50);	// its socket times out every half second
	if (httpd) {
		httpd_stop(httpd);
		httpd = NULL;
	}
	esp_wifi_stop();
	esp_wifi_deinit();
	if (netif) {
		esp_netif_destroy_default_wifi(netif);
		netif = NULL;
	}
	clients = 0;
	ESP_LOGI(TAG, "off");
}
