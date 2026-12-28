/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Stone, all of it (theme_module.h): its colours, its type and the look of rows and buttons. Every screen is the shared one. */
#include "theme_kit.h"
#include "theme_module.h"
#include <string.h>

LV_FONT_DECLARE(diskos_stone_ui_12) LV_FONT_DECLARE(diskos_stone_ui_14) LV_FONT_DECLARE(diskos_stone_ui_16) LV_FONT_DECLARE(diskos_stone_ui_18)
LV_FONT_DECLARE(diskos_stone_ui_20) LV_FONT_DECLARE(diskos_stone_ui_24)
LV_FONT_DECLARE(diskos_stone_clk_64)       /* shared with Squash's screensaver, so not in this folder */

#include "palette.inc"

/* ---- widgets ------------------------------------------------------------------------------------------------------ */
/* big words and numbers set in Default's large faces (the volume readout, the album-wall letter): the theme's own
 * largest text face instead. Glyph-only labels (icons) keep the icon-bearing face. */
static int is_large_default_text(lv_obj_t *o) {
    const char *t = lv_label_get_text(o);
    if (!t || !*t || (theme_text_icon(t) && strlen(t) == 3)) return 0;
    const lv_font_t *f = lv_obj_get_style_text_font(o, 0);
    return f == theme_font(THEME_FONT_UI_28) || f == theme_font(THEME_FONT_UI_32) || f == theme_font(THEME_FONT_UI_36)
        || f == theme_font(THEME_FONT_UI_40);
}

/* Soft and tactile: everything is a rounded pill sitting on the surface, with a solid 3 px edge underneath in the
 * shadow colour (DOT_GRID). The edge is below the pill, not inside it: the pill keeps its whole shape and its content
 * stays centred. It is drawn as the pill's own shape, filled and dropped 3 px, just before the pill (one more rounded
 * fill: LVGL's shadow path would rebuild a corner buffer on every draw here, with no shadow cache in this build). */
static void edge_cb(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    int drop = lv_obj_has_state(o, LV_STATE_PRESSED) ? 1 : (int)(intptr_t)lv_event_get_user_data(e);   /* pressed: sinks */
    if (lv_event_get_code(e) == LV_EVENT_REFR_EXT_DRAW_SIZE) {
        lv_event_set_ext_draw_size(e, 4);
        return;
    }
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.radius = lv_obj_get_style_radius(o, 0);
    d.bg_color = TC(DOT_GRID);
    d.bg_opa = lv_obj_get_style_opa_recursive(o, 0);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    lv_area_move(&a, 0, drop);
    lv_draw_rect(lv_event_get_layer(e), &d, &a);
}
static void edge(lv_obj_t *o, int drop) {
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_remove_event_cb_with_user_data(o, edge_cb, (void *)(intptr_t)3);   /* restyled: one edge, not two */
    lv_obj_remove_event_cb_with_user_data(o, edge_cb, (void *)(intptr_t)4);
    lv_obj_add_event_cb(o, edge_cb, LV_EVENT_DRAW_MAIN_BEGIN, (void *)(intptr_t)drop);
    lv_obj_add_event_cb(o, edge_cb, LV_EVENT_REFR_EXT_DRAW_SIZE, (void *)(intptr_t)drop);
    lv_obj_refresh_ext_draw_size(o);
}
static void pill(lv_obj_t *o, lv_color_t bg) {
    kit_keep(o);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    edge(o, 3);
    lv_obj_set_style_translate_y(o, 2, LV_STATE_PRESSED);            /* pressed: it sinks into the surface */
}
static void style(lv_obj_t *o, kit_role_t r) {
    switch (r) {
        case KIT_ROW:
            pill(o, TC(SURFACE));
            lv_obj_set_style_bg_color(o, TC(SURFACE_RAISED), LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
            break;
        case KIT_ROW_CHEVRON:
            lv_obj_set_style_text_color(o, TC(ACCENT_PRIMARY), 0);
            break;
        case KIT_BUTTON:
        case KIT_ICON_BUTTON:
            if (lv_obj_get_style_bg_opa(o, 0) > LV_OPA_10) pill(o, lv_obj_get_style_bg_color(o, 0));
            else lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
            break;
        case KIT_CARD:
            if (lv_obj_get_style_bg_opa(o, 0) > LV_OPA_10) lv_obj_set_style_radius(o, 22, 0);
            break;
        case KIT_POPUP:
            lv_obj_set_style_radius(o, 26, 0);
            if (lv_obj_get_style_bg_opa(o, 0) > LV_OPA_10) edge(o, 4);
            break;
        case KIT_SLIDER:
        case KIT_BAR:
            lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_MAIN);
            lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
            lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, LV_PART_KNOB);
            break;
        case KIT_ROLLER:
        case KIT_TEXTAREA:
            lv_obj_set_style_radius(o, 18, 0);
            lv_obj_set_style_radius(o, 14, LV_PART_SELECTED);
            break;
        case KIT_KEYBOARD:
            lv_obj_set_style_radius(o, 12, LV_PART_ITEMS);
            lv_obj_set_style_border_side(o, LV_BORDER_SIDE_BOTTOM, LV_PART_ITEMS);
            lv_obj_set_style_border_width(o, 2, LV_PART_ITEMS);
            lv_obj_set_style_border_color(o, TC(DOT_GRID), LV_PART_ITEMS);
            lv_obj_set_style_border_opa(o, LV_OPA_COVER, LV_PART_ITEMS);
            break;
        case KIT_TEXT:
            if (is_large_default_text(o)) lv_obj_set_style_text_font(o, TF(UI_24), 0);
            break;
        default:
            break;
    }
}
static const theme_kit_t kit = { .id = "stone", .style = style };

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_stone = {
    .id = 6, .place = 110,
    .def = { .name = "Stone", .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .fixed_accent = 1, .kit = &kit, .font = {
        F(UI_12) = &diskos_stone_ui_12, F(UI_14) = &diskos_stone_ui_14, F(USER_14) = &diskos_stone_ui_14, F(UI_16) = &diskos_stone_ui_16,
        F(USER_16) = &diskos_stone_ui_16, F(UI_18) = &diskos_stone_ui_18, F(USER_18) = &diskos_stone_ui_18, F(UI_20) = &diskos_stone_ui_20,
        F(USER_20) = &diskos_stone_ui_20, F(UI_24) = &diskos_stone_ui_24, F(HEADER) = &diskos_stone_ui_20, F(CLOCK) = &diskos_stone_clk_64,
        F(SAVER_CLOCK) = &diskos_stone_clk_64, F(DATE) = &diskos_stone_ui_16 } },
    .pal = g_pal, .saver_clock = &diskos_stone_clk_64,
};
