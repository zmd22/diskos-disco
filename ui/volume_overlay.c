/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The volume overlay: the arc (or each theme's own control) shown over any screen on a volume change. */
#include "simple_theme.h"
#include "null_theme.h"
#include "fwcaps.h"
#include "screens.h"
#include "braun.h"
#include "braun2.h"
#include "onboarding.h"
#include "anim.h"
#include "zune_dial.h"
#include <stdio.h>
#include <math.h>
#include "volume_overlay.h"

/* ---- volume overlay: a draggable arc on lv_layer_top (shows over any screen).
 * It appears on a hardware-volume change (a714) and is also touch-adjustable -
 * dragging the arc calls ui_set_volume() so you can set the level on-screen
 * instead of hammering the buttons (which double-press into next/prev). */
static lv_obj_t *g_vol_panel, *g_vol_arc, *g_vol_num;
static lv_timer_t *g_vol_timer;
int ui_volume_overlay_visible(void) {
    return th_simple() ? simple_volume_visible() : th_null() ? null_volume_visible() : (g_vol_panel && !lv_obj_has_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN));
}
static int g_vol_suppress;   /* 1 while we set the arc programmatically (no echo loop) */
static uint32_t g_vol_last_send;  /* throttle: tick of the last 0715 we sent */
static int g_vol_pending;         /* 1 if a value changed but was throttled (commit on release) */
static void vol_hide_cb(lv_timer_t *t) {
    if (g_vol_arc && lv_obj_has_state(g_vol_arc, LV_STATE_PRESSED)) {
        lv_timer_reset(t);
        return;
    }
    if (g_vol_panel) lv_obj_add_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN);
    lv_timer_pause(t);
}
/* Throttle volume commits to <=1 per 120ms while dragging (the arc fires
 * VALUE_CHANGED every step - sending each one hammers the player). The on-screen
 * number tracks live; the final value is always committed on RELEASED. */
#define VOL2_CX 193   /* Braun 2.0: the gain switch, centred under the number box */
static lv_obj_t *g_vol2_seg[2], *g_vol2_led;
static void vol2_gain_paint(void) {
    if (!g_vol2_led) return;
    int high = simple_cfg_get_int("audio_gain", 0) != 0;
    for (int k = 0; k < 2; k++) {
        int on = k == high;
        lv_obj_set_style_bg_color(g_vol2_seg[k], on ? TC(CONTROL_KNOB) : TC(SURFACE_STRONG), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(g_vol2_seg[k], 0), on ? TC(ON_CONTROL) : TC(TEXT_SECONDARY), 0);
    }
    lv_obj_set_style_bg_opa(g_vol2_led, high ? LV_OPA_COVER : 80, 0);   /* dull orange on low, bright on high */
    lv_obj_set_style_shadow_opa(g_vol2_led, high ? 200 : 0, 0);
}
static void vol2_gain_cb(lv_event_t *e) {
    int high = (int)(intptr_t)lv_event_get_user_data(e);
    if (high != (simple_cfg_get_int("audio_gain", 0) != 0)) {
        ui_set_gain(high);
        simple_cfg_set_int("audio_gain", high);
    }
    vol2_gain_paint();
    if (g_vol_timer) lv_timer_reset(g_vol_timer);
}
static void vol2_gain_build(lv_obj_t *panel) {
    static const char *const L[2] = { "LO", "HI" };
    for (int k = 0; k < 2; k++) {
        lv_obj_t *b = g_vol2_seg[k] = lv_button_create(panel);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 56, 36);
        lv_obj_set_pos(b, VOL2_CX - 59 + k * 62, 236);
        lv_obj_set_style_radius(b, 14, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), LV_STATE_PRESSED);
        br2_emboss(b, 1);
        lv_obj_t *l = br_label(b, L[k], br_font(16, 1), BR_TXT);
        lv_obj_center(l);
        lv_obj_add_event_cb(b, vol2_gain_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    }
    g_vol2_led = lv_obj_create(panel);
    lv_obj_remove_style_all(g_vol2_led);   /* the LED strip under the switch */
    lv_obj_set_size(g_vol2_led, 64, 6);
    lv_obj_set_pos(g_vol2_led, VOL2_CX - 32, 282);
    lv_obj_set_style_radius(g_vol2_led, 3, 0);
    lv_obj_set_style_bg_color(g_vol2_led, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_shadow_color(g_vol2_led, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_shadow_width(g_vol2_led, 12, 0);
    vol2_gain_paint();
}
static lv_obj_t *g_vol_needle;
static lv_point_precise_t g_vol_np[2];
static void vol_needle(int v) {                               /* Braun: an orange line across the band at the level */
    if (!g_vol_needle) return;
    if (v < 0) v = 0;
    if (v > VOL_MAX) v = VOL_MAX;
    float an = (48.0f - 96.0f * v / VOL_MAX) * 0.0174533f;    /* 0 at the bottom end, 120 at the top (the scale's 48..-48 degrees) */
    g_vol_np[0].x = 180 + 131 * cosf(an);
    g_vol_np[0].y = 180 + 131 * sinf(an);
    g_vol_np[1].x = 180 + 169 * cosf(an);
    g_vol_np[1].y = 180 + 169 * sinf(an);
    lv_line_set_points(g_vol_needle, g_vol_np, 2);
}
static void dvol_paint(int v);
static lv_obj_t *g_cvol_bar;   /* Graphite: the pill bar in the box; drives the (invisible) rim arc */
static void vol_arc_cb(lv_event_t *e);
static void cvol_bar_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (g_vol_suppress || !g_vol_arc) return;
    lv_arc_set_value(g_vol_arc, lv_slider_get_value(g_cvol_bar));
    lv_obj_send_event(g_vol_arc, code, NULL);
}
static void vol_arc_cb(lv_event_t *e)
{
    lv_event_code_t code = lv_event_get_code(e);
    if (g_vol_suppress) return;                       /* programmatic update, ignore */
    int v = lv_arc_get_value(g_vol_arc);
    dvol_paint(v);
    char b[12];
    snprintf(b, sizeof b, "%d", v);
    lv_label_set_text(g_vol_num, b);
    vol_needle(v);
    if (code == LV_EVENT_VALUE_CHANGED) {
        if (lv_tick_elaps(g_vol_last_send) >= 120) {
            ui_set_volume(v);
            g_vol_last_send = lv_tick_get();
            g_vol_pending = 0;
        } else {
            g_vol_pending = 1;                       /* defer to release */
        }
        if (g_vol_timer) {
            lv_timer_reset(g_vol_timer);
            lv_timer_resume(g_vol_timer);
        }
    } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
        /* commit the throttled final value on release OR press-lost (LVGL clears
         * LV_STATE_PRESSED on both - without this a deferred value never sends). */
        if (g_vol_pending) {
            ui_set_volume(v);
            g_vol_pending = 0;
            g_vol_last_send = lv_tick_get();
        }
    }
}
/* Disco: the hub field pops in with the value; the right-rim arc fills in the CD rainbow (or the accent: Disco Options >
 * Volume). The rainbow is ten fixed segments over the track, each shown up to the level; the track arc underneath still
 * takes the drag. The whole overlay sits on the top layer and closes on a tap anywhere off the arc. */
#define DV_N 10
#define DV_A0 40                                       /* bottom end (fills upward) */
#define DV_SPAN 80
static lv_obj_t *g_dv_seg[DV_N], *g_dv_cap;
static void dvol_paint(int v) {
    if (!g_dv_seg[0]) return;
    static const uint32_t IRI[DV_N] = { 0xFF5AA0, 0xFF8A78, 0xFFB45A, 0xFFE070, 0x9AF07A, 0x62F2B0, 0x4AD8FF, 0x5AA8FF, 0x7A8CFF, 0xB36BFF };
    int acc = simple_cfg_get_int("disco_vol", 0) == 1;
    float lvl = DV_A0 - DV_SPAN * (float)v / VOL_MAX;   /* the level's angle */
    for (int k = 0; k < DV_N; k++) {
        float s0 = DV_A0 - DV_SPAN * (k + 1) / (float)DV_N, s1 = DV_A0 - DV_SPAN * k / (float)DV_N;   /* s0 above s1 */
        if (lvl >= s1 - 0.01f) {
            lv_obj_add_flag(g_dv_seg[k], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        float st = lvl > s0 ? lvl : s0;
        int a = (int)lroundf(st), b = (int)lroundf(s1) + (k ? 1 : 0);
        lv_arc_set_angles(g_dv_seg[k], (a + 360) % 360, (b + 360) % 360);
        lv_obj_set_style_arc_color(g_dv_seg[k], acc ? ui_current_accent() : theme_color_from_rgb(IRI[k]), LV_PART_INDICATOR);
        lv_obj_remove_flag(g_dv_seg[k], LV_OBJ_FLAG_HIDDEN);
    }
    lv_obj_set_style_bg_color(g_dv_cap, acc ? ui_current_accent() : theme_color_from_rgb(IRI[0]), 0);
    if (v > 0) lv_obj_remove_flag(g_dv_cap, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_dv_cap, LV_OBJ_FLAG_HIDDEN);
    int kc = v * DV_N / (VOL_MAX + 1);                                  /* the knob wears the colour at the level */
    lv_obj_set_style_bg_color(g_vol_arc, acc ? ui_current_accent() : theme_color_from_rgb(IRI[kc]), LV_PART_KNOB);
}
/* Zune volume A: thin rim, large Light number, quiet labels and a square accent marker.
 * The arc stays interactive without a visible knob; a configured maximum still has its tick and label. */
LV_FONT_DECLARE(font_zune_light_96) LV_FONT_DECLARE(font_zune_regular_17) LV_FONT_DECLARE(font_zune_regular_14) LV_FONT_DECLARE(font_zune_regular_16) LV_FONT_DECLARE(font_zune_semibold_11)
static lv_obj_t *g_zvol_cap, *g_zvol_max, *g_zvol_out, *g_zvol_mark;
static lv_point_precise_t g_zvol_cp[2];
static void vol_tap_close_cb(lv_event_t *e);
static void zvol_build(void) {
    lv_obj_add_flag(g_vol_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_vol_panel, vol_tap_close_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_bg_color(g_vol_panel, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_vol_panel, LV_OPA_COVER, 0);
    lv_obj_set_size(g_vol_arc, 328, 328);
    lv_obj_center(g_vol_arc);
    lv_arc_set_rotation(g_vol_arc, 0);
    lv_arc_set_bg_angles(g_vol_arc, 135, 45);
    lv_arc_set_mode(g_vol_arc, LV_ARC_MODE_NORMAL);
    lv_obj_set_style_arc_width(g_vol_arc, 4, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_vol_arc, 8, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_vol_arc, TC(CONTROL_TRACK), LV_PART_MAIN);
    lv_obj_remove_style(g_vol_arc, NULL, LV_PART_KNOB); /* clean rounded end; the whole band remains draggable */
    lv_obj_t *badge = lv_obj_get_parent(g_vol_num);
    lv_obj_add_flag(lv_obj_get_child(badge, 0), LV_OBJ_FLAG_HIDDEN);                 /* no speaker */
    lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_opa(badge, 0, 0);
    lv_obj_set_style_pad_all(badge, 0, 0);
    lv_obj_set_style_pad_row(badge, 0, 0);
    lv_obj_set_size(badge, 200, LV_SIZE_CONTENT);
    lv_obj_set_flex_align(badge, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_align(badge, LV_ALIGN_TOP_MID, 0, 108);
    lv_obj_set_style_text_font(g_vol_num, zune_font(&font_zune_light_96), 0);
    lv_obj_t *cap = lv_label_create(g_vol_panel);
    lv_label_set_text(cap, "volume");
    lv_obj_set_style_text_font(cap, zune_font(&font_zune_regular_17), 0);
    lv_obj_set_style_text_color(cap, TC(TEXT_MUTED), 0);
    lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 52);
    g_zvol_out = lv_label_create(g_vol_panel);
    lv_obj_set_style_text_font(g_zvol_out, zune_font(&font_zune_regular_16), 0);
    lv_obj_set_style_text_color(g_zvol_out, TC(TEXT_MUTED), 0);
    lv_obj_align(g_zvol_out, LV_ALIGN_TOP_MID, 0, 244);
    g_zvol_mark = lv_obj_create(g_vol_panel);
    lv_obj_remove_style_all(g_zvol_mark);
    lv_obj_set_size(g_zvol_mark, 36, 4);
    lv_obj_align(g_zvol_mark, LV_ALIGN_TOP_MID, 0, 289);
    lv_obj_set_style_bg_opa(g_zvol_mark, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_zvol_mark, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(g_zvol_out, LV_OBJ_FLAG_CLICKABLE);
    g_zvol_cap = lv_line_create(g_vol_panel);
    lv_obj_set_style_line_width(g_zvol_cap, 3, 0);
    lv_obj_set_style_line_rounded(g_zvol_cap, true, 0);
    lv_obj_set_style_line_color(g_zvol_cap, TC(TEXT_PRIMARY), 0);
    lv_obj_clear_flag(g_zvol_cap, LV_OBJ_FLAG_CLICKABLE);
    g_zvol_max = lv_label_create(g_vol_panel);
    lv_obj_set_style_text_font(g_zvol_max, zune_font(&font_zune_regular_16), 0);
    lv_obj_set_style_text_color(g_zvol_max, TC(TEXT_MUTED), 0);
    lv_obj_clear_flag(g_zvol_max, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_move_foreground(g_vol_arc);
}
static void zvol_paint(void) {
    if (!g_zvol_cap) return;
    lv_label_set_text(g_zvol_out, !fw_gain_tag() ? "" : simple_cfg_get_int("audio_gain", 0) ? "high gain" : "low gain");
    int mx = simple_cfg_get_int("max_vol", VOL_MAX);
    if (mx < 1) mx = 1;
    if (mx > VOL_MAX) mx = VOL_MAX;
    if (mx >= VOL_MAX) {
        lv_obj_add_flag(g_zvol_cap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_zvol_max, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    float an = (135 + 270.0f * mx / VOL_MAX) * 0.0174533f;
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
static void vol_tap_close_cb(lv_event_t *e) {
    (void)e;
    if (g_vol_panel) lv_obj_add_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN);
    if (g_vol_timer) lv_timer_pause(g_vol_timer);
}
static lv_obj_t *imm_passive_controls[16];
static int imm_passive_count;
void imm_volume_input_restore(void) {
    for (int i = 0; i < imm_passive_count; i++) if (lv_obj_is_valid(imm_passive_controls[i])) lv_obj_add_flag(imm_passive_controls[i], LV_OBJ_FLAG_CLICKABLE);
    imm_passive_count = 0;
}
static void imm_volume_input_pass(lv_obj_t *o) {
    if (!o) return;
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && imm_passive_count < 16) {
        imm_passive_controls[imm_passive_count++] = o;
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) imm_volume_input_pass(lv_obj_get_child(o, i));
}
static void imm_volume_input_apply(lv_obj_t *root) {
    if (ui_imm_volume_mode()) imm_volume_input_pass(root);
    else imm_volume_input_restore();
}
void ui_show_volume(int vol)
{
    onboarding_context(HINT_VOLUME);
    if (th_simple()) {
        simple_volume_show(vol);
        imm_volume_input_apply(simple_volume_root());
        return;
    }
    if (th_null()) {
        null_volume_show(vol);
        imm_volume_input_apply(null_volume_root());
        return;
    }
    if (!g_vol_panel) {
        /* the rim arc: a level on the right rim filling bottom -> top in the current accent, rounded ends,
         * a white handle, and the value at clock size in a badge beside it. The screen stays visible,
         * lightly dimmed; only the arc and the number redraw while it's up. Drag the arc to set the level. */
        lv_obj_t *top = lv_layer_top();
        g_vol_panel = lv_obj_create(top);
        lv_obj_add_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_style_all(g_vol_panel);
        lv_obj_set_size(g_vol_panel, 360, 360);
        lv_obj_set_style_bg_color(g_vol_panel, TC(SCRIM), 0);
        lv_obj_set_style_bg_opa(g_vol_panel, 175, 0);   /* the screen behind recedes: the number never sits on readable text */
        lv_obj_clear_flag(g_vol_panel, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);   /* taps pass through */

        g_vol_arc = lv_arc_create(g_vol_panel);
        lv_obj_set_size(g_vol_arc, 332, 332);
        lv_obj_center(g_vol_arc);
        lv_obj_add_flag(g_vol_arc, LV_OBJ_FLAG_ADV_HITTEST);     /* only the band itself is draggable */
        lv_arc_set_rotation(g_vol_arc, 0);
        lv_arc_set_bg_angles(g_vol_arc, 320, 40);                 /* the right rim */
        lv_arc_set_mode(g_vol_arc, LV_ARC_MODE_REVERSE);          /* fills from the bottom end upward */
        lv_arc_set_range(g_vol_arc, 0, VOL_MAX);
        lv_obj_set_style_arc_width(g_vol_arc, 12, LV_PART_MAIN);
        lv_obj_set_style_arc_width(g_vol_arc, 12, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(g_vol_arc, true, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(g_vol_arc, true, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(g_vol_arc, TC(VOLUME_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_vol_arc, ui_current_accent(), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(g_vol_arc, ui_current_accent(), LV_PART_KNOB);         /* white ring, accent dot */
        lv_obj_set_style_bg_opa(g_vol_arc, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_border_color(g_vol_arc, TC(TEXT_PRIMARY), LV_PART_KNOB);
        lv_obj_set_style_border_width(g_vol_arc, 3, LV_PART_KNOB);
        lv_obj_set_style_pad_all(g_vol_arc, 2, LV_PART_KNOB);
        lv_obj_add_event_cb(g_vol_arc, vol_arc_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(g_vol_arc, vol_arc_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(g_vol_arc, vol_arc_cb, LV_EVENT_PRESS_LOST, NULL);

        lv_obj_t *badge = lv_obj_create(g_vol_panel);             /* speaker + value, clock-sized */
        lv_obj_remove_style_all(badge);
        lv_obj_set_size(badge, LV_SIZE_CONTENT, 60);
        lv_obj_set_style_radius(badge, 30, 0);
        lv_obj_set_style_bg_color(badge, TC(VOLUME_BADGE), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(badge, 22, 0);
        lv_obj_set_style_pad_column(badge, 10, 0);
        lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(badge, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_align(badge, LV_ALIGN_RIGHT_MID, -46, 0);
        lv_obj_t *spk = lv_label_create(badge);
        lv_label_set_text(spk, LV_SYMBOL_VOLUME_MAX);
        lv_obj_set_style_text_font(spk, TF(UI_28), 0);
        lv_obj_set_style_text_color(spk, ui_current_accent(), 0);
        g_vol_num = lv_label_create(badge);
        lv_obj_set_style_text_font(g_vol_num, TF(UI_46), 0);
        lv_obj_set_style_text_color(g_vol_num, TC(TEXT_PRIMARY), 0);

        g_vol_timer = lv_timer_create(vol_hide_cb, 1800, NULL);
        lv_timer_pause(g_vol_timer);
        lv_obj_t *mid = lv_obj_create(g_vol_panel);               /* a tap in the middle closes it */
        lv_obj_remove_style_all(mid);
        lv_obj_set_size(mid, 220, 220);
        lv_obj_center(mid);
        lv_obj_set_style_radius(mid, LV_RADIUS_CIRCLE, 0);
        lv_obj_add_flag(mid, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_ADV_HITTEST);
        lv_obj_add_event_cb(mid, vol_tap_close_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_move_to_index(mid, 0);                             /* under the arc and the badge */
        if (th_braun_family()) {
            /* Braun: a dark scale band along the right rim with light markings, an orange needle, and a
             * bigger dark number box. Same arc underneath, so dragging / auto-hide / tap-to-close are unchanged. */
            lv_obj_set_style_bg_color(g_vol_panel, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(g_vol_panel, th_braun2() ? 220 : 150, 0);   /* Braun 2.0: the gain switch needs a quieter background */
            lv_obj_set_size(g_vol_arc, 340, 340);
            lv_obj_center(g_vol_arc);
            lv_arc_set_bg_angles(g_vol_arc, 312, 48);                 /* exactly the scale: the needle lands on the marks */
            lv_obj_set_style_arc_width(g_vol_arc, 40, LV_PART_MAIN);
            lv_obj_set_style_arc_rounded(g_vol_arc, false, LV_PART_MAIN);
            int bdark = theme_variant() == 0;                        /* Braun Dark - a charcoal band like the body, not aluminium */
            lv_obj_set_style_arc_color(g_vol_arc, bdark ? TC(SURFACE_RAISED) : TC(CONTROL_KNOB), LV_PART_MAIN);
            lv_obj_set_style_arc_opa(g_vol_arc, LV_OPA_TRANSP, LV_PART_INDICATOR);   /* no fill: a needle reads the level */
            lv_obj_set_style_bg_color(g_vol_arc, TC(ACCENT_PRIMARY), LV_PART_KNOB);
            lv_obj_set_style_border_color(g_vol_arc, TC(ACCENT_PRIMARY), LV_PART_KNOB);
            lv_obj_set_style_border_width(g_vol_arc, 0, LV_PART_KNOB);
            lv_obj_set_style_pad_all(g_vol_arc, -14, LV_PART_KNOB);                 /* a small orange dot on the band */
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
                lv_obj_t *l = lv_line_create(g_vol_panel);
                lv_line_set_points(l, mk[k], 2);
                lv_obj_set_style_line_width(l, major ? 2 : 1, 0);
                lv_obj_set_style_line_color(l, bdark ? (major ? TC(TEXT_PRIMARY) : TC(TEXT_MUTED)) : major ? TC(VOLUME_TICK_MAJOR) : TC(VOLUME_TICK_MINOR), 0);
                lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
            }
            static const char *const LB[3] = { "0", "60", "120" };
            static const int LK[3] = { 0, 12, 24 };
            for (int i = 0; i < 3; i++) {
                float an = (48 - LK[i] * 4 + (i == 0 ? -5 : i == 2 ? 5 : 0)) * 0.0174533f;   /* the end labels a little inward, onto the band */
                lv_obj_t *l = br_label(g_vol_panel, LB[i], br_font(12, 0), theme_rgb(bdark ? THEME_CLR_TEXT_PRIMARY : THEME_CLR_VOLUME_TICK_MAJOR));
                lv_obj_align(l, LV_ALIGN_CENTER, (int32_t)(145 * cosf(an)), (int32_t)(145 * sinf(an)));   /* fully on the band */
            }
            /* the number box */
            lv_obj_t *badge = lv_obj_get_parent(g_vol_num);
            lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_size(badge, 118, 88);
            lv_obj_set_style_radius(badge, 20, 0);
            lv_obj_set_style_bg_color(badge, bdark ? TC(SURFACE_RAISED) : TC(CONTROL_KNOB), 0);
            lv_obj_set_style_border_color(badge, TC(CONTROL_FILL), 0);
            lv_obj_set_style_border_width(badge, 1, 0);
            lv_obj_set_style_pad_all(badge, 0, 0);
            lv_obj_set_style_pad_row(badge, 0, 0);
            lv_obj_align(badge, LV_ALIGN_CENTER, 13, 0);
            lv_obj_t *spk = lv_obj_get_child(badge, 0);
            lv_obj_add_flag(spk, LV_OBJ_FLAG_IGNORE_LAYOUT);
            lv_obj_set_style_text_font(spk, TF(UI_14), 0);
            lv_obj_set_style_text_color(spk, TC(ACCENT_PRIMARY), 0);
            lv_obj_align(spk, LV_ALIGN_TOP_LEFT, 12, 8);
            lv_obj_set_style_text_font(g_vol_num, br_font(44, 1), 0);
            lv_obj_set_style_text_color(g_vol_num, bdark ? TC(TEXT_PRIMARY) : TC(VOLUME_DIGITS), 0);
            lv_obj_t *cap = br_label(badge, "VOLUME", br_font(12, 0), theme_rgb(bdark ? THEME_CLR_TEXT_SECONDARY : THEME_CLR_VOLUME_CAPTION));
            (void)cap;
            g_vol_needle = lv_line_create(g_vol_panel);                /* the orange needle across the band */
            lv_obj_set_style_line_width(g_vol_needle, 3, 0);
            lv_obj_set_style_line_rounded(g_vol_needle, true, 0);
            lv_obj_set_style_line_color(g_vol_needle, TC(ACCENT_PRIMARY), 0);
            lv_obj_clear_flag(g_vol_needle, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_move_foreground(g_vol_needle);                      /* over the band and its marks (the number box is clear of it) */
            if (th_braun2() && fw_gain_tag()) {
                vol2_gain_build(g_vol_panel);
                lv_timer_set_period(g_vol_timer, 2500);
            }   /* Braun 2.0: + gain, under the box */
            if (th_braun2()) br2_keep_tree(g_vol_panel);
        }
        if (th_disco_family()) {
            lv_obj_add_flag(g_vol_panel, LV_OBJ_FLAG_CLICKABLE);               /* over everything; a tap off the arc closes it */
            lv_obj_add_event_cb(g_vol_panel, vol_tap_close_cb, LV_EVENT_CLICKED, NULL);
            lv_obj_set_style_bg_opa(g_vol_panel, 90, 0);
            lv_obj_t *f = lv_obj_create(g_vol_panel);
            lv_obj_remove_style_all(f);   /* the hub field, like Weather's */
            lv_obj_set_pos(f, 196, 90);
            lv_obj_set_size(f, 230, 180);
            lv_obj_set_style_radius(f, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(f, TC(SURFACE), 0);
            lv_obj_set_style_bg_opa(f, 225, 0);
            lv_obj_clear_flag(f, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_move_to_index(f, 0);
            lv_arc_set_bg_angles(g_vol_arc, 360 - DV_SPAN + DV_A0, DV_A0);
            lv_obj_set_style_arc_opa(g_vol_arc, LV_OPA_TRANSP, LV_PART_INDICATOR);   /* the segments are the fill */
            lv_obj_set_style_arc_opa(g_vol_arc, LV_OPA_TRANSP, LV_PART_MAIN);           /* input + knob only; the track is drawn below */
            {
                lv_obj_t *tr = lv_arc_create(g_vol_panel);
                lv_obj_remove_style(tr, NULL, LV_PART_KNOB);
                lv_obj_clear_flag(tr, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(tr, 332, 332);
                lv_obj_center(tr);
                lv_arc_set_bg_angles(tr, 360 - DV_SPAN + DV_A0, DV_A0);
                lv_obj_set_style_arc_width(tr, 12, LV_PART_MAIN);
                lv_obj_set_style_arc_rounded(tr, true, LV_PART_MAIN);
                lv_obj_set_style_arc_color(tr, TC(VOLUME_TRACK), LV_PART_MAIN);
                lv_obj_set_style_arc_opa(tr, 150, LV_PART_MAIN);
                lv_obj_set_style_arc_opa(tr, 0, LV_PART_INDICATOR);
            }
            for (int k = 0; k < DV_N; k++) {
                lv_obj_t *a2 = lv_arc_create(g_vol_panel);
                g_dv_seg[k] = a2;
                lv_obj_remove_style(a2, NULL, LV_PART_KNOB);
                lv_obj_clear_flag(a2, LV_OBJ_FLAG_CLICKABLE);
                lv_obj_set_size(a2, 332, 332);
                lv_obj_center(a2);
                lv_arc_set_bg_angles(a2, 0, 0);
                lv_obj_set_style_arc_opa(a2, 0, LV_PART_MAIN);
                lv_obj_set_style_arc_width(a2, 12, LV_PART_INDICATOR);
                lv_obj_set_style_arc_rounded(a2, false, LV_PART_INDICATOR);
            }
            g_dv_cap = lv_obj_create(g_vol_panel);
            lv_obj_remove_style_all(g_dv_cap);   /* the rounded bottom end */
            lv_obj_set_size(g_dv_cap, 12, 12);
            lv_obj_set_style_radius(g_dv_cap, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_opa(g_dv_cap, LV_OPA_COVER, 0);
            lv_obj_set_pos(g_dv_cap, 180 + (int)lroundf(160 * cosf(DV_A0 * 0.0174533f)) - 6, 180 + (int)lroundf(160 * sinf(DV_A0 * 0.0174533f)) - 6);
            lv_obj_clear_flag(g_dv_cap, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_move_foreground(g_vol_arc);                                  /* the knob over the segments; drag still works */
            lv_obj_t *badge = lv_obj_get_parent(g_vol_num);                     /* the value in the field: icon, number, caption */
            lv_obj_set_flex_flow(badge, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_size(badge, 140, 150);
            lv_obj_set_style_bg_opa(badge, 0, 0);
            lv_obj_set_style_pad_all(badge, 0, 0);
            lv_obj_set_style_pad_row(badge, 2, 0);
            lv_obj_align(badge, LV_ALIGN_TOP_LEFT, 262 - 70, 105);
            lv_obj_t *spk = lv_obj_get_child(badge, 0);
            lv_obj_set_style_text_font(spk, TF(UI_24), 0);
            lv_obj_set_style_text_font(g_vol_num, TF(UI_46), 0);
            lv_obj_t *cap = lv_label_create(badge);
            lv_label_set_text(cap, "Volume");
            lv_obj_set_style_text_font(cap, TF(UI_14), 0);
            lv_obj_set_style_text_color(cap, TC(TEXT_SECONDARY), 0);
            lv_obj_t *mid = lv_obj_get_child(g_vol_panel, 1);
            (void)mid;
        }
        if (th_classic()) {   /* Graphite: a framed box - "Volume", a small and a loud speaker, the theme's pill bar */
            lv_obj_set_style_bg_color(g_vol_panel, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(g_vol_panel, 140, 0);
            lv_obj_set_style_arc_opa(g_vol_arc, LV_OPA_TRANSP, LV_PART_MAIN);
            lv_obj_set_style_arc_opa(g_vol_arc, LV_OPA_TRANSP, LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(g_vol_arc, LV_OPA_TRANSP, LV_PART_KNOB);
            lv_obj_set_style_border_width(g_vol_arc, 0, LV_PART_KNOB);
            lv_obj_add_flag(lv_obj_get_parent(g_vol_num), LV_OBJ_FLAG_HIDDEN);
            lv_obj_t *box = lv_obj_create(g_vol_panel);
            lv_obj_remove_style_all(box);
            lv_obj_set_size(box, 280, 68);
            lv_obj_align(box, LV_ALIGN_CENTER, 0, 20);
            lv_obj_set_style_bg_color(box, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(box, 2, 0);
            lv_obj_set_style_border_color(box, TC(TEXT_PRIMARY), 0);
            lv_obj_set_style_radius(box, 6, 0);
            lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t *cap = lv_label_create(box);
            lv_label_set_text(cap, "Volume");
            lv_obj_set_style_text_font(cap, TF(UI_14), 0);
            lv_obj_set_style_text_color(cap, TC(TEXT_PRIMARY), 0);
            lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 6);
            lv_obj_t *lo = lv_label_create(box);
            lv_label_set_text(lo, LV_SYMBOL_VOLUME_MID);
            lv_obj_set_style_text_font(lo, TF(UI_14), 0);
            lv_obj_set_style_text_color(lo, TC(TEXT_PRIMARY), 0);
            lv_obj_align(lo, LV_ALIGN_BOTTOM_LEFT, 10, -10);
            lv_obj_t *hi = lv_label_create(box);
            lv_label_set_text(hi, LV_SYMBOL_VOLUME_MAX);
            lv_obj_set_style_text_font(hi, TF(UI_20), 0);
            lv_obj_set_style_text_color(hi, TC(TEXT_PRIMARY), 0);
            lv_obj_align(hi, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
            g_cvol_bar = lv_slider_create(box);
            lv_obj_remove_style_all(g_cvol_bar);
            lv_obj_set_size(g_cvol_bar, 192, 14);
            lv_obj_align(g_cvol_bar, LV_ALIGN_BOTTOM_MID, -2, -12);
            lv_slider_set_range(g_cvol_bar, 0, VOL_MAX);
            lv_obj_set_style_border_width(g_cvol_bar, 2, LV_PART_MAIN);
            lv_obj_set_style_border_color(g_cvol_bar, TC(TEXT_PRIMARY), LV_PART_MAIN);
            lv_obj_set_style_radius(g_cvol_bar, 7, LV_PART_MAIN);
            lv_obj_set_style_pad_all(g_cvol_bar, 3, LV_PART_MAIN);
            lv_obj_set_style_bg_opa(g_cvol_bar, LV_OPA_COVER, LV_PART_INDICATOR);
            lv_obj_set_style_bg_color(g_cvol_bar, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
            lv_obj_set_style_radius(g_cvol_bar, 4, LV_PART_INDICATOR);
            lv_obj_set_style_bg_opa(g_cvol_bar, LV_OPA_TRANSP, LV_PART_KNOB);
            lv_obj_set_ext_click_area(g_cvol_bar, 16);
            lv_obj_add_event_cb(g_cvol_bar, cvol_bar_cb, LV_EVENT_VALUE_CHANGED, NULL);
            lv_obj_add_event_cb(g_cvol_bar, cvol_bar_cb, LV_EVENT_RELEASED, NULL);
            lv_obj_add_event_cb(g_cvol_bar, cvol_bar_cb, LV_EVENT_PRESS_LOST, NULL);
            kit_keep(box);
            kit_keep(g_cvol_bar);
        }
    }
    if (th_braun2()) vol2_gain_paint();             /* gain may have changed in Settings or QS */
    if (th_zune() && !g_zvol_cap) zvol_build();
    int zvol_opening = th_zune() && lv_obj_has_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN);
    if (th_zune()) {
        zvol_paint();
        lv_obj_set_style_bg_color(g_zvol_mark, ui_current_accent(), 0);
    }
    if (!th_braun_family() && !th_classic()) {
        lv_color_t acc = ui_current_accent();       /* follow an accent change (Braun: always orange) */
        lv_obj_set_style_arc_color(g_vol_arc, acc, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(g_vol_arc, acc, LV_PART_KNOB);
        lv_obj_set_style_text_color(lv_obj_get_child(lv_obj_get_parent(g_vol_num), 0), acc, 0);
    }
    if (vol < 0) vol = 0;
    if (vol > VOL_MAX) vol = VOL_MAX;
    /* Don't yank the arc out from under an active finger drag: while the arc is
     * pressed, vol_arc_cb already tracks the live value, and a lagging a714 echo
     * would jump it back. Skip the programmatic value/number set in that case. */
    if (!(lv_obj_get_state(g_vol_arc) & LV_STATE_PRESSED) && !(g_cvol_bar && (lv_obj_get_state(g_cvol_bar) & LV_STATE_PRESSED))) {
        g_vol_suppress = 1;
        lv_arc_set_value(g_vol_arc, vol);
        if (g_cvol_bar) lv_slider_set_value(g_cvol_bar, vol, LV_ANIM_OFF);
        vol_needle(vol);
        dvol_paint(vol);
        g_vol_suppress = 0;
        char b[12];
        snprintf(b, sizeof b, "%d", vol);
        lv_label_set_text(g_vol_num, b);
    }
    if (lv_obj_has_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN)) anim_pop_in(g_vol_panel);   /* a quick fade-and-rise on opening */
    lv_obj_remove_flag(g_vol_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_vol_panel);
    if (zvol_opening && screen_get_anim()) anim_fade(g_vol_panel, 0, LV_OPA_COVER, 100, NULL);
    else if (th_zune() && !screen_get_anim()) {
        lv_anim_delete(g_vol_panel, NULL);
        lv_obj_set_style_opa(g_vol_panel, LV_OPA_COVER, 0);
    }
    lv_timer_reset(g_vol_timer);
    lv_timer_resume(g_vol_timer);
    imm_volume_input_apply(g_vol_panel);
}
