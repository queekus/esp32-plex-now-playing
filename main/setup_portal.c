#include "setup_portal.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "lvgl.h"
#include "settings.h"
#include "ui.h"

static const char *TAG = "setup";

static wifi_ap_record_t s_aps[20];
static uint16_t s_ap_count;

static const char PAGE_HEAD[] =
    "<!doctype html><html lang=en><meta charset=utf-8><meta name=viewport content='width=device-width'>"
    "<title>Now Playing setup</title><style>"
    "body{font:16px system-ui;max-width:26em;margin:2em auto;padding:0 1em;background:#111;color:#eee}"
    "label{display:block;margin:1.1em 0 .3em}input[type=text],input[type=password],input[type=number]"
    "{width:100%;box-sizing:border-box;padding:.7em;font-size:16px;border-radius:6px;border:1px solid #555;"
    "background:#222;color:#eee}small{color:#aaa}button{margin-top:1.5em;width:100%;padding:.9em;font-size:16px;"
    "border:0;border-radius:6px;background:#e5a00d;color:#111;font-weight:600}</style>"
    "<h1>Now Playing setup</h1>";

// Sends text with HTML special characters escaped; network names can contain anything.
static void send_escaped(httpd_req_t *r, const char *s)
{
    for (; *s; s++) {
        char c[7];
        if (strchr("<>&\"'", *s)) snprintf(c, sizeof(c), "&#%d;", *s);
        else c[0] = *s, c[1] = 0;
        httpd_resp_sendstr_chunk(r, c);
    }
}

static void send_input(httpd_req_t *r, const char *label, const char *attrs, const char *value)
{
    httpd_resp_sendstr_chunk(r, "<label>");
    httpd_resp_sendstr_chunk(r, label);
    httpd_resp_sendstr_chunk(r, "</label><input ");
    httpd_resp_sendstr_chunk(r, attrs);
    httpd_resp_sendstr_chunk(r, " value=\"");
    send_escaped(r, value);
    httpd_resp_sendstr_chunk(r, "\">");
}

static esp_err_t get_page(httpd_req_t *r)
{
    const settings_t *s = &g_settings;
    char number[8];
    httpd_resp_set_type(r, "text/html");
    httpd_resp_sendstr_chunk(r, PAGE_HEAD);
    httpd_resp_sendstr_chunk(r, "<form method=post action=/save autocomplete=off>");
    send_input(r, "Wi-Fi network <small>(2.4 GHz)</small>", "type=text name=ssid list=nets maxlength=32 required", s->ssid);
    httpd_resp_sendstr_chunk(r, "<datalist id=nets>");
    for (int i = 0; i < s_ap_count; i++) {
        httpd_resp_sendstr_chunk(r, "<option value=\"");
        send_escaped(r, (const char *)s_aps[i].ssid);
        httpd_resp_sendstr_chunk(r, "\">");
    }
    httpd_resp_sendstr_chunk(r, "</datalist>");
    send_input(r, s->ssid[0] ? "Wi-Fi password <small>(leave empty to keep the saved one)</small>" : "Wi-Fi password",
               "type=password name=pass maxlength=64", "");
    send_input(r, "Show what this Plex user is playing", "type=text name=user maxlength=63 required", s->plex_user);
    send_input(r, "Plex server address <small>(optional, found automatically)</small>",
               "type=text name=url maxlength=127 placeholder='http://192.168.1.10:32400'", s->server_url);
    snprintf(number, sizeof(number), "%d", s->brightness);
    send_input(r, "Brightness, 10 to 100", "type=number name=bright min=10 max=100", number);
    httpd_resp_sendstr_chunk(r, "<label><input type=checkbox name=flip value=1");
    if (s->flip) httpd_resp_sendstr_chunk(r, " checked");
    httpd_resp_sendstr_chunk(r, "> Turn the picture upside down</label>");
    if (s->token[0]) {
        httpd_resp_sendstr_chunk(r, "<label><input type=checkbox name=signout value=1> Sign out of Plex</label>");
    }
    httpd_resp_sendstr_chunk(r, "<button>Save and restart</button></form></html>");
    return httpd_resp_sendstr_chunk(r, NULL);
}

static int hex(char c)
{
    return isdigit((unsigned char)c) ? c - '0' : tolower((unsigned char)c) - 'a' + 10;
}

// Reads one field of a form body. Returns false if it is missing.
static bool form_get(const char *body, const char *key, char *out, size_t size)
{
    size_t klen = strlen(key);
    out[0] = 0;
    for (const char *p = body; p; p = strchr(p, '&') ? strchr(p, '&') + 1 : NULL) {
        if (strncmp(p, key, klen) || p[klen] != '=') continue;
        size_t n = 0;
        for (p += klen + 1; *p && *p != '&' && n + 1 < size; p++) {
            if (*p == '+') {
                out[n++] = ' ';
            } else if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
                out[n++] = (char)(hex(p[1]) << 4 | hex(p[2]));
                p += 2;
            } else {
                out[n++] = *p;
            }
        }
        out[n] = 0;
        return true;
    }
    return false;
}

static void trim(char *s)
{
    char *start = s;
    while (isspace((unsigned char)*start)) start++;
    memmove(s, start, strlen(start) + 1);
    for (size_t n = strlen(s); n && isspace((unsigned char)s[n - 1]); n--) s[n - 1] = 0;
}

static void restart_task(void *arg)
{
    vTaskDelay(pdMS_TO_TICKS(1500));  // let the answer reach the phone
    esp_restart();
}

static esp_err_t post_save(httpd_req_t *r)
{
    char body[1600];
    if (r->content_len >= sizeof(body)) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Too long");
    size_t got = 0;
    while (got < r->content_len) {
        int n = httpd_req_recv(r, body + got, r->content_len - got);
        if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (n <= 0) return ESP_FAIL;
        got += n;
    }
    body[got] = 0;

    settings_t s = g_settings;
    char v[sizeof(s.server_url)];
    if (!form_get(body, "ssid", v, sizeof(s.ssid)) || !v[0]) {
        return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Enter a Wi-Fi network");
    }
    bool new_network = strcmp(v, s.ssid) != 0;
    strlcpy(s.ssid, v, sizeof(s.ssid));
    if (form_get(body, "pass", v, sizeof(s.password)) && (v[0] || new_network)) {
        strlcpy(s.password, v, sizeof(s.password));
    }
    if (form_get(body, "user", v, sizeof(s.plex_user))) {
        trim(v);
        if (v[0]) strlcpy(s.plex_user, v, sizeof(s.plex_user));
    }
    if (!s.plex_user[0]) return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "Enter a Plex user");
    if (form_get(body, "url", v, sizeof(s.server_url))) {
        trim(v);
        while (v[0] && v[strlen(v) - 1] == '/') v[strlen(v) - 1] = 0;
        if (v[0] && strncmp(v, "http://", 7) && strncmp(v, "https://", 8)) {
            return httpd_resp_send_err(r, HTTPD_400_BAD_REQUEST, "The server address must start with http:// or https://");
        }
        strlcpy(s.server_url, v, sizeof(s.server_url));
    }
    if (form_get(body, "bright", v, 8) && atoi(v) >= 10 && atoi(v) <= 100) s.brightness = atoi(v);
    s.flip = form_get(body, "flip", v, 8);
    if (form_get(body, "signout", v, 8)) s.token[0] = 0;
    g_settings = s;
    settings_save();

    httpd_resp_set_type(r, "text/html");
    httpd_resp_sendstr_chunk(r, PAGE_HEAD);
    httpd_resp_sendstr_chunk(r, "<p>Saved. The display is restarting; follow the steps on its screen.</p></html>");
    httpd_resp_sendstr_chunk(r, NULL);
    xTaskCreate(restart_task, "restart", 3072, NULL, 5, NULL);
    return ESP_OK;
}

static esp_err_t redirect(httpd_req_t *r, httpd_err_code_t err)
{
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", "http://192.168.4.1/");
    return httpd_resp_sendstr(r, "Open http://192.168.4.1/");
}

// Answers every DNS question with our own address, so phones open the page by themselves.
static void dns_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in addr = {.sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = INADDR_ANY};
    if (sock < 0 || bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGW(TAG, "DNS server failed to start");
        vTaskDelete(NULL);
    }
    static uint8_t q[512 + 16];
    for (;;) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int n = recvfrom(sock, q, 512, 0, (struct sockaddr *)&from, &flen);
        if (n < 17 || (q[2] & 0x80)) continue;
        int end = 12;
        while (end < n && q[end]) end += q[end] + 1;  // skip the name
        end += 5;                                      // zero byte, type, class
        if (end > n) continue;
        bool is_a = q[end - 4] == 0 && q[end - 3] == 1;
        q[2] = 0x84;
        q[3] = 0;
        memset(q + 4, 0, 8);
        q[5] = 1;
        q[7] = is_a;
        if (is_a) {
            static const uint8_t answer[16] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4, 192, 168, 4, 1};
            memcpy(q + end, answer, sizeof(answer));
            end += sizeof(answer);
        }
        sendto(sock, q, end, 0, (struct sockaddr *)&from, flen);
    }
}

void setup_portal_run(void)
{
    esp_netif_create_default_wifi_ap();
    esp_netif_create_default_wifi_sta();
    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));

    uint8_t mac[6];
    char password[12];
    wifi_config_t ap = {.ap = {.max_connection = 4, .authmode = WIFI_AUTH_WPA2_PSK, .channel = 1}};
    ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP));
    snprintf((char *)ap.ap.ssid, sizeof(ap.ap.ssid), "NowPlaying-%02X%02X", mac[4], mac[5]);
    snprintf(password, sizeof(password), "%08lu", (unsigned long)(esp_random() % 100000000));
    strlcpy((char *)ap.ap.password, password, sizeof(ap.ap.password));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap));
    ESP_ERROR_CHECK(esp_wifi_start());

    s_ap_count = sizeof(s_aps) / sizeof(s_aps[0]);
    if (esp_wifi_scan_start(NULL, true) != ESP_OK || esp_wifi_scan_get_ap_records(&s_ap_count, s_aps) != ESP_OK) {
        s_ap_count = 0;
    }

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;
    cfg.lru_purge_enable = true;
    httpd_handle_t server;
    ESP_ERROR_CHECK(httpd_start(&server, &cfg));
    const httpd_uri_t page = {.uri = "/", .method = HTTP_GET, .handler = get_page};
    const httpd_uri_t save = {.uri = "/save", .method = HTTP_POST, .handler = post_save};
    httpd_register_uri_handler(server, &page);
    httpd_register_uri_handler(server, &save);
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, redirect);
    xTaskCreate(dns_task, "dns", 4096, NULL, 5, NULL);

    lv_lock();
    ui_show_wifi_setup((char *)ap.ap.ssid, password);
    lv_unlock();
    for (;;) vTaskDelay(portMAX_DELAY);
}
