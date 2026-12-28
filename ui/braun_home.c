/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Home in the Braun theme: the wall clock on the grille (the dial drawn once; only the hands move, the second hand once
 * a second while Home shows), the date in its window at 3, the weather under the centre, the battery as a printed scale
 * on the top rim. The white panel below has the track and Library / play / Search. home.c forwards its setters here. */
#include "screens.h"
#include "state.h"
#include "braun.h"
#include "theme.h"
#include <math.h>
#include <string.h>
#include <time.h>
#include <stdio.h>
#include <ctype.h>
#include <stdlib.h>
#include "ipc.h"
#include "braun_home.h"
extern const lv_font_t font_theme_20;

#define CX 180
#define CY 126
#define RD 95
#define SEAM 240
enum { HAND_H = 50, HAND_M = 78, HAND_S = 88 };
static lv_obj_t *g_hh, *g_mm, *g_ss, *g_wx, *g_date, *g_radio, *g_title, *g_artist, *g_pp, *g_batt;
static lv_point_precise_t g_hp[2], g_mp[2], g_sp[2];

static void hand(lv_obj_t *l, lv_point_precise_t *p, float deg, int len, int back) {
    float an = (deg - 90) * 0.0174533f;
    p[0].x = CX - back * cosf(an);
    p[0].y = CY - back * sinf(an);
    p[1].x = CX + len * cosf(an);
    p[1].y = CY + len * sinf(an);
    lv_line_set_points(l, p, 2);
}
static void hands(void) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    hand(g_hh, g_hp, (tm.tm_hour % 12 + tm.tm_min / 60.0f) * 30, HAND_H, 12);
    hand(g_mm, g_mp, (tm.tm_min + tm.tm_sec / 60.0f) * 6, HAND_M, 12);
    hand(g_ss, g_sp, tm.tm_sec * 6, HAND_S, 22);
}
static void tick_cb(lv_timer_t *t) {
    (void)t;
    if (screen_current() == SCR_HOME) hands();
}
static lv_obj_t *mkhand(lv_obj_t *root, int w, uint32_t col) {
    lv_obj_t *l = lv_line_create(root);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, theme_color_from_rgb(col), 0);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}
static void nav_cb(lv_event_t *e) {
    screen_show((int)(intptr_t)lv_event_get_user_data(e));
}
static void pp_cb(lv_event_t *e) {
    (void)e;
    if (ui_transport_command(PLAYER_TOGGLE) == 0 && g_pp) ui_pp_glyph(lv_obj_get_child(g_pp, 0), ui_pp_icon_playing(ui_is_playing()));
}   /* play/pause, as Home does */
static void wx_cb(lv_event_t *e) {
    (void)e;
    weather_app_open();
}
static lv_obj_t *line_label(lv_obj_t *parent, const char *t, const lv_font_t *f, uint32_t col, int y) {
    lv_obj_t *l = br_label(parent, t, f, col);
    lv_obj_set_size(l, 244, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}

static void batt_show(lv_obj_t *scale) {
    int batt = state_status()->batt;
    br_scale_set(scale, batt < 0 ? -1 : batt * 10, state_status()->charging || (batt >= 0 && batt <= 15));
}
static void radio_show(lv_obj_t *l) {
    int wifi = state_status()->wifi, bt = state_status()->bt;
    char r[16];
    snprintf(r, sizeof r, "%s%s%s", wifi ? LV_SYMBOL_WIFI : "", wifi && bt ? " " : "", bt ? LV_SYMBOL_BLUETOOTH : "");
    if (strcmp(lv_label_get_text(l), r)) lv_label_set_text(l, r);
}
void bhome_create(lv_obj_t *root) {
    br_grille(root);
    br_clock_face(root, CX, CY, RD, 1);
    g_batt = br_scale_rim(root, 240, 300, 21, 5, 0);
    g_date = br_window(root, CX + RD - 38, CY, 56, 22);
    g_radio = br_label(root, "", theme_font_original(14), BR_TXT2);       /* the radios that are on, under the 12 */
    lv_obj_set_style_text_letter_space(g_radio, 4, 0);
    lv_obj_align(g_radio, LV_ALIGN_TOP_MID, 0, CY - 48);
    lv_obj_t *wx = lv_obj_create(root);                                  /* the weather, over the 6 (tap: its screen) */
    lv_obj_remove_style_all(wx);
    lv_obj_set_size(wx, 84, 26);
    lv_obj_set_pos(wx, CX - 42, CY + 26);
    lv_obj_add_flag(wx, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(wx, 8);
    lv_obj_add_event_cb(wx, wx_cb, LV_EVENT_CLICKED, NULL);
    g_wx = br_label(wx, "", br_weather_font(), BR_TXT2);
    lv_obj_center(g_wx);
    g_hh = mkhand(root, 7, BR_TXT);
    g_mm = mkhand(root, 4, BR_TXT);
    g_ss = mkhand(root, 2, BR_ACC);
    br_disc(root, CX, CY, 6, BR_ACC);
    br_segment(root, SEAM);
    lv_obj_t *trk = lv_obj_create(root);
    lv_obj_remove_style_all(trk);
    lv_obj_set_size(trk, 244, 50);
    lv_obj_align(trk, LV_ALIGN_TOP_MID, 0, SEAM + 1);
    lv_obj_add_flag(trk, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(trk, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)SCR_NOWPLAYING);
    const lv_font_t *tf = br_font(20, 1);
    int th = lv_font_get_line_height(tf);
    g_title = line_label(trk, "Not playing", tf, BR_TXT, 3);
    g_artist = line_label(trk, "", br_font(16, 0), BR_TXT2, 3 + th - 2);
    lv_obj_t *lib = br_button(root, 118, 319, 23, LV_SYMBOL_LIST, TF(UI_20), 0);
    lv_obj_add_event_cb(lib, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)SCR_LIBRARY);
    g_pp = br_button(root, 180, 319, 27, LV_SYMBOL_PLAY, TF(UI_24), 1);
    lv_obj_add_event_cb(g_pp, pp_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *srch = br_button(root, 242, 319, 23, TH_IC_SEARCH, &font_theme_20, 0);
    lv_obj_add_event_cb(srch, nav_cb, LV_EVENT_CLICKED, (void *)(intptr_t)SCR_SEARCH);
    br_keep_tree(root);
    state_watch_status(g_batt, batt_show);
    state_watch_status(g_radio, radio_show);
    lv_timer_create(tick_cb, 1000, NULL);
    hands();                                                             /* first paint even before Home shows */
}
/* "Thursday, 17 September" -> "THU 17" */
void bhome_set_clock(const char *t, const char *sub) {
    (void)t;
    if (!g_date) return;
    char out[16] = "";
    int n = 0;
    if (sub) for (int i = 0; sub[i] && n < 3 && isalpha((unsigned char)sub[i]); i++) out[n++] = (char)toupper((unsigned char)sub[i]);
    out[n] = 0;
    const char *d = sub;
    while (d && *d && !isdigit((unsigned char)*d)) d++;
    if (d && *d) snprintf(out + n, sizeof out - n, " %d", atoi(d));
    if (strcmp(lv_label_get_text(g_date), out)) lv_label_set_text(g_date, out);
}
void bhome_set_weather(const char *s) {
    br_weather_text(g_wx, s);
}
void bhome_set_now_playing(const char *title, const char *artist, bool playing) {
    static char last[2][160];                    /* labels in "..." mode rewrite their text, so compare with what was set */
    const char *want[2] = { title ? title : "Not playing", artist ? artist : "" };
    lv_obj_t *lab[2] = { g_title, g_artist };
    for (int i = 0; i < 2; i++) if (lab[i] && strncmp(last[i], want[i], sizeof last[i] - 1)) {
        snprintf(last[i], sizeof last[i], "%s", want[i]);
        lv_label_set_text(lab[i], want[i]);
    }
    if (g_title) lv_obj_set_style_text_color(g_title, title ? TC(TEXT_PRIMARY) : TC(TEXT_SECONDARY), 0);
    if (g_pp) {
        lv_obj_t *l = lv_obj_get_child(g_pp, 0);
        const char *g = playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY;
        if (l && strcmp(lv_label_get_text(l), g)) lv_label_set_text(l, g);
    }
}
