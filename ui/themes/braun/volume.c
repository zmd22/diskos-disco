/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The volume in Braun: a scale band on the right rim with a needle, and the number large (volume_overlay.c owns the panel). */
#include "themes/braun/braun.h"
#include <math.h>

static lv_obj_t *g_needle;
static lv_point_precise_t g_np[2];
void braun_volume_level(int v, int max) {                      /* an orange line across the band at the level */
    if (!g_needle) return;
    if (v < 0) v = 0;
    if (v > max) v = max;
    float an = (48.0f - 96.0f * v / max) * 0.0174533f;    /* 0 at the bottom end, 120 at the top (the scale's 48..-48 degrees) */
    g_np[0].x = 180 + 131 * cosf(an);
    g_np[0].y = 180 + 131 * sinf(an);
    g_np[1].x = 180 + 169 * cosf(an);
    g_np[1].y = 180 + 169 * sinf(an);
    lv_line_set_points(g_needle, g_np, 2);
}
void braun_volume_dress(lv_obj_t *panel, lv_obj_t *arc, lv_obj_t *num) {
    /* A dark scale band along the right rim with light markings, an orange needle, and a
     * bigger dark number box. Same arc underneath, so dragging / auto-hide / tap-to-close are unchanged. */
    lv_obj_set_style_bg_color(panel, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(panel, 214, 0);   /* Braun: the gain switch needs a quieter background */
    lv_obj_set_size(arc, 340, 340);
    lv_obj_center(arc);
    lv_arc_set_bg_angles(arc, 312, 48);                 /* exactly the scale: the needle lands on the marks */
    lv_obj_set_style_arc_width(arc, 40, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
    int bdark = theme_variant() == 0;                        /* Braun Dark - a charcoal band like the body, not aluminium */
    lv_obj_set_style_arc_color(arc, bdark ? TC(SURFACE) : TC(CONTROL_FILL), LV_PART_MAIN);
    lv_obj_set_style_arc_opa(arc, LV_OPA_TRANSP, LV_PART_INDICATOR);   /* no fill: a needle reads the level */
    lv_obj_set_style_bg_color(arc, TC(ACCENT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_border_color(arc, TC(ACCENT_PRIMARY), LV_PART_KNOB);
    lv_obj_set_style_border_width(arc, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(arc, -14, LV_PART_KNOB);                 /* a small orange dot on the band */
    /* the scale: 25 marks, every 4th long, 0 / 60 / 120 in light type */
    static lv_point_precise_t mk[25][2];
    for (int k = 0; k < 25; k++) {
        float an = (48 - k * 4) * 0.0174533f;
        int major = (k % 4 == 0);
        float r1 = major ? 155 : 159, r2 = 166;
        mk[k][0].x = 180 + r1 * cosf(an);
        mk[k][0].y = 180 + r1 * sinf(an);
        mk[k][1].x = 180 + r2 * cosf(an);
        mk[k][1].y = 180 + r2 * sinf(an);
        lv_obj_t *l = lv_line_create(panel);
        lv_line_set_points(l, mk[k], 2);
        lv_obj_set_style_line_width(l, major ? 2 : 1, 0);
        lv_obj_set_style_line_color(l, bdark ? (major ? TC(TEXT_PRIMARY) : TC(TEXT_MUTED)) : major ? TC(VOLUME_TICK_MAJOR) : TC(VOLUME_TICK_MINOR), 0);
        lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    }
    static const char *const LB[3] = { "0", "60", "120" };
    static const int LK[3] = { 0, 12, 24 };
    for (int i = 0; i < 3; i++) {
        float an = (48 - LK[i] * 4 + (i == 0 ? -5 : i == 2 ? 5 : 0)) * 0.0174533f;   /* the end labels a little inward, onto the band */
        lv_obj_t *l = br_label(panel, LB[i], br_font(12, 0), theme_rgb(bdark ? THEME_CLR_TEXT_PRIMARY : THEME_CLR_VOLUME_TICK_MAJOR));
        lv_obj_align(l, LV_ALIGN_CENTER, (int32_t)(145 * cosf(an)), (int32_t)(145 * sinf(an)));   /* fully on the band */
    }
    /* the number box */
    lv_obj_t *badge = lv_obj_get_parent(num);
    lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(badge, 118, 88);
    lv_obj_set_style_radius(badge, 14, 0);
    lv_obj_set_style_bg_color(badge, bdark ? TC(SURFACE) : TC(CONTROL_FILL), 0);
    lv_obj_set_style_border_color(badge, bdark ? TC(BORDER) : TC(CONTROL_FILL), 0);
    lv_obj_set_style_border_width(badge, 1, 0);
    lv_obj_set_style_pad_all(badge, 0, 0);
    lv_obj_set_style_pad_row(badge, 0, 0);
    lv_obj_align(badge, LV_ALIGN_CENTER, 13, 0);
    lv_obj_t *spk = lv_obj_get_child(badge, 0);
    lv_obj_add_flag(spk, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_set_style_text_font(spk, TF(UI_14), 0);
    lv_obj_set_style_text_color(spk, TC(ACCENT_PRIMARY), 0);
    lv_obj_align(spk, LV_ALIGN_TOP_LEFT, 12, 8);
    lv_obj_set_style_text_font(num, br_font(44, 1), 0);
    lv_obj_set_style_text_color(num, bdark ? TC(TEXT_PRIMARY) : TC(VOLUME_DIGITS), 0);
    lv_obj_t *cap = br_label(badge, "VOLUME", br_font(12, 0), theme_rgb(bdark ? THEME_CLR_TEXT_SECONDARY : THEME_CLR_VOLUME_CAPTION));
    (void)cap;
    g_needle = lv_line_create(panel);                /* the orange needle across the band */
    lv_obj_set_style_line_width(g_needle, 3, 0);
    lv_obj_set_style_line_rounded(g_needle, true, 0);
    lv_obj_set_style_line_color(g_needle, TC(ACCENT_PRIMARY), 0);
    lv_obj_clear_flag(g_needle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(g_needle);                      /* over the band and its marks (the number box is clear of it) */
    br_keep_tree(panel);
}
