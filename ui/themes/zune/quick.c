/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Quick Settings in Zune (Figma 04): the song as a line that runs, then toggles in two columns, each with its name and state (on: the
 * accent); brightness as an arc round the bottom of the glass. A tap toggles a radio or opens the item, a hold opens its page. */
#include "themes/zune/zune.h"
#include "quicksettings.h"
#include "config.h"
#include "modes.h"
#include "screens.h"
#include "state.h"
#include "theme_kit.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
extern const lv_font_t font_zune_light_24, font_zune_light_32, font_zune_regular_16;

static lv_obj_t *g_zq_btn[QS_MAX_ITEMS], *g_zq_ic[QS_MAX_ITEMS], *g_zq_sub[QS_MAX_ITEMS], *g_zq_hit[QS_MAX_ITEMS], *g_zq_mark[QS_MAX_ITEMS], *g_zq_bright, *g_zq_items;
static lv_obj_t *g_zq_banner, *g_zq_row, *g_zq_title, *g_zq_artist, *g_zq_title_copy, *g_zq_artist_copy;
static int g_ids[QS_MAX_ITEMS], g_n;
static void text(lv_obj_t *l, const char *t) {
    if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}
static void bright_cb(lv_event_t *e) {
    ui_brightness_try(lv_arc_get_value(lv_event_get_target(e)));
}
static void bright_set_cb(lv_event_t *e) {
    ui_set_brightness(lv_arc_get_value(lv_event_get_target(e)));
}
static int g_zq_cycle;
static int g_zq_playing = -1 /* 1 = a song plays and its name runs */, g_zq_visible, g_zq_scroll;
static void zq_move(void *o, int32_t x) {
    lv_obj_set_x(o, x);
}
static void zq_scroll_update(void) {
    if (!g_zq_row) return;
    int want = g_zq_visible && g_zq_playing && g_zq_cycle > 0;
    if (want == g_zq_scroll) return;
    g_zq_scroll = want;
    lv_anim_delete(g_zq_row, zq_move);
    if (!want) {
        lv_obj_set_x(g_zq_row, g_zq_playing ? 0 : (272-lv_obj_get_width(g_zq_row))/2);
        return;
    }
    lv_obj_set_x(g_zq_row, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_zq_row);
    lv_anim_set_exec_cb(&a, zq_move);
    lv_anim_set_values(&a, 0, -g_zq_cycle);
    lv_anim_set_duration(&a, g_zq_cycle*18);
    lv_anim_set_path_cb(&a, lv_anim_path_linear);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}
void zqs_shown(int on) {
    g_zq_visible = on;
    zq_scroll_update();
}
static void zqs_track(int playing) {
    const disc_song_t *s = state_song();
    char a[204], b[168];
    playing = playing && s->title[0];
    snprintf(a, sizeof a, "%s%s", playing ? s->title : s->title[0] ? "paused / " : "no music", playing ? " " : "");
    snprintf(b, sizeof b, "%s%s", playing ? s->artist[0] ? "by " : "" : s->title[0] ? "resume" : "", playing ? s->artist : "");
    if (g_zq_playing == playing && !strcmp(lv_label_get_text(g_zq_title), a) && !strcmp(lv_label_get_text(g_zq_artist), b)) return;   /* the running name isn't started again */
    g_zq_playing = playing;
    lv_anim_delete(g_zq_row, zq_move);
    g_zq_scroll = 0;
    lv_label_set_text(g_zq_title, a);
    lv_label_set_text(g_zq_artist, b);
    lv_obj_set_style_text_color(g_zq_title, playing ? TC(TEXT_PRIMARY) : TC(TEXT_MUTED), 0);
    lv_obj_set_style_text_color(g_zq_artist, playing ? TC(TEXT_MUTED) : TC(TEXT_PRIMARY), 0);
    lv_obj_update_layout(g_zq_title);
    int w = lv_obj_get_width(g_zq_title);
    lv_obj_set_pos(g_zq_artist, w, 0);
    lv_obj_update_layout(g_zq_artist);
    int content = w+lv_obj_get_width(g_zq_artist);
    g_zq_cycle = content+48;
    if (g_zq_cycle < 272) g_zq_cycle = 272;
    lv_label_set_text(g_zq_title_copy, a);
    lv_label_set_text(g_zq_artist_copy, b);
    lv_obj_set_pos(g_zq_title_copy, g_zq_cycle, 0);
    lv_obj_set_pos(g_zq_artist_copy, g_zq_cycle+w, 0);
    if (playing) {
        lv_obj_remove_flag(g_zq_title_copy, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_zq_artist_copy, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_add_flag(g_zq_title_copy, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_zq_artist_copy, LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_width(g_zq_row, playing ? g_zq_cycle+content : content);
    /* Position explicitly even when both the old and new states are stationary. */
    lv_obj_set_x(g_zq_row, playing ? 0 : (272-content)/2);
    zq_scroll_update();
}
static void zqs_song_show(lv_obj_t *w) {
    (void)w;
    zqs_track(state_play()->icon);
}
static void zq_banner_tap(lv_event_t *e) {
    (void)e;
    if (!state_song()->have) {
        ui_toast("No track playing");
        return;
    }
    int next = !ui_is_playing();
    if (ui_transport_command(PLAYER_TOGGLE) == 0) zqs_track(next);
}
void zqs_paint(void) {
    for (int i = 0; i < g_n; i++) {
        if (!g_zq_btn[i]) continue;
        int id = g_ids[i], on = quicksettings_item_active(id);
        const char *sub = "";
        if (id == Q_SHUFFLE || id == Q_SLEEP) sub = on ? "on" : "off";
        if (id == T_WIFI || id == T_BT || id == Q_EQ || id == T_RESCAN) sub = id == T_BT && bt_state() == BT_TURNING_ON ? "starting" : on ? "on" : "off";
        if (id == Q_EQ && on) sub = ui_eq_name(cfg_get_int("eq_preset", 0));
        if (id == T_MODE && ui_get_source_mode() == 0) sub = modes_current() == 6 ? "sendspin in" : modes_current() ? "sendspin out" : "player";
        lv_opa_t opacity = LV_OPA_COVER;
        if (lv_obj_get_style_opa(g_zq_btn[i], 0) != opacity) lv_obj_set_style_opa(g_zq_btn[i], opacity, 0);
        lv_color_t ink = on ? ui_current_accent() : TC(TEXT_PRIMARY), mark = on ? ui_current_accent() : TC(CONTROL_TRACK);
        if (!lv_color_eq(lv_obj_get_style_text_color(g_zq_ic[i], 0), ink)) lv_obj_set_style_text_color(g_zq_ic[i], ink, 0);
        if (!lv_color_eq(lv_obj_get_style_bg_color(g_zq_mark[i], 0), mark)) lv_obj_set_style_bg_color(g_zq_mark[i], mark, 0);
        text(g_zq_sub[i], sub);
    }
    if (g_zq_bright && !lv_obj_has_state(g_zq_bright, LV_STATE_PRESSED) && lv_arc_get_value(g_zq_bright) != ui_get_brightness()) lv_arc_set_value(g_zq_bright, ui_get_brightness());
}
static void zq_tap(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= g_n) return;
    quicksettings_null_action(g_ids[i], 0);
    zqs_paint();
}
static void zq_hold(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= g_n) return;
    int id = g_ids[i];
    if (id == T_WIFI || id == T_BT || id == Q_EQ) quicksettings_null_action(id, 1);
    else if (id == Q_PLAYBACK || id == Q_SHUFFLE) setlist_open("Playback");
    else quicksettings_null_action(id, 0);
}
static lv_obj_t *zq_plain(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    kit_keep(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *zq_label(lv_obj_t *p, const char *t, int x, int y, int w, const lv_font_t *f, lv_color_t color) {
    lv_obj_t *l = lv_label_create(p);
    kit_keep(l);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, zune_font(f), 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    if (w) lv_obj_set_width(l, w);
    lv_obj_set_height(l, lv_font_get_line_height(zune_font(f)));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}
void zqs_build(void) {
    if (!g_zq_items) return;
    lv_obj_clean(g_zq_items);
    memset(g_zq_btn, 0, sizeof g_zq_btn);
    memset(g_zq_hit, 0, sizeof g_zq_hit);
    static const char *const names[Q_COUNT] = {[T_WIFI] = "wi-fi", [T_BT] = "bluetooth", [T_LIB] = "library", [T_RESCAN] = "rescan", [T_MODE] = "modes", [T_SET] = "settings", [Q_EQ] = "equalizer", [Q_SEARCH] = "search", [Q_QUEUE] = "queue", [Q_UPNEXT] = "up next", [Q_SHORTCUTS] = "shortcuts", [Q_WEATHER] = "weather", [Q_LYRICS] = "lyrics", [Q_INFO] = "song info", [Q_IMMERSIVE] = "immersive", [Q_FOLDERS] = "folders", [Q_FAVS] = "favourites", [Q_PLAYBACK] = "play mode", [Q_SHUFFLE] = "shuffle", [Q_SLEEP] = "sleep"};
    g_n = quicksettings_items_load(g_ids);
    lv_obj_t *divider = zq_plain(g_zq_items, 179, 116, 1, 166);
    lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(divider, TC(CONTROL_TRACK), 0);
    for (int i = 0; i < g_n; i++) {
        int x = i%2 ? 190 : 38, y = 113+i/2*60, id = g_ids[i];
        lv_obj_t *b = zq_plain(g_zq_items, x, y, 144, 56);
        g_zq_btn[i] = g_zq_hit[i] = b;
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        ui_on(b, zq_tap, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i, "qs.zune.item", UI_CORE);
        lv_obj_add_event_cb(b, zq_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
        g_zq_mark[i] = zq_plain(b, 0, 7, 3, 42);
        lv_obj_set_style_bg_opa(g_zq_mark[i], LV_OPA_COVER, 0);
        g_zq_ic[i] = zq_label(b, names[id], 11, 0, 130, &font_zune_light_24, TC(TEXT_PRIMARY));
        g_zq_sub[i] = zq_label(b, "", 12, 31, 128, &font_zune_regular_16, TC(TEXT_MUTED));
    }
}
void zqs_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    /* Add the arc first: its large transparent object must not intercept rows/banner. */
    lv_obj_t *br = lv_arc_create(root);
    kit_keep(br);
    lv_obj_set_size(br, 340, 340);
    lv_obj_center(br);
    lv_obj_add_flag(br, LV_OBJ_FLAG_ADV_HITTEST);
    lv_arc_set_bg_angles(br, 45, 135);
    lv_arc_set_mode(br, LV_ARC_MODE_REVERSE);
    lv_arc_set_range(br, 4, 40);
    lv_arc_set_value(br, ui_get_brightness());
    lv_obj_set_style_arc_width(br, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_color(br, TC(CONTROL_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_width(br, 5, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(br, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(br, true, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(br, TC(TEXT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_bg_opa(br, LV_OPA_COVER, LV_PART_KNOB);
    lv_obj_set_style_pad_all(br, 5, LV_PART_KNOB);
    lv_obj_set_style_radius(br, LV_RADIUS_CIRCLE, LV_PART_KNOB);
    lv_obj_add_event_cb(br, bright_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(br, bright_set_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(br, bright_set_cb, LV_EVENT_PRESS_LOST, NULL);
    g_zq_bright = br;
    g_zq_items = zq_plain(root, 0, 0, 360, 292);
    zqs_build();
    g_zq_banner = zq_plain(root, 44, 53, 272, 52);
    lv_obj_add_flag(g_zq_banner, LV_OBJ_FLAG_CLICKABLE);
    ui_on(g_zq_banner, zq_banner_tap, LV_EVENT_CLICKED, NULL, "qs.zune.track", UI_CORE);
    g_zq_row = zq_plain(g_zq_banner, 0, 0, 600, 52);
    g_zq_title = zq_label(g_zq_row, "", 0, 0, 0, &font_zune_light_32, TC(TEXT_PRIMARY));
    g_zq_artist = zq_label(g_zq_row, "", 0, 0, 0, &font_zune_light_32, TC(TEXT_MUTED));
    g_zq_title_copy = zq_label(g_zq_row, "", 0, 0, 0, &font_zune_light_32, TC(TEXT_PRIMARY));
    g_zq_artist_copy = zq_label(g_zq_row, "", 0, 0, 0, &font_zune_light_32, TC(TEXT_MUTED));
    lv_obj_t *l = zq_label(root, "brightness", 110, 304, 140, &font_zune_regular_16, TC(TEXT_MUTED));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    zune_status(root, SCR_QUICK);
    g_zq_playing = -1;
    zqs_paint();
    state_watch_song(root, zqs_song_show);
    state_watch_play(root, zqs_song_show);
}
lv_obj_t *zqs_button(int slot) {
    return slot >= 0 && slot < g_n ? g_zq_hit[slot] : NULL;
}

/* ==== A theme with a column: the drawer as a settings list - name left, state right - and brightness as
 * a pill bar between a small and a large sun. Taps and holds act as in Zune. ==== */
