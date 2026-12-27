#include "plex_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "settings.h"

static const char *TAG = "plex";

#define MAX_SERVERS 4
#define MAX_BODY    (1024 * 1024)

typedef struct {
    char *data;
    size_t len, cap;
    bool failed;
} body_t;

typedef struct {
    char url[192];
    char token[128];
    esp_http_client_handle_t http;  // kept open between polls
    body_t body;
} server_t;

static server_t s_servers[MAX_SERVERS];
static int s_server_count;

static esp_err_t on_http(esp_http_client_event_t *e)
{
    body_t *b = e->user_data;
    if (e->event_id != HTTP_EVENT_ON_DATA || b->failed) return ESP_OK;
    size_t need = b->len + e->data_len + 1;
    if (need > b->cap) {
        size_t cap = b->cap ? b->cap : 16 * 1024;
        while (cap < need) cap *= 2;
        char *p = cap <= MAX_BODY ? heap_caps_realloc(b->data, cap, MALLOC_CAP_SPIRAM) : NULL;
        if (!p) {
            b->failed = true;
            return ESP_OK;
        }
        b->data = p;
        b->cap = cap;
    }
    memcpy(b->data + b->len, e->data, e->data_len);
    b->len += e->data_len;
    b->data[b->len] = 0;
    return ESP_OK;
}

static void free_body(body_t *b)
{
    heap_caps_free(b->data);
    memset(b, 0, sizeof(*b));
}

static esp_http_client_handle_t open_client(const char *url, const char *token, int timeout_ms, body_t *body)
{
    const esp_http_client_config_t cfg = {
        .url = url,
        .timeout_ms = timeout_ms,
        .event_handler = on_http,
        .user_data = body,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t h = esp_http_client_init(&cfg);
    if (!h) return NULL;
    esp_http_client_set_header(h, "Accept", "application/json");
    esp_http_client_set_header(h, "X-Plex-Client-Identifier", g_settings.client_id);
    esp_http_client_set_header(h, "X-Plex-Product", "ESP32 Now Playing");
    esp_http_client_set_header(h, "X-Plex-Device", "ESP32-S3");
    esp_http_client_set_header(h, "X-Plex-Device-Name", "Now Playing display");
    if (token && token[0]) esp_http_client_set_header(h, "X-Plex-Token", token);
    return h;
}

// Returns the HTTP status, or -1 when there was no usable answer.
static int perform(esp_http_client_handle_t h, body_t *body)
{
    body->len = 0;
    body->failed = false;
    if (body->data) body->data[0] = 0;
    esp_err_t err = esp_http_client_perform(h);
    if (err != ESP_OK || body->failed) {
        ESP_LOGW(TAG, "Request failed: %s", body->failed ? "answer too large" : esp_err_to_name(err));
        return -1;
    }
    return esp_http_client_get_status_code(h);
}

static int request(esp_http_client_method_t method, const char *url, const char *token, body_t *body)
{
    esp_http_client_handle_t h = open_client(url, token, 10000, body);
    if (!h) return -1;
    esp_http_client_set_method(h, method);
    int status = perform(h, body);
    esp_http_client_cleanup(h);
    return status;
}

plex_err_t plex_pin_create(plex_pin_t *pin)
{
    body_t body = {0};
    plex_err_t result = PLEX_ERR_NETWORK;
    memset(pin, 0, sizeof(*pin));
    int status = request(HTTP_METHOD_POST, "https://plex.tv/api/v2/pins", NULL, &body);
    if (status == 200 || status == 201) {
        cJSON *root = cJSON_Parse(body.data);
        const cJSON *id = cJSON_GetObjectItem(root, "id");
        const char *code = cJSON_GetStringValue(cJSON_GetObjectItem(root, "code"));
        const cJSON *expires = cJSON_GetObjectItem(root, "expiresIn");
        if (cJSON_IsNumber(id) && code) {
            pin->id = (long)id->valuedouble;
            pin->expires_in = cJSON_IsNumber(expires) ? expires->valueint : 600;
            strlcpy(pin->code, code, sizeof(pin->code));
            result = PLEX_OK;
        }
        cJSON_Delete(root);
    } else {
        ESP_LOGW(TAG, "Creating a sign-in code: HTTP %d", status);
    }
    free_body(&body);
    return result;
}

plex_err_t plex_pin_check(const plex_pin_t *pin, char *token, size_t size)
{
    char url[96];
    body_t body = {0};
    plex_err_t result = PLEX_ERR_NETWORK;
    token[0] = 0;
    snprintf(url, sizeof(url), "https://plex.tv/api/v2/pins/%ld", pin->id);
    int status = request(HTTP_METHOD_GET, url, NULL, &body);
    if (status == 200) {
        cJSON *root = cJSON_Parse(body.data);
        const char *t = cJSON_GetStringValue(cJSON_GetObjectItem(root, "authToken"));
        if (t) strlcpy(token, t, size);
        if (root) result = PLEX_OK;
        cJSON_Delete(root);
    } else if (status == 404) {
        result = PLEX_ERR_AUTH;  // the code expired
    }
    free_body(&body);
    return result;
}

static void close_server(server_t *s)
{
    if (s->http) esp_http_client_cleanup(s->http);
    s->http = NULL;
    free_body(&s->body);
}

static int poll_server(server_t *s)
{
    if (!s->http) s->http = open_client(s->url, s->token, 4000, &s->body);
    if (!s->http) return -1;
    int status = perform(s->http, &s->body);
    if (status < 0) close_server(s);
    return status;
}

// Adds a server if `base` answers. Returns the HTTP status.
static int try_server(const char *base, const char *token)
{
    server_t *s = &s_servers[s_server_count];
    memset(s, 0, sizeof(*s));
    snprintf(s->url, sizeof(s->url), "%s/status/sessions", base);
    strlcpy(s->token, token, sizeof(s->token));
    int status = poll_server(s);
    if (status == 200) {
        ESP_LOGI(TAG, "Using %s", base);
        s_server_count++;
    } else {
        ESP_LOGW(TAG, "%s: HTTP %d", base, status);
        close_server(s);
    }
    return status;
}

static plex_err_t discover(void)
{
    body_t body = {0};
    int status = request(HTTP_METHOD_GET, "https://clients.plex.tv/api/v2/resources?includeHttps=1",
                         g_settings.token, &body);
    plex_server_t *found = heap_caps_calloc(MAX_SERVERS, sizeof(*found), MALLOC_CAP_SPIRAM);
    int n = status == 200 && found && body.data ? plex_parse_servers(body.data, found, MAX_SERVERS) : -1;
    free_body(&body);

    plex_err_t result = PLEX_ERR_NETWORK;
    if (status == 401 || status == 403) {
        result = PLEX_ERR_AUTH;
    } else if (n == 0) {
        result = PLEX_ERR_NO_SERVER;
    }
    for (int i = 0; i < n; i++) {
        for (int c = 0; c < found[i].count; c++) {
            if (try_server(found[i].url[c], found[i].token) == 200) {
                result = PLEX_OK;
                break;
            }
        }
    }
    heap_caps_free(found);
    return result;
}

plex_err_t plex_connect(void)
{
    for (int i = 0; i < s_server_count; i++) close_server(&s_servers[i]);
    s_server_count = 0;
    if (!g_settings.server_url[0]) return discover();

    int status = try_server(g_settings.server_url, g_settings.token);
    if (status == 200) return PLEX_OK;
    return status == 401 || status == 403 ? PLEX_ERR_AUTH : PLEX_ERR_NETWORK;
}

plex_err_t plex_get_now_playing(now_playing_t *out)
{
    plex_err_t result = PLEX_ERR_NETWORK;
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < s_server_count; i++) {
        now_playing_t np;
        server_t *s = &s_servers[i];
        int status = poll_server(s);
        if (status == 401 || status == 403) {
            if (result != PLEX_OK) result = PLEX_ERR_AUTH;
        } else if (status == 200 && s->body.data && np_parse_sessions(s->body.data, g_settings.plex_user, &np)) {
            result = PLEX_OK;
            if (np.state > out->state) *out = np;
        }
    }
    return result;
}
