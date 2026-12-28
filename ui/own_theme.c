/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Which theme draws its own screens, and what those themes share (own_theme.h). */
#include "own_theme.h"
#include "lvgl/src/misc/lv_text_private.h"
#include "simple_theme.h"
#include "state.h"
#include "theme.h"
#include "theme_kit.h"
#include "theme_module.h"
#include <stdio.h>
#include <string.h>

const own_theme_t *own_theme(void) {
    if (theme_module()) return theme_module()->own;
    return th_tide() ? &theme_own_tide : th_peek() ? &theme_own_peek : th_ring() ? &theme_own_ring : NULL;
}
void own_theme_changed(int v) {
    (void)v;
    own_theme()->home_apply();
}
/* the draw tasks so far, finished now: the overlay reads their pixels */
void ot_settle(lv_obj_t *o, lv_layer_t *layer) {
    while (layer->draw_task_head) {
        lv_draw_dispatch_wait_for_request();
        if (!lv_draw_dispatch_layer(lv_obj_get_display(o), layer)) {
            lv_draw_wait_for_finish();
            lv_draw_dispatch_request();
        }
    }
}
int ot_clamp256(int v) {
    return v < 0 ? 0 : v > 256 ? 256 : v;
}
int ot_isqrt(int v) {                              /* up to 32767 */
    int r = 0;
    for (int b = 1 << 14; b; b >>= 1) if ((r + b) * (r + b) <= v) r += b;
    return r;
}
int ot_isqrt32(uint32_t v) {
    uint32_t r = 0;
    for (uint32_t b = 1u << 30; b; b >>= 2) {
        if (v >= r + b) {
            v -= r + b;
            r = (r >> 1) + b;
        } else r >>= 1;
    }
    return (int)r;
}
lv_obj_t *ot_text(lv_obj_t *p, const char *s, const lv_font_t *f) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(l);
    return l;
}
void ot_put(lv_obj_t *l, const char *s) {       /* a label's text, only when it is another */
    if (strcmp(lv_label_get_text(l), s)) lv_label_set_text(l, s);
}
static void time_show(lv_obj_t *l) {
    ot_put(l, state_clock()->time);
}
static void date_show(lv_obj_t *l) {
    ot_put(l, state_clock()->date);
}
void ot_watch_time(lv_obj_t *l) {
    state_watch_clock(l, time_show);
}
void ot_watch_date(lv_obj_t *l) {
    state_watch_clock(l, date_show);
}
lv_obj_t *ot_plain(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(o);
    return o;
}
void ot_show(lv_obj_t *o, int on) {
    if (!on == !!lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
const char *ot_batt_glyph(int pct, int charging) {
    return charging ? LV_SYMBOL_CHARGE : pct >= 90 ? LV_SYMBOL_BATTERY_FULL : pct >= 65 ? LV_SYMBOL_BATTERY_3 : pct >= 40 ? LV_SYMBOL_BATTERY_2 : pct >= 15 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
}
void ot_time_text(char *b, size_t n, long ms) {
    long s = ms < 0 ? 0 : ms / 1000;
    if (s >= 3600) snprintf(b, n, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
    else snprintf(b, n, "%ld:%02ld", s / 60, s % 60);
}

/* Japanese and Chinese are written without spaces: a line may end after any character */
static int wide_char(uint32_t c) {
    return (c >= 0x3000 && c <= 0x30FF) || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) || (c >= 0xFF01 && c <= 0xFF9F);
}
/* ... except in front of closing marks, small kana and the long-vowel mark, or behind an opening bracket */
static int listed(uint32_t c, const char *set) {
    uint32_t i = 0, k;
    while ((k = lv_text_encoded_next(set, &i))) if (k == c) return 1;
    return 0;
}
int ot_has_wide(const char *s) {
    uint32_t i = 0, c;
    while ((c = lv_text_encoded_next(s, &i))) if (wide_char(c)) return 1;
    return 0;
}
static int cut_word(const char *s) {                /* bytes up to the next place for a line end: a space, the end, or between two wide characters */
    uint32_t i = 0, before = 0;
    for (;;) {
        uint32_t at = i, c = s[i] ? lv_text_encoded_next(s, &i) : 0;
        if (!c || c == ' ') return (int)at;
        if (before && (wide_char(before) || wide_char(c)) &&
            !listed(c, "、。，．・：；？！ー〜～」』）】〉》］｝ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ々ゝゞヽヾ゛゜\u3099\u309A,.:;?!)]") &&
            !listed(before, "「『（【〈《［｛([")) return (int)at;
        before = c;
    }
}
static int width_of(const char *s, int n, const lv_font_t *f) {
    char b[256];
    if (n > (int)sizeof b - 1) n = (int)sizeof b - 1;
    memcpy(b, s, (size_t)n);
    b[n] = 0;
    lv_point_t p;
    lv_text_get_size(&p, b, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}
static int break_lines(const char *s, const lv_font_t *f, int width, int lines, char *out, size_t cap, int *widest) {
    size_t o = 0;
    int line = 1;
    *widest = 0;
    const char *start = s, *p = s;
    while (*p) {
        const char *q = p + cut_word(p);
        if (width_of(start, (int)(q - start), f) > width) {
            if (p == start || ++line > lines) return 0;
            if (o && out[o - 1] == ' ') o--;                                 /* the space before this word */
            out[o++] = '\n';
            start = p;
            continue;
        }
        if (o + (size_t)(q - p) + 3 > cap) return 0;
        memcpy(out + o, p, (size_t)(q - p));
        o += (size_t)(q - p);
        int w = width_of(start, (int)(q - start), f);
        if (w > *widest) *widest = w;
        if (*q == ' ') out[o++] = ' ';
        while (*q == ' ') q++;
        p = q;
    }
    if (o && out[o - 1] == ' ') o--;
    out[o] = 0;
    return 1;
}
/* the title in as few, as large lines as fit; 0 if it does not at this size */
int ot_break_lines(const char *s, const lv_font_t *f, int width, int lines, char *out, size_t cap, int *widest) {
    if (!break_lines(s, f, width, lines, out, cap, widest)) return 0;
    const char *last = strrchr(out, '\n');
    uint32_t i = 0;
    if (last && ot_has_wide(last + 1) && lv_text_encoded_next(last + 1, &i) && !last[1 + i]) {   /* one kanji left over: it takes another with it */
        char b[320];
        int w = 0;
        if (cap <= sizeof b && break_lines(s, f, *widest - 1, lines, b, cap, &w)) {
            memcpy(out, b, cap);
            *widest = w;
        }
    }
    return 1;
}
void ot_music_clock(lv_obj_t *l, int weather) {
    int batt = state_status()->batt < 0 ? 100 : state_status()->batt, charging = state_status()->charging;
    char b[80], pct[8] = "";
    const char *t = state_clock()->time, *wx = weather && simple_cfg_get_int("clock_weather", 1) ? state_weather()->brief : "";
    int num = simple_cfg_get_int("clock_batt_pct", 0), icon = num || charging || batt < 15;   /* the battery when it matters, or always as a number */
    if (num) snprintf(pct, sizeof pct, " %d%%", batt);
    snprintf(b, sizeof b, "%s%s%s%s%s%s", t, wx[0] ? "   " : "", wx, icon ? "   " : "", icon ? ot_batt_glyph(batt, charging) : "", pct);
    ot_put(l, b);
}
