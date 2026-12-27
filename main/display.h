#pragma once
#include <stdbool.h>
#include "esp_err.h"

esp_err_t display_init(bool flip);        // panel, backlight and LVGL
void display_set_brightness(int percent); // 8..100
void display_touch_init(void);
bool display_touched(void);
