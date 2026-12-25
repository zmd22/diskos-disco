/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Tide: every amount is water. The song fills Music as it plays, the volume fills the screen, the battery stands in
 * standby, a list drains as it scrolls, and a Quick settings bubble is full when it is on.
 *
 * Two colours at a time (theme.c picks the pair from the cover): water with air-coloured text under the surface, and
 * the reverse above it. Screens are built as if they were all under water. An overlay on top of them then turns the
 * pixels above the surface round: every pixel there is a mix of the two colours, so air + water - pixel is the same
 * mix the other way, anti-aliasing included. That costs no second set of labels and redraws only the strip that moved.
 *
 * It is built on Dunkel (th_dunkel() is true): sheets, gestures and every screen not drawn here are Dunkel's. */
#include "own_theme.h"
#include "lvgl/src/misc/lv_area_private.h"
#include "config.h"
#include "disco.h"
#include "disco_home.h"
#include "dunkel.h"
#include "ipc.h"
#include "quicksettings.h"
#include "screens.h"
#include "simple_theme.h"
#include "theme.h"
#include "theme_kit.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

LV_FONT_DECLARE(font_tide_20)
LV_FONT_DECLARE(font_tide_22)
LV_FONT_DECLARE(font_tide_30)
LV_FONT_DECLARE(font_tide_40)
LV_FONT_DECLARE(font_tide_52)
LV_FONT_DECLARE(font_tide_112)
LV_FONT_DECLARE(font_tide_170)
LV_FONT_DECLARE(font_dunkel_icons_26)
LV_FONT_DECLARE(font_dunkel_icons_52)
extern const lv_font_t font_weather16;

/* ---- the water ---------------------------------------------------------------------------------------------------- */
#define W 360
#define BACK 7                                      /* the paler wave behind stands this much higher */
#define MAX_RECTS 12
typedef struct {
    int level;                                      /* the surface, 1/256 px from the top */
    int amp;                                        /* wave height, 1/256 px; 0 = flat, and no wave behind */
    int phase;                                      /* degrees */
    lv_obj_t *pictures;                             /* pictures under here keep their colours (NULL = none) */
} water_t;

static int wave_y(const water_t *w, int x, int back) {
    int s = lv_trigo_sin((int16_t)((x * 3 / 2 + (back ? 109 - w->phase / 2 : w->phase)) % 360 + 360));   /* one and a half waves across */
    return w->level - (back ? BACK * 256 : 0) + (int)((long)w->amp * s / 32767);
}
typedef struct {
    uint8_t ink[3], bg[3], mid[3];                  /* B, G, R */
    int ch, span;                                   /* the channel the two differ most in */
} duo_t;
static void duo_set(duo_t *d, uint32_t ink, uint32_t bg) {
    d->span = 0;
    for (int c = 0; c < 3; c++) {
        d->ink[c] = (uint8_t)(ink >> (8 * c));
        d->bg[c] = (uint8_t)(bg >> (8 * c));
        d->mid[c] = (uint8_t)((d->ink[c] * 166 + d->bg[c] * 90) >> 8);
        int k = d->ink[c] - d->bg[c];
        if (abs(k) > abs(d->span)) {
            d->span = k;
            d->ch = c;
        }
    }
    if (!d->span) d->span = 1;
}
static void turn(uint8_t *p, const duo_t *d) {      /* one pixel of the mix, the other way round */
    for (int c = 0; c < 3; c++) {
        int v = d->ink[c] + d->bg[c] - p[c];
        p[c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
}
static void turn_run(uint8_t *p, int n, int bpp, const duo_t *d) {
    for (; n > 0; n--, p += bpp) {
        if (p[0] == d->bg[0] && p[1] == d->bg[1] && p[2] == d->bg[2]) {
            p[0] = d->ink[0];
            p[1] = d->ink[1];
            p[2] = d->ink[2];
        } else turn(p, d);
    }
}
/* a pixel at the surface: `front` of 256 is under it, and of the rest `back` of 256 is in the wave behind */
static void edge(uint8_t *p, int front, int back, const duo_t *d) {
    if (front >= 256) return;
    if (!front && back >= 256 && p[0] == d->bg[0] && p[1] == d->bg[1] && p[2] == d->bg[2]) {   /* the wave behind, nothing on it */
        p[0] = d->mid[0];
        p[1] = d->mid[1];
        p[2] = d->mid[2];
        return;
    }
    int t = (p[d->ch] - d->bg[d->ch]) * 256 / d->span;                  /* how much of it is text */
    if (t < 0) t = 0;
    if (t > 256) t = 256;
    for (int c = 0; c < 3; c++) {
        int b = d->ink[c] + (d->mid[c] - d->ink[c]) * back / 256;
        int a = b + (d->bg[c] - b) * t / 256;
        p[c] = (uint8_t)(a + (p[c] - a) * front / 256);
    }
}
/* pictures on screen above the surface, so the overlay leaves them alone: the part that shows, and the shape its frame
 * cuts out (box, r). A badge that lies on the picture's right edge (the next object, LV_OBJ_FLAG_USER_3) turns with the rest. */
typedef struct {
    lv_area_t a, box, badge;
    int r;
} picture_t;
static int round_inset(const lv_area_t *box, int r, int y) {   /* how far a rounded box starts in from its side in this row */
    int d = y < box->y1 + r ? box->y1 + r - y : y > box->y2 - r ? y - (box->y2 - r) : 0;
    if (d <= 0) return 0;
    return d >= r ? r : r - (int)sqrtf((float)(r * r - d * d));
}
static void picture_row(const picture_t *p, int y, int *x1, int *x2) {   /* what of this row the picture covers; none: x1 > x2 */
    *x1 = 1;
    *x2 = 0;
    if (y < p->a.y1 || y > p->a.y2) return;
    int in = p->r ? round_inset(&p->box, p->r, y) : 0;
    *x1 = LV_MAX(p->a.x1, p->box.x1 + in);
    *x2 = LV_MIN(p->a.x2, p->box.x2 - in);
    if (p->badge.x2 > p->badge.x1 && y >= p->badge.y1 && y <= p->badge.y2) {
        int b = p->badge.x1 + round_inset(&p->badge, lv_area_get_width(&p->badge) / 2, y);
        if (*x2 >= b) *x2 = b - 1;
    }
}
static int pictures_in(lv_obj_t *o, const lv_area_t *clip, picture_t *out, int n) {
    if (n >= MAX_RECTS || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return n;
    lv_area_t a, seen;
    lv_obj_get_coords(o, &a);
    if (!lv_area_intersect(&seen, &a, clip)) return n;
    if (lv_obj_check_type(o, &lv_image_class)) {
        const void *src = lv_image_get_src(o);
        if (src && lv_image_src_get_type(src) == LV_IMAGE_SRC_VARIABLE) {
            lv_color_format_t cf = ((const lv_image_dsc_t *)src)->header.cf;
            if (cf == LV_COLOR_FORMAT_RGB888 || cf == LV_COLOR_FORMAT_XRGB8888 || cf == LV_COLOR_FORMAT_ARGB8888 || cf == LV_COLOR_FORMAT_RGB565) {
                picture_t *p = &out[n++];
                memset(p, 0, sizeof *p);
                p->a = p->box = seen;
                lv_obj_t *frame = lv_obj_get_parent(o);
                if (frame && lv_obj_get_style_clip_corner(frame, LV_PART_MAIN)) {
                    lv_obj_get_coords(frame, &p->box);
                    int most = LV_MIN(lv_area_get_width(&p->box), lv_area_get_height(&p->box)) / 2;
                    p->r = LV_MIN(lv_obj_get_style_radius(frame, LV_PART_MAIN), most);
                    lv_obj_t *next = lv_obj_get_sibling(frame, 1);
                    if (next && lv_obj_has_flag(next, LV_OBJ_FLAG_USER_3)) lv_obj_get_coords(next, &p->badge);
                }
            }
        }
        return n;
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n = pictures_in(lv_obj_get_child(o, (int32_t)i), &seen, out, n);
    return n;
}
static void water_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    const water_t *w = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box, a;
    lv_obj_get_coords(o, &box);
    if (!lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area) || !layer->draw_buf) return;
    int top = box.y1 + ((w->level - w->amp - (w->amp ? BACK * 256 : 0)) >> 8), foot = box.y1 + ((w->level + w->amp) >> 8) + 1;
    if (a.y1 > foot) return;                        /* all under water: as drawn */
    ot_settle(o, layer);
    int bpp = lv_color_format_get_size(layer->color_format), stride = (int)layer->draw_buf->header.stride;
    if (bpp < 3) return;
    duo_t d;
    duo_set(&d, theme_rgb(THEME_CLR_TEXT_PRIMARY), theme_rgb(THEME_CLR_CANVAS));
    picture_t skip[MAX_RECTS];
    int ns = 0;
    if (w->pictures) {
        lv_area_t above = a;
        if (above.y2 > foot) above.y2 = foot;
        ns = pictures_in(w->pictures, &above, skip, 0);
    }
    int32_t front[W], back[W];
    if (a.y2 >= top) for (int x = a.x1; x <= a.x2; x++) {
        int k = x - box.x1;
        if (k < 0 || k >= W) continue;
        front[k] = wave_y(w, k, 0);
        back[k] = w->amp ? wave_y(w, k, 1) : front[k];
    }
    for (int y = a.y1; y <= a.y2 && y <= foot; y++) {
        uint8_t *row = layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * (size_t)stride;
        int x = a.x1, s1[MAX_RECTS], s2[MAX_RECTS];
        for (int i = 0; i < ns; i++) picture_row(&skip[i], y, &s1[i], &s2[i]);
        while (x <= a.x2) {
            int end = a.x2 + 1;                     /* up to the next picture */
            for (int i = 0; i < ns; i++) if (s1[i] <= s2[i] && s2[i] >= x) {
                if (s1[i] <= x) end = x;
                else if (s1[i] < end) end = s1[i];
            }
            if (end == x) {
                for (int i = 0; i < ns; i++) if (s1[i] <= x && s2[i] >= x) x = s2[i] + 1;
                continue;
            }
            uint8_t *p = row + (size_t)(x - layer->buf_area.x1) * (size_t)bpp;
            if (y < top) turn_run(p, end - x, bpp, &d);
            else for (int i = x, bottom = (y - box.y1 + 1) * 256; i < end; i++, p += bpp) {
                int k = i - box.x1;
                if (k < 0 || k >= W) continue;
                int f = bottom - front[k], b = bottom - back[k];
                if (f >= 256) continue;             /* most of the strip is one or the other */
                if (f <= 0 && b <= 0) turn_run(p, 1, bpp, &d);
                else edge(p, f < 0 ? 0 : f, ot_clamp256(b), &d);
            }
            x = end;
        }
    }
}
/* the overlay: it covers what is on `root` so far and takes no touch */
static lv_obj_t *water_new(lv_obj_t *root, water_t *w) {
    lv_obj_t *o = lv_obj_create(root);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, W, W);
    lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    kit_bare(o);
    lv_obj_add_event_cb(o, water_draw, LV_EVENT_DRAW_MAIN, w);
    return o;
}
/* the surface moves: from where it was to where it will be */
static void water_move(lv_obj_t *o, water_t *w, int level, int amp, int phase) {
    if (level == w->level && amp == w->amp && phase == w->phase) return;
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int y0 = a.y1, hi = level < w->level ? level : w->level, lo = level > w->level ? level : w->level, am = amp > w->amp ? amp : w->amp;
    a.y1 = y0 + ((hi - am) >> 8) - (am ? BACK : 0) - 1;
    a.y2 = y0 + ((lo + am) >> 8) + 2;
    w->level = level;
    w->amp = amp;
    w->phase = phase;
    lv_obj_invalidate_area(o, &a);
}
/* ---- Music -------------------------------------------------------------------------------------------------------- */
#define SEA_LOW 236                                 /* the surface at the start of a song, and at its end */
#define SEA_HIGH 84
#define ART 80
#define ART_TOP 49                                  /* as high as the cover floats: clear of the clock and the round edge */
#define AMP (6 * 256)
#define WAVE_MS 66                                  /* 15 frames a second, and only while something moves */
static lv_obj_t *h_root, *h_title, *h_artist, *h_clock, *h_water, *h_art, *h_img, *h_note, *h_time, *h_btn[3], *h_lbl[3], *h_idle, *h_fx;
static water_t h_w = { SEA_LOW * 256, 0, 0, NULL };
static lv_timer_t *h_wave, *h_tick;
static int h_target = SEA_LOW * 256, h_have, h_isidle, h_playing, h_drag, h_batt = 100, h_chg;
static char h_t[16] = "--:--", h_wx[24], h_ttl[256];
static uint8_t *h_px;                               /* the cover at its drawn size, corners cut: ART^2 ARGB8888 */
static lv_image_dsc_t h_dsc;
static uint32_t h_sum;

static int level_for(int f) {                       /* f: 0..1000 of the song */
    return (SEA_LOW * 1000 - (SEA_LOW - SEA_HIGH) * f) * 256 / 1000;
}
/* the cover floats on the surface; near the top it stays clear of the clock and the water climbs over it */
static void art_float(void) {
    if (!h_art) return;
    int cx = 284, y = ((wave_y(&h_w, cx, 0) + h_w.level) / 2 >> 8) - 61;   /* rides the wave, half as far */
    if (y < ART_TOP) y = ART_TOP;
    int right = 180 + ot_isqrt(177 * 177 - (180 - y) * (180 - y)), x = right - ART - 4;
    if (x > 244) x = 244;
    int dy = abs(lv_obj_get_y(h_art) - y);
    if (dy < (h_w.level == h_target && h_w.amp == AMP ? 2 : 1) && abs(lv_obj_get_x(h_art) - x) < 2) return;   /* a picture costs more than a wave: two pixels at a time */
    lv_obj_set_pos(h_art, x, y);
    lv_obj_set_pos(h_time, x + ART / 2 - 40, y + ART + 12);
}
static int sea_visible(void) {
    return h_root && screen_current() == SCR_HOME && !ui_display_is_off() && !dunkel_sheet_active() && !simple_volume_visible();
}
static int waves_on(void) {
    return h_playing && !h_isidle && screen_get_anim() && cfg_get_int("tide_waves", 1);
}
static void wave_tick(lv_timer_t *t) {
    int amp = waves_on() ? AMP : 0, a = h_w.amp, level = h_w.level, d = h_target - level;
    if (!sea_visible()) {                           /* unseen: arrive at once, then rest until it is seen again */
        lv_timer_pause(t);
        h_w.level = h_target;
        h_w.amp = amp;
        art_float();
        return;
    }
    if (h_drag) level = h_target;
    else if (abs(d) <= 256) level = h_target;
    else level += d / 5;
    if (a < amp) a = a + 128 > amp ? amp : a + 128;
    else if (a > amp) a = a - 128 < amp ? amp : a - 128;
    water_move(h_water, &h_w, level, a, a ? (h_w.phase + 3) % 720 : h_w.phase);
    art_float();
    if (level == h_target && !a && !amp) lv_timer_pause(t);   /* still water costs nothing */
}
static void wave_wake(void) {
    if (h_wave && sea_visible() && (waves_on() || h_w.amp || h_w.level != h_target)) lv_timer_resume(h_wave);
}
static void home_time(long pos) {
    char b[40];
    ot_time_text(b, sizeof b, pos);
    ot_put(h_time, b);
}
static void home_tick(lv_timer_t *t) {              /* once a second: where the song is */
    (void)t;
    if (!h_root || ui_display_is_off() || h_drag || screen_current() != SCR_HOME) return;
    track_state_t st;
    ipc_get_state(&st);
    int f = st.have_track && st.duration_ms > 0 ? (int)((long long)st.position_ms * 1000 / st.duration_ms) : 0;
    h_target = level_for(f < 0 ? 0 : f > 1000 ? 1000 : f);
    home_time(st.have_track ? st.position_ms : 0);
    wave_wake();
}
static void tide_screen(int scr) {
    if (!h_tick) return;
    if (scr == SCR_HOME) {
        lv_timer_resume(h_tick);
        lv_timer_ready(h_tick);
    } else lv_timer_pause(h_tick);
}
#define TITLE_W 196
static void title_fit(void) {
    static const struct {
        const lv_font_t *f;
        int px, pitch, lines;
    } S[] = { { &font_tide_52, 52, 48, 2 }, { &font_tide_40, 40, 37, 2 }, { &font_tide_30, 30, 29, 3 } };
    static lv_font_t face[3];                       /* with the other alphabets behind them */
    char b[320];
    int widest = 0, k;
    for (k = 0; k < 3; k++) {
        face[k] = *S[k].f;
        face[k].fallback = ui_font_cjk(20);
        if (ot_break_lines(h_ttl, &face[k], TITLE_W, S[k].lines, b, sizeof b, &widest)) break;
    }
    int cut = k == 3;                               /* still too long: three lines of the smallest, cut with "..." */
    if (cut) k = 2;
    const lv_font_t *f = &face[k];
    int lh = lv_font_get_line_height(f), n = 1;
    lv_obj_set_style_text_font(h_title, f, 0);
    lv_obj_set_style_text_line_space(h_title, S[k].pitch - lh, 0);
    lv_label_set_long_mode(h_title, cut ? LV_LABEL_LONG_DOT : LV_LABEL_LONG_CLIP);
    lv_label_set_text(h_title, cut ? h_ttl : b);
    if (cut) n = 3;
    else for (const char *p = b; *p; p++) if (*p == '\n') n++;
    int h = lh + (n - 1) * S[k].pitch, x = 24 + (!cut && widest < TITLE_W - 10 ? 10 : 0);
    lv_obj_set_size(h_title, TITLE_W + 4, h);
    lv_obj_set_pos(h_title, x, 198 - (h - f->base_line));    /* the last line stands on y 198 */
    lv_obj_set_x(h_artist, x + 1);
}
static void clock_paint(void) {
    ot_music_clock(h_clock, h_t, h_wx, h_batt, h_chg);
}
static void tide_home_clock(const char *t) {
    if (!t) return;
    snprintf(h_t, sizeof h_t, "%s", t);
    if (h_clock) clock_paint();
}
static void tide_home_weather(const char *s) {             /* "<icon> 14°", already short */
    snprintf(h_wx, sizeof h_wx, "%s", s ? s : "");
    if (h_clock) clock_paint();
}
static void tide_home_status(int batt, int charging) {
    h_batt = batt < 0 ? 100 : batt;
    h_chg = charging;
    if (h_clock) clock_paint();
}
static void home_parts(void) {
    int buttons = cfg_get_int("tide_buttons", 1);
    for (int k = 0; k < 3; k++) ot_show(h_btn[k], !h_isidle && buttons);
    ot_show(h_art, !h_isidle);
    ot_show(h_time, !h_isidle && simple_cfg_get_int("disco_times", 1));
    ot_show(h_clock, simple_cfg_get_int("disco_clock", 1));
    if (h_isidle && !h_idle) h_idle = ui_idle_actions(h_root);
    if (h_idle) {
        ui_idle_actions_show(h_idle, h_isidle);
        lv_obj_align(h_idle, LV_ALIGN_TOP_MID, 0, 262);
        lv_obj_move_foreground(h_idle);
    }
}
static void tide_home_apply(void) {
    if (!h_root) return;
    home_parts();
    clock_paint();
    wave_wake();
}
static void tide_home_track(const char *title, const char *artist, int have, int idle, int playing) {
    if (!h_root) return;
    int parts = idle != h_isidle || have != h_have;
    h_have = have;
    h_isidle = idle;
    if (h_playing != playing) {
        h_playing = playing;
        lv_label_set_text(h_lbl[1], playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    }
    if (strcmp(h_ttl, title)) {
        snprintf(h_ttl, sizeof h_ttl, "%s", title);
        title_fit();
        if (!have) h_target = SEA_LOW * 256;
    }
    if (parts) lv_obj_set_width(h_artist, idle ? 296 : 212);   /* no cover beside it: the whole width */
    ot_put(h_artist, artist);
    if (parts) home_parts();
    wave_wake();
}
static void tide_home_art(void) {
    if (!h_root) return;
    const lv_image_dsc_t *d = ui_current_sharp_img() ? ui_current_sharp_img() : ui_current_cover_dsc();
    if (d && !h_px) h_px = lv_malloc(ART * ART * 4);
    uint32_t sum = d ? dhome_art_sum(d) : 0;
    int ok = d && h_px && (sum == h_sum || dhome_art_shrink(d, h_px, ART));
    ot_show(h_img, ok);
    ot_show(h_note, !ok);
    if (!ok || sum == h_sum) return;
    h_sum = sum;
    for (int y = 0; y < ART; y++) for (int x = 0; x < ART; x++) {       /* round the corners, 10 px */
        int dx = x < 10 ? 19 - 2 * x : x >= ART - 10 ? 2 * (x - ART + 10) + 1 : 0, dy = y < 10 ? 19 - 2 * y : y >= ART - 10 ? 2 * (y - ART + 10) + 1 : 0;
        int r = dx && dy ? ot_isqrt((dx * dx + dy * dy) * 64) : 0, a = 160 + 8 - r;   /* in 1/16 px */
        h_px[(y * ART + x) * 4 + 3] = (uint8_t)(a >= 16 ? 255 : a <= 0 ? 0 : a * 16);
    }
    lv_image_set_src(h_img, NULL);                  /* same buffer, new pixels */
    lv_image_set_src(h_img, &h_dsc);
}
static void fx_opa(void *o, int32_t v) {
    lv_obj_set_style_opa(o, (lv_opa_t)v, 0);
}
static void fx(const char *g) {                     /* what a gesture on the cover did, on the cover */
    lv_label_set_text(h_fx, g);
    lv_obj_center(h_fx);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, h_fx);
    lv_anim_set_exec_cb(&a, fx_opa);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_delay(&a, 450);
    lv_anim_set_duration(&a, 300);
    fx_opa(h_fx, 255);
    lv_anim_start(&a);
}
/* the cover: drag it up or down to seek, swipe it for the next or previous song, tap twice to play or pause */
static void art_cb(lv_event_t *e) {
    static int x0, y0, from, side;
    static uint32_t t0, tap;
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        y0 = p.y;
        t0 = lv_tick_get();
        side = 0;
        from = h_target;
        return;
    }
    if (!h_have) return;
    int dx = p.x - x0, dy = p.y - y0;
    track_state_t st;
    ipc_get_state(&st);
    if (c == LV_EVENT_PRESSING) {
        if (!side && abs(dx) > 14 && abs(dx) > abs(dy)) side = 1;
        if (side || (!h_drag && abs(dy) < 8) || st.duration_ms <= 0) return;
        h_drag = 1;
        int level = from + dy * 256;
        h_target = level > SEA_LOW * 256 ? SEA_LOW * 256 : level < SEA_HIGH * 256 ? SEA_HIGH * 256 : level;
        home_time((long)((long long)st.duration_ms * (SEA_LOW * 256 - h_target) / ((SEA_LOW - SEA_HIGH) * 256)));
        if (h_wave) lv_timer_resume(h_wave);
        return;
    }
    if (c != LV_EVENT_RELEASED && c != LV_EVENT_PRESS_LOST) return;
    if (h_drag) {
        h_drag = 0;
        if (st.have_track && st.duration_ms > 0) ui_seek_to((long)((long long)st.duration_ms * (SEA_LOW * 256 - h_target) / ((SEA_LOW - SEA_HIGH) * 256)));
        return;
    }
    if (c == LV_EVENT_PRESS_LOST) return;
    uint32_t now = lv_tick_get();
    if (side && abs(dx) >= 40 && now - t0 < 700) {
        tap = 0;
        ui_transport_command(dx > 0 ? "0201000C0001" : "0201000C0002");
        fx(dx > 0 ? LV_SYMBOL_NEXT : LV_SYMBOL_PREV);
    } else if (abs(dx) < 14 && abs(dy) < 14 && now - t0 < 400) {
        if (tap && now - tap < 400) {
            tap = 0;
            fx(ui_is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
            ui_transport_command("0201000C0000");
        } else tap = now;
    }
}
static int tide_home_owns(int x, int y) {
    if (!h_art || lv_obj_has_flag(h_art, LV_OBJ_FLAG_HIDDEN)) return 0;
    lv_area_t a;
    lv_obj_get_coords(h_art, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}
static void press_cb(lv_event_t *e) {
    ui_transport_command(lv_event_get_user_data(e));
}
static void title_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SHORT_CLICKED) {
        if (h_isidle) screen_show(SCR_LIBRARY);
        else dunkel_track_menu();
    } else if (c == LV_EVENT_LONG_PRESSED && h_have) {
        int h = simple_cfg_get_int("disco_title_hold", 0);
        if (h == 0) disco_open_np_immersive();
        else if (h == 1) ui_np_fav_toggle();
    }
}
static void clock_cb(lv_event_t *e) {
    (void)e;
    if (ui_press_travel() < 20 && simple_cfg_get_int("clock_weather", 1)) weather_app_open();
}
static void tide_home_create(lv_obj_t *root) {
    static const char *const CMD[3] = { "0201000C0002", "0201000C0000", "0201000C0001" };
    static const char *const GL[3] = { LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT };
    static lv_font_t clock_face;
    h_root = ot_plain(root, 0, 0, W, W);
    lv_obj_set_style_bg_color(h_root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(h_root, LV_OPA_COVER, 0);
    lv_obj_t *hit = ot_plain(h_root, 100, 14, 160, 44);
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    ui_on(hit, clock_cb, LV_EVENT_SHORT_CLICKED, NULL, "np.clock", UI_DECORATIVE);
    clock_face = *TF(UI_18);
    clock_face.fallback = &font_weather16;
    static lv_font_t weather_face;
    weather_face = font_weather16;
    weather_face.fallback = ui_font_cjk(18);        /* the battery symbol */
    clock_face = font_tide_20;
    clock_face.fallback = &weather_face;
    h_clock = ot_text(h_root, "", &clock_face);
    lv_obj_align(h_clock, LV_ALIGN_TOP_MID, 0, 25);
    hit = ot_plain(h_root, 20, 92, 224, 148);          /* title and artist: the track menu */
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    ui_on(hit, title_cb, LV_EVENT_ALL, NULL, "np.title", UI_CORE);
    h_title = ot_text(h_root, "", &font_tide_52);
    h_artist = ot_text(h_root, "", TF(MUSIC_ARTIST));
    lv_label_set_long_mode(h_artist, LV_LABEL_LONG_DOT);
    lv_obj_set_size(h_artist, 212, lv_font_get_line_height(TF(MUSIC_ARTIST)));
    lv_obj_set_pos(h_artist, 35, 208);
    for (int k = 0; k < 3; k++) {
        const lv_font_t *f = k == 1 ? &font_dunkel_icons_52 : &font_dunkel_icons_26;
        lv_obj_t *b = h_btn[k] = ot_plain(h_root, 180 + (k - 1) * 66 - 33, 264, 66, 68);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
        h_lbl[k] = ot_text(b, GL[k], f);
        lv_obj_center(h_lbl[k]);
        ui_on(b, press_cb, LV_EVENT_CLICKED, (void *)CMD[k], k == 0 ? "np.prev" : k == 1 ? "np.pp" : "np.next", UI_CORE);
    }
    h_water = water_new(h_root, &h_w);
    h_time = ot_text(h_root, "0:00", &font_tide_20);
    lv_obj_set_width(h_time, 80);
    lv_obj_set_style_text_align(h_time, LV_TEXT_ALIGN_CENTER, 0);
    h_art = ot_plain(h_root, 244, 175, ART, ART);
    lv_obj_add_flag(h_art, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(h_art, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_ext_click_area(h_art, 6);
    ui_on(h_art, art_cb, LV_EVENT_ALL, NULL, "np.cover", UI_CORE);
    h_note = ot_plain(h_art, 0, 0, ART, ART);          /* a song without a cover */
    lv_obj_set_style_radius(h_note, 10, 0);
    lv_obj_set_style_bg_color(h_note, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(h_note, LV_OPA_COVER, 0);
    lv_obj_center(ot_text(h_note, LV_SYMBOL_AUDIO, TF(QS_ICON_28)));
    h_img = lv_image_create(h_art);
    kit_keep(h_img);
    lv_obj_add_flag(h_img, LV_OBJ_FLAG_HIDDEN);
    memset(&h_dsc, 0, sizeof h_dsc);
    h_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    h_dsc.header.cf = LV_COLOR_FORMAT_ARGB8888;
    h_dsc.header.w = h_dsc.header.h = ART;
    h_dsc.header.stride = ART * 4;
    h_dsc.data_size = ART * ART * 4;
    h_px = lv_malloc(ART * ART * 4);
    h_dsc.data = h_px;
    h_fx = ot_text(h_art, LV_SYMBOL_NEXT, &font_dunkel_icons_52);
    lv_obj_set_style_text_color(h_fx, TC(FIXED_MEDIA_WHITE), 0);
    lv_obj_set_style_opa(h_fx, 0, 0);
    snprintf(h_ttl, sizeof h_ttl, "%s", "Not Playing");
    title_fit();
    clock_paint();
    art_float();
    h_wave = lv_timer_create(wave_tick, WAVE_MS, NULL);
    lv_timer_pause(h_wave);
    h_tick = lv_timer_create(home_tick, 1000, NULL);
    home_parts();
}

/* ---- lists -------------------------------------------------------------------------------------------------------- */
#define LIST_FULL 61                                /* just under the header */
#define LIST_LOW 306
typedef struct {
    lv_obj_t *root, *water;
    water_t w;
} sea_t;
static sea_t g_sea[SCR_COUNT + 4];
static void sea_gone(lv_event_t *e) {
    sea_t *s = lv_event_get_user_data(e);
    s->water = s->root = NULL;
}
/* where the water of an unscrolled list stands: under the title, or under what else a screen keeps above its list */
static int list_full(lv_obj_t *root) {
    static const struct { uint8_t scr, y; } deep[] = {{SCR_QUEUE, 78}, {SCR_APPPICK, 78}, {SCR_STATS, 84}};
    for (unsigned i = 0; i < sizeof deep / sizeof deep[0]; i++) if (screen_get_root(deep[i].scr) == root) return deep[i].y;
    return LIST_FULL;
}
static void tide_list(lv_obj_t *root, int position, int total) {
    sea_t *s = NULL, *spare = NULL;
    for (unsigned i = 0; i < sizeof g_sea / sizeof g_sea[0]; i++) {
        if (g_sea[i].water && g_sea[i].root == root) s = &g_sea[i];
        else if (!g_sea[i].water && !spare) spare = &g_sea[i];
    }
    if (position < 0) position = 0;
    if (position > total) position = total;
    int full = list_full(root), level = total <= 24 ? full : full + (int)((long long)position * (LIST_LOW - full) / total);
    if (!s) {
        if (!spare) return;
        s = spare;
        s->root = root;
        s->w = (water_t){ level * 256, 4 * 256, 0, root };
        s->water = water_new(root, &s->w);
        lv_obj_add_event_cb(s->water, sea_gone, LV_EVENT_DELETE, s);
        return;
    }
    if (lv_obj_get_index(s->water) != (int32_t)lv_obj_get_child_count(root) - 1) lv_obj_move_foreground(s->water);
    water_move(s->water, &s->w, level * 256, s->w.amp, (level * 2) % 720);
}
#define TIDE_CREST 14                               /* the waves on top of a sheet */
/* a sheet is water that rose: its upper edge is the surface, over whatever is on the screen */
static void crest_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box, a;
    lv_obj_get_coords(o, &box);
    if (!layer->draw_buf || !lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    ot_settle(o, layer);
    int bpp = lv_color_format_get_size(layer->color_format), stride = (int)layer->draw_buf->header.stride;
    if (bpp < 3) return;
    duo_t d;
    duo_set(&d, theme_rgb(THEME_CLR_TEXT_PRIMARY), theme_rgb(THEME_CLR_CANVAS));
    water_t w = { (TIDE_CREST - 4) * 256, 3 * 256, 60, NULL };
    for (int x = a.x1; x <= a.x2; x++) {
        int front = wave_y(&w, x - box.x1, 0), back = wave_y(&w, x - box.x1, 1);
        for (int y = a.y1; y <= a.y2; y++) {
            uint8_t *p = layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * (size_t)stride + (size_t)(x - layer->buf_area.x1) * (size_t)bpp;
            int bottom = (y - box.y1 + 1) * 256, f = ot_clamp256(bottom - front), b = ot_clamp256(bottom - back);
            for (int c = 0; c < 3; c++) {
                int v = p[c] + (d.mid[c] - p[c]) * b / 256;
                p[c] = (uint8_t)(v + (d.bg[c] - v) * f / 256);
            }
        }
    }
}
static void tide_crest(lv_obj_t *sheet, int top) {
    lv_obj_t *o = ot_plain(sheet, 0, top - TIDE_CREST, W, TIDE_CREST);
    lv_obj_add_event_cb(o, crest_draw, LV_EVENT_DRAW_MAIN, NULL);
}
static void tide_pair_changed(void) {
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

/* ---- Quick settings ----------------------------------------------------------------------------------------------- */
#define BUB 100
#define BUB_NAME 84                                 /* room for a name, below the glyph */
#define BUBBLES 7                                   /* the middle one is the brightness, the rest are the chosen items */
typedef struct {
    lv_obj_t *tile, *glyph, *name, *fill;
    int id, level;                                  /* 0..256 full */
} bubble_t;
static lv_obj_t *q_root, *q_batt;
static bubble_t q_b[BUBBLES];
static int q_n, q_pct = -1, q_chg, q_drag;
/* a bubble's own water: the disc turned round below its surface, its edge kept smooth */
static void bubble_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    const bubble_t *b = lv_event_get_user_data(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    if (b->level <= 0 || !layer->draw_buf) return;
    lv_area_t box, a;
    lv_obj_get_coords(o, &box);
    if (!lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    ot_settle(o, layer);
    int bpp = lv_color_format_get_size(layer->color_format), stride = (int)layer->draw_buf->header.stride;
    if (bpp < 3) return;
    duo_t d;
    duo_set(&d, theme_rgb(THEME_CLR_TEXT_PRIMARY), theme_rgb(THEME_CLR_SURFACE_RAISED));
    int full = b->level >= 256;
    water_t w = { (BUB * 256 - b->level * BUB), full ? 0 : 3 * 256, box.x1, NULL };
    for (int y = a.y1; y <= a.y2; y++) {
        uint8_t *p = layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * (size_t)stride + (size_t)(a.x1 - layer->buf_area.x1) * (size_t)bpp;
        int dy = 2 * (y - box.y1) + 1 - BUB;
        for (int x = a.x1; x <= a.x2; x++, p += bpp) {
            int dx = 2 * (x - box.x1) + 1 - BUB, r2 = dx * dx + dy * dy, in = 256;
            if (r2 > (BUB - 3) * (BUB - 3)) {
                if (r2 >= (BUB + 1) * (BUB + 1)) continue;
                in = ot_clamp256((BUB + 1) * 128 - ot_isqrt(r2 * 256) * 8);   /* this much of the pixel is inside */
            }
            int wet = full ? 256 : ot_clamp256((y - box.y1 + 1) * 256 - wave_y(&w, x - box.x1, 0));
            if (!wet || !in) continue;
            if (in < 256) {
                for (int c = 0; c < 3; c++) {
                    int v = p[c] + (d.ink[c] - d.bg[c]) * in / 256 * wet / 256;
                    p[c] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
                }
            } else {
                uint8_t q[3] = { p[0], p[1], p[2] };
                turn(q, &d);
                for (int c = 0; c < 3; c++) p[c] = (uint8_t)(p[c] + (q[c] - p[c]) * wet / 256);
            }
        }
    }
}
static int is_sleep(int id) {
    const qs_item_t *it = quicksettings_item(id);
    return it && it->code[0] == 't';
}
static void bubble_level(bubble_t *b, int level) {
    level = ot_clamp256(level);
    if (level == b->level) return;
    b->level = level;
    lv_obj_invalidate(b->fill);
}
static void bubble_text(bubble_t *b, const char *s) {
    if (strcmp(lv_label_get_text(b->name), s)) lv_label_set_text(b->name, s);
}
static void bright_paint(int v) {
    char t[16];
    snprintf(t, sizeof t, "%d%%", v * 100 / 40);
    bubble_text(&q_b[0], t);
    bubble_level(&q_b[0], v * 256 / 40);
}
static void sleep_paint(bubble_t *b, int minutes) {
    char t[24];
    if (minutes > 0) snprintf(t, sizeof t, "%d min", minutes);
    else snprintf(t, sizeof t, "Sleep");
    bubble_text(b, t);
    bubble_level(b, minutes * 256 / 60);
}
static void tide_qs_refresh(void);
/* a bubble's amount follows the finger: its own height is the whole range */
static void bubble_cb(lv_event_t *e) {
    static int y0, x0, v0, v;
    bubble_t *b = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    int bright = b == &q_b[0], timer = !bright && is_sleep(b->id);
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
        if (bright) {
            int n = v0 + (y0 - p.y) * 40 / BUB;
            n = n < 1 ? 1 : n > 40 ? 40 : n;
            if (n != v) ui_backlight(n);
            v = n;
            bright_paint(v);
        } else {
            int n = v0 + (y0 - p.y) * 60 / BUB;
            v = n < 3 ? 0 : n > 60 ? 60 : (n + 2) / 5 * 5;
            sleep_paint(b, v);
        }
        return;
    }
    if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && q_drag) {
        if (bright) ui_set_brightness(v);
        else ui_set_sleep_timer(v);
        return;
    }
    if (bright || q_drag || abs(p.x - x0) > 24 || abs(p.y - y0) > 24) return;
    if (c == LV_EVENT_LONG_PRESSED) quicksettings_null_action(b->id, 1);
    else if (c == LV_EVENT_SHORT_CLICKED) {
        quicksettings_null_action(b->id, 0);
        tide_qs_refresh();
    }
}
static void bubble_glyph(bubble_t *b, const char *g) {
    if (!strcmp(lv_label_get_text(b->glyph), g)) return;
    lv_label_set_text(b->glyph, g);
    lv_obj_set_style_text_font(b->glyph, (unsigned char)g[0] < 128 ? TF(UI_24) : TF(QS_ICON_28), 0);
    lv_obj_align(b->glyph, LV_ALIGN_CENTER, 0, -11);
}
static void bubble_new(int i, int cx, int cy, const char *name, const char *action) {
    bubble_t *b = &q_b[i];
    b->level = 0;
    b->tile = ot_plain(q_root, cx - BUB / 2, cy - BUB / 2, BUB, BUB);
    lv_obj_add_flag(b->tile, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(b->tile, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_radius(b->tile, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b->tile, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(b->tile, LV_OPA_COVER, 0);
    b->glyph = ot_text(b->tile, "", TF(QS_ICON_28));
    b->name = ot_text(b->tile, name, TF(UI_18));
    lv_label_set_long_mode(b->name, LV_LABEL_LONG_DOT);
    lv_obj_set_size(b->name, BUB_NAME + 2, lv_font_get_line_height(TF(UI_18)));
    lv_obj_set_style_text_align(b->name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(b->name, LV_ALIGN_CENTER, 0, 24);
    b->fill = ot_plain(b->tile, 0, 0, BUB, BUB);
    lv_obj_add_event_cb(b->fill, bubble_draw, LV_EVENT_DRAW_MAIN, b);
    ui_on(b->tile, bubble_cb, LV_EVENT_ALL, b, action, UI_CORE);
}
static void tide_qs_refresh(void) {
    if (!q_root || !q_n || screen_current() != SCR_QUICK || (q_drag && lv_obj_has_state(q_b[0].tile, LV_STATE_PRESSED))) return;
    bright_paint(ui_get_brightness());
    int wifi = wifi_radio_live() > 0, bt = bt_state(), mode = ui_get_source_mode(), left = 0;
    int timer = ui_sleep_state(&left);
    for (int i = 1; i < q_n; i++) {
        bubble_t *b = &q_b[i];
        if (is_sleep(b->id)) {
            if (!lv_obj_has_state(b->tile, LV_STATE_PRESSED)) sleep_paint(b, timer == 1 ? (left + 59) / 60 : 0);
            if (timer > SLEEP_TIME) {
                bubble_level(b, 256);
                if (timer != SLEEP_CHAPTER) bubble_text(b, timer == SLEEP_SONG ? "Song end" : "Album end");
            }
        } else {
            int on = b->id == 0 ? wifi : b->id == 1 ? bt : quicksettings_item_active(b->id);
            bubble_level(b, on == 1 ? 256 : on == BT_TURNING_ON ? 128 : 0);
        }
        bubble_glyph(b, b->id == 4 && mode == 0 ? "\xEF\x83\xAC" : quicksettings_item_glyph(b->id));
    }
}
/* every name in the same face: the largest in which the longest one fits its bubble */
static void bubble_names_fit(void) {
    const lv_font_t *const F[] = { TF(UI_18), TF(UI_16), TF(UI_14), TF(UI_12) };
    const lv_font_t *f = F[0];
    for (int k = 0; k < 4; k++) {
        int widest = 0;
        f = F[k];
        for (int i = 1; i < q_n; i++) {
            const qs_item_t *it = quicksettings_item(q_b[i].id);   /* the label itself may already hold a cut name */
            const char *s = it ? it->name : "";
            int w = lv_text_get_width(s, (uint32_t)strlen(s), f, 0);
            if (w > widest) widest = w;
        }
        if (widest <= BUB_NAME) break;
    }
    for (int i = 0; i < q_n; i++) {
        lv_obj_set_style_text_font(q_b[i].name, f, 0);
        lv_obj_set_height(q_b[i].name, lv_font_get_line_height(f));
        lv_obj_align(q_b[i].name, LV_ALIGN_CENTER, 0, 22);
    }
}
static void tide_qs_build(void) {
    /* honeycomb: the brightness in the middle, then top, left, bottom left, right, bottom right */
    static const int X[BUBBLES] = { 180, 120, 240, 60, 120, 300, 240 }, Y[BUBBLES] = { 180, 76, 76, 180, 284, 180, 284 };
    if (!q_root) return;
    for (int i = 0; i < q_n; i++) if (q_b[i].tile) lv_obj_delete(q_b[i].tile);
    memset(q_b, 0, sizeof q_b);
    int ids[QS_MAX_ITEMS], n = quicksettings_items_load(ids);
    if (n > BUBBLES - 1) n = BUBBLES - 1;
    q_n = n + 1;
    bubble_new(0, X[0], Y[0], "", "qs.brightness");
    bubble_glyph(&q_b[0], "\xEF\x86\x85");
    for (int i = 1; i < q_n; i++) {
        const qs_item_t *it = quicksettings_item(ids[i - 1]);
        q_b[i].id = ids[i - 1];
        bubble_new(i, X[i], Y[i], it ? it->name : "", "simple.qs.item");
        q_b[i].id = ids[i - 1];
    }
    bubble_names_fit();
    tide_qs_refresh();
}
static void tide_qs_battery(int pct, int charging) {
    q_pct = pct;
    q_chg = charging;
    if (!q_batt) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? "%s" : "%s %d%%", ot_batt_glyph(pct, charging), pct > 100 ? 100 : pct);
    ot_put(q_batt, b);
}
static void tide_qs_create(lv_obj_t *root) {
    q_root = root;
    q_n = 0;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    q_batt = ot_text(root, "", TF(UI_16));
    lv_obj_align(q_batt, LV_ALIGN_TOP_MID, 0, 14);
    tide_qs_battery(q_pct, q_chg);
    tide_qs_build();
}
static int tide_qs_owns(int x, int y) {
    if (screen_current() != SCR_QUICK) return 0;
    for (int i = 0; i < q_n; i++) if (q_b[i].tile && (i == 0 || is_sleep(q_b[i].id))) {
        lv_area_t a;
        lv_obj_get_coords(q_b[i].tile, &a);
        int dx = x - (a.x1 + a.x2) / 2, dy = y - (a.y1 + a.y2) / 2;
        if (dx * dx + dy * dy <= BUB * BUB / 4) return 1;
    }
    return 0;
}

/* ---- volume ------------------------------------------------------------------------------------------------------- */
#define VOL_TOP 34
#define VOL_FOOT 330
static lv_obj_t *v_hit, *v_num, *v_water;
static water_t v_w = { VOL_FOOT * 256, 5 * 256, 0, NULL };
static int v_val;
static void (*v_close)(void);
static int tide_volume_get(void) {
    return v_val;
}
static void tide_volume_set(int v) {
    char b[8];
    v_val = v < 0 ? 0 : v > VOL_MAX ? VOL_MAX : v;
    if (!v_num) return;
    snprintf(b, sizeof b, "%d", v_val);
    ot_put(v_num, b);
    water_move(v_water, &v_w, (VOL_FOOT - (VOL_FOOT - VOL_TOP) * v_val / VOL_MAX) * 256, v_w.amp, v_val * 11 % 720);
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
        int v = v0 + (y0 - p.y) * VOL_MAX / 220, was = v_val;
        tide_volume_set(v);
        if (v_val != was) lv_obj_send_event(v_hit, LV_EVENT_VALUE_CHANGED, NULL);
    } else if (c == LV_EVENT_SHORT_CLICKED && !moved && abs(p.x - x0) < 20) v_close();
}
static lv_obj_t *tide_volume_build(lv_obj_t *sheet, void (*close)(void)) {
    v_close = close;
    lv_obj_set_size(sheet, W, W);
    lv_obj_set_style_bg_color(sheet, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    v_num = ot_text(sheet, "0", &font_tide_170);
    lv_obj_align(v_num, LV_ALIGN_TOP_MID, 0, 109);
    lv_obj_align(ot_text(sheet, "Volume", TF(UI_24)), LV_ALIGN_TOP_MID, 0, 254);
    v_water = water_new(sheet, &v_w);
    v_hit = ot_plain(sheet, 0, 0, W, W);
    lv_obj_add_flag(v_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(v_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(v_hit, vol_cb, LV_EVENT_ALL, NULL);
    return v_hit;
}

/* ---- standby ------------------------------------------------------------------------------------------------------ */
static lv_obj_t *s_clock, *s_date, *s_batt, *s_track, *s_water;
static water_t s_w = { 180 * 256, 6 * 256, 0, NULL };
static int s_pct = -1, s_chg;
static void tide_saver_battery(int pct, int charging) {
    s_pct = pct;
    s_chg = charging;
    if (!s_water) return;
    char b[32];
    int p = pct < 0 ? 50 : pct > 100 ? 100 : pct;
    snprintf(b, sizeof b, pct < 0 ? " " : charging ? "Charging %d%%" : "Battery %d%%", p);
    ot_put(s_batt, b);
    water_move(s_water, &s_w, (340 - 320 * p / 100) * 256, s_w.amp, p * 7 % 720);
}
static void tide_saver_clock(const char *t, const char *date) {
    if (!s_clock) return;
    ot_put(s_clock, t && t[0] ? t : "--:--");
    ot_put(s_date, date ? date : "");
}
static void tide_saver_track(const char *title, const char *artist) {
    if (!s_track) return;
    char b[256];
    snprintf(b, sizeof b, "%s%s%s", title ? title : "", title && title[0] && artist && artist[0] ? " \xE2\x80\xA2 " : "", artist ? artist : "");
    ot_put(s_track, b);
}
static void tide_saver_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(root, NULL, 0);
    s_date = ot_text(root, "", TF(UI_22));
    lv_obj_align(s_date, LV_ALIGN_TOP_MID, 0, 64);
    s_clock = ot_text(root, "--:--", &font_tide_112);
    lv_obj_align(s_clock, LV_ALIGN_TOP_MID, 0, 118);
    s_batt = ot_text(root, " ", TF(UI_22));
    lv_obj_align(s_batt, LV_ALIGN_TOP_MID, 0, 270);
    s_track = ot_text(root, "", TF(UI_18));
    lv_label_set_long_mode(s_track, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_track, 270, lv_font_get_line_height(TF(UI_18)));
    lv_obj_set_style_text_align(s_track, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_track, LV_ALIGN_TOP_MID, 0, 234);
    s_water = water_new(root, &s_w);
    int pct = s_pct;
    s_pct = -2;
    tide_saver_battery(pct, s_chg);
}

static int sheet_edge(int top) {
    return top - TIDE_CREST;
}
const own_theme_t theme_own_tide = {
    tide_home_create, tide_home_clock, tide_home_weather, tide_home_status, tide_home_track, tide_home_art, tide_home_apply, tide_home_owns, tide_screen,
    tide_pair_changed, tide_list, tide_crest, sheet_edge,
    tide_qs_create, tide_qs_build, tide_qs_refresh, tide_qs_battery, tide_qs_owns,
    tide_volume_build, tide_volume_get, tide_volume_set,
    tide_saver_create, tide_saver_clock, tide_saver_battery, tide_saver_track
};
