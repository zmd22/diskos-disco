/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Quick Settings in Braun: eight round keys with their names, two rows of four either side of the centre line; a key that is on turns dark
 * (light in the dark variant) and lights its lamp. The battery is a printed scale on the top rim, brightness the same
 * scale on the bottom rim with a needle to drag. Selection and actions are the shared QS catalogue's. */
#include "themes/braun/braun.h"
#include "quicksettings.h"
#include "screens.h"
#include "state.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
extern const lv_font_t font_theme_20, font_weather20;
#define SUN "\xEF\x86\x85"

static lv_obj_t *g_keys, *g_lamp[QS_MAX_ITEMS], *g_ic[QS_MAX_ITEMS], *g_cap[QS_MAX_ITEMS];
static lv_obj_t *g_clock, *g_bscale, *g_lscale, *g_num;
static lv_obj_t *g_btn[QS_MAX_ITEMS], *g_status, *g_bright;
static int g_on[QS_MAX_ITEMS], g_ids[QS_MAX_ITEMS], g_n;
static void text(lv_obj_t *l, const char *t) {
    if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}
static void level_show(void) {
    if (!g_num || !g_bright) return;
    int v = lv_arc_get_value(g_bright);
    char b[24];
    snprintf(b, sizeof b, "%d%%", (v - 4) * 100 / 36);
    text(g_num, b);
    br_scale_set(g_lscale, (v - 4) * 1000 / 36, 0);
}
static void level_set_cb(lv_event_t *e) {
    ui_set_brightness(lv_arc_get_value(lv_event_get_target(e)));
}
static void level_cb(lv_event_t *e) {
    ui_brightness_try(lv_arc_get_value(lv_event_get_target(e)));
    level_show();
}
static void tap(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < g_n) {
        quicksettings_null_action(g_ids[i], 0);
        braun_qs_paint();
    }
}
static void hold(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < g_n) quicksettings_null_action(g_ids[i], 1);
}
void braun_qs_paint(void) {
    if (!g_keys) return;
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char b[24];
    snprintf(b, sizeof b, "%02d:%02d", tm.tm_hour, tm.tm_min);
    text(g_clock, b);
    static int pct = -1;                                        /* the last level that was known */
    int chg = state_status()->charging;
    if (state_status()->batt >= 0) pct = state_status()->batt;
    if (pct >= 0) snprintf(b, sizeof b, "%s%d%%", chg ? LV_SYMBOL_CHARGE " " : "", pct);
    else snprintf(b, sizeof b, "--%%");
    text(g_status, b);
    br_scale_set(g_bscale, pct < 0 ? -1 : pct * 10, chg || (pct >= 0 && pct <= 15));
    for (int i = 0; i < g_n; i++) {
        int on = quicksettings_item_active(g_ids[i]) != 0;
        text(g_ic[i], quicksettings_item_glyph(g_ids[i]));
        if (on == g_on[i]) continue;
        g_on[i] = on;
        br_key_on(g_btn[i], g_ic[i], g_lamp[i], on);
        lv_obj_set_style_text_color(g_cap[i], on ? TC(TEXT_PRIMARY) : TC(TEXT_SECONDARY), 0);
    }
    if (g_bright && !lv_obj_has_state(g_bright, LV_STATE_PRESSED)) lv_arc_set_value(g_bright, ui_get_brightness());
    level_show();
}
static const lv_font_t *font(int id) {   /* the face that has this item's glyph */
    switch (quicksettings_item(id)->code[0]) {
        case 'f': return &font_theme_20;                         /* Search */
        case 't': return &font_weather20;                        /* Sleep */
        case 'h': case 'a': return TF(ICON_20);                  /* Weather, Favourites */
        case 'e': return br_font(16, 1);                         /* Equalizer: the letters */
        default: return TF(UI_20);
    }
}
void braun_qs_build(void) {
    if (!g_keys) return;
    lv_obj_clean(g_keys);
    memset(g_btn, 0, sizeof g_btn);
    g_n = quicksettings_items_load(g_ids);
    int rows = g_n > 4 ? 2 : 1;
    const lv_font_t *cf = br_font(12, 0);
    for (int i = 0; i < g_n; i++) {
        int row = i / 4, n = row ? g_n - 4 : g_n < 4 ? g_n : 4;      /* a short row is centred */
        int cx = 180 + (2 * (i % 4) - (n - 1)) * 37, cy = rows == 1 ? 170 : row ? 212 : 130;
        lv_obj_t *b = g_btn[i] = lv_button_create(g_keys);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, cx - 27, cy - 27);
        lv_obj_set_size(b, 54, 54);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_ext_click_area(b, 8);
        br_key(b);
        g_ic[i] = br_label(b, quicksettings_item_glyph(g_ids[i]), font(g_ids[i]), BR_TXT);
        lv_obj_center(g_ic[i]);
        g_lamp[i] = br_lamp(b, 8);
        g_cap[i] = br_label(g_keys, quicksettings_item(g_ids[i])->name, cf, BR_TXT2);
        lv_obj_set_size(g_cap[i], 72, lv_font_get_line_height(cf));
        lv_label_set_long_mode(g_cap[i], LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(g_cap[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_cap[i], cx - 36, cy + 30);
        g_on[i] = -1;
        ui_on(b, tap, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i, "qs.item", UI_CORE);
        ui_on(b, hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i, "qs.detail", UI_REACHABLE);
        br_keep_tree(b);
        kit_keep(g_cap[i]);
    }
    braun_qs_paint();
}
void braun_qs_create(lv_obj_t *root) {
    br_face(root);
    g_bscale = br_scale_rim(root, 225, 315, 31, 5, 0);
    g_status = br_label(root, "", br_font(14, 0), BR_TXT2);
    lv_obj_align(g_status, LV_ALIGN_TOP_MID, 0, 27);
    kit_keep(g_status);
    g_clock = br_label(root, "", TF(UI_32), BR_TXT);
    lv_obj_align(g_clock, LV_ALIGN_TOP_MID, 0, 46);
    kit_keep(g_clock);
    g_keys = lv_obj_create(root);
    lv_obj_remove_style_all(g_keys);
    lv_obj_set_size(g_keys, 360, 274);
    lv_obj_remove_flag(g_keys, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(g_keys);
    g_bright = lv_arc_create(root);                /* invisible: takes the drag, the scale shows the level */
    lv_obj_set_size(g_bright, 344, 344);
    lv_obj_center(g_bright);
    lv_arc_set_rotation(g_bright, 0);
    lv_arc_set_bg_angles(g_bright, 45, 135);
    lv_arc_set_mode(g_bright, LV_ARC_MODE_REVERSE);
    lv_arc_set_range(g_bright, 4, 40);
    lv_obj_set_style_arc_opa(g_bright, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(g_bright, LV_OPA_TRANSP, LV_PART_INDICATOR);
    lv_obj_set_style_arc_width(g_bright, 44, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_bright, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_style_pad_all(g_bright, -5, LV_PART_KNOB);
    lv_obj_add_flag(g_bright, LV_OBJ_FLAG_ADV_HITTEST);
    ui_on(g_bright, level_cb, LV_EVENT_VALUE_CHANGED, NULL, "qs.brightness", UI_CORE);
    lv_obj_add_event_cb(g_bright, level_set_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(g_bright, level_set_cb, LV_EVENT_PRESS_LOST, NULL);
    kit_keep(g_bright);
    g_lscale = br_scale_rim(root, 135, 45, 31, 5, 1);
    lv_obj_t *row = lv_obj_create(root);           /* sun + level, centred over the scale */
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, 28);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 291);
    kit_keep(row);
    kit_keep(br_label(row, SUN, TF(ICON_20), BR_TXT2));
    g_num = br_label(row, "", br_font(16, 1), BR_TXT);
    kit_keep(g_num);
    braun_qs_build();
}
lv_obj_t *braun_qs_button(int slot) {
    return slot >= 0 && slot < g_n ? g_btn[slot] : NULL;
}
