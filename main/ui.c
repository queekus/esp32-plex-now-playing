#include "ui.h"

#include <stdio.h>
#include <string.h>
#include "lvgl.h"

LV_FONT_DECLARE(font_ui_18);
LV_FONT_DECLARE(font_ui_24);
LV_FONT_DECLARE(font_ui_36);

#define COL_BG     lv_color_hex(0x000000)
#define COL_TEXT   lv_color_hex(0xFFFFFF)
#define COL_MUTED  lv_color_hex(0xA8A8A8)
#define COL_TRACK  lv_color_hex(0x303030)
#define COL_PLEX   lv_color_hex(0xE5A00D)
#define COL_PAUSED lv_color_hex(0x8A8A8A)

#define MARGIN    16
#define WIDTH     640
#define BAR_STEPS 640   // one step per pixel

static lv_obj_t *s_page[4];
enum { PAGE_MESSAGE, PAGE_WIFI, PAGE_LINK, PAGE_PLAYING };

static lv_obj_t *s_msg_title, *s_msg_detail;
static lv_obj_t *s_qr, *s_wifi_text;
static lv_obj_t *s_link_code;
static lv_obj_t *s_bar, *s_title, *s_subtitle, *s_icon, *s_elapsed, *s_remaining;

static void show(int page)
{
    for (int i = 0; i < 4; i++) {
        if (i == page) lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_page[i], LV_OBJ_FLAG_HIDDEN);
    }
}

// Setting the same text again would restart the scrolling of a long title.
static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    if (w) lv_obj_set_width(l, w);
    lv_label_set_text(l, "");
    return l;
}

void ui_init(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < 4; i++) {
        s_page[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(s_page[i]);
        lv_obj_set_size(s_page[i], LV_PCT(100), LV_PCT(100));
        lv_obj_remove_flag(s_page[i], LV_OBJ_FLAG_SCROLLABLE);
    }
    const int inner = WIDTH - 2 * MARGIN;

    lv_obj_t *p = s_page[PAGE_MESSAGE];
    s_msg_title = label(p, &font_ui_36, COL_TEXT, MARGIN, 38, inner);
    lv_label_set_long_mode(s_msg_title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(s_msg_title, 46);
    s_msg_detail = label(p, &font_ui_18, COL_MUTED, MARGIN, 94, inner);

    p = s_page[PAGE_WIFI];
    s_qr = lv_qrcode_create(p);
    lv_qrcode_set_size(s_qr, 140);
    lv_qrcode_set_dark_color(s_qr, lv_color_black());
    lv_qrcode_set_light_color(s_qr, lv_color_white());
    lv_obj_set_style_border_color(s_qr, lv_color_white(), 0);
    lv_obj_set_style_border_width(s_qr, 8, 0);
    lv_obj_set_pos(s_qr, 8, 8);
    lv_obj_t *l = label(p, &font_ui_24, COL_TEXT, 184, 14, 0);
    lv_label_set_text(l, "Scan to set up Wi-Fi");
    s_wifi_text = label(p, &font_ui_18, COL_MUTED, 184, 54, WIDTH - 184 - MARGIN);

    p = s_page[PAGE_LINK];
    l = label(p, &font_ui_24, COL_TEXT, MARGIN, 14, 0);
    lv_label_set_text(l, "Sign in at plex.tv/link with this code");
    s_link_code = label(p, &lv_font_montserrat_48, COL_PLEX, MARGIN, 52, 0);
    lv_obj_set_style_text_letter_space(s_link_code, 14, 0);
    l = label(p, &font_ui_18, COL_MUTED, MARGIN, 124, inner);
    lv_label_set_text(l, "Use the account that owns the Plex server.");

    p = s_page[PAGE_PLAYING];
    s_bar = lv_bar_create(p);
    lv_obj_remove_style_all(s_bar);
    lv_obj_set_size(s_bar, WIDTH, 14);
    lv_obj_set_pos(s_bar, 0, 0);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_bar, COL_TRACK, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(s_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_bar, COL_PLEX, LV_PART_INDICATOR);
    lv_bar_set_range(s_bar, 0, BAR_STEPS);

    s_title = label(p, &font_ui_36, COL_TEXT, MARGIN, 28, inner);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    s_subtitle = label(p, &font_ui_24, COL_MUTED, MARGIN, 78, inner);
    lv_label_set_long_mode(s_subtitle, LV_LABEL_LONG_MODE_SCROLL_CIRCULAR);
    s_icon = label(p, &font_ui_24, COL_PLEX, MARGIN, 128, 0);
    s_elapsed = label(p, &font_ui_24, COL_TEXT, MARGIN + 34, 128, 0);
    s_remaining = label(p, &font_ui_24, COL_MUTED, 0, 0, 0);
    lv_obj_align(s_remaining, LV_ALIGN_TOP_RIGHT, -MARGIN, 128);

    show(PAGE_MESSAGE);
}

void ui_show_message(const char *title, const char *detail)
{
    set_text(s_msg_title, title);
    set_text(s_msg_detail, detail);
    show(PAGE_MESSAGE);
}

void ui_show_wifi_setup(const char *ssid, const char *password)
{
    char text[256];
    snprintf(text, sizeof(text), "WIFI:T:WPA;S:%s;P:%s;;", ssid, password);
    lv_qrcode_update(s_qr, text, strlen(text));
    snprintf(text, sizeof(text),
             "Or join it by hand:\nNetwork  %s\nPassword  %s\nThen open http://192.168.4.1", ssid, password);
    set_text(s_wifi_text, text);
    show(PAGE_WIFI);
}

void ui_show_link(const char *code)
{
    set_text(s_link_code, code);
    show(PAGE_LINK);
}

void ui_show_now_playing(const now_playing_t *np, int64_t position_ms)
{
    bool playing = np->state == NP_PLAYING;
    char a[24], b[24], text[64];

    set_text(s_title, np->title);
    set_text(s_subtitle, np->subtitle);
    set_text(s_icon, np->state == NP_PAUSED ? LV_SYMBOL_PAUSE : playing ? LV_SYMBOL_PLAY : LV_SYMBOL_REFRESH);
    lv_obj_set_style_text_color(s_icon, playing ? COL_PLEX : COL_PAUSED, 0);
    lv_obj_set_style_bg_color(s_bar, playing ? COL_PLEX : COL_PAUSED, LV_PART_INDICATOR);

    np_format_time(position_ms, a, sizeof(a));
    if (np->duration_ms > 0) {
        lv_obj_remove_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        lv_bar_set_value(s_bar, (int32_t)(position_ms * BAR_STEPS / np->duration_ms), LV_ANIM_OFF);
        np_format_time(np->duration_ms, b, sizeof(b));
        snprintf(text, sizeof(text), "%s / %s", a, b);
        set_text(s_elapsed, text);
        np_format_time(np->duration_ms - position_ms, b, sizeof(b));
        snprintf(text, sizeof(text), "%s left", b);
        set_text(s_remaining, text);
    } else {
        lv_obj_add_flag(s_bar, LV_OBJ_FLAG_HIDDEN);
        set_text(s_elapsed, a);
        set_text(s_remaining, "Live");
    }
    show(PAGE_PLAYING);
}
