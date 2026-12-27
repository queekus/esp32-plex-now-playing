// Turns Plex JSON into what the screen needs. No ESP-IDF calls, so it can be tested on a PC.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { NP_NONE = 0, NP_BUFFERING, NP_PAUSED, NP_PLAYING } np_state_t;

typedef struct {
    np_state_t state;      // NP_NONE when the user is not playing anything
    char id[96];           // changes when a different item or session starts
    char title[160];
    char subtitle[240];
    int64_t offset_ms;
    int64_t duration_ms;   // 0 when Plex gives none, e.g. live TV
} now_playing_t;

// Parses GET /status/sessions and picks the session of `user` (case-insensitive).
// Playing wins over paused when the user has several. Returns false if the JSON is invalid.
bool np_parse_sessions(const char *json, const char *user, now_playing_t *out);

// Moves the position smoothly between polls. Plex itself only updates it every few seconds.
typedef struct {
    now_playing_t np;
    int64_t base_ms;
    int64_t base_at;
} np_clock_t;

void np_clock_update(np_clock_t *c, const now_playing_t *np, int64_t now_ms);
int64_t np_clock_position(const np_clock_t *c, int64_t now_ms);

// "1:02:03" or "4:05"
void np_format_time(int64_t ms, char *out, size_t size);

#define PLEX_MAX_CANDIDATES 8
typedef struct {
    char name[48];
    char token[128];
    int count;
    char url[PLEX_MAX_CANDIDATES][160];  // best first
} plex_server_t;

// Parses GET /api/v2/resources into the servers this account owns. Returns the count, or -1.
int plex_parse_servers(const char *json, plex_server_t *out, int max);
