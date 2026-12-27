// Shows what one Plex user is playing, with a progress bar across the top.
// Board: Waveshare ESP32-S3-Touch-LCD-3.49 V2

#include <stdio.h>
#include <string.h>
#include "board.h"
#include "display.h"
#include "driver/gpio.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "expander.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl.h"
#include "network.h"
#include "plex_client.h"
#include "settings.h"
#include "setup_portal.h"
#include "ui.h"

static const char *TAG = "main";

#define POLL_MS         2000
#define DIM_AFTER_MS    60000
#define DIM_PERCENT     8
#define SETUP_HOLD_MS   3000
#define OFF_HOLD_MS     2000

static np_clock_t s_clock;                 // guarded by s_mux
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_idle;               // connected, nothing playing

static int64_t now_ms(void)
{
    return esp_timer_get_time() / 1000;
}

static void message(const char *title, const char *detail)
{
    ESP_LOGI(TAG, "%s", title);
    lv_lock();
    ui_show_message(title, detail);
    lv_unlock();
}

// Buttons, touch and backlight.
static void input_task(void *arg)
{
    const int tick = 20;
    const uint8_t levels[] = {100, 40, 10};
    int boot_held = 0, pwr_held = 0, idle_for = 0, shown = -1;
    bool boot_armed = false, pwr_armed = false, was_touched = false;

    for (;;) {
        // A button that is already down at power-on counts only after it has been released.
        bool boot_down = gpio_get_level(PIN_BTN_BOOT) == 0;
        if (!boot_down) boot_armed = true;
        boot_held = boot_down && boot_armed ? boot_held + tick : 0;
        if (boot_held >= SETUP_HOLD_MS) {
            message("Opening setup", "");
            settings_request_setup();
            vTaskDelay(pdMS_TO_TICKS(500));
            esp_restart();
        }

        bool pwr_down = gpio_get_level(PIN_BTN_PWR) == 0;
        if (!pwr_down) pwr_armed = true;
        pwr_held = pwr_down && pwr_armed ? pwr_held + tick : 0;
        if (pwr_held == OFF_HOLD_MS) expander_set(EXIO_SYS_EN, false);  // no effect on USB power

        bool touched = display_touched();
        bool dimmed = idle_for >= DIM_AFTER_MS;
        if (touched && !was_touched && !dimmed) {
            size_t next = 0;
            for (size_t i = 0; i < sizeof(levels); i++) {
                if (g_settings.brightness <= levels[i]) next = (i + 1) % sizeof(levels);
            }
            g_settings.brightness = levels[next];
            settings_save();
            ESP_LOGI(TAG, "Tap: brightness %d%%", g_settings.brightness);
        }
        was_touched = touched;

        idle_for = s_idle && !touched ? idle_for + tick : 0;
        if (idle_for > DIM_AFTER_MS) idle_for = DIM_AFTER_MS;
        int want = g_settings.brightness;
        if (idle_for >= DIM_AFTER_MS && want > DIM_PERCENT) want = DIM_PERCENT;
        if (want != shown) display_set_brightness(shown = want);
        vTaskDelay(pdMS_TO_TICKS(tick));
    }
}

// Redraws the position between polls.
static void on_ui_timer(lv_timer_t *t)
{
    np_clock_t c;
    taskENTER_CRITICAL(&s_mux);
    c = s_clock;
    taskEXIT_CRITICAL(&s_mux);
    if (c.np.state != NP_NONE) ui_show_now_playing(&c.np, np_clock_position(&c, now_ms()));
}

static void set_now_playing(const now_playing_t *np)
{
    taskENTER_CRITICAL(&s_mux);
    np_clock_update(&s_clock, np, now_ms());
    taskEXIT_CRITICAL(&s_mux);
}

static void clear_now_playing(void)
{
    const now_playing_t none = {0};
    set_now_playing(&none);
}

static void wait_for_network(void)
{
    char detail[160];
    int64_t start = now_ms();
    s_idle = false;
    clear_now_playing();
    snprintf(detail, sizeof(detail), "Network: %s", g_settings.ssid);
    message("Connecting to Wi-Fi", detail);
    bool warned = false;
    while (!network_is_up()) {
        if (!warned && now_ms() - start > 20000) {
            snprintf(detail, sizeof(detail), "Still trying %s. To change the network or password,\n"
                     "hold the BOOT button for 3 seconds.", g_settings.ssid);
            message("Can't join Wi-Fi", detail);
            warned = true;
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
}

static void sign_in(void)
{
    while (!g_settings.token[0] && network_is_up()) {
        plex_pin_t pin;
        message("Contacting Plex", "Getting a sign-in code");
        if (plex_pin_create(&pin) != PLEX_OK) {
            message("Can't reach plex.tv", "Trying again in a few seconds.");
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }
        lv_lock();
        ui_show_link(pin.code);
        lv_unlock();
        int64_t deadline = now_ms() + (int64_t)(pin.expires_in - 10) * 1000;
        while (now_ms() < deadline && network_is_up()) {
            vTaskDelay(pdMS_TO_TICKS(3000));
            char token[sizeof(g_settings.token)];
            plex_err_t err = plex_pin_check(&pin, token, sizeof(token));
            if (err == PLEX_ERR_AUTH) break;
            if (err == PLEX_OK && token[0]) {
                strlcpy(g_settings.token, token, sizeof(g_settings.token));
                settings_save();
                break;
            }
        }
    }
}

static bool find_server(void)
{
    message("Finding your Plex server", "");
    switch (plex_connect()) {
    case PLEX_OK:
        return true;
    case PLEX_ERR_AUTH:
        if (g_settings.server_url[0]) {
            message("Plex refused access", "Sign in with the account that owns the server.\n"
                    "Hold BOOT for 3 seconds, then choose Sign out of Plex.");
        } else {
            g_settings.token[0] = 0;  // signed out remotely, so ask for a new code
            settings_save();
            return false;
        }
        break;
    case PLEX_ERR_NO_SERVER:
        message("No Plex server on this account", "Sign in with the account that owns the server.\n"
                "Hold BOOT for 3 seconds, then choose Sign out of Plex.");
        break;
    default:
        message("Can't reach the Plex server", "Trying again. If this stays, hold BOOT for 3 seconds\n"
                "and enter the server's address.");
        break;
    }
    vTaskDelay(pdMS_TO_TICKS(10000));
    return false;
}

static void watch(void)
{
    char detail[128];
    int failures = 0;
    snprintf(detail, sizeof(detail), "Waiting for %s to start something in Plex", g_settings.plex_user);
    while (network_is_up() && failures < 5) {
        static now_playing_t np;
        if (plex_get_now_playing(&np) == PLEX_OK) {
            failures = 0;
            set_now_playing(&np);
            if (np.state == NP_NONE && !s_idle) message("Nothing playing", detail);
            s_idle = np.state == NP_NONE;
        } else {
            failures++;
        }
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
    }
    s_idle = false;
    clear_now_playing();
}

static void plex_task(void *arg)
{
    network_start();
    for (;;) {
        if (!network_is_up()) wait_for_network();
        if (!g_settings.token[0]) sign_in();
        if (g_settings.token[0] && network_is_up() && find_server()) watch();
    }
}

void app_main(void)
{
    const gpio_config_t buttons = {
        .pin_bit_mask = 1ULL << PIN_BTN_BOOT | 1ULL << PIN_BTN_PWR,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&buttons));
    expander_init();
    settings_load();
    ESP_ERROR_CHECK(display_init(g_settings.flip));
    display_touch_init();
    lv_lock();
    ui_init();
    ui_show_message("Starting", "");
    lv_timer_create(on_ui_timer, 250, NULL);
    lv_unlock();
    xTaskCreate(input_task, "input", 6144, NULL, 3, NULL);

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    if (settings_take_setup_request() || !g_settings.ssid[0] || !g_settings.plex_user[0]) setup_portal_run();
    xTaskCreate(plex_task, "plex", 12 * 1024, NULL, 3, NULL);
}
