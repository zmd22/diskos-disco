/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The standby screen in the Braun theme: the wall clock alone and large, hour marks only, no second hand, dimmed; the
 * date in its window, the weather under the centre, the track over the 6. The hands move when the minute changes, so it
 * redraws once a minute. saver.c forwards here when th_braun(). */
#include "screens.h"
#include "braun.h"
#include "braun_saver.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define CX 180
#define CY 180
#define RD 172
static lv_obj_t *g_hh, *g_mm, *g_wx, *g_date, *g_title, *g_artist;
static lv_point_precise_t g_hp[2], g_mp[2];
static char g_last[16];

static lv_obj_t *mkline(lv_obj_t *root, int w) {
    lv_obj_t *l = lv_line_create(root);
    lv_obj_set_style_line_width(l, w, 0);
    lv_obj_set_style_line_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}
static void hand(lv_obj_t *l, lv_point_precise_t *p, float deg, int len) {
    float an = (deg - 90) * 0.0174533f;
    p[0].x = CX - 18 * cosf(an);
    p[0].y = CY - 18 * sinf(an);
    p[1].x = CX + len * cosf(an);
    p[1].y = CY + len * sinf(an);
    lv_line_set_points(l, p, 2);
}
static void hands_now(void) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    hand(g_hh, g_hp, (tm.tm_hour % 12 + tm.tm_min / 60.0f) * 30, 84);
    hand(g_mm, g_mp, tm.tm_min * 6, 134);
    static const char *const WD[7] = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" };
    char d[12];
    snprintf(d, sizeof d, "%s %d", WD[tm.tm_wday], tm.tm_mday);
    lv_label_set_text(g_date, d);
}
static lv_obj_t *line_label(lv_obj_t *root, const lv_font_t *f, uint32_t col, int w, int y) {
    lv_obj_t *l = br_label(root, "", f, col);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
void bsaver_create(lv_obj_t *root) {
    br_face(root);
    br_clock_face(root, CX, CY, RD, 0);                       /* hour marks only */
    g_date = br_window(root, CX + 108, CY, 58, 24);
    g_wx = line_label(root, br_weather_font(), BR_TXT2, 120, CY - 74);
    g_title = line_label(root, br_font(18, 1), BR_TXT, 190, 246);
    g_artist = line_label(root, br_font(14, 0), BR_TXT2, 170, 270);
    g_hh = mkline(root, 11);
    g_mm = mkline(root, 6);
    br_disc(root, CX, CY, 9, BR_ACC);
    lv_obj_t *dim = lv_obj_create(root);                        /* standby: the whole face dimmed */
    lv_obj_remove_style_all(dim);
    lv_obj_set_size(dim, 360, 360);
    lv_obj_set_style_bg_color(dim, TC(SCRIM), 0);
    lv_obj_set_style_bg_opa(dim, br_dark() ? 80 : 110, 0);
    lv_obj_clear_flag(dim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    br_keep_tree(root);
    hands_now();
}
void bsaver_set_clock(const char *t) {                          /* the hands move when the minute changes */
    if (!g_hh || !t || !strcmp(t, g_last)) return;
    strncpy(g_last, t, sizeof g_last - 1);
    hands_now();
}
void bsaver_set_weather(const char *s) {
    br_weather_text(g_wx, s);
}
void bsaver_set_track(const char *title, const char *artist) {
    int have = title != NULL;
    if (g_title) lv_label_set_text(g_title, have ? title : "");
    if (g_artist) lv_label_set_text(g_artist, have && artist ? artist : "");
}
