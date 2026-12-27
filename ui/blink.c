/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Blink: the Disc is a face. The cover is in both pupils and gives the skin its colour, the song is written in the mouth
 * and the tongue is how far it has played. Menus open in the mouth, Quick settings are its teeth, the volume opens it
 * wider, and standby is the face asleep.
 *
 * Faces are drawn by hand into LVGL's buffer: one object paints skin, eyes, mouth and tongue, and only the part that
 * changed (one eye, a strip of tongue) is painted again. Everything inside a mouth is ordinary light on dark, so every
 * screen not drawn here is Dunkel's (th_dunkel() is true) in Blink's colours; lists get a strip of skin above them. */
#include "ma.h"
#include "sendsign.h"
#include "own_theme.h"
#include "lvgl/src/misc/lv_area_private.h"
#include "config.h"
#include "disco.h"
#include "disco_home.h"
#include "dunkel.h"
#include "ipc.h"
#include "quicksettings.h"
#include "screens.h"
#include "discfw.h"
#include "simple_theme.h"
#include "theme.h"
#include "theme_kit.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(font_blink_15)
LV_FONT_DECLARE(font_blink_21)
LV_FONT_DECLARE(font_blink_23)
LV_FONT_DECLARE(font_blink_28)
LV_FONT_DECLARE(font_blink_33)
LV_FONT_DECLARE(font_blink_84)
LV_FONT_DECLARE(font_blink_92)
LV_FONT_DECLARE(font_dunkel_icons_22)
extern const lv_font_t font_weather16;

#define W 360
#define INK  0x12251A
#define EYE  0xFFFFFF
#define SUN  0xFFD43B                               /* a tooth that is on */
#define NIGHT 0x1D3A5F
#define MOON 0xA9CBEA
#define NEXT "0201000C0001"
#define PREV "0201000C0002"
#define PLAY "0201000C0000"

/* ---- drawing ------------------------------------------------------------------------------------------------------ */
typedef struct {
    lv_layer_t *layer;
    lv_area_t a;                                    /* what may be painted, in the object's own coordinates */
    int ox, oy;                                     /* the object on the screen */
    int bpp, stride;
} pen_t;
static int pen_begin(lv_event_t *e, pen_t *p) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t box;
    p->layer = lv_event_get_layer(e);
    lv_obj_get_coords(o, &box);
    if (!p->layer->draw_buf || !lv_area_intersect(&p->a, &box, &p->layer->_clip_area) || !lv_area_intersect(&p->a, &p->a, &p->layer->buf_area)) return 0;
    p->bpp = lv_color_format_get_size(p->layer->color_format);
    p->stride = (int)p->layer->draw_buf->header.stride;
    if (p->bpp < 3) return 0;
    ot_settle(o, p->layer);
    p->ox = box.x1;
    p->oy = box.y1;
    lv_area_move(&p->a, -box.x1, -box.y1);
    return 1;
}
static uint8_t *at(const pen_t *p, int x, int y) {
    return p->layer->draw_buf->data + (size_t)(y + p->oy - p->layer->buf_area.y1) * (size_t)p->stride + (size_t)(x + p->ox - p->layer->buf_area.x1) * (size_t)p->bpp;
}
typedef struct {
    uint8_t c[3];                                   /* B, G, R */
} ink_t;
static ink_t ink(uint32_t rgb) {
    uint32_t v = lv_color_to_u32(theme_color_from_rgb(rgb));
    return (ink_t){{ (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16) }};
}
static void mix(uint8_t *p, const uint8_t *c, int a) {   /* a of 256 */
    if (a >= 256) {
        p[0] = c[0];
        p[1] = c[1];
        p[2] = c[2];
    } else if (a > 0) for (int k = 0; k < 3; k++) p[k] = (uint8_t)(p[k] + ((c[k] - p[k]) * a >> 8));
}
static void run(uint8_t *p, int n, int bpp, const uint8_t *c) {
    if (bpp == 4) {
        uint32_t v = c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | 0xFF000000u, *q = (uint32_t *)(void *)p;
        while (n-- > 0) *q++ = v;
    } else for (; n > 0; n--, p += bpp) {
        p[0] = c[0];
        p[1] = c[1];
        p[2] = c[2];
    }
}
static void box(const pen_t *p, int x0, int y0, int x1, int y1, ink_t c) {   /* x1, y1 not included */
    if (x0 < p->a.x1) x0 = p->a.x1;
    if (y0 < p->a.y1) y0 = p->a.y1;
    if (x1 > p->a.x2 + 1) x1 = p->a.x2 + 1;
    if (y1 > p->a.y2 + 1) y1 = p->a.y2 + 1;
    for (int y = y0; y < y1; y++) run(at(p, x0, y), x1 - x0, p->bpp, c.c);
}
/* a disc round the corner of four pixels at cx, cy; only its rows y0..y1-1. With a picture, that in it (2r x 2r, 4 bytes) */
static void disc(const pen_t *p, int cx, int cy, int r, int y0, int y1, ink_t c, const uint8_t *pic) {
    if (r <= 0) return;
    if (y0 < cy - r) y0 = cy - r;
    if (y1 > cy + r) y1 = cy + r;
    if (y0 < p->a.y1) y0 = p->a.y1;
    if (y1 > p->a.y2 + 1) y1 = p->a.y2 + 1;
    int in2 = (2 * r - 2) * (2 * r - 2), out2 = (2 * r + 1) * (2 * r + 1);
    for (int y = y0; y < y1; y++) {
        int dy = 2 * (y - cy) + 1, d = dy * dy;
        if (d >= out2) continue;
        int far = (ot_isqrt(out2 - d) + 1) / 2, near = d < in2 ? (ot_isqrt(in2 - d) - 1) / 2 : 0;   /* half widths: touched, and surely full */
        int x0 = cx - far, x1 = cx + far;
        if (x0 < p->a.x1) x0 = p->a.x1;
        if (x1 > p->a.x2 + 1) x1 = p->a.x2 + 1;
        for (int x = x0; x < x1; x++) {
            uint8_t *q = at(p, x, y);
            const uint8_t *s = pic ? pic + ((size_t)(y - cy + r) * (size_t)(2 * r) + (size_t)(x - cx + r)) * 4 : c.c;
            if (x >= cx - near && x < cx + near) {
                if (!pic) {
                    int end = cx + near < x1 ? cx + near : x1;
                    run(q, end - x, p->bpp, c.c);
                    x = end - 1;
                } else mix(q, s, 256);
                continue;
            }
            if (pic && (x < cx - r || x >= cx + r)) continue;
            int dx = 2 * (x - cx) + 1;
            mix(q, s, ot_clamp256((2 * r + 1) * 128 - ot_isqrt((dx * dx + d) * 256) * 8));
        }
    }
}
/* a line that hangs between two points at the same height, with round ends: the tongue, closed eyes */
typedef struct {
    int x0, len, y, sag, width;                     /* it hangs sag / 2 lower in the middle */
} bow_t;
static int bow_y(const bow_t *b, int x16) {         /* x in 1/16 px from its start -> y in 1/256 px */
    int n = b->len * 16;
    if (x16 < 0) x16 = 0;
    if (x16 > n) x16 = n;
    return b->y * 256 + (int)((long long)2 * b->sag * 256 * x16 * (n - x16) / ((long long)n * n));
}
static int apart(int dx, int dy) {                  /* 1/256 px */
    return ot_isqrt((dx / 4) * (dx / 4) + (dy / 4) * (dy / 4)) * 4;
}
static void bow(const pen_t *p, const bow_t *b, int from, int to, ink_t c) {   /* the part from..to, px from its start */
    int h = b->width * 128, x0 = b->x0 + from - b->width, x1 = b->x0 + to + b->width;
    int yfrom = bow_y(b, from * 16), yto = bow_y(b, to * 16);
    if (x0 < p->a.x1) x0 = p->a.x1;
    if (x1 > p->a.x2 + 1) x1 = p->a.x2 + 1;
    for (int x = x0; x < x1; x++) {
        int u = (x - b->x0) * 16 + 8, in = u < from * 16 ? from * 16 : u > to * 16 ? to * 16 : u, yc = bow_y(b, in);
        int slope = b->sag * 2 * (b->len * 16 - 2 * in) * 16 / (b->len * b->len);   /* 1/256 */
        int cosine = 65536 / ot_isqrt(65536 + slope * slope), reach = (h + 256) / cosine + 1;
        int y0 = (yc >> 8) - reach, y1 = (yc >> 8) + reach + 1;
        if (y0 < p->a.y1) y0 = p->a.y1;
        if (y1 > p->a.y2 + 1) y1 = p->a.y2 + 1;
        for (int y = y0; y < y1; y++) {
            int dy = y * 256 + 128 - yc, foot = u * 16 + dy * slope / 256 * cosine / 256 * cosine / 256;   /* the nearest place on the line */
            int d = foot <= from * 256 ? apart(u * 16 - from * 256, y * 256 + 128 - yfrom)
                  : foot >= to * 256 ? apart(u * 16 - to * 256, y * 256 + 128 - yto) : abs(dy) * cosine / 256;
            mix(at(p, x, y), c.c, ot_clamp256(h - d + 128));
        }
    }
}
/* a mouth: for every column where it starts and ends, at four places across the pixel, in 1/16 px */
typedef struct {
    int16_t top[W][4], end[W][4];
} mouth_t;
static void mouth_none(mouth_t *m) {
    memset(m, 0, sizeof *m);
}
static void mouth_draw(const pen_t *p, const mouth_t *m, ink_t c) {
    for (int x = p->a.x1 < 0 ? 0 : p->a.x1; x <= p->a.x2 && x < W; x++) {
        const int16_t *t = m->top[x], *b = m->end[x];
        int t0 = 32767, t1 = 0, b0 = 32767, b1 = 0;
        for (int k = 0; k < 4; k++) {
            int tt = t[k], bb = b[k];
            if (bb <= tt) {                         /* not here: one side of the pixel is outside */
                b0 = 0;
                t1 = 32767;
                continue;
            }
            if (tt < t0) t0 = tt;
            if (tt > t1) t1 = tt;
            if (bb < b0) b0 = bb;
            if (bb > b1) b1 = bb;
        }
        if (!b1) continue;
        int y0 = t0 >> 4, y1 = (b1 + 15) >> 4;
        if (y0 < p->a.y1) y0 = p->a.y1;
        if (y1 > p->a.y2 + 1) y1 = p->a.y2 + 1;
        if (y0 >= y1) continue;
        uint8_t *q = at(p, x, y0);
        for (int y = y0; y < y1; y++, q += p->stride) {
            int lo = y * 16, hi = lo + 16;
            if (lo >= t1 && hi <= b0) {
                mix(q, c.c, 256);
                continue;
            }
            int sum = 0;
            for (int k = 0; k < 4; k++) {
                int f = t[k] > lo ? t[k] : lo, g = b[k] < hi ? b[k] : hi;
                if (g > f) sum += g - f;
            }
            mix(q, c.c, sum * 4);
        }
    }
}
typedef struct {
    int cx, cy, r;                                  /* the white */
    int px, py, pr;                                 /* the pupil, from the middle of the white */
    int lid;                                        /* 0 open .. 256 shut */
} eye_t;
#define RIM 7                                       /* dark round the cover in a pupil */
static void eye(const pen_t *p, const eye_t *e, const uint8_t *cover, ink_t lid) {
    int shut = e->cy - e->r + 2 * e->r * e->lid / 256, x = e->cx + e->px, y = e->cy + e->py, big = e->cy + e->r;
    ink_t black = ink(INK), white = ink(EYE);
    if (e->cx - e->r > p->a.x2 + 1 || e->cx + e->r < p->a.x1 || e->cy - e->r > p->a.y2 + 1 || big < p->a.y1) return;
    disc(p, e->cx, e->cy, e->r, -W, shut, lid, NULL);
    disc(p, e->cx, e->cy, e->r, shut, big, white, NULL);
    disc(p, x, y, e->pr, shut, big, black, NULL);
    if (cover) disc(p, x, y, e->pr - RIM, shut, big, black, cover);
    disc(p, x + e->pr * 38 / 100, y - e->pr * 42 / 100, e->pr / 5, shut, big, white, NULL);
    if (e->lid >= 250) {                            /* shut: the lashes */
        bow_t b = { e->cx - e->r * 5 / 8, e->r * 5 / 4, e->cy + e->r / 4, e->r * 5 / 8, 7 };
        bow(p, &b, 0, b.len, black);
    }
}
/* an object that covers all behind it, painted by cb */
static void cover_cb(lv_event_t *e) {
    lv_event_set_cover_res(e, LV_COVER_RES_COVER);
}
static lv_obj_t *painted(lv_obj_t *p, int y, int h, lv_event_cb_t cb, void *ud, int solid) {
    lv_obj_t *o = ot_plain(p, 0, y, W, h);
    lv_obj_add_flag(o, LV_OBJ_FLAG_IGNORE_LAYOUT);
    kit_bare(o);
    lv_obj_add_event_cb(o, cb, LV_EVENT_DRAW_MAIN, ud);
    if (solid) lv_obj_add_event_cb(o, cover_cb, LV_EVENT_COVER_CHECK, NULL);
    return o;
}
static void dirty(lv_obj_t *o, int x0, int y0, int x1, int y1) {   /* x1, y1 included */
    if (!o) return;
    lv_area_t a, b;
    lv_obj_get_coords(o, &a);
    b.x1 = a.x1 + x0;
    b.y1 = a.y1 + y0;
    b.x2 = a.x1 + x1;
    b.y2 = a.y1 + y1;
    lv_obj_invalidate_area(o, &b);
}
static void eye_dirty(lv_obj_t *o, const eye_t *e) {
    dirty(o, e->cx - e->r - 1, e->cy - e->r - 1, e->cx + e->r, e->cy + e->r);
}
static void skins(ink_t *skin, ink_t *lid) {
    uint32_t s, l;
    theme_blink_skin(&s, &l);
    *skin = ink(s);
    *lid = ink(l);
}
static lv_obj_t *dark(lv_obj_t *l) {                /* a label on skin, not in a mouth */
    lv_obj_set_style_text_color(l, theme_color_from_rgb(INK), 0);
    kit_bare(l);
    return l;
}
static void baseline(lv_obj_t *l, const lv_font_t *f, int y) {
    lv_obj_set_y(l, y - (lv_font_get_line_height(f) - f->base_line));
}

/* ---- Music -------------------------------------------------------------------------------------------------------- */
#define ART 66
#define FRAME_MS 33                                 /* only while an eye moves */
#define HALF 115                                    /* paused: the lids hang */
static const bow_t TONGUE = { 108, 144, 298, 32, 13 };
#define FRAMES 6
static const uint16_t BLINKS[FRAMES] = { 110, 216, 256, 256, 200, 90 };   /* how shut, frame by frame */
static lv_obj_t *h_root, *h_face, *h_title, *h_artist, *h_clock, *h_idle;
static mouth_t *h_mouth;
static eye_t h_eye[2] = { { 112, 110, 62, 8, 14, 40, HALF }, { 248, 110, 62, 8, 14, 40, HALF } };
static int h_shut[2], h_base = HALF, h_lookx = 8, h_looky = 14, h_wait = 5, h_away;
static lv_timer_t *h_move, *h_tick;
static int h_have, h_isidle, h_playing, h_drag, h_pos, h_batt = 100, h_chg, h_seen;
static char h_t[16] = "--:--", h_wx[24], h_ttl[256], h_art[256];
static uint8_t *h_px;                               /* the cover at the size of a pupil */
static uint32_t h_sum;

static void home_draw(lv_event_t *e) {
    pen_t p;
    if (!pen_begin(e, &p)) return;
    ink_t skin, lid;
    skins(&skin, &lid);
    box(&p, 0, 0, W, W, skin);
    const uint8_t *pic = h_sum && cfg_get_int("blink_cover", 1) ? h_px : NULL;
    for (int k = 0; k < 2; k++) eye(&p, &h_eye[k], pic, lid);
    if (p.a.y2 < 186) return;
    mouth_draw(&p, h_mouth, ink(INK));
    if (h_isidle || p.a.y2 < TONGUE.y - 8) return;
    bow(&p, &TONGUE, 0, TONGUE.len, ink(0x3B5443));
    bow(&p, &TONGUE, 0, h_pos, ink(0xFF6A4D));
}
static void home_mouth(void) {                      /* the smile: a shallow upper lip and a deep lower one */
    mouth_none(h_mouth);
    int last = -1;
    for (int i = 0; i <= 1600; i++) {               /* the right half of the lower lip, corner to middle; the left mirrors it */
        long long t = i, u = 1600 - i, q = 1600LL * 1600 * 1600;
        int x = (int)((326 * u * u * u + 3 * 322 * u * u * t + 3 * 250 * u * t * t + 180 * t * t * t) * 64 / q);
        int y = (int)((186 * u * u * u + 3 * 290 * u * u * t + 3 * 332 * u * t * t + 332 * t * t * t) * 16 / q);
        int s = x / 16;                             /* quarter pixels */
        for (int k = last < 0 ? s : last - 1; k >= s; k--) if (k < 326 * 4 && k >= 180 * 4) {
            h_mouth->end[k / 4][k % 4] = (int16_t)y;
            int m = W * 4 - 1 - k;
            h_mouth->end[m / 4][m % 4] = (int16_t)y;
        }
        last = s;
    }
    for (int k = 34 * 4; k < 326 * 4; k++) {
        int a = k - 34 * 4, n = 292 * 4;
        h_mouth->top[k / 4][k % 4] = (int16_t)(186 * 16 + 2 * 28 * 16 * a / n * (n - a) / n);
    }
}
static int face_visible(void) {
    return h_root && screen_current() == SCR_HOME && !ui_display_is_off() && !dunkel_sheet_active() && !simple_volume_visible();
}
static int alive(void) {                            /* it blinks and looks around */
    return h_playing && !h_isidle && screen_get_anim() && cfg_get_int("blink_blinks", 1);
}
static int toward(int from, int to, int step) {
    return from < to ? (from + step > to ? to : from + step) : from - step < to ? to : from - step;
}
/* one frame: lids and pupils go where they should be, then the timer rests */
static void move_tick(lv_timer_t *t) {
    int still = 1, base = h_playing && !h_isidle ? 0 : HALF, jump = !face_visible() || !screen_get_anim();
    h_base = jump ? base : toward(h_base, base, 40);
    if (h_base != base) still = 0;
    for (int k = 0; k < 2; k++) {
        eye_t *e = &h_eye[k], was = *e;
        int lid = h_base;
        if (jump) h_shut[k] = 0;
        if (h_shut[k]) {
            int s = BLINKS[FRAMES - h_shut[k]];
            if (s > lid) lid = s;
            h_shut[k]--;
            still = 0;
        }
        e->lid = lid;
        e->px = toward(e->px, h_lookx, jump ? 99 : 4);
        e->py = toward(e->py, h_looky, jump ? 99 : 4);
        if (e->px != h_lookx || e->py != h_looky) still = 0;
        if (was.lid != e->lid || was.px != e->px || was.py != e->py) eye_dirty(h_face, e);
    }
    if (still) lv_timer_pause(t);
}
static void look(int x, int y) {
    if (h_lookx == x && h_looky == y) return;
    h_lookx = x;
    h_looky = y;
    if (h_move) lv_timer_resume(h_move);
}
static void blink(int which) {                      /* 1 left, 2 right, 3 both */
    for (int k = 0; k < 2; k++) if (which >> k & 1) h_shut[k] = FRAMES;
    if (h_move) lv_timer_resume(h_move);
}
static void tongue(int pos) {
    pos = pos < 0 ? 0 : pos > TONGUE.len ? TONGUE.len : pos;
    if (pos == h_pos) return;
    int a = pos < h_pos ? pos : h_pos, b = pos < h_pos ? h_pos : pos;
    h_pos = pos;
    dirty(h_face, TONGUE.x0 + a - 8, TONGUE.y - 8, TONGUE.x0 + b + 8, TONGUE.y + 24);
}
static void home_tick(lv_timer_t *t) {              /* once a second: where the song is, and whether to blink */
    (void)t;
    if (!h_root || ui_display_is_off() || h_drag || screen_current() != SCR_HOME) return;
    track_state_t st;
    ipc_get_state(&st);
    tongue(st.have_track && st.duration_ms > 0 ? (int)((long long)st.position_ms * TONGUE.len / st.duration_ms) : 0);
    if (!alive() || !face_visible()) return;
    if (h_away && !--h_away) look(8, 14);           /* back to the front */
    if (--h_wait > 0) return;
    h_wait = 4 + rand() % 6;
    if (rand() % 3) blink(3);
    else {                                          /* a glance to a side */
        h_away = 1 + rand() % 2;
        look(rand() % 2 ? 15 : -15, rand() % 2 ? 10 : -4);
    }
}
static void strip_on(int scr);
static void blink_screen(int scr) {
    strip_on(scr);
    if (!h_tick) return;
    if (scr == SCR_HOME) {
        lv_timer_resume(h_tick);
        lv_timer_ready(h_tick);
        lv_timer_resume(h_move);
    } else lv_timer_pause(h_tick);
}
static void artist_text(void) {
    if (h_artist) ot_put(h_artist, h_art);
}
/* the title: one large line, else two smaller ones, else two of the smallest cut with "..." */
#define TITLE_W 242
static void title_fit(void) {
    static const struct {
        const lv_font_t *f;
        int lines, first, pitch, artist;            /* baselines */
    } S[] = { { &font_blink_33, 1, 246, 0, 274 }, { &font_blink_28, 2, 229, 26, 278 }, { &font_blink_23, 2, 231, 23, 277 } };
    static lv_font_t face[3];                       /* with the other alphabets behind them */
    char b[320];
    int widest = 0, k;
    for (k = 0; k < 3; k++) {
        face[k] = *S[k].f;
        face[k].fallback = ui_font_cjk_behind(S[k].f, k < 2 ? 28 : 20);
        if (ot_break_lines(h_ttl, &face[k], TITLE_W - send_sign_room(), S[k].lines, b, sizeof b, &widest)) break;
    }
    int cut = k == 3;
    if (cut) k = 2;
    const lv_font_t *f = &face[k];
    int lh = lv_font_get_line_height(f), two = cut || strchr(b, '\n') != NULL;
    lv_obj_set_style_text_font(h_title, f, 0);
    lv_obj_set_style_text_line_space(h_title, S[k].pitch ? S[k].pitch - lh : 0, 0);
    lv_label_set_long_mode(h_title, cut ? LV_LABEL_LONG_DOT : LV_LABEL_LONG_CLIP);
    lv_label_set_text(h_title, cut ? h_ttl : b);
    lv_obj_set_size(h_title, TITLE_W + 6, lh + (two ? S[k].pitch : 0));
    lv_obj_set_x(h_title, (W - TITLE_W - 6) / 2);
    int up = h_isidle ? 16 : 0;                     /* room for the buttons under it */
    baseline(h_title, f, S[k].first + (two || !S[k].pitch ? 0 : S[k].pitch / 2) - up);
    baseline(h_artist, TF(MUSIC_ARTIST), S[k].artist - up - up / 4);
}
static void clock_paint(void) {
    ot_music_clock(h_clock, h_t, h_wx, h_batt, h_chg);
}
static void blink_home_clock(const char *t) {
    if (!t) return;
    snprintf(h_t, sizeof h_t, "%s", t);
    if (h_clock) clock_paint();
}
static void blink_home_weather(const char *s) {
    snprintf(h_wx, sizeof h_wx, "%s", s ? s : "");
    if (h_clock) clock_paint();
}
static void blink_home_status(int batt, int charging) {
    h_batt = batt < 0 ? 100 : batt;
    h_chg = charging;
    if (h_clock) clock_paint();
}
static void home_parts(void) {
    ot_show(h_clock, simple_cfg_get_int("disco_clock", 1));
    if (h_isidle && !h_idle) h_idle = ui_idle_actions(h_root);
    if (h_idle) {
        ui_idle_actions_show(h_idle, h_isidle);
        lv_obj_align(h_idle, LV_ALIGN_TOP_MID, 0, 263);
        lv_obj_move_foreground(h_idle);
    }
}
static void blink_home_apply(void) {
    if (!h_root) return;
    home_parts();
    clock_paint();
    if (!alive()) look(8, 14);
    lv_obj_invalidate(h_face);
    lv_timer_resume(h_move);
}
static void blink_home_track(const char *title, const char *artist, int have, int idle, int playing) {
    if (!h_root) return;
    int parts = idle != h_isidle || have != h_have;
    h_have = have;
    h_isidle = idle;
    h_playing = playing;
    if (strcmp(h_ttl, title)) {
        snprintf(h_ttl, sizeof h_ttl, "%s", title);
        title_fit();
        if (!have) tongue(0);
        if (h_seen && playing && screen_get_anim()) blink(3);   /* a new song */
        h_seen = 1;
    }
    snprintf(h_art, sizeof h_art, "%s", artist);
    if (!h_drag) artist_text();
    if (parts) {
        title_fit();
        home_parts();
        lv_obj_invalidate(h_face);
    }
    if (h_base != (playing && !idle ? 0 : HALF)) lv_timer_resume(h_move);
}
static void blink_home_art(void) {
    if (!h_root) return;
    const lv_image_dsc_t *d = ui_current_sharp_img() ? ui_current_sharp_img() : ui_current_cover_dsc();
    if (d && !h_px) h_px = lv_malloc(ART * ART * 4);
    uint32_t sum = d ? dhome_art_sum(d) : 0;
    if (sum == h_sum) return;
    h_sum = d && h_px && dhome_art_shrink(d, h_px, ART) ? sum : 0;
    for (int k = 0; k < 2; k++) eye_dirty(h_face, &h_eye[k]);
}
static void skip(int next) {                        /* the eye winks; a real blink follows with the new song */
    blink(next ? 2 : 1);
    ui_transport_command(next ? NEXT : PREV);
}
static int seek_at(int x) {
    x -= TONGUE.x0;
    return x < 0 ? 0 : x > TONGUE.len ? TONGUE.len : x;
}
/* eyes: tap to skip, swipe across for the same, hold for full screen. Tongue: drag it along to seek. */
enum { ON_LEFT, ON_RIGHT, ON_TONGUE };
static void drag_cb(lv_event_t *e) {
    static int x0, y0, way;                         /* 1 across, 2 up, 3 held, 4 something else */
    static uint32_t t0;
    int on = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        y0 = p.y;
        t0 = lv_tick_get();
        way = 0;
        return;
    }
    int dx = p.x - x0, dy = p.y - y0;
    track_state_t st;
    if (c == LV_EVENT_PRESSING) {
        if (!way && (abs(dx) > 10 || abs(dy) > 10)) way = abs(dx) > abs(dy) ? 1 : dy < 0 ? 2 : 4;
        if (way == 2 && dy < -40) {                 /* the menu's own swipe also starts here */
            way = 4;
            if (in) lv_indev_wait_release(in);
            dunkel_nav_sheet();
            return;
        }
        if (way != 1 || on != ON_TONGUE || !h_have) return;
        ipc_get_state(&st);
        if (st.duration_ms <= 0) return;
        h_drag = 1;
        tongue(seek_at(p.x));
        look((TONGUE.x0 + h_pos - 180) / 5, 16);
        char now[32], all[32], both[72];
        ot_time_text(now, sizeof now, (long)((long long)st.duration_ms * h_pos / TONGUE.len));
        ot_time_text(all, sizeof all, st.duration_ms);
        snprintf(both, sizeof both, "%s / %s", now, all);
        ot_put(h_artist, both);
        return;
    }
    if (c == LV_EVENT_LONG_PRESSED && !way && h_have) {
        way = 3;
        if (on == ON_TONGUE) dunkel_track_menu();
        else disco_open_np_immersive();
        return;
    }
    if (c != LV_EVENT_RELEASED && c != LV_EVENT_PRESS_LOST) return;
    if (h_drag) {
        h_drag = 0;
        look(8, 14);
        artist_text();
        ipc_get_state(&st);
        if (st.have_track && st.duration_ms > 0) ui_seek_to((long)((long long)st.duration_ms * h_pos / TONGUE.len));
        return;
    }
    if (c == LV_EVENT_PRESS_LOST) return;
    if (way == 0) {
        if (on == ON_TONGUE) ui_transport_command(PLAY);
        else if (h_have) skip(on == ON_RIGHT);
    } else if (way == 1 && on != ON_TONGUE && h_have && abs(dx) >= 40 && lv_tick_elaps(t0) < 700) skip(dx > 0);
}
static int blink_home_owns(int x, int y) {
    if (!h_root || h_isidle) return 0;
    for (int k = 0; k < 2; k++) {
        int dx = x - h_eye[k].cx, dy = y - h_eye[k].cy;
        if (dx * dx + dy * dy <= h_eye[k].r * h_eye[k].r) return 1;
    }
    return x >= TONGUE.x0 - 14 && x <= TONGUE.x0 + TONGUE.len + 14 && y >= TONGUE.y - 14 && y <= TONGUE.y + 30;
}
static void mouth_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_SHORT_CLICKED && ui_press_travel() < 20) {
        if (h_isidle) screen_show(SCR_LIBRARY);
        else ui_transport_command(PLAY);
    } else if (c == LV_EVENT_LONG_PRESSED && ui_press_travel() < 20) dunkel_track_menu();
}
static void clock_cb(lv_event_t *e) {
    (void)e;
    if (ui_press_travel() < 20 && simple_cfg_get_int("clock_weather", 1)) weather_app_open();
}
static lv_obj_t *touch(lv_obj_t *root, int x, int y, int w, int h) {
    lv_obj_t *o = ot_plain(root, x, y, w, h);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static void blink_home_create(lv_obj_t *root) {
    static lv_font_t clock_face, weather_face;
    h_root = ot_plain(root, 0, 0, W, W);
    kit_bare(h_root);
    h_mouth = lv_malloc(sizeof *h_mouth);
    if (!h_mouth) return;
    home_mouth();
    h_face = painted(h_root, 0, W, home_draw, NULL, 1);
    weather_face = font_weather16;
    weather_face.fallback = ui_font_cjk(18);        /* the battery symbol */
    clock_face = font_blink_21;
    clock_face.fallback = &weather_face;
    h_clock = dark(ot_text(h_root, "", &clock_face));
    lv_obj_align(h_clock, LV_ALIGN_TOP_MID, 0, 0);
    baseline(h_clock, &clock_face, 36);
    h_title = ot_text(h_root, "", &font_blink_33);
    send_sign_title(h_title, title_fit);
    lv_obj_set_style_text_align(h_title, LV_TEXT_ALIGN_CENTER, 0);
    h_artist = ot_text(h_root, "", TF(MUSIC_ARTIST));
    lv_obj_set_style_text_color(h_artist, TC(TEXT_SECONDARY), 0);
    lv_obj_set_style_text_align(h_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(h_artist, LV_LABEL_LONG_DOT);
    lv_obj_set_size(h_artist, 200, lv_font_get_line_height(TF(MUSIC_ARTIST)));
    lv_obj_set_x(h_artist, 80);
    ui_on(touch(h_root, 100, 6, 160, 38), clock_cb, LV_EVENT_SHORT_CLICKED, NULL, "np.clock", UI_DECORATIVE);
    ui_on(touch(h_root, 34, 188, 292, 140), mouth_cb, LV_EVENT_ALL, NULL, "np.mouth", UI_CORE);
    for (int k = 0; k < 2; k++) {
        lv_obj_t *o = touch(h_root, h_eye[k].cx - 62, 48, 124, 124);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
        ui_on(o, drag_cb, LV_EVENT_ALL, (void *)(intptr_t)(k ? ON_RIGHT : ON_LEFT), k ? "np.next" : "np.prev", UI_CORE);
    }
    lv_obj_t *o = touch(h_root, TONGUE.x0 - 14, TONGUE.y - 14, TONGUE.len + 28, 44);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    ui_on(o, drag_cb, LV_EVENT_ALL, (void *)(intptr_t)ON_TONGUE, "np.seek", UI_CORE);
    snprintf(h_ttl, sizeof h_ttl, "%s", "Not Playing");
    title_fit();
    clock_paint();
    h_move = lv_timer_create(move_tick, FRAME_MS, NULL);
    lv_timer_pause(h_move);
    h_tick = lv_timer_create(home_tick, 1000, NULL);
    home_parts();
}

/* ---- lists and sheets --------------------------------------------------------------------------------------------- */
/* above a list: skin with the title in ink on it, down to a lip that curves. The title is drawn by its screen, light on
 * dark; every pixel there is a mix of those two, and becomes the same mix of ink and skin. */
#define CURVE 12
static int lip(int foot, int x) {                   /* its lower edge, 1/256 px; foot is the middle */
    int d = 2 * x + 1 - W;
    return foot * 256 - CURVE * 256 * (d * d / 16) / (W * W / 16);
}
static void strip_draw(lv_event_t *e) {
    pen_t p;
    lv_area_t box;
    lv_obj_get_coords(lv_event_get_target(e), &box);
    if (lv_event_get_layer(e)->_clip_area.y1 >= box.y1 + (int)(intptr_t)lv_event_get_user_data(e)) return;   /* nothing up there to draw */
    if (!pen_begin(e, &p)) return;
    int foot = (int)(intptr_t)lv_event_get_user_data(e);
    if (p.a.y2 >= foot) p.a.y2 = foot - 1;
    ink_t skin, lid, black = ink(INK);
    skins(&skin, &lid);
    uint32_t bg = theme_rgb(THEME_CLR_CANVAS), fg = theme_rgb(THEME_CLR_TEXT_PRIMARY);
    int base = (int)(bg >> 16 & 255), span = (int)(fg >> 16 & 255) - base;
    if (!span) return;
    int32_t edge[W];
    for (int x = p.a.x1; x <= p.a.x2 && x < W; x++) edge[x] = lip(foot, x);
    for (int y = p.a.y1; y <= p.a.y2; y++) {
        uint8_t *q = at(&p, p.a.x1, y);
        for (int x = p.a.x1; x <= p.a.x2 && x < W; x++, q += p.bpp) {
            int in = ot_clamp256(edge[x] - y * 256);
            if (!in) continue;
            int t = ot_clamp256((q[2] - base) * 256 / span);
            uint8_t c[3] = { skin.c[0], skin.c[1], skin.c[2] };
            if (t) mix(c, black.c, t);
            mix(q, c, in);
        }
    }
}
/* where the skin of a screen ends: under the title, or under what else it keeps above its content; 0 = no skin */
static int strip_foot(int scr) {
    switch (scr) {
        case SCR_LIBRARY: case SCR_SETTINGS: case SCR_SETTING_DETAIL: case SCR_SONGINFO: case SCR_APPS: case SCR_PLPICK:
        case SCR_PLVIEW: case SCR_WEATHER: case SCR_LASTFM: case SCR_FOLDER: case SCR_BOOKS: case SCR_CHAPTERS:
        case SCR_SETLIST: case SCR_QSCONFIG: case SCR_USAGE: case SCR_SCCONFIG: case SCR_MODEINFO: case SCR_UPNEXT: case SCR_DATETIME:
        case SCR_EQ: case SCR_EQ_BAND: case SCR_EQ_LIST: case SCR_APPSHELF: case SCR_DEBUG: return 64;
        case SCR_EQ_EDITOR: return ON_DISCFW ? 64 : 72;
        case SCR_SEARCH: return 74;
        case SCR_MA: return ma_send_supported() ? 26 : 48;                  /* the In / Out switch stands right below it */
        case SCR_WORKMODE: return 58;
        case SCR_QUEUE: case SCR_APPPICK: return 80;
        case SCR_STATS: return 86;
        default: return 0;
    }
}
/* drawn after everything on the screen, by the screen itself, so nothing a screen adds later can cover it */
static void strip_on(int scr) {
    lv_obj_t *root = scr >= 0 && scr < SCR_COUNT ? screen_get_root(scr) : NULL;
    int foot = strip_foot(scr);
    if (!root || !foot) return;
    for (uint32_t i = 0; i < lv_obj_get_event_count(root); i++) if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(root, i)) == strip_draw) return;
    lv_obj_add_event_cb(root, strip_draw, LV_EVENT_DRAW_POST, (void *)(intptr_t)foot);
}
/* a sheet is the mouth opening: skin above it, and the eyes look down at the rows where there is room for them */
static void sheet_draw(lv_event_t *e) {
    pen_t p;
    if (!pen_begin(e, &p)) return;
    int top = (int)(intptr_t)lv_event_get_user_data(e);
    ink_t skin, lid, black = ink(INK);
    skins(&skin, &lid);
    box(&p, 0, 0, W, top, skin);
    if (top >= 76) {
        int r = (top - 16) / 2;
        if (r > 44) r = 44;
        int cy = top - 12 - r - (top > 104 ? 2 : 0), pr = r * 24 / 44;
        eye_t a = { 180 - r - 12, cy, r, r * 5 / 44, r * 18 / 44, pr, 0 }, b = { 180 + r + 12, cy, r, -r * 5 / 44, r * 18 / 44, pr, 0 };
        eye(&p, &a, NULL, lid);
        eye(&p, &b, NULL, lid);
    }
    for (int y = top - CURVE < p.a.y1 ? p.a.y1 : top - CURVE; y <= p.a.y2; y++)
        for (int x = p.a.x1; x <= p.a.x2; x++) mix(at(&p, x, y), black.c, ot_clamp256((y + 1) * 256 - lip(top, x)));
}
static void blink_sheet(lv_obj_t *sheet, int top) {
    painted(sheet, 0, top, sheet_draw, (void *)(intptr_t)top, 1);
}
static int sheet_edge(int top) {
    (void)top;
    return 0;
}
static void blink_colours(void) {
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

/* ---- Quick settings ----------------------------------------------------------------------------------------------- */
#define TEETH 8
#define MX 18                                       /* the mouth */
#define MY 100
#define MW 324
#define MH 196
#define MR 66
#define BX 136                                      /* the brightness line under it */
#define BW 112
#define BY 320
typedef struct {
    lv_obj_t *tile, *glyph, *name;
    int id, on, cx, cy;
} tooth_t;
static lv_obj_t *q_root, *q_face, *q_mouth, *q_batt;
static tooth_t q_t[TEETH];
static eye_t q_eye[2] = { { 130, 48, 38, 0, 14, 21, 0 }, { 230, 48, 38, 0, 14, 21, 0 } };
static int q_n, q_pct = -1, q_chg, q_drag, q_bright = 20;

static void qs_draw(lv_event_t *e) {
    pen_t p;
    if (!pen_begin(e, &p)) return;
    ink_t skin, lid;
    skins(&skin, &lid);
    box(&p, 0, 0, W, W, skin);
    eye(&p, &q_eye[0], NULL, lid);
    eye(&p, &q_eye[1], NULL, lid);
    bow_t line = { BX, BW, BY, 0, 12 };
    bow(&p, &line, 0, BW, lid);
    bow(&p, &line, 0, q_bright * BW / 40, ink(INK));
}
/* the round corners of the mouth, over the outer teeth: outside them it is skin again */
static void gum_draw(lv_event_t *e) {
    pen_t p;
    if (!pen_begin(e, &p)) return;
    ink_t skin, lid;
    skins(&skin, &lid);
    for (int y = p.a.y1; y <= p.a.y2; y++) {
        int dy = y < MR ? 2 * (MR - y) - 1 : y >= MH - MR ? 2 * (y - MH + MR) + 1 : 0;
        if (!dy) {
            y = MH - MR - 1;
            continue;
        }
        for (int x = p.a.x1; x <= p.a.x2; x++) {
            int dx = x < MR ? 2 * (MR - x) - 1 : x >= MW - MR ? 2 * (x - MW + MR) + 1 : 0, r2 = dx * dx + dy * dy;
            if (!dx) {
                x = MW - MR - 1;
                continue;
            }
            if (r2 < (2 * MR - 2) * (2 * MR - 2)) continue;
            mix(at(&p, x, y), skin.c, 256 - ot_clamp256((2 * MR + 1) * 128 - ot_isqrt(r2 * 256) * 8));
        }
    }
}
static void qs_look(int x, int y) {
    if (q_eye[0].px == x && q_eye[0].py == y) return;
    for (int k = 0; k < 2; k++) {
        q_eye[k].px = x;
        q_eye[k].py = y;
        eye_dirty(q_face, &q_eye[k]);
    }
}
static void bright_paint(int v) {
    if (v == q_bright) return;
    q_bright = v;
    dirty(q_face, BX - 8, BY - 8, BX + BW + 8, BY + 8);
}
static void blink_qs_refresh(void);
static void bright_cb(lv_event_t *e) {
    static int v;
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING) {
        lv_point_t p = { 0, 0 };
        lv_indev_t *in = lv_indev_active();
        if (in) lv_indev_get_point(in, &p);
        int n = (p.x - BX) * 40 / BW;
        n = n < 1 ? 1 : n > 40 ? 40 : n;
        q_drag = 1;
        qs_look((p.x - 180) / 8, 14);
        if (n != v || c == LV_EVENT_PRESSED) ui_backlight(n);
        v = n;
        bright_paint(v);
    } else if ((c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) && q_drag) {
        q_drag = 0;
        ui_set_brightness(v);
        qs_look(0, 14);
    }
}
static void tooth_cb(lv_event_t *e) {
    tooth_t *b = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    if (c == LV_EVENT_PRESSED) qs_look((b->cx - 180) / 9, b->cy > 200 ? 16 : 12);   /* they look at what is touched */
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST) qs_look(0, 14);
    else if (c == LV_EVENT_LONG_PRESSED && ui_press_travel() < 24) quicksettings_null_action(b->id, 1);
    else if (c == LV_EVENT_SHORT_CLICKED && ui_press_travel() < 24) {
        quicksettings_null_action(b->id, 0);
        blink_qs_refresh();
    }
}
static void tooth_glyph(tooth_t *b, const char *g) {
    if (!strcmp(lv_label_get_text(b->glyph), g)) return;
    lv_label_set_text(b->glyph, g);
    lv_obj_set_style_text_font(b->glyph, (unsigned char)g[0] < 128 ? &font_blink_28 : TF(QS_ICON_28), 0);
    lv_obj_align(b->glyph, LV_ALIGN_CENTER, 0, b->cy > 200 ? -20 : 0);
}
static void blink_qs_refresh(void) {
    if (!q_root || !q_n || screen_current() != SCR_QUICK || q_drag) return;
    bright_paint(ui_get_brightness());
    int wifi = wifi_radio_live() > 0, bt = bt_state(), mode = ui_get_source_mode(), left = 0;
    int timer = ui_sleep_state(&left);
    for (int i = 0; i < q_n; i++) {
        tooth_t *b = &q_t[i];
        const qs_item_t *it = quicksettings_item(b->id);
        int on = b->id == 0 ? wifi : b->id == 1 ? bt : quicksettings_item_active(b->id);
        if (it && it->code[0] == 't') {
            char t[24];
            on = timer != 0;
            if (timer == 1) snprintf(t, sizeof t, "%d min", (left + 59) / 60);
            else snprintf(t, sizeof t, "%s", it->name);
            ot_put(b->name, t);
        }
        if (on != b->on) {
            b->on = on;
            lv_obj_set_style_bg_color(b->tile, theme_color_from_rgb(on == 1 ? SUN : on == BT_TURNING_ON ? 0xFFEDB0 : EYE), 0);
        }
        tooth_glyph(b, b->id == 4 && mode == 0 ? "\xEF\x83\xAC" : quicksettings_item_glyph(b->id));
    }
}
static void blink_qs_build(void) {
    if (!q_root) return;
    for (int i = 0; i < q_n; i++) if (q_t[i].tile) lv_obj_delete(q_t[i].tile);
    memset(q_t, 0, sizeof q_t);
    int ids[QS_MAX_ITEMS], n = quicksettings_items_load(ids);
    if (n > TEETH) n = TEETH;
    q_n = n;
    for (int i = 0; i < n; i++) {
        tooth_t *b = &q_t[i];
        const qs_item_t *it = quicksettings_item(ids[i]);
        int up = i < (n + 1) / 2, cols = up ? (n + 1) / 2 : n / 2, c = up ? i : i - (n + 1) / 2;
        int wide = cols > 4 ? 66 : (286 - 6 * (cols - 1)) / cols, x = (MW - wide * cols - 6 * (cols - 1)) / 2 + c * (wide + 6);
        b->id = ids[i];
        b->on = -9;
        b->cx = MX + x + wide / 2;
        b->cy = up ? MY + 47 : MY + MH - 47;
        b->tile = ot_plain(q_mouth, x, up ? -20 : 102, wide, 114);   /* its root is outside the mouth, which cuts it straight */
        lv_obj_add_flag(b->tile, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(b->tile, 18, 0);
        lv_obj_set_style_bg_opa(b->tile, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(b->tile, 200, LV_STATE_PRESSED);
        b->glyph = dark(ot_text(b->tile, "", TF(QS_ICON_28)));
        b->name = dark(ot_text(b->tile, it ? it->name : "", &font_blink_15));
        lv_label_set_long_mode(b->name, LV_LABEL_LONG_DOT);
        lv_obj_update_layout(b->name);
        if (lv_obj_get_width(b->name) > wide) lv_obj_set_style_text_letter_space(b->name, -1, 0);
        lv_obj_set_size(b->name, wide, lv_font_get_line_height(&font_blink_15));
        lv_obj_set_style_text_align(b->name, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(b->name, LV_ALIGN_CENTER, 0, up ? 30 : 10);
        ui_on(b->tile, tooth_cb, LV_EVENT_ALL, b, "simple.qs.item", UI_CORE);
    }
    blink_qs_refresh();
    painted(q_mouth, 0, MH, gum_draw, NULL, 0);
}
static void blink_qs_battery(int pct, int charging) {
    q_pct = pct;
    q_chg = charging;
    if (!q_batt) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? "%s" : "%s %d%%", ot_batt_glyph(pct, charging), pct > 100 ? 100 : pct);
    ot_put(q_batt, b);
}
static void blink_qs_create(lv_obj_t *root) {
    q_root = root;
    q_n = 0;
    q_face = painted(root, 0, W, qs_draw, NULL, 1);
    q_mouth = ot_plain(root, MX, MY, MW, MH);
    kit_bare(q_mouth);
    lv_obj_set_style_bg_color(q_mouth, theme_color_from_rgb(INK), 0);
    lv_obj_set_style_bg_opa(q_mouth, LV_OPA_COVER, 0);
    lv_obj_t *sun = dark(ot_text(root, "\xEF\x86\x85", &font_dunkel_icons_22));
    lv_obj_update_layout(sun);
    lv_obj_set_pos(sun, 110 - lv_obj_get_width(sun) / 2, BY - lv_obj_get_height(sun) / 2);
    q_batt = dark(ot_text(root, "", TF(UI_12)));
    lv_obj_align(q_batt, LV_ALIGN_TOP_MID, 0, 331);
    lv_obj_t *hit = touch(root, BX - 36, BY - 16, BW + 60, 34);
    lv_obj_remove_flag(hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    ui_on(hit, bright_cb, LV_EVENT_ALL, NULL, "qs.brightness", UI_CORE);
    blink_qs_battery(q_pct, q_chg);
    blink_qs_build();
}
static int blink_qs_owns(int x, int y) {
    return screen_current() == SCR_QUICK && x >= BX - 36 && x < BX + BW + 24 && y >= BY - 16 && y < BY + 18;
}

/* ---- volume ------------------------------------------------------------------------------------------------------- */
static lv_obj_t *v_hit, *v_num, *v_face;
static mouth_t *v_mouth;
static eye_t v_eye[2] = { { 104, 104, 66, 0, 0, 46, 0 }, { 256, 104, 66, 0, 0, 46, 0 } };
static int v_val;
static void (*v_close)(void);
static int blink_volume_get(void) {
    return v_val;
}
static void vol_draw(lv_event_t *e) {
    pen_t p;
    if (!pen_begin(e, &p)) return;
    ink_t skin, lid;
    skins(&skin, &lid);
    box(&p, 0, 0, W, W, skin);
    eye(&p, &v_eye[0], NULL, lid);
    eye(&p, &v_eye[1], NULL, lid);
    if (v_mouth) mouth_draw(&p, v_mouth, ink(INK));
}
static void blink_volume_set(int v) {               /* louder: a wider mouth and smaller pupils */
    char b[8];
    v_val = v < 0 ? 0 : v > VOL_MAX ? VOL_MAX : v;
    if (!v_num) return;
    snprintf(b, sizeof b, "%d", v_val);
    if (!strcmp(lv_label_get_text(v_num), b)) return;
    lv_label_set_text(v_num, b);
    int pr = 46 - 29 * v_val / VOL_MAX, rx = 58 + 40 * v_val / VOL_MAX, ry = 42 + 36 * v_val / VOL_MAX, cy = 256, lid = v_val ? 0 : HALF;
    for (int k = 0; k < 2; k++) if (v_eye[k].pr != pr || v_eye[k].lid != lid) {
        v_eye[k].pr = pr;
        v_eye[k].lid = lid;
        eye_dirty(v_face, &v_eye[k]);
    }
    if (!v_mouth) return;
    mouth_none(v_mouth);
    for (int s = (180 - rx) * 4; s < (180 + rx) * 4; s++) {
        int d = 2 * (s - 720) + 1, h = ry * 16 * ot_isqrt((rx * rx * 64 - d * d) * 16) / (rx * 32);   /* half its height here, 1/16 px */
        v_mouth->top[s / 4][s % 4] = (int16_t)(cy * 16 - h);
        v_mouth->end[s / 4][s % 4] = (int16_t)(cy * 16 + h);
    }
    dirty(v_face, 180 - 100, cy - 80, 180 + 100, cy + 80);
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
        blink_volume_set(v0 + (y0 - p.y) * VOL_MAX / 220);
        if (v_val != was) lv_obj_send_event(v_hit, LV_EVENT_VALUE_CHANGED, NULL);
    } else if (c == LV_EVENT_SHORT_CLICKED && !moved && abs(p.x - x0) < 20) v_close();
}
static lv_obj_t *blink_volume_build(lv_obj_t *sheet, void (*close)(void)) {
    v_close = close;
    lv_obj_set_size(sheet, W, W);
    v_mouth = lv_malloc(sizeof *v_mouth);
    if (v_mouth) mouth_none(v_mouth);
    v_face = painted(sheet, 0, W, vol_draw, NULL, 1);
    v_num = ot_text(sheet, "", &font_blink_92);
    lv_obj_align(v_num, LV_ALIGN_TOP_MID, 0, 0);
    baseline(v_num, &font_blink_92, 286);
    v_hit = touch(sheet, 0, 0, W, W);
    lv_obj_remove_flag(v_hit, LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(v_hit, vol_cb, LV_EVENT_ALL, NULL);
    blink_volume_set(v_val);
    return v_hit;
}

/* ---- standby: asleep ---------------------------------------------------------------------------------------------- */
static lv_obj_t *s_clock, *s_date, *s_batt, *s_track;
static int s_pct = -1, s_chg;
static void saver_draw(lv_event_t *e) {
    static const bow_t SHUT[2] = { { 62, 96, 104, 44, 11 }, { 202, 96, 104, 44, 11 } };
    pen_t p;
    if (!pen_begin(e, &p)) return;
    box(&p, 0, 0, W, W, ink(NIGHT));
    for (int k = 0; k < 2; k++) bow(&p, &SHUT[k], 0, SHUT[k].len, ink(MOON));
}
static void blink_saver_battery(int pct, int charging) {
    s_pct = pct;
    s_chg = charging;
    if (!s_batt) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? " " : charging ? "Charging %d%%" : "Battery %d%%", pct > 100 ? 100 : pct);
    ot_put(s_batt, b);
}
static void blink_saver_clock(const char *t, const char *date) {
    if (!s_clock) return;
    ot_put(s_clock, t && t[0] ? t : "--:--");
    ot_put(s_date, date ? date : "");
}
static void blink_saver_track(const char *title, const char *artist) {
    if (!s_track) return;
    char b[256];
    snprintf(b, sizeof b, "%s%s%s", title ? title : "", title && title[0] && artist && artist[0] ? " \xE2\x80\xA2 " : "", artist ? artist : "");
    ot_put(s_track, b);
}
static lv_obj_t *night(lv_obj_t *root, const lv_font_t *f, int y) {
    lv_obj_t *l = ot_text(root, "", f);
    lv_obj_set_style_text_color(l, theme_color_from_rgb(MOON), 0);
    kit_bare(l);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 0);
    baseline(l, f, y);
    return l;
}
static void blink_saver_create(lv_obj_t *root) {
    lv_obj_set_style_bg_image_src(root, NULL, 0);
    painted(root, 0, W, saver_draw, NULL, 1);
    s_clock = night(root, &font_blink_84, 234);
    s_date = night(root, TF(UI_20), 268);
    s_track = night(root, TF(UI_18), 296);
    lv_label_set_long_mode(s_track, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_track, 230, lv_font_get_line_height(TF(UI_18)));
    lv_obj_set_style_text_align(s_track, LV_TEXT_ALIGN_CENTER, 0);
    s_batt = night(root, TF(UI_14), 324);
    blink_saver_battery(s_pct, s_chg);
}

const own_theme_t theme_own_blink = {
    blink_home_create, blink_home_clock, blink_home_weather, blink_home_status, blink_home_track, blink_home_art, blink_home_apply, blink_home_owns, blink_screen,
    blink_colours, NULL, blink_sheet, sheet_edge,
    blink_qs_create, blink_qs_build, blink_qs_refresh, blink_qs_battery, blink_qs_owns,
    blink_volume_build, blink_volume_get, blink_volume_set,
    blink_saver_create, blink_saver_clock, blink_saver_battery, blink_saver_track
};
