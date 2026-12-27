// The TCA9554 IO expander. It switches the board's power, the backlight and the panel reset.
#pragma once
#include <stdbool.h>

#define EXIO_BL_EN   1
#define EXIO_LCD_RST 5
#define EXIO_SYS_EN  6   // high keeps the board on when running from a battery

bool expander_init(void);          // power on, backlight off, panel not in reset
void expander_set(int pin, bool high);
