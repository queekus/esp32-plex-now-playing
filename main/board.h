// Pins for the Waveshare ESP32-S3-Touch-LCD-3.49 V2 ("Rev1.1" on the circuit board), taken from
// https://github.com/waveshareteam/ESP32-S3-Touch-LCD-3.49-V2
// On V1 the backlight is GPIO 8 and the panel reset is GPIO 21. On V2 other chips drive those two
// pins, so firmware for one version must not run on the other.
#pragma once

#define PIN_LCD_CS      9
#define PIN_LCD_CLK     10
#define PIN_LCD_D0      11
#define PIN_LCD_D1      12
#define PIN_LCD_D2      13
#define PIN_LCD_D3      14
#define PIN_LCD_BL      42   // PWM, higher is darker

#define PIN_TOUCH_SCL   18
#define PIN_TOUCH_SDA   17
#define TOUCH_ADDR      0x3B

#define PIN_SYS_SCL     48   // bus with the TCA9554 IO expander
#define PIN_SYS_SDA     47
#define TCA9554_ADDR    0x20

#define PIN_BTN_BOOT    0    // active low
#define PIN_BTN_PWR     16   // active low

// The panel is portrait; the UI is drawn landscape and rotated while flushing.
#define PANEL_W 172
#define PANEL_H 640
#define UI_W    640
#define UI_H    172
