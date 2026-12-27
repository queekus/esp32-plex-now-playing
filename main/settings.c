#include "settings.h"

#include <stdio.h>
#include <string.h>
#include "esp_check.h"
#include "esp_random.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NS "plexdisp"

settings_t g_settings;

static void get_str(nvs_handle_t h, const char *key, char *out, size_t size, const char *fallback)
{
    size_t len = size;
    if (nvs_get_str(h, key, out, &len) != ESP_OK) {
        strlcpy(out, fallback, size);
    }
}

void settings_load(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    nvs_handle_t h;
    ESP_ERROR_CHECK(nvs_open(NS, NVS_READWRITE, &h));
    settings_t *s = &g_settings;
    get_str(h, "ssid", s->ssid, sizeof(s->ssid), "");
    get_str(h, "pass", s->password, sizeof(s->password), "");
    get_str(h, "user", s->plex_user, sizeof(s->plex_user), "");
    get_str(h, "url", s->server_url, sizeof(s->server_url), "");
    get_str(h, "token", s->token, sizeof(s->token), "");
    get_str(h, "cid", s->client_id, sizeof(s->client_id), "");
    uint8_t v = 0;
    s->flip = nvs_get_u8(h, "flip", &v) == ESP_OK && v;
    s->brightness = nvs_get_u8(h, "bright", &v) == ESP_OK ? v : 100;
    nvs_close(h);

    if (!s->client_id[0]) {
        uint32_t r[4];
        esp_fill_random(r, sizeof(r));
        snprintf(s->client_id, sizeof(s->client_id), "%08lx-%04lx-%04lx-%04lx-%08lx",
                 (unsigned long)r[0], (unsigned long)(r[1] >> 16), (unsigned long)(r[1] & 0xffff),
                 (unsigned long)(r[2] >> 16), (unsigned long)r[3]);
        settings_save();
    }
}

void settings_save(void)
{
    const settings_t *s = &g_settings;
    nvs_handle_t h;
    ESP_ERROR_CHECK(nvs_open(NS, NVS_READWRITE, &h));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(h, "ssid", s->ssid));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(h, "pass", s->password));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(h, "user", s->plex_user));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(h, "url", s->server_url));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(h, "token", s->token));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_str(h, "cid", s->client_id));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_u8(h, "flip", s->flip));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_set_u8(h, "bright", s->brightness));
    ESP_ERROR_CHECK_WITHOUT_ABORT(nvs_commit(h));
    nvs_close(h);
}

void settings_request_setup(void)
{
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "setup", 1);
        nvs_commit(h);
        nvs_close(h);
    }
}

bool settings_take_setup_request(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open(NS, NVS_READWRITE, &h) == ESP_OK) {
        if (nvs_get_u8(h, "setup", &v) == ESP_OK) {
            nvs_erase_key(h, "setup");
            nvs_commit(h);
        }
        nvs_close(h);
    }
    return v != 0;
}
