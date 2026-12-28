/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The four squares at the right edge of Zune's Home: a tap, a double tap and a hold each do what Settings says. */
#include "themes/zune/zune.h"
#include "config.h"
#include "screens.h"
#include "theme_kit.h"
#include "ui.h"
#include <stdlib.h>

const char *const zmain_names[ZMAIN_COUNT] = {"Up Next", "Queue", "Music screen", "Library", "Search", "Shortcuts", "Quick Settings", "Weather", "Equalizer", "Folders", "Immersive", "Lyrics", "Song Info", "Audiobooks", "Battery", "Last.fm", "All apps", "Settings", "Working modes", "Volume", "Screen off", "Play/Pause", "Next track", "Shuffle!", "Nothing", "Wi-Fi", "Bluetooth"};
static void run(int action) {
    if (action < 0 || action >= ZMAIN_COUNT) return;
    static const char *const key[ZMAIN_COUNT] = {[ZMAIN_WEATHER] = "weather", [ZMAIN_EQ] = "eq", [ZMAIN_FOLDERS] = "folders", [ZMAIN_IMMERSIVE] = "immersive", [ZMAIN_LYRICS] = "lyrics", [ZMAIN_INFO] = "info", [ZMAIN_BOOKS] = "books", [ZMAIN_BATTERY] = "battery", [ZMAIN_LASTFM] = "lastfm", [ZMAIN_APPS] = "allapps"};
    if (key[action]) {
        shortcut_run(key[action]);
        if (action == ZMAIN_APPS) screen_show(SCR_APPS);
        return;
    }
    switch (action) {
        case ZMAIN_UPNEXT:
            upnext_open();
            break;
        case ZMAIN_QUEUE:
            queue_open();
            break;
        case ZMAIN_MUSIC:
            screen_show(SCR_NOWPLAYING);
            break;
        case ZMAIN_LIBRARY:
            screen_show(SCR_LIBRARY);
            break;
        case ZMAIN_SEARCH:
            screen_show(SCR_SEARCH);
            break;
        case ZMAIN_SHORTCUTS:
            apps_reload();
            screen_show(SCR_APPS);
            break;
        case ZMAIN_QUICK:
            screen_show(SCR_QUICK);
            break;
        case ZMAIN_SETTINGS:
            screen_show(SCR_SETTINGS);
            break;
        case ZMAIN_MODES:
            screen_show(SCR_WORKMODE);
            break;
        case ZMAIN_WIFI:
            screen_show(SCR_WIFI);
            break;
        case ZMAIN_BT:
            screen_show(SCR_BT);
            break;
        case ZMAIN_VOLUME:
            disco_nav_action_run(DISCO_NAV_VOLUME);
            break;
        case ZMAIN_SCREENOFF:
            disco_nav_action_run(DISCO_NAV_SCREENOFF);
            break;
        case ZMAIN_PLAYPAUSE:
            disco_nav_action_run(DISCO_NAV_PLAYPAUSE);
            break;
        case ZMAIN_NEXT:
            disco_nav_action_run(DISCO_NAV_NEXT);
            break;
        case ZMAIN_SHUFFLE:
            disco_nav_action_run(DISCO_NAV_SHUFFLE);
            break;
        default:
            break;
    }
}
static int main_choice(const char *key, int def) {
    int a = cfg_get_int(key, def);
    return a >= 0 && a < ZMAIN_COUNT ? a : def;
}
static lv_timer_t *g_main_tap;
static int g_main_held;
static void main_cancel(void) {
    if (g_main_tap) {
        lv_timer_delete(g_main_tap);
        g_main_tap = NULL;
    }
}
static void main_tap_done(lv_timer_t *t) {
    (void)t;
    main_cancel();
    if (screen_current() == SCR_HOME) run(main_choice("zune_main", ZMAIN_UPNEXT));
}
static lv_obj_t *g_icon, *g_tiles[4];

static lv_point_t g_press;
static int g_press_valid;
static void press_cb(lv_event_t *e) {
    (void)e;
    lv_indev_t *id = lv_indev_active();
    g_press_valid = id != NULL;
    if (id) lv_indev_get_point(id, &g_press);
    g_main_held = 0;
}
static int tap_ok(void) {
    lv_indev_t *id = lv_indev_active();
    if (!id || !g_press_valid) return 1;
    lv_point_t p;
    lv_indev_get_point(id, &p);
    return abs(p.x-g_press.x) <= 16 && abs(p.y-g_press.y) <= 16;
}
static void main_hold(lv_event_t *e) {
    (void)e;
    if (!tap_ok()) return;
    g_main_held = 1;
    main_cancel();
    run(main_choice("zune_hold", ZMAIN_MUSIC));
}
static void main_lost(lv_event_t *e) {
    (void)e;
    main_cancel();
}
static void tap_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED || g_main_held || !tap_ok()) return;
    int twice = main_choice("zune_double", ZMAIN_SEARCH);
    if (g_main_tap) {
        main_cancel();
        run(twice);
    }
    else if (twice == ZMAIN_NONE) run(main_choice("zune_main", ZMAIN_UPNEXT));
    else g_main_tap = lv_timer_create(main_tap_done, 330, NULL);
}
void zmain_refresh(void) {
    if (!g_icon) return;
    int a = main_choice("zune_main", ZMAIN_UPNEXT);
    for (int i = 0; i < 4; i++) if (g_tiles[i]) {
        lv_color_t ink = i == 1 ? ui_current_accent() : TC(TEXT_PRIMARY);
        if (!lv_color_eq(lv_obj_get_style_border_color(g_tiles[i], 0), ink)) lv_obj_set_style_border_color(g_tiles[i], ink, 0);
    }
    if (a == ZMAIN_NONE) lv_obj_add_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(g_icon, LV_OBJ_FLAG_HIDDEN);
}
void zmain_create(lv_obj_t *root) {
    lv_obj_t *b = g_icon = lv_button_create(root);
    lv_obj_remove_style_all(b);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE), 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_RAISED), LV_STATE_PRESSED);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_ext_click_area(b, 0);
    kit_keep(g_icon);
    lv_obj_set_pos(g_icon, 316, 158);
    lv_obj_set_size(g_icon, 44, 44);
    lv_obj_set_style_pad_all(g_icon, 0, 0);
    lv_obj_set_style_bg_opa(g_icon, LV_OPA_TRANSP, 0);
    lv_obj_t *icon = lv_obj_create(g_icon);        /* drawn: the icon fonts have no such glyph */
    lv_obj_remove_style_all(icon);
    kit_keep(icon);
    lv_obj_set_size(icon, 19, 19);
    lv_obj_align(icon, LV_ALIGN_RIGHT_MID, -2, 0);
    lv_obj_clear_flag(icon, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *tile = lv_obj_create(icon);
        lv_obj_remove_style_all(tile);
        kit_keep(tile);
        g_tiles[i] = tile;
        lv_obj_set_pos(tile, (i%2)*11, (i/2)*11);
        lv_obj_set_size(tile, 8, 8);
        lv_obj_set_style_border_width(tile, 1, 0);
        lv_obj_set_style_border_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(tile, 0, 0);
        lv_obj_clear_flag(tile, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    }
    lv_obj_add_event_cb(g_icon, main_hold, LV_EVENT_LONG_PRESSED, NULL);
    lv_obj_add_event_cb(g_icon, main_lost, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(g_icon, press_cb, LV_EVENT_PRESSED, NULL);
    ui_on(g_icon, tap_cb, LV_EVENT_CLICKED, NULL, "home.upnext", UI_REACHABLE);
    zmain_refresh();
}
