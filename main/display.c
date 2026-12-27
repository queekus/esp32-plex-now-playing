// Panel start-up, touch query and pin set-up are adapted from Waveshare's ESP-IDF examples for this
// board (Apache-2.0), rewritten and changed; see NOTICE.
#include "display.h"

#include <string.h>
#include "board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/ledc.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "expander.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

static const char *TAG = "display";

#define STRIP_ROWS 64
#define BL_MAX     1023
#define FB_BYTES   (UI_W * UI_H * 2)

// AXS15231B over QSPI: the opcode goes in the top byte, the command in the middle.
#define CMD(c)   ((0x02 << 24) | ((c) << 8))
#define COLOR(c) ((0x32 << 24) | ((c) << 8))

static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_strip_done;
static uint16_t *s_strip;   // internal DMA memory; the frame itself lives in PSRAM
static bool s_flip;
static i2c_master_dev_handle_t s_touch;

static bool IRAM_ATTR on_strip_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *e, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_strip_done, &woken);
    return woken == pdTRUE;
}

// The controller ignores row addresses over QSPI, so every flush sends the whole frame, top to bottom.
static void flush(lv_display_t *disp, const lv_area_t *area, uint8_t *pixels)
{
    const uint16_t *src = (const uint16_t *)pixels;
    for (int y0 = 0; y0 < PANEL_H; y0 += STRIP_ROWS) {
        uint16_t *dst = s_strip;
        for (int y = y0; y < y0 + STRIP_ROWS; y++) {
            for (int x = 0; x < PANEL_W; x++) {
                int ux = s_flip ? y : UI_W - 1 - y;
                int uy = s_flip ? UI_H - 1 - x : x;
                *dst++ = __builtin_bswap16(src[uy * UI_W + ux]);
            }
        }
        const uint8_t columns[] = {0, 0, 0, PANEL_W - 1};
        esp_lcd_panel_io_tx_param(s_io, CMD(0x2A), columns, sizeof(columns));
        esp_err_t err = esp_lcd_panel_io_tx_color(s_io, COLOR(y0 == 0 ? 0x2C : 0x3C), s_strip,
                                                  PANEL_W * STRIP_ROWS * 2);
        if (err == ESP_OK) xSemaphoreTake(s_strip_done, portMAX_DELAY);
    }
    lv_display_flush_ready(disp);
}

static uint32_t tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void lvgl_task(void *arg)
{
    for (;;) {
        uint32_t wait = lv_timer_handler();
        if (wait < 5) wait = 5;
        if (wait > 100) wait = 100;
        vTaskDelay(pdMS_TO_TICKS(wait));
    }
}

// Share of the time that the backlight pin is really high, to tell a PWM fault from a panel one.
static int backlight_measure(void)
{
    const int samples = 2000;
    int high = 0;
    for (int i = 0; i < samples; i++) {
        high += gpio_get_level(PIN_LCD_BL);
        esp_rom_delay_us(1);
    }
    return high * 100 / samples;
}

// The pin's average voltage is added to the LED driver's feedback, so a higher one means less light.
// By the V2 schematic (R48, R49, R52, 0.2 V feedback) the LEDs go out at 2.1 V, which is 64% high.
#define BL_OFF_DUTY 64
#define BL_MIN      8    // the parts vary, so stay clear of the point where the screen goes black

void display_set_brightness(int percent)
{
    if (percent < BL_MIN) percent = BL_MIN;
    if (percent > 100) percent = 100;
    int high = (100 - percent) * BL_OFF_DUTY / 100;
    esp_err_t err = ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, BL_MAX * high / 100);
    if (err == ESP_OK) err = ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
    vTaskDelay(pdMS_TO_TICKS(2));  // takes effect at the next PWM period
    ESP_LOGI(TAG, "Backlight %d%%: pin should be high %d%%, measures %d%% (%s)", percent, high,
             backlight_measure(), esp_err_to_name(err));
}

// Runs from the APB clock rather than RC_FAST, which Waveshare's display examples use.
static esp_err_t backlight_init(void)
{
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 25 * 1000,
        .clk_cfg = LEDC_USE_APB_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "backlight timer");
    const ledc_channel_config_t channel = {
        .gpio_num = PIN_LCD_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = BL_MAX,  // dark until the first frame is ready
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "backlight channel");
    expander_set(EXIO_BL_EN, true);
    return gpio_input_enable(PIN_LCD_BL);  // only so that it can be measured
}

static esp_err_t panel_init(void)
{
    const spi_bus_config_t bus = {
        .sclk_io_num = PIN_LCD_CLK,
        .data0_io_num = PIN_LCD_D0,
        .data1_io_num = PIN_LCD_D1,
        .data2_io_num = PIN_LCD_D2,
        .data3_io_num = PIN_LCD_D3,
        .max_transfer_sz = PANEL_W * STRIP_ROWS * 2,
    };
    ESP_RETURN_ON_ERROR(spi_bus_initialize(SPI3_HOST, &bus, SPI_DMA_CH_AUTO), TAG, "spi bus");
    const esp_lcd_panel_io_spi_config_t io = {
        .cs_gpio_num = PIN_LCD_CS,
        .dc_gpio_num = -1,
        .spi_mode = 3,
        .pclk_hz = 40 * 1000 * 1000,
        .trans_queue_depth = 10,
        .on_color_trans_done = on_strip_done,
        .lcd_cmd_bits = 32,
        .lcd_param_bits = 8,
        .flags.quad_mode = true,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi(SPI3_HOST, &io, &s_io), TAG, "panel io");

    expander_set(EXIO_LCD_RST, true);
    vTaskDelay(pdMS_TO_TICKS(30));
    expander_set(EXIO_LCD_RST, false);
    vTaskDelay(pdMS_TO_TICKS(250));
    expander_set(EXIO_LCD_RST, true);
    vTaskDelay(pdMS_TO_TICKS(30));

    const uint8_t madctl = 0x00, rgb565 = 0x55;
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, CMD(0x11), NULL, 0), TAG, "sleep out");
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, CMD(0x36), &madctl, 1), TAG, "madctl");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, CMD(0x3A), &rgb565, 1), TAG, "pixel format");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, CMD(0x11), NULL, 0), TAG, "sleep out");
    vTaskDelay(pdMS_TO_TICKS(100));
    ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, CMD(0x29), NULL, 0), TAG, "display on");
    vTaskDelay(pdMS_TO_TICKS(100));
    return ESP_OK;
}

esp_err_t display_init(bool flip)
{
    s_flip = flip;
    s_strip_done = xSemaphoreCreateBinary();
    s_strip = heap_caps_malloc(PANEL_W * STRIP_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    void *frame = heap_caps_malloc(FB_BYTES, MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(s_strip_done && s_strip && frame, ESP_ERR_NO_MEM, TAG, "no memory");
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
    ESP_RETURN_ON_ERROR(panel_init(), TAG, "panel");

    lv_init();
    lv_tick_set_cb(tick_ms);
    lv_display_t *disp = lv_display_create(UI_W, UI_H);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, frame, NULL, FB_BYTES, LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(disp, flush);
    ESP_RETURN_ON_FALSE(xTaskCreatePinnedToCore(lvgl_task, "lvgl", 10 * 1024, NULL, 4, NULL, 1) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "lvgl task");
    return ESP_OK;
}

void display_touch_init(void)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_1,
        .scl_io_num = PIN_TOUCH_SCL,
        .sda_io_num = PIN_TOUCH_SDA,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = TOUCH_ADDR,
        .scl_speed_hz = 300000,
    };
    i2c_master_bus_handle_t bus;
    if (i2c_new_master_bus(&bus_cfg, &bus) != ESP_OK ||
        i2c_master_bus_add_device(bus, &dev_cfg, &s_touch) != ESP_OK) {
        ESP_LOGW(TAG, "Touch is not available");
        s_touch = NULL;
    }
}

// The controller sometimes refuses a read, and a tap can be short. So a failed read says nothing
// about the finger, and it takes two clean "no finger" answers in a row to count as a release.
bool display_touched(void)
{
    static const uint8_t query[11] = {0xb5, 0xab, 0xa5, 0x5a, 0, 0, 0, 0x0e, 0, 0, 0};
    static bool touched;
    static int clear_reads, log_lines;
    static uint32_t good, bad, reported_bad;
    static int64_t report_at = 10 * 1000000;
    uint8_t r[32] = {0};
    if (!s_touch) return false;

    esp_err_t err = i2c_master_transmit_receive(s_touch, query, sizeof(query), r, sizeof(r), 50);
    if (err == ESP_OK) {
        good++;
        static uint8_t last[2];
        if (memcmp(last, r, 2) && log_lines < 60) {
            ESP_LOGI(TAG, "Touch data %02x %02x %02x %02x %02x %02x", r[0], r[1], r[2], r[3], r[4], r[5]);
            log_lines++;
        }
        memcpy(last, r, 2);
        if (r[1] > 0 && r[1] < 5) {  // number of fingers
            touched = true;
            clear_reads = 0;
        } else if (++clear_reads >= 2) {
            touched = false;
        }
    } else {
        bad++;
    }
    if (esp_timer_get_time() > report_at) {
        report_at = esp_timer_get_time() + 10 * 1000000;
        if (bad != reported_bad) {
            ESP_LOGW(TAG, "Touch reads: %lu good, %lu failed, last error %s", (unsigned long)good,
                     (unsigned long)bad, esp_err_to_name(err));
        }
        reported_bad = bad;
    }
    return touched;
}
