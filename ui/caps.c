/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "caps.h"
#include "curvelist.h"
#include "disco.h"
#include "disco_home.h"
#include "theme_module.h"
#include "main.h"
#include "screens.h"
#include "theme.h"
#include "theme_kit.h"
#include <string.h>

/* Plate: caps in the body colour, rows and the switched-off page on its white panel; on, the cap turns dark like its keys */
static lv_color_t cap_col(void) {
    return plate() ? TC(CANVAS) : TC(SURFACE_RAISED);
}
static lv_color_t row_col(void) {
    return plate() ? TC(SURFACE_STRONG) : TC(SURFACE);
}

#define TOP_H    77
#define LIST_Y   80
#define LIST_H  205
#define FOOT_Y  288
#define ROW_H    45      /* a name */
#define ROW_H2   66      /* a name and a second line */
#define INSET    14      /* from the glass to the text */

static lv_obj_t *plain(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *band(lv_obj_t *p, int x, int y, int w, int h, lv_color_t c) {
    lv_obj_t *o = plain(p, x, y, w, h);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, lv_color_t c, const char *s) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    return l;
}
/* text on one line of width w; a longer one runs through a few times, then rests */
static void one_line(lv_obj_t *l, int w) {
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_anim(l, disco_scroll5(), 0);
    lv_obj_set_size(l, w, lv_font_get_line_height(lv_obj_get_style_text_font(l, 0)));
}
static const lv_font_t *head_font(void) {
    return blocks() ? TF(UI_20) : TF(UI_22);
}
/* names are user data, in every script: the theme's own faces carry that behind them, the default ones as a chain */
static const lv_font_t *name_font(int down) {
    if (blocks()) return down ? TF(UI_16) : TF(UI_18);
    static const uint8_t OWN[] = { THEME_FONT_UI_18, THEME_FONT_UI_20, THEME_FONT_UI_22, THEME_FONT_UI_24 };
    int k = theme_font_size() + 1 - down;                  /* Settings > Display > Font Size */
    return TF(UI_22)->dsc != theme_font_default(THEME_FONT_UI_22)->dsc ? theme_font((theme_font_role_t)OWN[k]) : ui_font_cjk(16 + 2 * k);
}
static const lv_font_t *small_font(void) {
    return blocks() ? TF(UI_16) : TF(UI_18);
}
/* a swipe that began on a cap (Quick settings from the top, Home from the bottom) is no tap */
static void only_taps(lv_event_t *e) {
    if (ui_press_travel() >= 24) lv_event_stop_processing(e);
}
static void tappable(lv_obj_t *o, lv_event_cb_t cb, void *data, const char *action) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, only_taps, LV_EVENT_CLICKED, NULL);
    ui_on(o, cb, LV_EVENT_CLICKED, data, action, UI_CORE);
}

/* ---- rows ---- */
/* Disco's navigation circle and Null's menu arrow lie over the rim on one side, at the middle of the screen */
static int nav_side(void) {
    return blocks() ? 1 : !themed()->on_cover ? 0 : disco_mirror() ? -1 : 1;
}
static void place_row(caps_t *c, lv_obj_t *row) {
    lv_obj_t *in = lv_obj_get_child(row, 0), *name = lv_obj_get_child(in, 0);
    lv_area_t a;
    lv_obj_get_coords(row, &a);
    if (a.y2 < LIST_Y - ROW_H || a.y1 > FOOT_Y + ROW_H) return;
    int y1 = a.y1 + 10, y2 = a.y2 - 10, d1 = LV_ABS(y1 - 180), d2 = LV_ABS(y2 - 180), d = LV_MAX(d1, d2);
    int lim = LV_MAX(180 - LIST_Y, FOOT_Y - 180);
    int e = (180 - curvelist_circle_half(180, LV_MIN(d, lim)) + INSET + 3) & ~3, l = e, r = e, s = nav_side();
    if (s && a.y2 > 96 && a.y1 < 264) {
        if (s > 0) r = LV_MAX(r, 48);
        else l = LV_MAX(l, 48);
    }
    int w = 360 - l - r;
    if (lv_obj_get_style_x(in, 0) == l && lv_obj_get_style_width(in, 0) == w) return;
    lv_obj_set_x(in, l);
    lv_obj_set_width(in, w);
    lv_obj_set_width(name, w - (int)(intptr_t)lv_obj_get_user_data(name));   /* what the right end needs */
    (void)c;
}
void caps_place(caps_t *c) {
    lv_obj_update_layout(c->list);
    for (uint32_t i = 0; i < lv_obj_get_child_count(c->list); i++) {
        lv_obj_t *r = lv_obj_get_child(c->list, (int32_t)i);
        if (lv_obj_has_flag(r, LV_OBJ_FLAG_USER_1)) place_row(c, r);
    }
}
static void scrolled(lv_event_t *e) {
    caps_place(lv_event_get_user_data(e));
}
void caps_clear(caps_t *c) {
    lv_obj_clean(c->list);
    lv_obj_scroll_to_y(c->list, 0, LV_ANIM_OFF);
}
static void bars_of(lv_obj_t *p, int right, int y, int n, lv_color_t on, lv_color_t bg) {
    for (int i = 0; i < 4; i++) {
        int h = 7 + i * 4;
        lv_obj_t *b = band(p, 0, 0, 5, h, i < n ? on : theme_color_mix(on, bg, 60));
        lv_obj_set_style_radius(b, 1, 0);
        lv_obj_align(b, LV_ALIGN_RIGHT_MID, -(right + (3 - i) * 7), y + (19 - h) / 2);
    }
}
static void padlock(lv_obj_t *p, int right, int y, lv_color_t c) {   /* the fonts have none */
    lv_obj_t *s = plain(p, 0, 0, 10, 12);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(s, 2, 0);
    lv_obj_set_style_border_color(s, c, 0);
    lv_obj_align(s, LV_ALIGN_RIGHT_MID, -(right + 2), y - 3);
    lv_obj_t *b = band(p, 0, 0, 14, 10, c);
    lv_obj_set_style_radius(b, 2, 0);
    lv_obj_align(b, LV_ALIGN_RIGHT_MID, -right, y + 4);
}
lv_obj_t *caps_row(caps_t *c, const char *glyph, const char *name, const char *sub, int on, int bars, int lock, const char *note) {
    lv_color_t acc = ui_current_accent(), tx = TC(TEXT_PRIMARY), mu = TC(TEXT_SECONDARY);
    lv_color_t bg = on ? theme_color_mix(acc, cap_col(), 46) : row_col();
    int h = sub ? ROW_H2 : ROW_H, up = sub ? -13 : 0, x = glyph ? 34 : 0, need = x;
    lv_obj_set_flex_align(c->list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_t *r = band(c->list, 0, 0, 360, h, bg);
    lv_obj_set_style_bg_color(r, theme_color_mix(tx, bg, 40), LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_USER_1 | LV_OBJ_FLAG_CLICKABLE);
    if (plate()) {                                      /* its lists have a hairline between the rows */
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, TC(BORDER), 0);
    }
    lv_obj_t *in = plain(r, 0, 0, 360, h);
    const lv_font_t *f = name_font(0);
    lv_obj_t *n = text(in, f, tx, name);
    if (glyph) lv_obj_align(text(in, theme_font_default(THEME_FONT_UI_22), on ? acc : mu, glyph), LV_ALIGN_LEFT_MID, 2, 0);
    if (bars >= 0) {
        bars_of(in, 0, up, bars, on ? acc : tx, bg);
        need += 36;
    }
    if (lock) {
        padlock(in, need - x + 1, up, mu);
        need += 24;
    }
    if (note) {
        lv_obj_t *l = text(in, small_font(), mu, note);
        lv_obj_align(l, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_point_t z;
        lv_text_get_size(&z, note, small_font(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        need += z.x + 10;
    }
    lv_obj_set_user_data(n, (void *)(intptr_t)need);
    one_line(n, 200);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, x, up);
    if (sub) {
        lv_obj_t *s = text(in, small_font(), tx, sub);
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_size(s, lv_pct(glyph ? 87 : 100), lv_font_get_line_height(small_font()));
        lv_obj_align(s, LV_ALIGN_LEFT_MID, x, 14);
    }
    return r;
}
void caps_pair(caps_t *c, const char *key, const char *value) {
    lv_point_t z;
    lv_text_get_size(&z, key, small_font(), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    lv_obj_t *r = caps_row(c, NULL, value && value[0] ? value : "-", NULL, 0, -1, 0, NULL), *in = lv_obj_get_child(r, 0), *n = lv_obj_get_child(in, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_text_font(n, name_font(1), 0);
    one_line(n, 200);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(n, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_set_user_data(n, (void *)(intptr_t)(z.x + 12));
    lv_obj_align(text(in, small_font(), TC(TEXT_SECONDARY), key), LV_ALIGN_LEFT_MID, 0, 0);
}
void caps_message(caps_t *c, const char *s) {
    caps_clear(c);
    lv_obj_set_flex_align(c->list, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *l = text(c->list, head_font(), TC(TEXT_SECONDARY), s);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, 260);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

/* ---- the caps ---- */
static void run_exec(void *o, int32_t v) {
    lv_obj_set_x((lv_obj_t *)o, v);
}
static void line_update(caps_t *c) {
    int on = c->busy || c->state == CAPS_TURNING;
    lv_anim_delete(c->line, run_exec);
    if (!on) {
        lv_obj_add_flag(c->line, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_remove_flag(c->line, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, c->line);
    lv_anim_set_exec_cb(&a, run_exec);
    lv_anim_set_values(&a, -60, 330);
    lv_anim_set_duration(&a, 1100);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}
void caps_busy(caps_t *c, int on) {
    if (!c->root || c->busy == !!on) return;
    c->busy = !!on;
    line_update(c);
}
void caps_colours(caps_t *c) {
    if (!c->root) return;
    lv_color_t acc = ui_current_accent(), bg = c->state == CAPS_ON ? (plate() ? TC(CONTROL_FILL) : acc) : cap_col();
    lv_color_t ink = c->state == CAPS_ON ? (plate() ? TC(CANVAS) : theme_on_color(acc)) : TC(TEXT_PRIMARY);
    lv_obj_set_style_bg_color(c->top, bg, 0);
    lv_obj_set_style_bg_color(c->top, theme_color_mix(ink, bg, 50), LV_STATE_PRESSED);
    lv_obj_set_style_text_color(c->icon, c->state == CAPS_ON ? (plate() ? acc : ink) : TC(TEXT_SECONDARY), 0);
    lv_obj_set_style_text_color(c->title, ink, 0);
    lv_obj_set_style_bg_color(c->line, acc, 0);
    lv_obj_set_style_bg_color(c->off_disc, acc, 0);
    lv_obj_set_style_text_color(c->off_icon, theme_on_color(acc), 0);
}
void caps_state(caps_t *c, int state, const char *title, const char *note) {
    if (!c->root) return;
    c->state = state;
    lv_label_set_text(c->title, title);
    lv_label_set_text(c->off_note, note ? note : "");
    if (state == CAPS_OFF) lv_obj_remove_flag(c->off, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(c->off, LV_OBJ_FLAG_HIDDEN);
    caps_colours(c);
    line_update(c);
}
void caps_foot(caps_t *c, int half, const char *glyph, const char *label, lv_color_t ink, lv_event_cb_t cb, const char *action) {
    int i = half > 0, x = i ? 182 : 0, w = half < 0 ? 360 : 178;
    /* a hair off the surface colour: Disco turns cards of exactly that colour into rounded glass, and this is a band */
    lv_color_t bg = theme_color_mix(TC(TEXT_PRIMARY), cap_col(), 4);
    lv_obj_t *f = band(c->root, x, FOOT_Y, w, 360 - FOOT_Y, bg);
    lv_obj_set_style_bg_color(f, theme_color_mix(TC(TEXT_PRIMARY), cap_col(), 50), LV_STATE_PRESSED);
    tappable(f, cb, NULL, action);
    if (half < 0) lv_obj_align(text(f, theme_font_default(THEME_FONT_UI_20), ink, glyph), LV_ALIGN_TOP_MID, 0, 8);
    lv_obj_t *l = text(f, small_font(), half < 0 ? TC(TEXT_PRIMARY) : ink, label);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, half < 0 ? 0 : i ? -34 : 34, half < 0 ? 33 : 14);
    c->foot[i] = f;
    c->foot_l[i] = l;
    lv_obj_move_foreground(c->line);
    lv_obj_move_foreground(c->off);
}
void caps_create(caps_t *c, lv_obj_t *root, const char *glyph, const char *title, int power, lv_event_cb_t cb, const char *action) {
    memset(c, 0, sizeof *c);
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *p = c->root = band(root, 0, 0, 360, 360, plate() ? row_col() : TC(CANVAS));   /* over a theme's backdrop: names read better */
    kit_bare(p);                                           /* hand-coloured: the theme's styling pass leaves it alone */
    c->top = band(p, 0, 0, 360, TOP_H, cap_col());
    tappable(c->top, cb, NULL, action);
    c->icon = text(c->top, theme_font_default(THEME_FONT_UI_28), TC(TEXT_PRIMARY), glyph);
    lv_obj_align(c->icon, LV_ALIGN_TOP_MID, 0, 9);
    c->title = text(c->top, head_font(), TC(TEXT_PRIMARY), title);
    one_line(c->title, 226);
    lv_obj_set_style_text_align(c->title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(c->title, LV_ALIGN_TOP_MID, 0, 57 - lv_font_get_line_height(head_font()) / 2);

    c->list = plain(p, 0, LIST_Y, 360, LIST_H);
    lv_obj_add_flag(c->list, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC |
                             LV_OBJ_FLAG_CLICKABLE);       /* without it a list whose rows can't be tapped, the details, never scrolled */
    lv_obj_set_scroll_dir(c->list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(c->list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_row(c->list, plate() ? 0 : 3, 0);
    lv_obj_set_flex_flow(c->list, LV_FLEX_FLOW_COLUMN);
    lv_obj_add_event_cb(c->list, scrolled, LV_EVENT_SCROLL, c);

    c->line = band(p, 0, FOOT_Y - 4, 90, 4, TC(ACCENT_PRIMARY));
    lv_obj_add_flag(c->line, LV_OBJ_FLAG_HIDDEN);

    c->off = band(p, 0, LIST_Y, 360, 360 - LIST_Y, row_col());   /* switched off: one large button */
    lv_obj_add_flag(c->off, LV_OBJ_FLAG_HIDDEN);
    if (power) tappable(c->off, cb, NULL, "caps.turn_on");
    c->off_disc = band(c->off, 122, 32, 116, 116, TC(ACCENT_PRIMARY));
    lv_obj_set_style_radius(c->off_disc, blocks() ? 0 : LV_RADIUS_CIRCLE, 0);
    c->off_icon = text(c->off_disc, theme_font_default(THEME_FONT_UI_48), TC(ON_ACCENT), LV_SYMBOL_POWER);
    lv_obj_center(c->off_icon);
    lv_obj_align(text(c->off, TF(UI_24), TC(TEXT_PRIMARY), "Turn on"), LV_ALIGN_TOP_MID, 0, 162);
    c->off_note = text(c->off, small_font(), TC(TEXT_SECONDARY), "");
    lv_obj_align(c->off_note, LV_ALIGN_TOP_MID, 0, 200);
    caps_state(c, CAPS_ON, title, "");
}
