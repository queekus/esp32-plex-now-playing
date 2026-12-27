// The screens. Plain LVGL, so it also runs on a PC. Call with the LVGL lock held.
#pragma once
#include "now_playing.h"

void ui_init(void);
void ui_show_message(const char *title, const char *detail);
void ui_show_wifi_setup(const char *ssid, const char *password);
void ui_show_link(const char *code);
void ui_show_now_playing(const now_playing_t *np, int64_t position_ms);
