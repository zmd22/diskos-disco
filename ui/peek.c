/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Peek: the cover shows through strips, and the music opens and closes them. The same strips are what is on in Quick
 * settings, the volume, the battery in standby and the left edge of the menu.
 *
 * The strips move 30 times a second, so they don't go through LVGL while nothing lies on them: only the rows a strip's end
 * passed are worked out, from the cover that is in memory anyway, and put on the panel (fbpan_direct). LVGL's own drawing of
 * the same place uses the same numbers, so it can repaint any part at any time.
 *
 * It is built on Dunkel (th_dunkel() is true): sheets, gestures and every screen not drawn here are Dunkel's. The two
 * colours come from the cover or from a fixed mix, as in Tide (theme.c). */
#include "sendsign.h"
#include "own_theme.h"
#include "lvgl/src/misc/lv_area_private.h"
#include "config.h"
#include "disco.h"
#include "disco_home.h"
#include "dunkel.h"
#include "fb_pan.h"
#include "ipc.h"
#include "peek.h"
#include "quicksettings.h"
#include "screens.h"
#include "simple_theme.h"
#include "soundtap.h"
#include "theme.h"
#include "theme_kit.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(font_peek_14)
LV_FONT_DECLARE(font_peek_16)
LV_FONT_DECLARE(font_peek_18)
LV_FONT_DECLARE(font_peek_20)
LV_FONT_DECLARE(font_peek_22)
LV_FONT_DECLARE(font_peek_25)
LV_FONT_DECLARE(font_peek_29)
LV_FONT_DECLARE(font_peek_96)
LV_FONT_DECLARE(font_dunkel_icons_26)
LV_FONT_DECLARE(font_dunkel_icons_52)
LV_FONT_DECLARE(font_tide_icons_66)
extern const lv_font_t font_weather16;

#define W 360

/* ---- the cover, as wide as the screen ------------------------------------------------------------------------------ */
static struct {
    const uint8_t *px;                              /* NULL = no cover: the two colours, one into the other */
    int bpp, stride, w, h, step;                    /* step: 1/65536 source pixels a pixel, 0 = one to one */
    int ox, oy;                                     /* one to one: what is cut off on each side */
} C;
static uint32_t c_shade[W];                         /* without a cover: the colour of each row */

static uint32_t mix(uint32_t a, uint32_t b, int t) {   /* t/256 of a over b */
    uint32_t s = (uint32_t)t, r = 256 - s;
    return ((((a & 0xFF00FFu) * s + (b & 0xFF00FFu) * r) >> 8) & 0xFF00FFu) | ((((a & 0xFF00u) * s + (b & 0xFF00u) * r) >> 8) & 0xFF00u);
}
static void cover_take(void) {
    const lv_image_dsc_t *d = ui_current_sharp_img() ? ui_current_sharp_img() : ui_current_cover_dsc();
    memset(&C, 0, sizeof C);
    if (d) {
        lv_color_format_t cf = d->header.cf;
        int bpp = cf == LV_COLOR_FORMAT_RGB888 ? 3 : cf == LV_COLOR_FORMAT_XRGB8888 || cf == LV_COLOR_FORMAT_ARGB8888 ? 4 : 0;
        if (bpp && d->data && d->header.w && d->header.h) {
            C.px = d->data;
            C.bpp = bpp;
            C.w = d->header.w;
            C.h = d->header.h;
            C.stride = d->header.stride ? (int)d->header.stride : C.w * bpp;
            int side = LV_MIN(C.w, C.h);
            if (side >= W && side < W + 16) {
                C.ox = (C.w - W) / 2;
                C.oy = (C.h - W) / 2;
            } else C.step = (side << 16) / W;
        }
    }
    uint32_t air = theme_rgb(THEME_CLR_TEXT_PRIMARY), ground = theme_rgb(THEME_CLR_CANVAS);
    for (int y = 0; y < W; y++) c_shade[y] = mix(air, ground, 236 - y * 150 / W);
}
/* n pixels of the cover's row y, from x (both 0..359, cut to that) */
static void cover_row(uint32_t *o, int x, int y, int n) {
    y = y < 0 ? 0 : y >= W ? W - 1 : y;
    if (!C.px) {
        for (int i = 0; i < n; i++) o[i] = c_shade[y];
        return;
    }
    if (C.step) {
        const uint8_t *row = C.px + (size_t)(y * C.step >> 16) * (size_t)C.stride;
        for (int i = 0; i < n; i++) {
            int k = x + i;
            const uint8_t *p = row + ((k < 0 ? 0 : k >= W ? W - 1 : k) * C.step >> 16) * C.bpp;
            o[i] = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
        }
        return;
    }
    const uint8_t *p = C.px + (size_t)(y + C.oy) * (size_t)C.stride + (size_t)C.ox * (size_t)C.bpp;
    for (; n > 0 && x < 0; n--, x++) *o++ = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
    int in = LV_MIN(n, W - x);
    p += x * C.bpp;
    for (int i = 0; i < in; i++, p += C.bpp) o[i] = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
    for (int i = in < 0 ? 0 : in; i < n; i++) o[i] = i ? o[i - 1] : 0;
}
/* how much of a pixel lies inside a rounded corner: k rows and j columns from the box's own corner */
static int corner(int r, int k, int j) {
    if (k >= r || j >= r || k < 0 || j < 0) return 256;
    int dx = 2 * (r - j) - 1, dy = 2 * (r - k) - 1;
    return ot_clamp256((2 * r + 1) * 128 - ot_isqrt32((uint32_t)(dx * dx + dy * dy) * 1024) * 4);
}
/* a rounded box of the cover, straight into the layer: from row `lit` down it is the cover, above that `rest`,
 * or TONED: the cover again, most of the way to the ground.
 * cx, cy: where the cover's upper left corner would be */
#define TONED 0xFF000000u
static void panel_draw(lv_obj_t *o, lv_layer_t *layer, const lv_area_t *box, int r, int lit, uint32_t rest, int cx, int cy) {
    lv_area_t a;
    if (!layer->draw_buf || !lv_area_intersect(&a, box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    ot_settle(o, layer);
    uint32_t line[W], ground = theme_rgb(THEME_CLR_CANVAS);
    if (lv_area_get_width(&a) > W) return;
    for (int y = a.y1; y <= a.y2; y++) {
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) + (a.x1 - layer->buf_area.x1);
        int n = a.x2 - a.x1 + 1, k = LV_MIN(y - box->y1, box->y2 - y);
        if (y >= lit || rest == TONED) {
            cover_row(line, a.x1 - cx, y - cy, n);
            if (y < lit) for (int i = 0; i < n; i++) line[i] = mix(line[i], ground, 84);
        } else for (int i = 0; i < n; i++) line[i] = rest;
        if (k < r) for (int i = 0; i < n; i++) {
            int x = a.x1 + i, in = corner(r, k, LV_MIN(x - box->x1, box->x2 - x));
            if (in < 256) line[i] = mix(line[i], d[i] & 0xFFFFFFu, in);
        }
        for (int i = 0; i < n; i++) d[i] = line[i] | 0xFF000000u;
    }
}
/* the menu's left edge: each row a strip, and the cover stays where it is while the rows move */
static void strip_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t box;
    lv_obj_get_coords(o, &box);
    panel_draw(o, lv_event_get_layer(e), &box, 11, box.y1, 0, 0, 0);
}
lv_obj_t *peek_strip(lv_obj_t *parent, int x, int y, int w, int h) {
    lv_obj_t *o = ot_plain(parent, x, y, w, h);
    lv_obj_add_event_cb(o, strip_draw, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}

/* ---- Music --------------------------------------------------------------------------------------------------------- */
enum { MIDDLE, SPOTLIGHT, CURTAIN };                /* peek_screen: open from the middle / rise from below / hang from the edge */
#define STRIPS 9
#define MOVE_MS 33                                  /* 30 pictures a second, and only while something moves */
#define ROUND 9                                     /* a strip's corners */
#define TEXT_OUT 72
static lv_obj_t *h_root, *h_strips, *h_title, *h_artist, *h_clock, *h_time, *h_track, *h_fill, *h_seek, *h_cover, *h_field, *h_btn[3], *h_lbl[3], *h_idle, *h_sign;
static lv_timer_t *h_move, *h_tick, *h_back, *h_tap;
static int h_have, h_isidle, h_playing, h_batt = 100, h_chg, h_seeking, h_dir;
static char h_t[16] = "--:--", h_wx[24], h_ttl[256], h_who[256];
static uint32_t h_sum;
static struct {
    int kind, n, x0, pitch, w;                      /* the strips across */
    int mid, foot;                                  /* Middle: the row they open from. Spotlight: the row they stand on */
    int least, most[STRIPS];                        /* heights (Middle: half) */
    int y1, y2, cy;                                 /* the rows they can reach, and where the cover's first row would be */
    int h[STRIPS];                                  /* now */
    int closed;                                     /* paused: no strips, the whole cover */
    uint32_t ground;
} S;
static uint8_t s_corner[ROUND][ROUND];              /* 0..255 */

static int gestures(void) {
    return cfg_get_int("peek_controls", 0) == 1;
}
static void strips_plan(void) {                     /* where everything is, for this layout and these controls */
    int low = !gestures() || h_isidle, half;        /* buttons below: less room */
    S.kind = cfg_get_int("peek_screen", MIDDLE);
    if (S.kind < MIDDLE || S.kind > CURTAIN) S.kind = MIDDLE;
    S.ground = theme_rgb(THEME_CLR_CANVAS);
    S.pitch = 40;
    if (S.kind == MIDDLE) {
        S.n = 8;
        S.x0 = 23;
        S.w = 34;
        S.mid = low ? 124 : 146;
        S.least = 14;
        S.cy = S.mid - 182;
        half = low ? 74 : 98;
        S.y1 = S.mid - 98;
        S.y2 = S.mid + 97;
        for (int i = 0; i < S.n; i++) {             /* inside the round glass */
            int x = LV_MAX(abs(S.x0 + i * S.pitch - 180), abs(S.x0 + i * S.pitch + S.w - 180)), m = ot_isqrt(174 * 174 - x * x) - (180 - S.mid);
            S.most[i] = m > half ? half : m < S.least ? S.least : m;
        }
    } else {
        S.n = 9;
        S.x0 = S.kind == SPOTLIGHT ? 1 : 2;
        S.w = S.kind == SPOTLIGHT ? 38 : 36;
        S.foot = S.kind == SPOTLIGHT ? low ? 196 : 240 : low ? 186 : 238;
        S.least = S.kind == SPOTLIGHT ? 20 : 64;
        S.cy = S.kind == SPOTLIGHT ? low ? -92 : -58 : low ? -96 : -52;
        S.y1 = 0;
        S.y2 = S.foot - 1;
        for (int i = 0; i < S.n; i++) S.most[i] = S.kind == SPOTLIGHT ? S.foot - 42 : S.foot;
    }
}
/* the rows strip i covers at height h */
static void strip_span(int h, int *a, int *b) {
    *a = S.kind == MIDDLE ? S.mid - h : S.kind == SPOTLIGHT ? S.foot - h : 0;
    *b = S.kind == MIDDLE ? S.mid + h - 1 : S.kind == SPOTLIGHT ? S.foot - 1 : h - 1;
}
static void dim_row(uint32_t *o, int n) {           /* Spotlight: what no strip lights */
    for (int i = 0; i < n; i++) o[i] = mix(o[i], S.ground, 72);
}
/* row y of strip i, S.w pixels: the cover inside, its rounded ends mixed with what is behind */
static void strip_row(uint32_t *o, int i, int y) {
    int a, b, x = S.x0 + i * S.pitch;
    strip_span(S.h[i], &a, &b);
    if (y < a || y > b) {
        if (S.kind != SPOTLIGHT) for (int k = 0; k < S.w; k++) o[k] = S.ground;
        else {
            cover_row(o, x, y - S.cy, S.w);
            dim_row(o, S.w);
        }
        return;
    }
    cover_row(o, x, y - S.cy, S.w);
    int k = S.kind == MIDDLE ? LV_MIN(y - a, b - y) : S.kind == SPOTLIGHT ? y - a : b - y;
    if (k < ROUND) for (int j = 0; j < ROUND && s_corner[k][j] < 255; j++) {
        uint32_t *l = &o[j], *r = &o[S.w - 1 - j];
        *l = mix(*l, S.kind == SPOTLIGHT ? mix(*l, S.ground, 72) : S.ground, s_corner[k][j]);
        *r = mix(*r, S.kind == SPOTLIGHT ? mix(*r, S.ground, 72) : S.ground, s_corner[k][j]);
    }
}
static void strips_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box, a;
    lv_obj_get_coords(o, &box);
    if (S.closed) {                                 /* the whole cover: a picture in Middle, up to the edge in the others */
        lv_area_t all = box;
        all.y1 = box.y1 + S.y1;
        all.y2 = box.y1 + S.y2;
        if (S.kind == MIDDLE) {
            int half = gestures() && !h_isidle ? 96 : 78;
            lv_area_set(&all, box.x1 + 66, box.y1 + S.mid - half, box.x1 + 293, box.y1 + S.mid + half - 1);
        }
        panel_draw(o, layer, &all, S.kind == MIDDLE ? 14 : 0, all.y1, 0, box.x1, box.y1 + S.cy);
        return;
    }
    box.y2 = box.y1 + S.y2;
    box.y1 += S.y1;
    if (!layer->draw_buf || !lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    ot_settle(o, layer);
    uint32_t line[W];
    for (int y = a.y1; y <= a.y2; y++) {
        int row = y - box.y1 + S.y1;
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride);
        if (S.kind == SPOTLIGHT) {
            cover_row(line, 0, row - S.cy, W);
            dim_row(line, W);
        } else for (int x = 0; x < W; x++) line[x] = S.ground;
        for (int i = 0; i < S.n; i++) {
            int x = S.x0 + i * S.pitch;
            if (box.x1 + x <= a.x2 && box.x1 + x + S.w > a.x1) strip_row(line + x, i, row);
        }
        for (int x = a.x1; x <= a.x2; x++) d[x - layer->buf_area.x1] = line[x - box.x1] | 0xFF000000u;
    }
}
static int home_visible(void) {
    return h_root && screen_current() == SCR_HOME && !ui_display_is_off() && !dunkel_sheet_active() && !simple_volume_visible();
}
/* something above Music lies on the strips (a toast, a hint, a box): LVGL has to put it back on top */
static int covered(void) {
    lv_area_t s, a;
    lv_area_set(&s, 0, S.y1, W - 1, S.y2);
    lv_obj_t *over[2] = { lv_layer_top(), lv_layer_sys() };
    for (int k = 0; k < 2; k++) for (uint32_t i = 0; i < lv_obj_get_child_count(over[k]); i++) {
        lv_obj_t *o = lv_obj_get_child(over[k], (int32_t)i);
        if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_obj_get_coords(o, &a);
        if (lv_area_intersect(&a, &a, &s)) return 1;
    }
    if (h_sign && !lv_obj_has_flag(h_sign, LV_OBJ_FLAG_HIDDEN)) return 1;
    return lv_obj_get_screen(h_root) != lv_screen_active();
}
/* rows y1..y2 of strip i as they are now, to the panel */
static void strip_put(int i, int y1, int y2, int direct) {
    enum { ROWS = 16 };
    static uint32_t px[ROWS * 40];
    int x = S.x0 + i * S.pitch;
    if (y1 < S.y1) y1 = S.y1;
    if (y2 > S.y2) y2 = S.y2;
    if (y2 < y1) return;
    if (!direct) {
        lv_area_t a, o;
        lv_obj_get_coords(h_strips, &o);
        lv_area_set(&a, o.x1 + x, o.y1 + y1, o.x1 + x + S.w - 1, o.y1 + y2);
        lv_obj_invalidate_area(h_strips, &a);
        return;
    }
    while (y1 <= y2) {
        int n = LV_MIN(ROWS, y2 - y1 + 1);
        for (int k = 0; k < n; k++) strip_row(px + k * S.w, i, y1 + k);
        fbpan_direct(px, x, y1, x + S.w - 1, y1 + n - 1);
        y1 += n;
    }
}
static void strip_move(int i, int h, int direct) {
    int a0, b0, a1, b1;
    if (h == S.h[i]) return;
    strip_span(S.h[i], &a0, &b0);
    S.h[i] = h;
    strip_span(h, &a1, &b1);
    if (S.kind != CURTAIN) strip_put(i, LV_MIN(a0, a1), LV_MAX(a0, a1) + ROUND - 1, direct);
    if (S.kind != SPOTLIGHT) strip_put(i, LV_MIN(b0, b1) - ROUND + 1, LV_MAX(b0, b1), direct);
}
static void strips_open(void) {
    static const uint8_t REST[STRIPS] = { 90, 170, 110, 230, 150, 200, 120, 180, 80 };   /* nothing playing: a still picture */
    for (int i = 0; i < S.n; i++) S.h[i] = h_isidle ? S.least + (S.most[i] - S.least) * REST[i] / 256 : S.most[i];
}
static int closed_wanted(void) {
    return !h_playing && !h_isidle;
}
static int moving(void) {                           /* the setting, and no "animations off" */
    return h_playing && !h_isidle && cfg_get_int("peek_moves", 1) && screen_get_anim();
}
static void strips_close(int on) {                  /* paused: the strips become the whole cover, and back */
    if (S.closed == on) return;
    if (home_visible() && screen_get_anim() && !fbpan_gliding()) fbpan_glide(FBPAN_FADE, 0, -1, 200);
    S.closed = on;
    strips_open();
    lv_obj_set_style_bg_opa(h_clock, on && S.kind == SPOTLIGHT ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_invalidate(h_strips);
}
static void move_tick(lv_timer_t *t) {
    int lv[STRIPS], live = 0, busy = 0;
    if (!home_visible()) {                          /* unseen: rest until it is seen again */
        lv_timer_pause(t);
        return;
    }
    if (fbpan_gliding()) return;
    if (!h_playing || h_isidle) {
        strips_close(closed_wanted());
        lv_timer_pause(t);
        return;
    }
    strips_close(0);
    if (moving()) {
        soundtap_look();
        live = soundtap_levels(lv, S.n);
    }
    int direct = fbpan_direct_ok() && !covered();
    for (int i = 0; i < S.n; i++) {
        int l = live ? lv[S.kind == CURTAIN ? S.n - 1 - i : i] : 256, want = S.least + (S.most[i] - S.least) * l / 256, d = want - S.h[i];
        if (d) busy = 1;
        strip_move(i, d > 0 ? S.h[i] + (d * 3 + 3) / 4 : S.h[i] - (5 - d) / 6, direct);   /* up at once, down softly */
    }
    if (!live && !busy) lv_timer_pause(t);          /* open and still; the seconds' timer looks for sound again */
}
static void move_wake(void) {
    if (!h_move || !home_visible()) return;
    if (closed_wanted() != S.closed || moving()) lv_timer_resume(h_move);
}

static void time_paint(long pos, long dur) {
    char b[40];
    ot_time_text(b, sizeof b, pos);
    ot_put(h_time, b);
    int w = dur > 0 ? (int)((long long)pos * 120 / dur) : 0;
    w = w < 0 ? 0 : w > 120 ? 120 : w;
    if (lv_obj_get_style_width(h_fill, 0) != w) lv_obj_set_width(h_fill, w);
}
static void home_tick(lv_timer_t *t) {              /* once a second: where the song is, and whether there is sound to show */
    (void)t;
    if (!h_root || ui_display_is_off() || screen_current() != SCR_HOME) return;
    track_state_t st;
    ipc_get_state(&st);
    if (!h_seeking) time_paint(st.have_track ? st.position_ms : 0, st.have_track ? st.duration_ms : 0);
    if (!home_visible()) return;
    if (moving()) {
        soundtap_look();
        if (soundtap_alive()) move_wake();
    } else if (closed_wanted() != S.closed) move_wake();
}
static void peek_screen(int scr) {
    if (!h_tick) return;
    if (scr == SCR_HOME) {
        lv_timer_resume(h_tick);
        lv_timer_ready(h_tick);
        move_wake();
    } else {
        lv_timer_pause(h_tick);
        lv_timer_pause(h_move);
    }
}

/* ---- the words, and where they stand ---- */
static void clock_paint(void) {
    int foot = S.kind == CURTAIN && gestures() && !h_isidle;          /* beside the time: no room for the weather */
    ot_music_clock(h_clock, h_t, foot ? "" : h_wx, h_batt, h_chg);
}
static void peek_home_clock(const char *t) {
    if (!t) return;
    snprintf(h_t, sizeof h_t, "%s", t);
    if (h_clock) clock_paint();
}
static void peek_home_weather(const char *s) {
    snprintf(h_wx, sizeof h_wx, "%s", s ? s : "");
    if (h_clock) clock_paint();
}
static void peek_home_status(int batt, int charging) {
    h_batt = batt < 0 ? 100 : batt;
    h_chg = charging;
    if (h_clock) clock_paint();
}
/* one line, in the largest face it fits; longer than that ends in dots */
static void line_fit(lv_obj_t *l, const char *s, const lv_font_t *const *f, int nf, int width, int base) {
    static lv_font_t face[2][3];                    /* with the other alphabets behind them */
    lv_font_t *mine = face[l == h_artist];
    int k = 0;
    for (; k < nf; k++) {
        mine[k] = *f[k];
        mine[k].fallback = ui_font_cjk_behind(f[k], k ? 20 : f[k] == &font_peek_29 ? 28 : 20);
        lv_point_t p;
        lv_text_get_size(&p, s, &mine[k], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (p.x <= width - (l == h_title ? send_sign_room() : 0)) break;
    }
    if (k == nf) k--;
    int lh = lv_font_get_line_height(&mine[k]);
    lv_obj_set_style_text_font(l, &mine[k], 0);
    lv_obj_set_size(l, width, lh);
    lv_obj_set_pos(l, 180 - width / 2, base - (lh - mine[k].base_line));
    ot_put(l, s);
}
static void place(void) {
    static const lv_font_t *const T[3] = { &font_peek_29, &font_peek_25, &font_peek_22 }, *const A[2] = { &font_peek_20, &font_peek_18 };
    int k = S.kind, low = !gestures() || h_isidle;
    int title = low ? k == MIDDLE ? 234 : k == SPOTLIGHT ? 232 : 224 : k == MIDDLE ? 284 : k == SPOTLIGHT ? 280 : 276;   /* baselines */
    int line = title + (low ? 40 : 38), foot = k == MIDDLE ? 346 : k == SPOTLIGHT ? 343 : 341;
    line_fit(h_title, h_ttl, T, 3, low ? 292 : 256, title);
    line_fit(h_artist, h_who, A, 2, low ? 270 : 226, title + 25);
    lv_obj_set_pos(h_track, 120, line);
    lv_obj_set_pos(h_seek, 80, line - 15);
    for (int i = 0; i < 3; i++) lv_obj_set_pos(h_btn[i], 180 + (i - 1) * 68 - 34, (k == CURTAIN ? 298 : 308) - 28);
    int curtain = k == CURTAIN, lh = lv_font_get_line_height(&font_peek_16);
    lv_obj_align(h_time, LV_ALIGN_TOP_MID, curtain ? -28 : 0, foot - lh + 4);
    lv_obj_align(h_clock, LV_ALIGN_TOP_MID, curtain && !low ? 28 : 0, curtain ? foot - lh + 1 : 16);
    lv_obj_set_pos(h_cover, 0, 48);
    lv_obj_set_size(h_cover, W, title - 28 - 48);
    lv_obj_set_pos(h_field, 20, title - 28);
}
static void home_parts(void) {
    int field = gestures() && !h_isidle, clock = simple_cfg_get_int("disco_clock", 1), times = simple_cfg_get_int("disco_times", 1);
    for (int k = 0; k < 3; k++) ot_show(h_btn[k], !h_isidle && !field);
    ot_show(h_time, field && times);
    ot_show(h_clock, clock && !(h_isidle && S.kind == CURTAIN));
    ot_show(h_track, !h_isidle);
    ot_show(h_seek, !h_isidle);
    if (h_isidle && !h_idle) h_idle = ui_idle_actions(h_root);
    if (h_idle) {
        ui_idle_actions_show(h_idle, h_isidle);
        lv_obj_align(h_idle, LV_ALIGN_TOP_MID, 0, 274);
        lv_obj_move_foreground(h_idle);
    }
}
static void peek_home_apply(void) {                 /* a setting changed: all of it again */
    if (!h_root) return;
    strips_plan();
    S.closed = closed_wanted();
    strips_open();
    lv_obj_set_style_bg_opa(h_clock, S.closed && S.kind == SPOTLIGHT ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    place();
    home_parts();
    clock_paint();
    lv_obj_invalidate(h_root);
    move_wake();
}
static void text_x(void *o, int32_t v) {
    (void)o;
    lv_obj_t *l[2] = { h_title, h_artist };
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_translate_x(l[i], v, 0);
        lv_obj_set_style_opa(l[i], (lv_opa_t)(255 - 255 * abs((int)v) / TEXT_OUT), 0);
    }
}
static void text_run(int from, int to, int ms) {
    lv_anim_delete(h_title, text_x);
    if (!screen_get_anim()) {
        text_x(h_title, to);
        return;
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, h_title);
    lv_anim_set_exec_cb(&a, text_x);
    lv_anim_set_values(&a, from, to);
    lv_anim_set_duration(&a, (uint32_t)ms);
    lv_anim_set_path_cb(&a, to ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    lv_anim_start(&a);
}
static void text_in(void) {
    if (h_back) lv_timer_delete(h_back);
    h_back = NULL;
    int dir = h_dir;
    h_dir = 0;
    if (dir) text_run(-dir * TEXT_OUT, 0, 200);
}
static void text_back(lv_timer_t *t) {              /* no new title came: previous went to the song's start */
    (void)t;
    text_in();
}
static void text_out(int dir) {
    h_dir = dir;
    text_run(dir * 24, dir * TEXT_OUT, 110);
    if (h_back) lv_timer_delete(h_back);
    h_back = lv_timer_create(text_back, 600, NULL);
}
static void text_follow(int dx) {
    if (h_dir) return;
    int d = dx / 3, now = lv_obj_get_style_translate_x(h_title, 0);
    d = d > 36 ? 36 : d < -36 ? -36 : d;
    if (now == d) return;
    if (d) {
        lv_anim_delete(h_title, text_x);
        text_x(h_title, d);
    } else if (!lv_anim_get(h_title, text_x)) text_run(now, 0, 120);
}
static void peek_home_track(const char *title, const char *artist, int have, int idle, int playing) {
    if (!h_root) return;
    int parts = idle != h_isidle || have != h_have, another = strcmp(h_ttl, title) != 0;
    h_have = have;
    h_isidle = idle;
    if (h_playing != playing) {
        h_playing = playing;
        lv_label_set_text(h_lbl[1], playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    }
    if (another || strcmp(h_who, artist)) {
        snprintf(h_ttl, sizeof h_ttl, "%s", title);
        snprintf(h_who, sizeof h_who, "%s", artist);
        if (!parts) place();
        if (another) text_in();
        parts |= idle;                              /* the first songs were found: there is something to shuffle */
    }
    if (parts) peek_home_apply();
    move_wake();
}
static void peek_home_art(void) {
    if (!h_root) return;
    const lv_image_dsc_t *d = ui_current_sharp_img() ? ui_current_sharp_img() : ui_current_cover_dsc();
    uint32_t sum = d ? dhome_art_sum(d) : 1;
    int other = sum != h_sum;
    if (other && h_sum && home_visible() && screen_get_anim() && !fbpan_gliding()) fbpan_glide(FBPAN_FADE, 0, -1, 260);
    h_sum = sum;
    cover_take();
    if (other) lv_obj_invalidate(h_strips);
}
/* what a gesture did: its sign on the cover for a moment */
static void sign_off(lv_timer_t *t) {
    (void)t;
    ot_show(h_sign, 0);
}
static void sign(const char *g) {
    static lv_timer_t *off;
    lv_obj_t *l = lv_obj_get_child(h_sign, 0);
    lv_label_set_text(l, g);
    lv_obj_center(l);
    lv_obj_set_pos(h_sign, 180 - 48, (S.kind == MIDDLE ? S.mid : S.foot / 2 + 12) - 48);
    ot_show(h_sign, 1);
    if (!off) off = lv_timer_create(sign_off, 650, NULL);
    lv_timer_set_repeat_count(off, 1);
    lv_timer_set_auto_delete(off, false);
    lv_timer_reset(off);
    lv_timer_resume(off);
}
static void skip(int dir) {
    ui_transport_command(dir > 0 ? PLAYER_NEXT : PLAYER_PREV);
    sign(dir > 0 ? LV_SYMBOL_NEXT : LV_SYMBOL_PREV);
    text_out(dir);
}
static void play_pause(void) {
    sign(ui_is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    ui_transport_command(PLAYER_TOGGLE);
}
static void press_cb(lv_event_t *e) {
    ui_transport_command((player_key_t)(intptr_t)lv_event_get_user_data(e));
}
static void tap_cancel(void) {
    if (h_tap) lv_timer_delete(h_tap);
    h_tap = NULL;
}
static void tap_done(lv_timer_t *t) {               /* no second tap came */
    (void)t;
    tap_cancel();
    if (screen_current() == SCR_HOME && !dunkel_sheet_active()) dunkel_track_menu();
}
/* The cover, and with gestures title and artist too: swipe right for the next song, left for the previous, tap twice to play
 * or pause. One tap on the words opens the track menu; hold them for what Title hold says. */
static void field_cb(lv_event_t *e) {
    static int x0, y0, moved, held;
    static uint32_t t0, last;
    lv_event_code_t c = lv_event_get_code(e);
    int words = lv_event_get_target(e) == h_field;
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        y0 = p.y;
        t0 = lv_tick_get();
        moved = held = 0;
        return;
    }
    int dx = p.x - x0, dy = p.y - y0, edge_in = dx < 0 && x0 >= 296;   /* in from the right edge: Next up (main.c) */
    if (c == LV_EVENT_PRESSING) {
        if (abs(dx) > 18 || abs(dy) > 18) moved = 1;
        if (h_have) text_follow(!held && !edge_in && abs(dx) > 10 && abs(dx) > abs(dy) ? dx : 0);
        return;
    }
    if (c == LV_EVENT_LONG_PRESSED) {
        if (moved || !h_have || !words) return;
        held = 1;
        tap_cancel();
        int h = simple_cfg_get_int("disco_title_hold", 0);
        if (h == 0) disco_open_np_immersive();
        else if (h == 1) ui_np_fav_toggle();
        return;
    }
    if (c != LV_EVENT_RELEASED && c != LV_EVENT_PRESS_LOST) return;
    uint32_t took = lv_tick_elaps(t0);
    if (c == LV_EVENT_RELEASED && h_have && !held && !edge_in && abs(dx) >= 40 && abs(dx) > 2 * abs(dy) && took < 700) {
        tap_cancel();
        last = 0;
        skip(dx > 0 ? 1 : -1);
        return;
    }
    text_follow(0);
    if (c == LV_EVENT_PRESS_LOST || held || moved || abs(dx) > 18 || abs(dy) > 18 || took > 400) return;
    if (!h_have) {
        if (h_isidle) screen_show(SCR_LIBRARY);
    } else if (last && lv_tick_elaps(last) < 410) {
        tap_cancel();
        last = 0;
        play_pause();
    } else {
        last = lv_tick_get();
        if (words && !gestures()) dunkel_track_menu();
        else if (words) h_tap = lv_timer_create(tap_done, 410, NULL);
    }
}
static void seek_cb(lv_event_t *e) {                /* the line: drag along it, or tap a place on it */
    lv_event_code_t c = lv_event_get_code(e);
    static int x0;
    static long to;
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || st.duration_ms <= 0) return;
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        to = -1;
    }
    if (c == LV_EVENT_PRESSING && (h_seeking || abs(p.x - x0) >= 6)) {
        int x = p.x - 120;
        h_seeking = 1;
        to = (long)((long long)st.duration_ms * (x < 0 ? 0 : x > 120 ? 120 : x) / 120);
        ot_show(h_time, 1);
        time_paint(to, st.duration_ms);
    }
    if (c != LV_EVENT_RELEASED && c != LV_EVENT_PRESS_LOST) return;
    if (!h_seeking && c == LV_EVENT_RELEASED) to = (long)((long long)st.duration_ms * LV_CLAMP(0, p.x - 120, 120) / 120);
    h_seeking = 0;
    if (to >= 0) ui_seek_to(to);
    home_parts();
}
static int peek_home_owns(int x, int y) {           /* the back strip of the cover and the words; the line, all of it */
    lv_area_t a;
    if (!h_root || h_isidle) return 0;
    lv_obj_get_coords(h_seek, &a);
    if (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) return 1;
    lv_obj_t *f[2] = { h_cover, h_field };
    for (int i = 0; i < 2; i++) {
        lv_obj_get_coords(f[i], &a);
        if (x < 64 && y >= a.y1 && y <= a.y2 && (!i || gestures())) return 1;
    }
    return 0;
}
static void clock_cb(lv_event_t *e) {
    (void)e;
    if (ui_press_travel() < 20 && simple_cfg_get_int("clock_weather", 1)) weather_app_open();
}
static lv_obj_t *touch(int x, int y, int w, int h) {
    lv_obj_t *o = ot_plain(h_root, x, y, w, h);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    return o;
}
static lv_obj_t *bar(lv_obj_t *p, int w, int h, int r, theme_color_role_t c) {
    lv_obj_t *o = ot_plain(p, 0, 0, w, h);
    lv_obj_set_style_radius(o, r, 0);
    lv_obj_set_style_bg_color(o, theme_color(c), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    return o;
}
static void peek_home_create(lv_obj_t *root) {
    static const player_key_t CMD[3] = {PLAYER_PREV, PLAYER_TOGGLE, PLAYER_NEXT };
    static const char *const GL[3] = { LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT };
    static lv_font_t clock_face, weather_face;
    for (int k = 0; k < ROUND; k++) for (int j = 0; j < ROUND; j++) s_corner[k][j] = (uint8_t)LV_MIN(255, corner(ROUND, k, j));
    h_root = ot_plain(root, 0, 0, W, W);
    lv_obj_set_style_bg_color(h_root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(h_root, LV_OPA_COVER, 0);
    cover_take();
    h_strips = ot_plain(h_root, 0, 0, W, 252);
    lv_obj_add_event_cb(h_strips, strips_draw, LV_EVENT_DRAW_MAIN, NULL);
    h_cover = touch(0, 48, W, 160);
    ui_on(h_cover, field_cb, LV_EVENT_ALL, NULL, "np.cover", UI_CORE);
    h_field = touch(20, 210, 320, 62);
    ui_on(h_field, field_cb, LV_EVENT_ALL, NULL, "np.title", UI_CORE);
    weather_face = font_weather16;
    weather_face.fallback = ui_font_cjk(16);        /* the battery symbol */
    clock_face = font_peek_16;
    clock_face.fallback = &weather_face;
    h_clock = ot_text(h_root, "", &clock_face);
    lv_obj_set_style_pad_hor(h_clock, 12, 0);
    lv_obj_set_style_pad_ver(h_clock, 3, 0);
    lv_obj_set_style_radius(h_clock, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(h_clock, TC(CANVAS), 0);
    lv_obj_add_flag(h_clock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(h_clock, 10);
    ui_on(h_clock, clock_cb, LV_EVENT_SHORT_CLICKED, NULL, "np.clock", UI_DECORATIVE);
    h_title = ot_text(h_root, "", &font_peek_29);
    send_sign_title(h_title, place);
    h_artist = ot_text(h_root, "", &font_peek_20);
    lv_obj_set_style_text_color(h_artist, TC(TEXT_SECONDARY), 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = i ? h_artist : h_title;
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    h_track = bar(h_root, 120, 5, 2, THEME_CLR_CONTROL_TRACK);
    h_fill = bar(h_track, 0, 5, 2, THEME_CLR_ACCENT_PRIMARY);
    h_time = ot_text(h_root, "0:00", &font_peek_16);
    lv_obj_set_style_text_color(h_time, TC(TEXT_SECONDARY), 0);
    for (int k = 0; k < 3; k++) {
        const lv_font_t *f = k == 1 ? &font_dunkel_icons_52 : &font_dunkel_icons_26;
        lv_obj_t *b = h_btn[k] = touch(0, 0, 68, 56);
        lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
        h_lbl[k] = ot_text(b, GL[k], f);
        lv_obj_center(h_lbl[k]);
        ui_on(b, press_cb, LV_EVENT_CLICKED, (void *)(intptr_t)CMD[k], k == 0 ? "np.prev" : k == 1 ? "np.pp" : "np.next", UI_CORE);
    }
    h_seek = touch(80, 260, 200, 34);
    ui_on(h_seek, seek_cb, LV_EVENT_ALL, NULL, "np.seek", UI_CORE);
    h_sign = ot_plain(h_root, 132, 98, 96, 96);
    lv_obj_set_style_radius(h_sign, 24, 0);
    lv_obj_set_style_bg_color(h_sign, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(h_sign, LV_OPA_COVER, 0);
    ot_text(h_sign, LV_SYMBOL_PLAY, &font_dunkel_icons_52);
    lv_obj_add_flag(h_sign, LV_OBJ_FLAG_HIDDEN);
    snprintf(h_ttl, sizeof h_ttl, "%s", "Not Playing");
    h_move = lv_timer_create(move_tick, MOVE_MS, NULL);
    lv_timer_pause(h_move);
    h_tick = lv_timer_create(home_tick, 1000, NULL);
    peek_home_apply();
}
static lv_obj_t *q_root, *v_sheet;
static void qs_colours(void);
static void peek_colours(void) {                    /* other colours: what is drawn by hand follows */
    cover_take();
    S.ground = theme_rgb(THEME_CLR_CANVAS);
    qs_colours();
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}
static void peek_sheet(lv_obj_t *sheet, int top) {
    if (top < 40) lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);     /* no sliver of the clock above the menu */
}
static int sheet_edge(int top) {
    return top;
}

/* ---- Quick settings: five strips of the cover; the button at the foot of each shows whether it is on ----------------- */
#define QS_N 5
#define QS_W 60
#define QS_BRIGHT 2                                 /* the middle one */
static const int16_t Q_H[QS_N] = { 184, 262, 288, 262, 184 };
typedef struct {
    lv_obj_t *tile, *badge, *glyph, *name;
    int id, level;                                  /* 0..256: an amount; the cover is toned down above it */
    int on;                                         /* 0 off, 1 on, 2 on its way */
} tile_t;
static lv_obj_t *q_batt;
static tile_t q_t[QS_N];
static int q_built, q_pct = -1, q_chg, q_drag;
static int is_sleep(int id) {
    const qs_item_t *it = quicksettings_item(id);
    return it && it->code[0] == 't';
}
static void tile_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    const tile_t *t = lv_event_get_user_data(e);
    lv_area_t box;
    lv_obj_get_coords(o, &box);
    int lit = box.y2 + 1 - lv_area_get_height(&box) * t->level / 256;
    panel_draw(o, lv_event_get_layer(e), &box, 16, lit, TONED, box.x1 - lv_obj_get_x(o), box.y1 - lv_obj_get_y(o));
}
static void tile_level(tile_t *t, int level) {
    level = ot_clamp256(level);
    if (level == t->level) return;
    t->level = level;
    lv_obj_invalidate(t->tile);
}
static void tile_on(tile_t *t, int on) {
    if (on == t->on) return;
    t->on = on;
    lv_color_t ink = theme_color(on == 1 ? THEME_CLR_CANVAS : THEME_CLR_TEXT_PRIMARY);
    lv_obj_set_style_bg_color(t->badge, theme_color(on == 1 ? THEME_CLR_TEXT_PRIMARY : on ? THEME_CLR_CONTROL_TRACK : THEME_CLR_CANVAS), 0);
    lv_obj_set_style_text_color(t->glyph, ink, 0);
    lv_obj_set_style_text_color(t->name, ink, 0);
}
static void qs_colours(void) {
    if (q_root && q_built) for (int i = 0; i < QS_N; i++) {
        int on = q_t[i].on;
        q_t[i].on = -1;
        tile_on(&q_t[i], on);
    }
}
static void bright_paint(int v) {
    char b[16];
    snprintf(b, sizeof b, "%d%%", v * 100 / 40);
    ot_put(q_t[QS_BRIGHT].name, b);
    tile_level(&q_t[QS_BRIGHT], v * 256 / 40);
}
static void sleep_paint(tile_t *t, int minutes) {
    char b[24];
    if (minutes > 0) snprintf(b, sizeof b, "%d min", minutes);
    else snprintf(b, sizeof b, "Sleep");
    ot_put(t->name, b);
    tile_level(t, minutes > 0 ? minutes * 256 / 60 : 256);
    tile_on(t, minutes > 0);
}
static void peek_qs_refresh(void) {
    if (!q_root || !q_built || screen_current() != SCR_QUICK || (q_drag && lv_obj_has_state(q_t[QS_BRIGHT].tile, LV_STATE_PRESSED))) return;
    bright_paint(ui_get_brightness());
    int left = 0, timer = ui_sleep_state(&left);
    for (int i = 0; i < QS_N; i++) if (i != QS_BRIGHT) {
        tile_t *t = &q_t[i];
        if (is_sleep(t->id)) {
            if (!lv_obj_has_state(t->tile, LV_STATE_PRESSED)) sleep_paint(t, timer == 1 ? (left + 59) / 60 : 0);
            if (timer == 2) tile_on(t, 1);
        } else {
            int on = t->id == 0 ? wifi_radio_live() > 0 : t->id == 1 ? bt_state() : quicksettings_item_active(t->id);
            tile_on(t, on == 1 ? 1 : on == BT_TURNING_ON ? 2 : 0);
            if (t->id == quicksettings_equalizer_item()) ot_put(t->name, on == 1 ? "On" : "Off");   /* its sign is its name */
        }
        const char *g = t->id == 4 && ui_get_source_mode() == 0 ? "\xEF\x83\xAC" : quicksettings_item_glyph(t->id);
        if (strcmp(lv_label_get_text(t->glyph), g)) {
            lv_label_set_text(t->glyph, g);
            lv_obj_set_style_text_font(t->glyph, (unsigned char)g[0] < 128 ? TF(UI_20) : TF(QS_ICON_28), 0);
            lv_obj_align(t->glyph, LV_ALIGN_TOP_MID, 0, (unsigned char)g[0] < 128 ? 8 : 6);
        }
    }
}
/* an amount follows the finger: the strip's own height is the whole range */
static void tile_cb(lv_event_t *e) {
    static int y0, x0, v0, v;
    tile_t *t = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    int bright = t == &q_t[QS_BRIGHT], timer = !bright && is_sleep(t->id);
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        y0 = p.y;
        q_drag = 0;
        int left = 0;
        v0 = v = bright ? ui_get_brightness() : timer && ui_sleep_state(&left) == 1 ? (left + 59) / 60 : 0;
        return;
    }
    if (c == LV_EVENT_PRESSING && (bright || timer)) {
        if (!q_drag && abs(p.y - y0) < 8) return;
        q_drag = 1;
        int h = lv_obj_get_height(t->tile), n = v0 + (y0 - p.y) * (bright ? 40 : 60) / h;
        if (bright) {
            n = n < 1 ? 1 : n > 40 ? 40 : n;
            if (n != v) ui_brightness_try(n);
            v = n;
            bright_paint(v);
        } else {
            v = n < 3 ? 0 : n > 60 ? 60 : (n + 2) / 5 * 5;
            sleep_paint(t, v);
        }
        return;
    }
    if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && q_drag) {
        if (bright) ui_set_brightness(v);
        else ui_set_sleep_timer(v);
        return;
    }
    if (bright || q_drag || abs(p.x - x0) > 24 || abs(p.y - y0) > 24) return;
    if (c == LV_EVENT_LONG_PRESSED) quicksettings_null_action(t->id, 1);
    else if (c == LV_EVENT_SHORT_CLICKED) {
        quicksettings_null_action(t->id, 0);
        peek_qs_refresh();
    }
}
/* what a strip has room for */
static const char *tile_name(int id) {
    static const struct { char code; const char *name; } SHORT[] = {{'b', "BT"}, {'e', "EQ"}, {'a', "Favs"}, {'c', "Short"}, {'v', "Full"}, {'i', "Info"}, {'p', "Mode"}};
    const qs_item_t *it = quicksettings_item(id);
    if (!it) return "";
    for (unsigned i = 0; i < sizeof SHORT / sizeof SHORT[0]; i++) if (it->code[0] == SHORT[i].code) return SHORT[i].name;
    return it->name;
}
static void tile_new(int i, const char *name) {
    tile_t *t = &q_t[i];
    t->level = 256;
    t->tile = ot_plain(q_root, 22 + i * 64, 186 - Q_H[i] / 2, QS_W, Q_H[i]);
    lv_obj_add_flag(t->tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(t->tile, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(t->tile, tile_draw, LV_EVENT_DRAW_MAIN, t);
    t->badge = bar(t->tile, QS_W - 6, 58, 13, THEME_CLR_CANVAS);
    kit_bare(t->badge);                             /* it changes its colours itself, see tile_on */
    lv_obj_align(t->badge, LV_ALIGN_BOTTOM_MID, 0, -10);
    t->glyph = ot_text(t->badge, i == QS_BRIGHT ? "\xEF\x86\x85" : "", TF(QS_ICON_28));
    lv_obj_align(t->glyph, LV_ALIGN_TOP_MID, 0, 6);
    lv_point_t p;
    lv_text_get_size(&p, name, &font_peek_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    t->name = ot_text(t->badge, name, p.x <= QS_W - 8 && i != 3 ? &font_peek_16 : &font_peek_14);
    lv_label_set_long_mode(t->name, LV_LABEL_LONG_CLIP);
    lv_obj_align(t->name, LV_ALIGN_BOTTOM_MID, 0, -4);
    ui_on(t->tile, tile_cb, LV_EVENT_ALL, t, i == QS_BRIGHT ? "qs.brightness" : "simple.qs.item", UI_CORE);
}
static void peek_qs_build(void) {
    if (!q_root) return;
    if (q_built) for (int i = 0; i < QS_N; i++) lv_obj_delete(q_t[i].tile);
    memset(q_t, 0, sizeof q_t);
    int ids[QS_MAX_ITEMS], n = quicksettings_items_load(ids);         /* Wi-Fi, Bluetooth, the chosen one, Settings */
    for (int i = 0, k = 0; i < QS_N; i++) {
        q_t[i].id = i == QS_BRIGHT ? -1 : k < n ? ids[k++] : 5;
        tile_new(i, i == QS_BRIGHT ? "100%" : tile_name(q_t[i].id));
    }
    q_built = 1;
    peek_qs_refresh();
}
static void peek_qs_battery(int pct, int charging) {
    q_pct = pct;
    q_chg = charging;
    if (!q_batt) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? "%s" : "%s %d%%", ot_batt_glyph(pct, charging), pct > 100 ? 100 : pct);
    ot_put(q_batt, b);
}
static void peek_qs_create(lv_obj_t *root) {
    q_root = root;
    q_built = 0;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    q_batt = ot_text(root, "", TF(UI_12));
    lv_obj_align(q_batt, LV_ALIGN_TOP_MID, 0, 15);
    peek_qs_battery(q_pct, q_chg);
    peek_qs_build();
}
static int peek_qs_owns(int x, int y) {
    if (screen_current() != SCR_QUICK || !q_built) return 0;
    for (int i = 0; i < QS_N; i++) if (i == QS_BRIGHT || is_sleep(q_t[i].id)) {
        lv_area_t a;
        lv_obj_get_coords(q_t[i].tile, &a);
        if (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) return 1;
    }
    return 0;
}

/* ---- volume: eight bars over the cover; every other one slides up and the rest down, all shut at 0 and away at full ---- */
#define VEIL 205                                    /* 80 % opaque: the cover peeks through */
static lv_obj_t *v_hit, *v_num;
static int v_val;
static void (*v_close)(void);
static int vol_open(int v) {                        /* how far the bars have slid out, in rows */
    return W * v / VOL_MAX;
}
/* a see-through rounded bar over what is already in the layer */
static void veil_draw(lv_layer_t *layer, const lv_area_t *box, int r, uint32_t colour) {
    lv_area_t a;
    if (!layer->draw_buf || !lv_area_intersect(&a, box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    for (int y = a.y1; y <= a.y2; y++) {
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride);
        int k = LV_MIN(y - box->y1, box->y2 - y);
        for (int x = a.x1; x <= a.x2; x++) {
            int j = LV_MIN(x - box->x1, box->x2 - x), t = k < r && j < r ? VEIL * corner(r, k, j) / 256 : VEIL;
            uint32_t *o = &d[x - layer->buf_area.x1];
            *o = mix(colour, *o & 0xFFFFFFu, t) | 0xFF000000u;
        }
    }
}
static void vol_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t s, box;
    lv_obj_get_coords(o, &s);
    int open = vol_open(v_val);
    for (int i = 0; i < 8; i++) {
        lv_area_set(&box, s.x1 + 2 + i * 45, s.y1, s.x1 + 42 + i * 45, s.y1 + W - 1);
        panel_draw(o, layer, &box, 0, box.y1, 0, s.x1, s.y1);
        if (i & 1) {                                /* down; the rounded end is the one that moves, the other lies outside */
            box.y1 += open;
            box.y2 += open + ROUND;
        } else {
            box.y1 -= open + ROUND;
            box.y2 -= open;
        }
        veil_draw(layer, &box, open ? ROUND : 0, theme_rgb(THEME_CLR_CONTROL_TRACK));
    }
}
static int peek_volume_get(void) {
    return v_val;
}
static void peek_volume_set(int v) {
    char b[8];
    int was = vol_open(v_val);
    v_val = v < 0 ? 0 : v > VOL_MAX ? VOL_MAX : v;
    if (!v_num) return;
    snprintf(b, sizeof b, "%d", v_val);
    ot_put(v_num, b);
    int now = vol_open(v_val), lo = LV_MIN(now, was), hi = LV_MAX(now, was) + ROUND;
    if (now == was) return;
    lv_area_t a, m;
    lv_obj_get_coords(v_sheet, &a);
    for (int i = 0; i < 8; i++) {                   /* only the ends that moved */
        int x = a.x1 + 2 + i * 45;
        if (i & 1) lv_area_set(&m, x, a.y1 + lo, x + 40, a.y1 + hi);
        else lv_area_set(&m, x, a.y2 - hi, x + 40, a.y2 - lo);
        lv_obj_invalidate_area(v_sheet, &m);
    }
}
static void vol_cb(lv_event_t *e) {                 /* runs before the owner's handler, which reads the value */
    static int y0, x0, v0, moved;
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        y0 = p.y;
        v0 = v_val;
        moved = 0;
    } else if (c == LV_EVENT_PRESSING) {
        if (!moved && abs(p.y - y0) < 8) return;
        moved = 1;
        int was = v_val;
        peek_volume_set(v0 + (y0 - p.y) * VOL_MAX / 220);
        if (v_val != was) lv_obj_send_event(v_hit, LV_EVENT_VALUE_CHANGED, NULL);
    } else if (c == LV_EVENT_SHORT_CLICKED && !moved && abs(p.x - x0) < 20) v_close();
}
static lv_obj_t *peek_volume_build(lv_obj_t *sheet, void (*close)(void)) {
    v_close = close;
    lv_obj_set_size(sheet, W, W);
    lv_obj_set_style_bg_color(sheet, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    v_sheet = ot_plain(sheet, 0, 0, W, W);
    lv_obj_add_event_cb(v_sheet, vol_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_t *plate = bar(sheet, 196, 142, 30, THEME_CLR_CANVAS);     /* the number reads on any cover */
    lv_obj_center(plate);
    v_num = ot_text(plate, "0", &font_peek_96);
    lv_obj_align(v_num, LV_ALIGN_TOP_MID, 0, -4);
    lv_obj_align(ot_text(plate, "Volume", TF(UI_18)), LV_ALIGN_BOTTOM_MID, 0, -12);
    v_hit = ot_plain(sheet, 0, 0, W, W);
    lv_obj_add_flag(v_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(v_hit, vol_cb, LV_EVENT_ALL, NULL);
    return v_hit;
}

/* ---- standby: ten small strips are the battery --------------------------------------------------------------------- */
static lv_obj_t *s_clock, *s_date, *s_batt, *s_track, *s_strips;
static int s_pct = -1, s_chg;
static void saver_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t s, box;
    lv_obj_get_coords(o, &s);
    int pct = s_pct < 0 ? 50 : s_pct > 100 ? 100 : s_pct;
    for (int i = 0; i < 10; i++) {
        int part = LV_CLAMP(0, pct - i * 10, 10);
        lv_area_set(&box, s.x1 + i * 18, s.y1, s.x1 + i * 18 + 13, s.y2);
        panel_draw(o, lv_event_get_layer(e), &box, 4, box.y2 + 1 - lv_area_get_height(&box) * part / 10, theme_rgb(THEME_CLR_CONTROL_TRACK),
                   s.x1 - 90, s.y1 - 160);
    }
}
static void peek_saver_battery(int pct, int charging) {
    int other = pct != s_pct;
    s_pct = pct;
    s_chg = charging;
    if (!s_strips) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? " " : charging ? "Charging %d%%" : "Battery %d%%", pct > 100 ? 100 : pct);
    ot_put(s_batt, b);
    if (other) lv_obj_invalidate(s_strips);
}
static void peek_saver_clock(const char *t, const char *date) {
    if (!s_clock) return;
    ot_put(s_clock, t && t[0] ? t : "--:--");
    ot_put(s_date, date ? date : "");
}
static void peek_saver_track(const char *title, const char *artist) {
    if (!s_track) return;
    char b[256];
    snprintf(b, sizeof b, "%s%s%s", title ? title : "", title && title[0] && artist && artist[0] ? " \xE2\x80\xA2 " : "", artist ? artist : "");
    ot_put(s_track, b);
}
static void peek_saver_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(root, NULL, 0);
    s_date = ot_text(root, "", TF(UI_20));
    lv_obj_align(s_date, LV_ALIGN_TOP_MID, 0, 66);
    s_clock = ot_text(root, "--:--", &font_peek_96);
    lv_obj_align(s_clock, LV_ALIGN_TOP_MID, 0, 94);
    s_track = ot_text(root, "", TF(UI_16));
    lv_label_set_long_mode(s_track, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_track, 290, lv_font_get_line_height(TF(UI_16)));
    lv_obj_set_style_text_align(s_track, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_track, LV_ALIGN_TOP_MID, 0, 208);
    s_strips = ot_plain(root, 92, 246, 176, 40);
    lv_obj_add_event_cb(s_strips, saver_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_batt = ot_text(root, " ", TF(UI_16));
    lv_obj_align(s_batt, LV_ALIGN_TOP_MID, 0, 296);
    peek_saver_battery(s_pct, s_chg);
}

const own_theme_t theme_own_peek = {
    peek_home_create, peek_home_clock, peek_home_weather, peek_home_status, peek_home_track, peek_home_art, peek_home_apply, peek_home_owns, peek_screen,
    peek_colours, NULL, peek_sheet, sheet_edge,
    peek_qs_create, peek_qs_build, peek_qs_refresh, peek_qs_battery, peek_qs_owns,
    peek_volume_build, peek_volume_get, peek_volume_set,
    peek_saver_create, peek_saver_clock, peek_saver_battery, peek_saver_track
};
