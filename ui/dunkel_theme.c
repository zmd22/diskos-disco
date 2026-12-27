/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Dunkel: near-black, white type and one accent from the album art. Text on black: no pills, no
 * outlines, no shading. It is a Squash-family theme (th_simple() is true), so every screen keeps Squash's layout
 * and Disco's actions; this kit only changes how the pieces are drawn. Its Music screen, menus and Next up are
 * dunkel_sheets.c and disco_home.c. */
#include "own_theme.h"
#include "ring.h"
#include "theme.h"
#include "theme_kit.h"
#include "screens.h"
#include "simple_theme.h"
#include "ui.h"
#include <string.h>

LV_FONT_DECLARE(font_dunkel_bold_24)

/* a control drawn as its text or glyph only: white, the accent while pressed or on */
static void text_control(lv_obj_t *o, int text_button) {
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, LV_STATE_CHECKED);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, LV_STATE_CHECKED);
    lv_obj_set_style_outline_width(o, 0, 0);
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_color_t ink = text_button ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY);
    lv_obj_set_style_text_color(o, ink, 0);
    lv_obj_set_style_text_color(o, TC(ACCENT_PRIMARY), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(o, TC(ACCENT_PRIMARY), LV_STATE_CHECKED);
    lv_obj_set_style_text_color(o, TC(TEXT_DISABLED), LV_STATE_DISABLED);
    lv_obj_set_style_opa(o, 160, LV_STATE_PRESSED);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *l = lv_obj_get_child(o, (int32_t)i);
        if (!lv_obj_check_type(l, &lv_label_class) || simple_kit_skip(l)) continue;
        lv_obj_set_style_text_color(l, lv_obj_has_state(o, LV_STATE_CHECKED) ? TC(ACCENT_PRIMARY) : ink, 0);
    }
}

/* list text in Inter, whatever face the screen picked (its CJK / symbol fallbacks come with the role); glyph labels
 * keep their own icon face */
static void row_face(lv_obj_t *o, int big) {
    if (!lv_obj_check_type(o, &lv_label_class) || lv_obj_has_flag(o, THEME_TITLE_STEPPED)) return;   /* a long menu name, stepped down by its screen */
    const char *t = lv_label_get_text(o);
    if (!t || theme_text_icon(t)) return;
    const lv_font_t *f = lv_obj_get_style_text_font(o, 0);
    int lh = f ? lv_font_get_line_height(f) : 0;
    const lv_font_t *want = big == 20 && lh >= 19 ? TF(USER_20) : lh >= 17 ? TF(UI_16) : TF(UI_14);
    if (f != want) lv_obj_set_style_text_font(o, want, 0);
}
/* keyboard keys and text fields: black (KEY_SURFACE) on the #0D0D0D canvas, white type. They are styled by their
 * screen; the kit (which re-runs whenever the art's accent changes) would make them text-only. */
static int key_surface(lv_obj_t *o) {
    lv_obj_t *k = lv_obj_check_type(o, &lv_label_class) ? lv_obj_get_parent(o) : o;
    return k && lv_obj_get_style_bg_opa(k, 0) == LV_OPA_COVER && lv_color_eq(lv_obj_get_style_bg_color(k, 0), TC(KEY_SURFACE));
}
static int full_page(lv_obj_t *o) {
    return lv_obj_get_width(o) >= 340 && lv_obj_get_height(o) >= 340;
}
static void dunkel_style(lv_obj_t *o, kit_role_t role) {
    if (simple_kit_skip(o) || (role != KIT_SCREEN && key_surface(o))) return;
    if (lv_obj_check_type(o, &lv_label_class) && lv_label_get_long_mode(o) == LV_LABEL_LONG_SCROLL_CIRCULAR)
        lv_label_set_long_mode(o, LV_LABEL_LONG_DOT);
    switch (role) {
        case KIT_SCREEN:
            lv_obj_set_style_bg_color(o, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            if (th_ring()) ring_ground(o);
            else lv_obj_set_style_bg_image_src(o, NULL, 0);
            break;
        case KIT_TITLE:
            lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), 0);
            break;
        case KIT_BACK:
        case KIT_ICON_BUTTON:
            if (full_page(o)) {                                     /* a full-screen tap catcher */
                lv_obj_set_style_bg_color(o, TC(CANVAS), 0);
                lv_obj_set_style_border_width(o, 0, 0);
                if (th_ring() && lv_obj_get_style_bg_opa(o, 0) == LV_OPA_COVER) ring_ground(o);
                break;
            }
            text_control(o, 0);
            break;
        case KIT_BUTTON:
            if (lv_obj_get_width(o) >= 200 && lv_obj_get_height(o) > 100) {
                if (full_page(o)) {
                    lv_obj_set_style_bg_color(o, TC(CANVAS), 0);
                    lv_obj_set_style_border_width(o, 0, 0);
                }
                break;
            }
            text_control(o, 1);
            break;
        case KIT_ROW:
            lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
            lv_obj_set_style_bg_color(o, TC(SURFACE_PRESSED), LV_STATE_PRESSED);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
            lv_obj_set_style_bg_color(o, TC(SURFACE_SELECTED), LV_STATE_CHECKED);
            lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, LV_STATE_CHECKED);
            lv_obj_set_style_border_width(o, 0, 0);
            lv_obj_set_style_border_width(o, 0, LV_STATE_PRESSED);
            lv_obj_set_style_outline_width(o, 0, 0);
            lv_obj_set_style_shadow_width(o, 0, 0);
            lv_obj_set_style_radius(o, 10, 0);
            break;
        case KIT_ROW_TEXT:
            lv_label_set_long_mode(o, LV_LABEL_LONG_DOT);
            lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), 0);
            row_face(o, 20);
            break;
        case KIT_ROW_SUB: {
            lv_obj_t *first = lv_obj_get_child(lv_obj_get_parent(o), 0);   /* after an icon, this is the row's name */
            int named = lv_obj_get_index(o) == 1 && first && lv_obj_check_type(first, &lv_label_class) &&
                        theme_text_icon(lv_label_get_text(first));
            lv_obj_set_style_text_color(o, named ? TC(TEXT_PRIMARY) : TC(TEXT_SECONDARY), 0);
            row_face(o, named ? 20 : 16);
            break;
        }
        case KIT_ROW_CHEVRON:
            lv_obj_set_style_text_color(o, TC(TEXT_MUTED), 0);
            break;
        case KIT_CARD:                                              /* black, so nothing behind shows through */
            if (th_ring() && full_page(o)) ring_ground(o);
            lv_obj_set_style_bg_color(o, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
            lv_obj_set_style_shadow_width(o, 0, 0);
            lv_obj_set_style_outline_width(o, 0, 0);
            break;
        case KIT_SCRIM:
            lv_obj_set_style_bg_color(o, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(o, th_ring() ? 244 : 235, 0);
            break;
        case KIT_POPUP:
            lv_obj_set_style_bg_color(o, TC(SURFACE_RAISED), 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
            lv_obj_set_style_shadow_width(o, 0, 0);
            lv_obj_set_style_radius(o, 20, 0);
            break;
        case KIT_TEXTAREA:
            lv_obj_set_style_bg_color(o, TC(SURFACE_RAISED), 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(o, 0, 0);
            lv_obj_set_style_radius(o, 8, 0);
            break;
        case KIT_SLIDER:
        case KIT_BAR:
            lv_obj_set_style_bg_color(o, TC(CONTROL_TRACK), LV_PART_MAIN);
            lv_obj_set_style_bg_color(o, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(o, TC(TEXT_PRIMARY), LV_PART_KNOB);
            lv_obj_set_style_border_width(o, 0, LV_PART_MAIN);
            break;
        case KIT_ARC:
            lv_obj_set_style_arc_color(o, TC(CONTROL_TRACK), LV_PART_MAIN);
            lv_obj_set_style_arc_color(o, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
            break;
        case KIT_TOGGLE:
            lv_obj_set_style_bg_color(o, TC(SWITCH_OFF), LV_PART_MAIN);
            lv_obj_set_style_bg_color(o, TC(ACCENT_PRIMARY), LV_PART_INDICATOR | LV_STATE_CHECKED);
            lv_obj_set_style_bg_color(o, TC(SWITCH_KNOB), LV_PART_KNOB);
            lv_obj_set_style_border_width(o, 0, 0);
            break;
        default:
            break;
    }
}

static void dunkel_back(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) screen_back();
}
/* the header: a white chevron and the title in bold, both from the left of the top arc */
static lv_obj_t *dunkel_header(lv_obj_t *r, const char *t, lv_event_cb_t cb) {
    const char *shown = !strcmp(t, "Disco Options") ? th_blink() ? "Blink" : th_tide() ? "Tide" : th_peek() ? "Peek" : th_ring() ? "Ring" : "Dunkel" : !strcmp(t, "Disco Colours") ? "Colours"
                      : !strcmp(t, "Disco Layout") ? "Layout" : t;
    lv_obj_t *b = lv_obj_create(r);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 48, 48);
    lv_obj_set_pos(b, 66, 22);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_opa(b, 160, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_t *ic = lv_label_create(b);
    lv_label_set_text(ic, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(ic, TF(UI_20), 0);
    lv_obj_set_style_text_color(ic, TC(TEXT_PRIMARY), 0);
    lv_obj_center(ic);
    simple_keep_label(ic);
    ui_on(b, cb ? cb : dunkel_back, LV_EVENT_CLICKED, NULL, "nav.back", UI_CORE);
    const lv_font_t *f = own_theme() ? TF(HEADER) : ui_face_cjk(&font_dunkel_bold_24, 24);
    lv_point_t size;
    lv_text_get_size(&size, shown, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x > 180) f = TF(UI_22);
    lv_obj_t *l = lv_label_create(r);
    lv_label_set_text(l, shown);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_set_width(l, 190);
    lv_obj_set_pos(l, 112, 46 - lv_font_get_line_height(f) / 2);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    simple_keep_label(l);
    return l;
}
const theme_kit_t theme_kit_dunkel = {.id = "dunkel", .style = dunkel_style, .header = dunkel_header};
