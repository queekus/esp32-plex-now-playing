#include "now_playing.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "cJSON.h"

static const char *str(const cJSON *o, const char *key)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(o, key));
    return s ? s : "";
}

// Plex sends some numbers as strings, depending on the server version.
static int64_t num(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsNumber(v)) return (int64_t)v->valuedouble;
    if (cJSON_IsString(v)) return atoll(v->valuestring);
    return 0;
}

static bool truthy(const cJSON *o, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (cJSON_IsString(v)) return !strcmp(v->valuestring, "1") || !strcmp(v->valuestring, "true");
    return cJSON_IsTrue(v) || (cJSON_IsNumber(v) && v->valuedouble != 0);
}

// Copies UTF-8 without leaving half a character at the end.
static void copy(char *dst, size_t size, const char *src)
{
    size_t n = strlen(src);
    if (n >= size) {
        n = size - 1;
        while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
    }
    memcpy(dst, src, n);
    dst[n] = 0;
}

static void join(char *dst, size_t size, const char *a, const char *b)
{
    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s%s%s", a, a[0] && b[0] ? " • " : "", b);
    copy(dst, size, tmp);
}

static np_state_t state_of(const cJSON *item)
{
    const char *s = str(cJSON_GetObjectItemCaseSensitive(item, "Player"), "state");
    if (!strcmp(s, "paused")) return NP_PAUSED;
    if (!strcmp(s, "buffering")) return NP_BUFFERING;
    return NP_PLAYING;
}

static void describe(const cJSON *item, now_playing_t *out)
{
    const char *type = str(item, "type");
    const char *title = str(item, "title");
    const char *show = str(item, "grandparentTitle");

    if (!strcmp(type, "episode") && show[0]) {
        char number[40] = "";
        if (cJSON_HasObjectItem(item, "parentIndex") && cJSON_HasObjectItem(item, "index")) {
            snprintf(number, sizeof(number), "S%d E%d",
                     (int)num(item, "parentIndex"), (int)num(item, "index"));
        }
        copy(out->title, sizeof(out->title), show);
        join(out->subtitle, sizeof(out->subtitle), number, title);
    } else if (!strcmp(type, "track")) {
        const char *artist = str(item, "originalTitle");
        copy(out->title, sizeof(out->title), title);
        join(out->subtitle, sizeof(out->subtitle), artist[0] ? artist : show, str(item, "parentTitle"));
    } else {
        char year[16] = "";
        if (num(item, "year") > 0) snprintf(year, sizeof(year), "%d", (int)num(item, "year"));
        copy(out->title, sizeof(out->title), title);
        copy(out->subtitle, sizeof(out->subtitle), year);
    }
    if (!out->title[0]) copy(out->title, sizeof(out->title), "Untitled");
}

bool np_parse_sessions(const char *json, const char *user, now_playing_t *out)
{
    memset(out, 0, sizeof(*out));
    cJSON *root = cJSON_Parse(json);
    const cJSON *box = cJSON_GetObjectItemCaseSensitive(root, "MediaContainer");
    if (!cJSON_IsObject(box)) {
        cJSON_Delete(root);
        return false;
    }

    const cJSON *item, *best = NULL;
    np_state_t best_state = NP_NONE;
    cJSON_ArrayForEach(item, cJSON_GetObjectItemCaseSensitive(box, "Metadata")) {
        if (strcasecmp(str(cJSON_GetObjectItemCaseSensitive(item, "User"), "title"), user)) continue;
        np_state_t s = state_of(item);
        if (s > best_state) {
            best = item;
            best_state = s;
        }
    }

    if (best) {
        out->state = best_state;
        snprintf(out->id, sizeof(out->id), "%.40s/%.40s", str(best, "sessionKey"), str(best, "ratingKey"));
        out->offset_ms = num(best, "viewOffset");
        out->duration_ms = num(best, "duration");
        if (out->duration_ms <= 0) {
            const cJSON *media = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(best, "Media"), 0);
            out->duration_ms = num(media, "duration");
        }
        if (truthy(best, "live") || out->duration_ms < 0) out->duration_ms = 0;
        describe(best, out);
    }
    cJSON_Delete(root);
    return true;
}

int64_t np_clock_position(const np_clock_t *c, int64_t now_ms)
{
    int64_t pos = c->base_ms;
    if (c->np.state == NP_PLAYING) pos += now_ms - c->base_at;
    if (c->np.duration_ms > 0 && pos > c->np.duration_ms) pos = c->np.duration_ms;
    return pos < 0 ? 0 : pos;
}

void np_clock_update(np_clock_t *c, const now_playing_t *np, int64_t now_ms)
{
    int64_t estimate = np_clock_position(c, now_ms);
    int64_t error = estimate - np->offset_ms;
    if (error < 0) error = -error;
    bool same_item = c->np.state != NP_NONE && !strcmp(c->np.id, np->id);
    bool new_report = np->offset_ms != c->np.offset_ms;

    // An unchanged report is only an old one, so keep counting. A new one corrects the estimate,
    // unless it is so close that jumping would just make the bar twitch.
    if (!same_item || (new_report && (error > 2500 || np->state != NP_PLAYING))) {
        c->base_ms = np->offset_ms;
    } else {
        c->base_ms = estimate;
    }
    c->base_at = now_ms;
    c->np = *np;
}

void np_format_time(int64_t ms, char *out, size_t size)
{
    int s = (int)(ms / 1000);
    if (s >= 3600) {
        snprintf(out, size, "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    } else {
        snprintf(out, size, "%d:%02d", s / 60, s % 60);
    }
}

static void add_url(plex_server_t *s, const char *url)
{
    if (!url[0] || s->count >= PLEX_MAX_CANDIDATES || strlen(url) >= sizeof(s->url[0])) return;
    strcpy(s->url[s->count++], url);
}

int plex_parse_servers(const char *json, plex_server_t *out, int max)
{
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsArray(root)) {
        cJSON_Delete(root);
        return -1;
    }
    int n = 0;
    const cJSON *res, *c;
    cJSON_ArrayForEach(res, root) {
        // Only a server's owner may read its sessions, so shared servers are no use here.
        if (n >= max || !strstr(str(res, "provides"), "server") || !truthy(res, "owned")) continue;
        plex_server_t *s = &out[n];
        memset(s, 0, sizeof(*s));
        copy(s->name, sizeof(s->name), str(res, "name"));
        copy(s->token, sizeof(s->token), str(res, "accessToken"));
        const cJSON *conns = cJSON_GetObjectItemCaseSensitive(res, "connections");

        // Local HTTPS first, then plain HTTP for routers that block plex.direct names, then remote.
        cJSON_ArrayForEach(c, conns) {
            if (truthy(c, "local") && !strncmp(str(c, "uri"), "https", 5)) add_url(s, str(c, "uri"));
        }
        cJSON_ArrayForEach(c, conns) {
            if (!truthy(c, "local") || strchr(str(c, "address"), ':') || !str(c, "address")[0]) continue;
            char url[160];
            snprintf(url, sizeof(url), "http://%.120s:%d", str(c, "address"), (int)num(c, "port"));
            add_url(s, url);
        }
        cJSON_ArrayForEach(c, conns) {
            if (!truthy(c, "local") && !truthy(c, "relay") && !strncmp(str(c, "uri"), "https", 5)) {
                add_url(s, str(c, "uri"));
            }
        }
        if (s->count) n++;
    }
    cJSON_Delete(root);
    return n;
}
