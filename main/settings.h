#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char ssid[33];
    char password[65];
    char plex_user[64];    // whose playback to show
    char server_url[128];  // optional, e.g. http://192.168.1.10:32400; empty = find it automatically
    char token[128];       // Plex account token, filled in by the plex.tv/link sign-in
    char client_id[37];    // random id that identifies this display to Plex
    bool flip;             // rotate the picture by 180 degrees
    uint8_t brightness;    // percent
} settings_t;

extern settings_t g_settings;

void settings_load(void);
void settings_save(void);

// One-shot flag: open the setup page on the next boot.
void settings_request_setup(void);
bool settings_take_setup_request(void);
