/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Zune's volume: a thin rim, a large light number, quiet labels and a square accent mark. The arc is dragged without a visible knob;
 * a maximum that was set has its tick and label. */
#include "themes/zune/zune.h"
#include "config.h"
#include "screens.h"
#include "simple_theme.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>
extern const lv_font_t font_zune_light_96, font_zune_regular_16, font_zune_regular_17;

static lv_obj_t *g_zvol_cap, *g_zvol_max, *g_zvol_mark;
static lv_point_precise_t g_zvol_cp[2];
void zvol_dress(lv_obj_t *panel, lv_obj_t *arc, lv_obj_t *number) {
    lv_obj_set_style_bg_color(panel, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
    lv_obj_set_size(arc, 328, 328);
    lv_obj_center(arc);
    lv_arc_set_rotation(arc, 0);
    lv_arc_set_bg_angles(arc, 135, 45);
    lv_arc_set_mode(arc, LV_ARC_MODE_NORMAL);
    lv_obj_set_style_arc_width(arc, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(arc, TC(CONTROL_TRACK), LV_PART_MAIN);
    lv_obj_remove_style(arc, NULL, LV_PART_KNOB); /* clean rounded end; the whole band remains draggable */
    lv_obj_t *badge = lv_obj_get_parent(number);
    lv_obj_add_flag(lv_obj_get_child(badge, 0), LV_OBJ_FLAG_HIDDEN);                 /* no speaker */
    lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_opa(badge, 0, 0);
    lv_obj_set_style_pad_all(badge, 0, 0);
    lv_obj_set_style_pad_row(badge, 0, 0);
    lv_obj_set_size(badge, 200, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(badge, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 108);
    lv_obj_set_style_text_font(number, zune_font(&font_zune_light_96), 0);
    lv_obj_t *cap = lv_label_create(panel);
    lv_label_set_text(cap, "volume");
    lv_obj_set_style_text_font(cap, zune_font(&font_zune_regular_17), 0);
    lv_obj_set_style_text_color(cap, TC(TEXT_MUTED), 0);
    lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 52);
    g_zvol_mark = lv_obj_create(panel);
    lv_obj_remove_style_all(g_zvol_mark);
    lv_obj_set_size(g_zvol_mark, 36, 4);
    lv_obj_align(g_zvol_mark, LV_ALIGN_TOP_MID, 0, 289);
    lv_obj_set_style_bg_opa(g_zvol_mark, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_zvol_mark, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    g_zvol_cap = lv_line_create(panel);
    lv_obj_set_style_line_width(g_zvol_cap, 3, 0);
    lv_obj_set_style_line_rounded(g_zvol_cap, true, 0);
    lv_obj_set_style_line_color(g_zvol_cap, TC(TEXT_PRIMARY), 0);
    lv_obj_clear_flag(g_zvol_cap, LV_OBJ_FLAG_CLICKABLE);
    g_zvol_max = lv_label_create(panel);
    lv_obj_set_style_text_font(g_zvol_max, zune_font(&font_zune_regular_16), 0);
    lv_obj_set_style_text_color(g_zvol_max, TC(TEXT_MUTED), 0);
    lv_obj_clear_flag(g_zvol_max, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(arc);
}
void zvol_level(int v, int max) {
    (void)v;
    if (!g_zvol_cap) return;
    lv_obj_set_style_bg_color(g_zvol_mark, ui_current_accent(), 0);
    int mx = cfg_get_int("max_vol", max);
    if (mx < 1) mx = 1;
    if (mx > max) mx = max;
    if (mx >= max) {
        lv_obj_add_flag(g_zvol_cap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_zvol_max, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    float an = (135 + 270.0f * mx / max) * 0.0174533f;
    g_zvol_cp[0].x = 180 + 158 * cosf(an);
    g_zvol_cp[0].y = 180 + 158 * sinf(an);
    g_zvol_cp[1].x = 180 + 174 * cosf(an);
    g_zvol_cp[1].y = 180 + 174 * sinf(an);
    lv_line_set_points(g_zvol_cap, g_zvol_cp, 2);
    char b[16];
    snprintf(b, sizeof b, "max %d", mx);
    lv_label_set_text(g_zvol_max, b);
    lv_obj_align(g_zvol_max, LV_ALIGN_CENTER, (int32_t)(132 * cosf(an)) - 6, (int32_t)(132 * sinf(an)));
    lv_obj_remove_flag(g_zvol_cap, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_zvol_max, LV_OBJ_FLAG_HIDDEN);
}
