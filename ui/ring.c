/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Ring: the cover is a planet and a song is its day. The sun rises bottom left, stands on top in the middle of the song and sets
 * bottom right; the light on the cover follows it, and so do the shadows of the buttons. Menus lie on the same cover, blurred and
 * dark, with the sun on it. Levels (Quick settings, volume, the battery in standby) are phases of a moon.
 *
 * The cover is laid on the ball once a song. The light is worked out on a grid of 8 px and only spread over the pixels in between, every
 * two seconds; the sun moves once a second and repaints the few pixels around it. Nothing runs while the music rests.
 *
 * It is built on Dunkel (th_dunkel() is true): sheets, gestures and every screen not drawn here are Dunkel's. */
#include "sendsign.h"
#include "own_theme.h"
#include "lvgl/src/misc/lv_area_private.h"
#include "lvgl/src/misc/lv_text_private.h"
#include "config.h"
#include "disco.h"
#include "disco_home.h"
#include "dunkel.h"
#include "fb_pan.h"
#include "ipc.h"
#include "quicksettings.h"
#include "ring.h"
#include "screens.h"
#include "simple_theme.h"
#include "theme.h"
#include "theme_kit.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(font_ring_15)
LV_FONT_DECLARE(font_ring_17)
LV_FONT_DECLARE(font_ring_19)
LV_FONT_DECLARE(font_ring_21)
LV_FONT_DECLARE(font_ring_23)
LV_FONT_DECLARE(font_ring_27)
LV_FONT_DECLARE(font_ring_31)
LV_FONT_DECLARE(font_ring_36)
LV_FONT_DECLARE(font_ring_104)
LV_FONT_DECLARE(font_ring_152)
LV_FONT_DECLARE(font_dunkel_icons_26)
LV_FONT_DECLARE(font_dunkel_icons_40)
extern const lv_font_t font_weather16;

#define W 360
#define BALL 158                                    /* the planet */
#define ORBIT 168                                   /* the sun's way round it */
#define CELL 8
#define N (W / CELL)                                /* the grid has N + 1 nodes each way */
#define PI 3.14159265f

/* ---- colours ------------------------------------------------------------------------------------------------------- */
#define FAST __attribute__((optimize("O2")))         /* the loops over the whole picture; the rest is built for size */
static inline __attribute__((always_inline)) uint32_t mix(uint32_t a, uint32_t b, int t) {   /* t/256 of a over b */
    uint32_t s = (uint32_t)t, r = 256 - s;
    return ((((a & 0xFF00FFu) * s + (b & 0xFF00FFu) * r) >> 8) & 0xFF00FFu) | ((((a & 0xFF00u) * s + (b & 0xFF00u) * r) >> 8) & 0xFF00u);
}
static float clampf(float v) {
    return v < 0 ? 0 : v > 1 ? 1 : v;
}
static uint32_t g_night = 0x0D0A16, g_space = 0x07050C;   /* the cover's own dark, behind words and buttons; and around the planet */

/* ---- the day: where the sun is and what it does ---------------------------------------------------------------------- */
typedef struct {
    int sx, sy;                                     /* the sun, in 1/8 px */
    float dx, dy, dz;                               /* where its light comes from */
    float dark, gain, warm, high;                   /* light on the far side, what the near side has more, 0..1: how low, how high */
    uint32_t sun;                                   /* its colour */
    int q;                                          /* 0..65535: how much of the day has gone */
} day_t;
static void day_set(day_t *d, int q) {
    float t = (float)(q < 0 ? 0 : q > 65535 ? 65535 : q) / 65535, a = (135 + 270 * t) * PI / 180;
    d->q = q;
    d->sx = (int)((180 + ORBIT * cosf(a)) * 8 + 0.5f);
    d->sy = (int)((180 + ORBIT * sinf(a)) * 8 + 0.5f);
    if (!cfg_get_int("ring_day", 1)) {              /* always noon */
        t = 0.5f;
        a = PI * 1.5f;
    }
    d->high = sinf(PI * t);
    d->warm = powf(1 - d->high, 1.6f);
    float x = cosf(a), y = sinf(a), z = 0.12f + 1.05f * d->high, n = sqrtf(x * x + y * y + z * z);
    d->dx = x / n;
    d->dy = y / n;
    d->dz = z / n;
    d->dark = 0.46f - 0.04f * d->high;
    d->gain = 0.86f + 0.14f * d->high - d->dark;
    uint32_t acc = theme_rgb(THEME_CLR_ACCENT_PRIMARY);
    d->sun = mix(mix(0xFF9A3C, acc, 170), mix(acc, 0xFFFFFF, 30), (int)(256 * clampf(d->warm * 1.05f)));
}
static float day_light(const day_t *d, float x, float y, float z) {   /* 0..1: how far a place on a ball is in the sun */
    float s = clampf((x * d->dx + y * d->dy + z * d->dz + 0.34f) / 1.26f);
    return s * s * (3 - 2 * s);
}
static void day_tint(const day_t *d, float *c) {    /* a low sun takes the blue out: how much of blue, green and red stays in full light */
    for (int k = 0; k < 3; k++) c[k] = 1 - 0.42f * d->warm * (1 - (float)(d->sun >> (8 * k) & 255) / 255);
}
/* the sun and the glow around it, onto rows and columns of a picture as wide as the screen */
static void sun_paint(uint32_t *px, const day_t *d, int r8, int glow, int x1, int y1, int x2, int y2) {
    uint8_t lut[257];
    int cx = d->sx, cy = d->sy, g8 = glow * 8, a0 = (int)(256 * (0.46f + 0.26f * d->high));
    for (int i = 0; i <= 256; i++) {
        float t = 1 - sqrtf((float)i / 256);
        lut[i] = (uint8_t)LV_MIN(255, (int)((float)a0 * t * t));
    }
    x1 = LV_MAX(x1, (cx - g8) / 8);
    x2 = LV_MIN(x2, (cx + g8) / 8);
    y1 = LV_MAX(y1, (cy - g8) / 8);
    y2 = LV_MIN(y2, (cy + g8) / 8);
    int core = r8 * r8, out = (r8 + 8) * (r8 + 8), edge = (int)(150 + 100 * d->warm);
    for (int y = y1; y <= y2; y++) {
        int dy = y * 8 + 4 - cy;
        for (int x = x1; x <= x2; x++) {
            int dx = x * 8 + 4 - cx, q = dx * dx + dy * dy;
            uint32_t *p = &px[y * W + x];
            if (q >= core - 8 * r8 && q < g8 * g8) *p = mix(d->sun, *p & 0xFFFFFFu, lut[q / (g8 * g8 / 256 + 1)]);
            if (q < out) {
                int in = q * 256 / core;            /* white hot in the middle */
                uint32_t c = mix(d->sun, 0xFFFFFF, in > 256 ? edge : in * edge / 256);
                *p = q <= core - 8 * r8 ? c : mix(c, *p & 0xFFFFFFu, ot_clamp256((r8 + 4 - ot_isqrt(q)) * 32));
            }
            *p |= 0xFF000000u;
        }
    }
}

/* ---- the cover ------------------------------------------------------------------------------------------------------- */
static struct {
    const uint8_t *px;
    int bpp, stride, side, ox, oy;
} C;
#define BANDS 96
static int h_isidle;
static uint8_t c_bands[BANDS * BANDS * 3];          /* no cover: a planet with bands of cloud */
static void bands_make(void) {
    uint32_t acc = theme_rgb(THEME_CLR_ACCENT_PRIMARY), light = mix(0xFFFFFF, acc, 70), deep = mix(acc, 0x1A1030, 90);
    for (int y = 0; y < BANDS; y++) for (int x = 0; x < BANDS; x++) {
        float v = (float)y / BANDS + 0.014f * sinf((float)x * 0.13f + (float)y * 0.21f) + 0.008f * sinf((float)x * 0.31f);
        float t = 0.5f + 0.27f * sinf(v * 19) + 0.17f * sinf(v * 41 + 1.3f) + 0.08f * sinf(v * 87);
        uint32_t c = t > 0.5f ? mix(light, acc, (int)(512 * clampf(t - 0.5f)) * 3 / 4) : mix(acc, deep, (int)(512 * clampf(t)));
        for (int k = 0; k < 3; k++) c_bands[(y * BANDS + x) * 3 + k] = (uint8_t)(c >> (8 * k));
    }
    C.px = c_bands;
    C.bpp = 3;
    C.stride = BANDS * 3;
    C.side = BANDS;
}
static void cover_take(void) {
    const lv_image_dsc_t *d = ui_current_sharp_img() ? ui_current_sharp_img() : ui_current_cover_dsc();
    memset(&C, 0, sizeof C);
    if (d && !ui_art_is_default() && !h_isidle) {
        lv_color_format_t cf = d->header.cf;
        int bpp = cf == LV_COLOR_FORMAT_RGB888 ? 3 : cf == LV_COLOR_FORMAT_XRGB8888 || cf == LV_COLOR_FORMAT_ARGB8888 ? 4 : 0;
        if (bpp && d->data && d->header.w > 8 && d->header.h > 8) {
            C.px = d->data;
            C.bpp = bpp;
            C.stride = d->header.stride ? (int)d->header.stride : (int)d->header.w * bpp;
            C.side = LV_MIN(d->header.w, d->header.h);
            C.ox = ((int)d->header.w - C.side) / 2;
            C.oy = ((int)d->header.h - C.side) / 2;
        }
    }
    if (!C.px) bands_make();
}
FAST static uint32_t cover_at(int u, int v) {            /* 16.16 pixels of the cover, with the four around it mixed */
    int m = (C.side - 1) << 16;
    u = u < 0 ? 0 : u >= m ? m - 1 : u;
    v = v < 0 ? 0 : v >= m ? m - 1 : v;
    const uint8_t *p = C.px + (size_t)((v >> 16) + C.oy) * (size_t)C.stride + (size_t)((u >> 16) + C.ox) * (size_t)C.bpp, *q = p + C.stride;
    int fx = u >> 8 & 255, fy = v >> 8 & 255, a = (256 - fx) * (256 - fy), b = fx * (256 - fy), c = (256 - fx) * fy, d = fx * fy, n = C.bpp;
    return (uint32_t)((p[0] * a + p[n] * b + q[0] * c + q[n] * d) >> 16) |
           (uint32_t)((p[1] * a + p[n + 1] * b + q[1] * c + q[n + 1] * d) >> 16) << 8 |
           (uint32_t)((p[2] * a + p[n + 2] * b + q[2] * c + q[n + 2] * d) >> 16) << 16;
}

/* ---- the picture of Music: planet, orbit, shadows, sun ------------------------------------------------------------------ */
static uint32_t *h_tex, *h_px;                      /* the cover on the ball, unlit; the finished picture */
static lv_image_dsc_t h_dsc, b_dsc;
static uint8_t h_half[W], h_calm[W];                /* half the ball's width in each row; and up to where its rim has no shine */
static float h_node[N + 1][N + 1][3];               /* the ball's surface at the nodes: which way it looks */
static uint8_t *h_rim, *h_cov;                      /* by the square of the distance from the middle: shine, and how much of the pixel is ball */
#define R2(dx, dy) (((dx) * (dx) + (dy) * (dy)) >> 4)      /* of twice the distance */
#define R2_END (((2 * BALL + 3) * (2 * BALL + 3) >> 4) + 1)
static int h_light[4][N + 1][N + 1];                /* 16.16: blue, green, red; 0..256: the side the sun is on */
typedef struct {
    uint16_t x, at;                                 /* at: 0..65535 along the way */
    uint8_t lit, dim;                               /* how much of the pixel the line covers: travelled, and still to go */
} track_t;
static track_t *h_ring;
static int h_ring_row[W + 1];
static day_t D;                                     /* the light on screen */

static void geometry(void) {                        /* once */
    h_rim = calloc(R2_END + 1, 1);
    h_cov = calloc(R2_END + 1, 1);
    if (!h_rim || !h_cov) return;
    for (int i = 0; i <= R2_END; i++) {
        float r = sqrtf((float)i * 16 + 8) / 2, z = r < BALL ? sqrtf(1 - r * r / (BALL * BALL)) : 0;
        h_rim[i] = (uint8_t)(255 * 0.62f * powf(1 - z, 3.2f));
        h_cov[i] = (uint8_t)(255 * clampf(BALL + 0.5f - r));
    }
    for (int y = 0; y < W; y++) {
        float d = fabsf((float)y + 0.5f - 180), out = BALL + 1.0f, in = BALL * 0.80f;
        h_half[y] = (uint8_t)(d < out ? sqrtf(out * out - d * d) + 0.5f : 0);
        h_calm[y] = (uint8_t)(d < in ? sqrtf(in * in - d * d) : 0);
    }
    for (int j = 0; j <= N; j++) for (int i = 0; i <= N; i++) {
        float x = (float)(i * CELL - 180) / BALL, y = (float)(j * CELL - 180) / BALL, r2 = x * x + y * y;
        float k = r2 > 1 ? 1 / sqrtf(r2) : 1;
        h_node[j][i][0] = x * k;
        h_node[j][i][1] = y * k;
        h_node[j][i][2] = r2 > 1 ? 0 : sqrtf(1 - r2);
    }
    int n = 0, cap = 9000;
    h_ring = malloc((size_t)cap * sizeof *h_ring);
    for (int y = 0; y < W; y++) {
        h_ring_row[y] = n;
        for (int x = 0; x < W && h_ring && n < cap; x++) {
            float dx = (float)x + 0.5f - 180, dy = (float)y + 0.5f - 180, r = sqrtf(dx * dx + dy * dy), e = fabsf(r - ORBIT);
            if (e > 3) continue;
            float a = atan2f(dy, dx) * 180 / PI - 135;
            if (a < 0) a += 360;
            if (a > 270) {                          /* the round ends */
                float ex = ORBIT * 0.70710678f, sx = a > 315 ? -ex : ex;
                e = sqrtf((dx - sx) * (dx - sx) + (dy - ex) * (dy - ex));
                a = a > 315 ? 0 : 270;
            }
            float lit = clampf(2.4f - e), dim = clampf(1.6f - e);
            if (lit <= 0) continue;
            h_ring[n++] = (track_t){ (uint16_t)x, (uint16_t)(a * 65535 / 270), (uint8_t)(255 * lit), (uint8_t)(255 * dim) };
        }
    }
    h_ring_row[W] = n;
}
/* the cover onto the ball: its middle a little nearer than its edge, and darker where the words are */
FAST static void planet_bake(void) {
    static int turn[(2 * BALL + 3) * (2 * BALL + 3) / 32 + 2];
    static int side;
    if (!h_tex || !C.px) return;
    if (side != C.side) {
        side = C.side;
        for (int i = 0; i < (int)(sizeof turn / sizeof *turn); i++) {
            float r = sqrtf((float)i * 32 + 16) / (2 * BALL), f = 0.65f + 0.35f * asinf(r > 1 ? 1 : r) / (PI / 2) / r;
            turn[i] = (int)((float)side * f / (4 * BALL) * 65536);
        }
    }
    int mid = C.side << 15;
    for (int y = 180 - BALL - 1; y <= 180 + BALL; y++) {
        int dy = 2 * y + 1 - W, h = h_half[y];
        float t = (float)(y - 165) / 170;           /* the shade behind title and buttons, and the one behind the clock */
        float s = t <= 0 ? 0 : t < 0.42f ? 0.70f * t / 0.42f : t < 0.62f ? 0.70f + 0.04f * (t - 0.42f) / 0.2f : 0.74f - 0.24f * (t - 0.62f) / 0.38f;
        if (y < 84) s = 0.5f * (float)(84 - y) / 62;
        int shade = 256 - (int)(256 * s);
        uint32_t *o = h_tex + y * W;
        for (int x = 180 - h; x < 180 + h; x++) {
            int dx = 2 * x + 1 - W, i = (dx * dx + dy * dy) >> 5, k = turn[LV_MIN(i, (int)(sizeof turn / sizeof *turn) - 1)];
            uint32_t c = cover_at(mid + dx * k, mid + dy * k);
            o[x] = shade < 256 ? mix(c, g_night, shade) : c;
        }
    }
}
static void light_grid(void) {
    float tint[3], cx = D.dx, cy = D.dy, m = sqrtf(cx * cx + cy * cy);
    day_tint(&D, tint);
    if (m > 0) {
        cx /= m;
        cy /= m;
    }
    for (int j = 0; j <= N; j++) for (int i = 0; i <= N; i++) {
        const float *v = h_node[j][i];
        float s = day_light(&D, v[0], v[1], v[2]), f = (D.dark + D.gain * s) * 65536;
        for (int k = 0; k < 3; k++) h_light[k][j][i] = (int)(f * (1 - (1 - tint[k]) * s));
        h_light[3][j][i] = (int)(256 * clampf((v[0] * cx + v[1] * cy + 0.35f) / 1.2f));
    }
}
/* the shadows of the three buttons: soft shapes of their signs */
#define SH 72
static struct {
    uint8_t *a;
    int w, h, dx, dy;                               /* its corner from the button's middle */
} h_shape[4];                                       /* previous, play, pause, next */
static void shape_make(int k, const char *sign, const lv_font_t *f) {
    uint32_t i = 0, cp = lv_text_encoded_next(sign, &i);
    lv_font_glyph_dsc_t g;
    if (!lv_font_get_glyph_dsc(f, &g, cp, 0) || g.box_w + 12 > SH || g.box_h + 12 > SH) return;
    lv_draw_buf_t *b = lv_draw_buf_create(g.box_w, g.box_h, LV_COLOR_FORMAT_A8, 0);
    uint8_t *a = calloc(SH * SH, 1), *t = calloc(SH * SH, 1);
    const lv_draw_buf_t *got = b ? lv_font_get_glyph_bitmap(&g, b) : NULL;
    if (got && a && t) {
        int w = g.box_w + 12, h = g.box_h + 12;
        for (int y = 0; y < g.box_h; y++) memcpy(a + (y + 6) * SH + 6, got->data + (size_t)y * got->header.stride, g.box_w);
        for (int pass = 0; pass < 2; pass++) {
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                int s = 0;
                for (int d = -1; d <= 1; d++) if (x + d >= 0 && x + d < w) s += a[y * SH + x + d];
                t[y * SH + x] = (uint8_t)(s / 3);
            }
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                int s = 0;
                for (int d = -1; d <= 1; d++) if (y + d >= 0 && y + d < h) s += t[(y + d) * SH + x];
                a[y * SH + x] = (uint8_t)(s / 3);
            }
        }
        h_shape[k].a = a;
        h_shape[k].w = w;
        h_shape[k].h = h;
        h_shape[k].dx = -w / 2;
        h_shape[k].dy = -h / 2;
        a = NULL;
    }
    if (got) lv_font_glyph_release_draw_data(&g);
    if (b) lv_draw_buf_destroy(b);
    free(a);
    free(t);
}
#define BTN_Y 310
#define BTN_DX 66
static int h_shadows, h_playing;
static void shadows_paint(int x1, int y1, int x2, int y2) {
    if (!h_shadows || y2 < BTN_Y - 50) return;
    for (int b = 0; b < 3; b++) {
        int k = b == 0 ? 0 : b == 2 ? 3 : h_playing ? 2 : 1, cx = 180 + (b - 1) * BTN_DX;
        if (!h_shape[k].a) continue;
        float vx = (float)cx - (float)D.sx / 8, vy = BTN_Y - (float)D.sy / 8, m = sqrtf(vx * vx + vy * vy), len = (5 + 6 * (1 - D.high)) / (m > 1 ? m : 1);
        int ox = cx + h_shape[k].dx + (int)lroundf(vx * len), oy = BTN_Y + h_shape[k].dy + (int)lroundf(vy * len + 1.5f);
        for (int y = LV_MAX(oy, y1); y < oy + h_shape[k].h && y <= y2; y++) for (int x = LV_MAX(ox, x1); x < ox + h_shape[k].w && x <= x2; x++) {
            int a = h_shape[k].a[(y - oy) * SH + x - ox] * 3 / 4;
            if (a) h_px[y * W + x] = mix(0, h_px[y * W + x] & 0xFFFFFFu, a) | 0xFF000000u;
        }
    }
}
/* the finished picture within these columns and rows */
FAST static void day_paint(int x1, int y1, int x2, int y2) {
    if (!h_px || !h_tex) return;
    x1 = LV_MAX(x1, 0);
    y1 = LV_MAX(y1, 0);
    x2 = LV_MIN(x2, W - 1);
    y2 = LV_MIN(y2, W - 1);
    uint32_t space = g_space | 0xFF000000u, dim = mix(theme_rgb(THEME_CLR_ACCENT_PRIMARY), 0xFFFFFF, 90);
    for (int y = y1; y <= y2; y++) {
        uint32_t *o = h_px + y * W;
        const uint32_t *t = h_tex + y * W;
        int h = h_half[y], l = LV_MAX(180 - h, x1), r = LV_MIN(180 + h - 1, x2), j = y / CELL, f = y % CELL;
        for (int x = x1; x <= x2 && x < 180 - h; x++) o[x] = space;
        for (int x = LV_MAX(x1, 180 + h); x <= x2; x++) o[x] = space;
        for (int x = l; x <= r;) {                  /* the cover in the light */
            int i = x / CELL, at = x - i * CELL, end = LV_MIN(r, i * CELL + CELL - 1), v[3], e[3];
            for (int k = 0; k < 3; k++) {
                int a = h_light[k][j][i] * (CELL - f) + h_light[k][j + 1][i] * f, b = h_light[k][j][i + 1] * (CELL - f) + h_light[k][j + 1][i + 1] * f;
                e[k] = (b - a) / (CELL * CELL);
                v[k] = a / CELL + e[k] * at;
            }
            for (; x <= end; x++) {
                uint32_t p = t[x];
                o[x] = 0xFF000000u | ((p >> 16 & 255) * (uint32_t)v[2] & 0xFF0000u) | ((p >> 8 & 255) * (uint32_t)v[1] >> 16) << 8 | (p & 255) * (uint32_t)v[0] >> 16;
                v[0] += e[0];
                v[1] += e[1];
                v[2] += e[2];
            }
        }
        int calm = h_calm[y], dy = 2 * y + 1 - W;
        for (int x = l; x <= r;) {                  /* its rim: it shines where the sun is, and ends softly */
            if (x >= 180 - calm && x < 180 + calm) {
                x = 180 + calm;
                continue;
            }
            int c = x / CELL, at = x - c * CELL, end = LV_MIN(r, c * CELL + CELL - 1);
            if (x < 180 - calm) end = LV_MIN(end, 180 - calm - 1);
            int a = h_light[3][j][c] * (CELL - f) + h_light[3][j + 1][c] * f, b = h_light[3][j][c + 1] * (CELL - f) + h_light[3][j + 1][c + 1] * f, side = a * CELL + (b - a) * at;
            for (; x <= end; x++, side += b - a) {
                int dx = 2 * x + 1 - W, i = LV_MIN(R2(dx, dy), R2_END), cov = h_cov[i], shine = h_rim[i] * side >> 14;
                if (!shine && cov == 255) continue;
                uint32_t p = shine ? mix(D.sun, o[x] & 0xFFFFFFu, shine) : o[x] & 0xFFFFFFu;
                o[x] = (cov == 255 ? p : mix(p, g_space, cov + (cov >> 7))) | 0xFF000000u;
            }
        }
        if (h_ring) for (int k = h_ring_row[y]; k < h_ring_row[y + 1]; k++) {
            const track_t *w = &h_ring[k];
            if (w->x < x1 || w->x > x2) continue;
            uint32_t p = o[w->x] & 0xFFFFFFu;
            o[w->x] = (D.q >= 0 && w->at <= D.q ? mix(D.sun, p, w->lit) : w->dim ? mix(dim, p, w->dim * 66 >> 8) : p) | 0xFF000000u;
        }
    }
    shadows_paint(x1, y1, x2, y2);
    if (D.q >= 0) sun_paint(h_px, &D, 76, 28 + (int)(18 * D.high), x1, y1, x2, y2);
}

/* ---- the background of everything else: the cover blurred and dark, the sun without its orbit ------------------------------------- */
static uint32_t *b_px;
static float b_soft[N + 1][N + 1][3];               /* the cover, very soft */
static int b_node[3][N + 1][N + 1];                 /* ... in the light, 8.16 */
static day_t B;
static void soft_make(void) {
    static float t[N + 1][N + 1][3];
    float mean[3] = { 0, 0, 0 };
    int step = (C.side << 16) / N;
    for (int j = 0; j <= N; j++) for (int i = 0; i <= N; i++) {
        float s[3] = { 0, 0, 0 };
        for (int k = 0; k < 4; k++) {
            uint32_t c = cover_at(i * step + (k & 1 ? step / 4 : -step / 4), j * step + (k & 2 ? step / 4 : -step / 4));
            for (int m = 0; m < 3; m++) s[m] += (float)(c >> (8 * m) & 255) / 4;
        }
        for (int m = 0; m < 3; m++) {
            b_soft[j][i][m] = s[m];
            mean[m] += s[m] / ((N + 1) * (N + 1));
        }
    }
    for (int pass = 0; pass < 6; pass++) {          /* three times along the rows, three times along the columns */
        memcpy(t, b_soft, sizeof t);
        for (int j = 0; j <= N; j++) for (int i = 0; i <= N; i++) for (int m = 0; m < 3; m++) {
            float s = 0;
            for (int d = -3; d <= 3; d++) {
                int u = LV_CLAMP(0, i + (pass & 1 ? 0 : d), N), v = LV_CLAMP(0, j + (pass & 1 ? d : 0), N);
                s += t[v][u][m];
            }
            b_soft[j][i][m] = s / 7;
        }
    }
    float top = LV_MAX(mean[0], LV_MAX(mean[1], mean[2])), grey = (mean[0] + mean[1] + mean[2]) / 3;
    g_night = g_space = 0;
    for (int m = 0; m < 3; m++) {
        float c = clampf((grey + (mean[m] - grey) * 1.4f) / (top > 8 ? top : 8)) * LV_MIN(30, 8 + top / 3);
        g_night |= (uint32_t)c << (8 * m);
        g_space |= (uint32_t)(c * 0.5f) << (8 * m);
    }
}
static void bg_day(int q) {
    day_set(&B, q);
    B.sx = 1440 + (B.sx - 1440) * 175 / ORBIT;      /* further out than on Music: it clears the arrow of the headers */
    B.sy = 1440 + (B.sy - 1440) * 175 / ORBIT;
}
static void bg_light(int q) {                       /* the light of now on it */
    float tint[3];
    bg_day(q);
    day_tint(&B, tint);
    for (int j = 0; j <= N; j++) for (int i = 0; i <= N; i++) {
        float x = (float)(i * CELL - 180) / 183, y = (float)(j * CELL - 180) / 183, r2 = x * x + y * y, k = r2 > 1 ? 1 / sqrtf(r2) : 1;
        float s = day_light(&B, x * k, y * k, r2 > 1 ? 0 : sqrtf(1 - r2)), f = 0.50f * (B.dark + B.gain * s);
        float veil = i < N / 2 ? 0.10f + 0.24f * (float)i / (N / 2.0f) : 0.34f;   /* darker towards the names */
        for (int m = 0; m < 3; m++) b_node[m][j][i] = (int)((b_soft[j][i][m] * f * (1 - (1 - tint[m]) * s) * (1 - veil) + (float)(g_night >> (8 * m) & 255) * veil) * 65536);
    }
}
FAST static void bg_paint(int x1, int y1, int x2, int y2) {
    static const uint8_t DITHER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };   /* no steps in the soft colours */
    if (!b_px) return;
    x1 = LV_MAX(x1, 0);
    y1 = LV_MAX(y1, 0);
    x2 = LV_MIN(x2, W - 1);
    y2 = LV_MIN(y2, W - 1);
    for (int y = y1; y <= y2; y++) {
        uint32_t *o = b_px + y * W;
        int j = y / CELL, f = y % CELL;
        for (int x = x1; x <= x2;) {
            int i = x / CELL, at = x - i * CELL, end = LV_MIN(x2, i * CELL + CELL - 1), v[3], e[3];
            for (int k = 0; k < 3; k++) {
                int a = b_node[k][j][i] / CELL * (CELL - f) + b_node[k][j + 1][i] / CELL * f, b = b_node[k][j][i + 1] / CELL * (CELL - f) + b_node[k][j + 1][i + 1] / CELL * f;
                e[k] = (b - a) / CELL;
                v[k] = a + e[k] * at;
            }
            for (; x <= end; x++) {
                int d = DITHER[y & 3][x & 3] << 12;
                o[x] = 0xFF000000u | ((uint32_t)(v[2] + d) & 0xFF0000u) | ((uint32_t)(v[1] + d) >> 16) << 8 | (uint32_t)(v[0] + d) >> 16;
                v[0] += e[0];
                v[1] += e[1];
                v[2] += e[2];
            }
        }
    }
    if (B.q >= 0) sun_paint(b_px, &B, 66, 26 + (int)(12 * B.high), x1, y1, x2, y2);
}
static void image_dsc(lv_image_dsc_t *d, uint32_t *px) {
    memset(d, 0, sizeof *d);
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_XRGB8888;
    d->header.w = d->header.h = W;
    d->header.stride = W * 4;
    d->data = (const uint8_t *)px;
    d->data_size = W * W * 4;
}
static int plain_screen(int scr) {                  /* these draw their own background */
    return scr == SCR_HOME || scr == SCR_NOWPLAYING || scr == SCR_SAVER || scr == SCR_SPHERE;
}
void ring_ground(lv_obj_t *root) {
    if (!b_px || !root) return;
    for (int i = 0; i < SCR_COUNT; i++) if (plain_screen(i) && screen_get_root(i) == root) {
        lv_obj_set_style_bg_image_src(root, NULL, 0);
        return;
    }
    lv_obj_set_style_bg_image_src(root, &b_dsc, 0);
}
/* a part of the background again, over what scrolls below it */
static void veil_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    int down = (int)(intptr_t)lv_event_get_user_data(e);
    lv_area_t box, a, s;
    lv_obj_get_coords(o, &box);
    lv_obj_get_coords(lv_obj_get_screen(o), &s);
    if (!b_px || !layer->draw_buf || !lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    ot_settle(o, layer);
    int h = lv_area_get_height(&box);
    for (int y = a.y1; y <= a.y2; y++) {
        if (y < 0 || y >= W) continue;
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) - layer->buf_area.x1;
        int t = ot_clamp256((down ? box.y2 + 1 - y : y - box.y1 + 1) * 384 / h);
        const uint32_t *p = b_px + y * W;
        for (int x = LV_MAX(a.x1, 0); x <= a.x2 && x < W; x++) d[x] = mix(p[x] & 0xFFFFFFu, d[x] & 0xFFFFFFu, t) | 0xFF000000u;
    }
}
lv_obj_t *ring_veil(lv_obj_t *p, int y, int h, int down) {
    lv_obj_t *o = ot_plain(p, 0, y, W, h);
    kit_bare(o);
    lv_obj_add_event_cb(o, veil_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)down);
    return o;
}

/* ---- moons: how much of one is lit says how much there is ---------------------------------------------------------------------- */
typedef struct {
    int x, y, r;                                    /* its middle and size; x, y are corners of the pixels in the middle */
    int level;                                      /* 0..256 */
    int glass;                                      /* the dark side lets the background through */
} moon_t;
static uint32_t moon_lit(void) {
    return mix(theme_rgb(THEME_CLR_ACCENT_PRIMARY), 0xFFFFFF, 200);
}
static uint32_t moon_ink(void) {
    return mix(g_night, 0x000000, 180);
}
/* pass 0, below the words: the dark side, and black where it is lit; pass 1, above them: the lit side, with what is white turned to dark */
static FAST void moon_draw(lv_obj_t *o, lv_layer_t *layer, const moon_t *m, int pass) {
    lv_area_t box = { m->x - m->r - 1, m->y - m->r - 1, m->x + m->r, m->y + m->r }, a;
    if (!layer->draw_buf || (pass && m->level <= 0) || !lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    ot_settle(o, layer);
    uint32_t lit = moon_lit(), ink = moon_ink(), dark = m->glass ? mix(0x000000, g_night, 60) : mix(g_night, 0xFFFFFF, 236), line = mix(lit, 0xFFFFFF, 128);
    int r = m->r;
    for (int y = a.y1; y <= a.y2; y++) {
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) - layer->buf_area.x1;
        int dy = 2 * (y - m->y) + 1, room = (2 * r + 1) * (2 * r + 1) - dy * dy;
        if (room <= 0) continue;
        int half = ot_isqrt32((uint32_t)LV_MAX(0, 4 * r * r - dy * dy) * 1024), edge = m->x * 64 + half * (m->level * 2 - 256) / 256;   /* 1/64 px: where the light ends */
        int full = m->level >= 256, none = m->level <= 0, last = pass && !full ? LV_MIN(a.x2, edge / 64 + 1) : a.x2;
        for (int x = a.x1; x <= last; x++) {
            int dx = 2 * (x - m->x) + 1, q = dx * dx + dy * dy, in = 256, on = full ? 256 : none ? 0 : ot_clamp256((edge - x * 64) * 4);
            if (q >= (2 * r + 1) * (2 * r + 1)) continue;
            if (pass && !on) continue;
            if (q > (2 * r - 3) * (2 * r - 3)) in = ot_clamp256((2 * r + 1) * 128 - ot_isqrt32((uint32_t)q * 1024) * 4);
            uint32_t p = d[x] & 0xFFFFFFu, c;
            if (!pass) {
                if (on >= 256) c = 0;                   /* the lit side: black, for the words the second pass reads */
                else {
                    c = m->glass ? mix(dark, p, 150) : mix(dark, 0x000000, 256 - ot_clamp256((dx + dy) * 60 / (2 * r) + 40));
                    if (m->glass && q > (2 * r - 4) * (2 * r - 4)) c = mix(line, c, 70);
                    if (on) c = mix(0, c, on);
                }
            } else {
                int t = (int)(p >> 8 & 255), s = (dx * 5 + dy * 6) * 32 / r / 8;      /* white words are 255 on black; the moon is a little darker on its far side */
                if (on < 256) t = t < 128 ? 0 : 255;                                /* on the line between light and dark: word or not */
                c = mix(ink, s > 0 ? mix(0x000000, lit, s) : lit, t + (t >> 7));
                if (on < 256) c = mix(c, p, on);
            }
            d[x] = (in < 256 ? mix(c, p, in) : c) | 0xFF000000u;
        }
    }
}

/* ---- Music --------------------------------------------------------------------------------------------------------------------- */
#define TICK_MS 1000
#define TEXT_OUT 72
static lv_obj_t *h_root, *h_pic, *h_title, *h_artist, *h_clock, *h_time, *h_sun, *h_cover, *h_field, *h_btn[3], *h_lbl[3], *h_idle, *h_sign;
static lv_timer_t *h_tick, *h_back, *h_tap;
static int h_have, h_batt = 100, h_chg, h_seeking, h_dir;
static char h_t[16] = "--:--", h_wx[24], h_ttl[256], h_who[256];
static uint32_t h_sum, h_lit;                       /* h_lit: when the light was last worked out, */
static int h_litq;                                  /* and for which time of the day */

static int gestures(void) {
    return cfg_get_int("ring_controls", 0) == 1;
}
static int home_visible(void) {
    return h_root && screen_current() == SCR_HOME && !ui_display_is_off() && !dunkel_sheet_active() && !simple_volume_visible();
}
/* how much of the day has gone; no length known: noon, and no sun on the orbit (-1) */
static int now_q(void) {
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || st.duration_ms <= 0) return -1;
    long p = LV_CLAMP(0, st.position_ms, st.duration_ms);
    return (int)((long long)p * 65535 / st.duration_ms);
}
static void sun_touch(void) {                       /* the sun can be taken and moved: its button goes with it */
    ot_show(h_sun, D.q >= 0 && !h_isidle);
    if (D.q >= 0 && !h_seeking) lv_obj_set_pos(h_sun, D.sx / 8 - 30, D.sy / 8 - 30);
}
static void day_full(int q) {
    day_set(&D, q < 0 ? 32768 : q);
    D.q = q;
    h_lit = lv_tick_get();
    h_litq = q;
    light_grid();
    day_paint(0, 0, W - 1, W - 1);
    lv_obj_invalidate(h_pic);
    sun_touch();
}
/* the sun moved: the pixels around where it was and where it is, in the light there is */
static void sun_step(int q) {
    int x0 = D.sx / 8, y0 = D.sy / 8, g = 47;
    float keep[7] = { D.dx, D.dy, D.dz, D.dark, D.gain, D.warm, D.high };
    uint32_t colour = D.sun;
    day_set(&D, q);
    D.dx = keep[0];
    D.dy = keep[1];
    D.dz = keep[2];
    D.dark = keep[3];
    D.gain = keep[4];
    D.warm = keep[5];
    D.high = keep[6];
    D.sun = colour;
    lv_area_t a = { LV_MAX(0, LV_MIN(x0, D.sx / 8) - g), LV_MAX(0, LV_MIN(y0, D.sy / 8) - g), LV_MIN(W - 1, LV_MAX(x0, D.sx / 8) + g), LV_MIN(W - 1, LV_MAX(y0, D.sy / 8) + g) };
    day_paint(a.x1, a.y1, a.x2, a.y2);
    lv_obj_invalidate_area(h_pic, &a);              /* the picture starts at the screen's corner */
    sun_touch();
}
static int sun_far(const day_t *d, int q) {         /* 1/8 px from where it is drawn to where it should be */
    if (q < 0 || d->q < 0) return q < 0 && d->q < 0 ? 0 : W * 8;
    return abs(q - d->q) * (ORBIT * 47 / 10) * 8 / 65535;
}
static void time_paint(long pos) {
    char b[24];
    ot_time_text(b, sizeof b, pos);
    ot_put(h_time, b);
}
static int bg_visible(void) {
    return b_px && !ui_display_is_off() && (dunkel_sheet_active() || !plain_screen(screen_current()));
}
static void bg_sun(int q) {                         /* the same on the background of the menus */
    int x0 = B.sx / 8, y0 = B.sy / 8, g = 40;
    day_t was = B;
    bg_day(q);
    was.sx = B.sx;
    was.sy = B.sy;
    was.q = q;
    B = was;
    lv_area_t a = { LV_MAX(0, LV_MIN(x0, B.sx / 8) - g), LV_MAX(0, LV_MIN(y0, B.sy / 8) - g), LV_MIN(W - 1, LV_MAX(x0, B.sx / 8) + g), LV_MIN(W - 1, LV_MAX(y0, B.sy / 8) + g) };
    bg_paint(a.x1, a.y1, a.x2, a.y2);
    if (dunkel_sheet_active()) lv_obj_invalidate_area(lv_layer_top(), &a);
    if (!plain_screen(screen_current())) lv_obj_invalidate_area(lv_screen_active(), &a);
}
static void bg_now(void) {                          /* about to be seen: the light of now */
    int q = now_q();
    if (!b_px || (B.sun && sun_far(&B, q) < 12 * 8)) return;
    bg_light(q < 0 ? 32768 : q);
    B.q = q;
    bg_paint(0, 0, W - 1, W - 1);
}
static void home_tick(lv_timer_t *t) {
    if (!h_root || ui_display_is_off()) return;
    int q = now_q(), scr = screen_current();
    if (scr == SCR_SAVER || (!h_playing && scr != SCR_HOME)) {
        lv_timer_pause(t);
        return;
    }
    if (home_visible()) {
        track_state_t st;
        ipc_get_state(&st);
        if (h_seeking) return;
        time_paint(st.have_track ? st.position_ms : 0);
        int far = sun_far(&D, q);
        /* a new light once the sun has gone 6 px, about every two seconds; a long song needs it less often */
        if (far >= 24 * 8 || (far >= 4 && lv_tick_elaps(h_lit) >= 2 * TICK_MS - 60 && abs(q - h_litq) >= 65535 / 132)) day_full(q);
        else if (far >= 4) sun_step(q);
    } else if (bg_visible() && lv_display_get_inactive_time(NULL) > 600 && sun_far(&B, q) >= 16) bg_sun(q);   /* not under a moving finger */
}
static void ring_screen(int scr) {
    if (!h_tick) return;
    if (scr == SCR_SAVER) {
        lv_timer_pause(h_tick);
        return;
    }
    if (scr == SCR_HOME) {
        int q = now_q();
        if (sun_far(&D, q) >= 8) day_full(q);
    } else if (!plain_screen(scr)) {
        bg_now();
        ring_ground(screen_get_root(scr));
    }
    lv_timer_resume(h_tick);
}

/* ---- the words, and where they stand ---- */
static void clock_paint(void) {
    ot_music_clock(h_clock, h_t, h_wx, h_batt, h_chg);
}
static void ring_home_clock(const char *t) {
    if (!t) return;
    snprintf(h_t, sizeof h_t, "%s", t);
    if (h_clock) clock_paint();
}
static void ring_home_weather(const char *s) {
    snprintf(h_wx, sizeof h_wx, "%s", s ? s : "");
    if (h_clock) clock_paint();
}
static void ring_home_status(int batt, int charging) {
    h_batt = batt < 0 ? 100 : batt;
    h_chg = charging;
    if (h_clock) clock_paint();
}
/* one line, in the largest face it fits; longer than that ends in dots */
static void line_fit(lv_obj_t *l, const char *s, const lv_font_t *const *f, int nf, int width, int base) {
    static lv_font_t face[2][4];                    /* with the other alphabets behind them */
    lv_font_t *mine = face[l == h_artist];
    int k = 0;
    for (; k < nf; k++) {
        mine[k] = *f[k];
        mine[k].fallback = ui_font_cjk_behind(f[k], f[k] == &font_ring_36 || f[k] == &font_ring_31 ? 28 : 20);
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
static void words(const char *title, const char *artist) {
    static const lv_font_t *const T[4] = { &font_ring_36, &font_ring_31, &font_ring_27, &font_ring_23 }, *const A[2] = { &font_ring_23, &font_ring_21 };
    int low = !gestures() || h_isidle, base = low ? 238 : 256;
    line_fit(h_title, title, T, 4, low ? 280 : 266, base);
    line_fit(h_artist, artist, A, 2, low ? 262 : 240, base + 28);
}
static void place(void) {
    words(h_ttl, h_who);
    int low = !gestures() || h_isidle;
    lv_obj_align(h_clock, LV_ALIGN_TOP_MID, 0, 36);
    lv_obj_align(h_time, LV_ALIGN_TOP_MID, 0, low ? 338 : 298);
    lv_obj_set_pos(h_field, 30, low ? 206 : 222);
    lv_obj_set_size(h_field, 300, low ? 74 : 72);
}
static void home_parts(void) {
    int field = gestures() && !h_isidle;
    for (int k = 0; k < 3; k++) ot_show(h_btn[k], !h_isidle && !field);
    ot_show(h_time, !h_isidle && !h_seeking && simple_cfg_get_int("disco_times", 1));
    ot_show(h_clock, simple_cfg_get_int("disco_clock", 1));
    if (h_isidle && !h_idle) h_idle = ui_idle_actions(h_root);
    if (h_idle) {
        ui_idle_actions_show(h_idle, h_isidle);
        lv_obj_align(h_idle, LV_ALIGN_TOP_MID, 0, 276);
        lv_obj_move_foreground(h_idle);
    }
    h_shadows = !h_isidle && !field;
    sun_touch();
}
static void ring_home_apply(void) {                 /* a setting changed: all of it again */
    if (!h_root) return;
    place();
    home_parts();
    clock_paint();
    day_full(now_q());
    B.sun = 0;                                      /* the menus' light too, when they are opened */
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
static void soft_cut(int ms) {                      /* the next picture dissolves into place */
    if (home_visible() && screen_get_anim() && !fbpan_gliding()) fbpan_glide(FBPAN_FADE, 0, -1, ms);
}
static void ring_home_track(const char *title, const char *artist, int have, int idle, int playing) {
    if (!h_root) return;
    int parts = idle != h_isidle || have != h_have, another = strcmp(h_ttl, title) != 0;
    h_have = have;
    h_isidle = idle;
    if (another && have) soft_cut(320);             /* night is short: from sunset to the next sunrise */
    if (h_playing != playing) {
        h_playing = playing;
        lv_label_set_text(h_lbl[1], playing ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        day_paint(0, BTN_Y - 50, W - 1, W - 1);     /* its shadow has the other shape */
        lv_obj_invalidate(h_pic);
        if (playing && h_tick) lv_timer_resume(h_tick);
    }
    if (another || strcmp(h_who, artist)) {
        snprintf(h_ttl, sizeof h_ttl, "%s", title);
        snprintf(h_who, sizeof h_who, "%s", artist);
        if (!parts && !h_seeking) words(h_ttl, h_who);
        if (another) text_in();
        parts |= idle;                              /* the first songs were found: there is something to shuffle */
    }
    if (parts) ring_home_apply();
    else if (another) day_full(now_q());
}
static void ring_home_art(void) {
    if (!h_root) return;
    const lv_image_dsc_t *d = ui_current_sharp_img() ? ui_current_sharp_img() : ui_current_cover_dsc();
    uint32_t sum = d ? dhome_art_sum(d) : 1 + theme_rgb(THEME_CLR_ACCENT_PRIMARY);
    int other = sum != h_sum;
    cover_take();
    if (!other) return;
    if (h_sum) soft_cut(320);
    h_sum = sum;
    soft_make();
    planet_bake();
    day_full(now_q());
    B.sun = 0;
    if (bg_visible()) {
        bg_now();
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
    }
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
    int on_words = lv_event_get_target(e) == h_field;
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
        if (moved || !h_have || !on_words) return;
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
        if (on_words && !gestures()) dunkel_track_menu();
        else if (on_words) h_tap = lv_timer_create(tap_done, 410, NULL);
    }
}
/* the sun itself: take it and move it along its orbit; the day follows, and the words say where in the song it stands */
static void seek_cb(lv_event_t *e) {
    static int x0, y0;
    static long to;
    static uint32_t drawn;
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p = { 0, 0 };
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &p);
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || st.duration_ms <= 0) return;
    if (c == LV_EVENT_PRESSED) {
        x0 = p.x;
        y0 = p.y;
        to = -1;
    }
    if (c == LV_EVENT_PRESSING && (h_seeking || abs(p.x - x0) + abs(p.y - y0) >= 8)) {
        float a = atan2f((float)(p.y - 180), (float)(p.x - 180)) * 180 / PI - 135;
        if (a < 0) a += 360;
        if (a > 270) a = a > 315 ? 0 : 270;
        int q = (int)(a * 65535 / 270);
        if (h_seeking && abs(q - D.q) > 40000) q = D.q > 32768 ? 65535 : 0;   /* not across the gap */
        if (!h_seeking) {
            h_seeking = 1;
            home_parts();
        }
        to = (long)((long long)st.duration_ms * q / 65535);
        char t[24], d[32], of[24];
        ot_time_text(t, sizeof t, to);
        ot_time_text(of, sizeof of, st.duration_ms);
        snprintf(d, sizeof d, "of %s", of);
        words(t, d);
        if (sun_far(&D, q) < 8) return;
        if (lv_tick_elaps(drawn) >= 90) {
            day_full(q);
            drawn = lv_tick_get();
        } else sun_step(q);
    }
    if ((c != LV_EVENT_RELEASED && c != LV_EVENT_PRESS_LOST) || !h_seeking) return;
    h_seeking = 0;
    if (to >= 0) {
        ui_seek_to(to);
        day_full((int)((long long)to * 65535 / st.duration_ms));
    }
    words(h_ttl, h_who);
    home_parts();
}
static int ring_home_owns(int x, int y) {           /* the sun, all around it; the back strip of the cover and the words */
    lv_area_t a;
    if (!h_root || h_isidle) return 0;
    if (h_seeking) return 1;
    if (!lv_obj_has_flag(h_sun, LV_OBJ_FLAG_HIDDEN)) {
        lv_obj_get_coords(h_sun, &a);
        if (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) return 1;
    }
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
static lv_obj_t *touch(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *o = ot_plain(p, x, y, w, h);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_GESTURE_BUBBLE);
    return o;
}
static void home_ink(void) {                        /* the second line has a little of the cover's colour in it */
    uint32_t c = mix(theme_rgb(THEME_CLR_ACCENT_PRIMARY), 0xFFFFFF, 80);
    lv_obj_set_style_text_color(h_artist, theme_color_from_rgb(c), 0);
    lv_obj_set_style_text_color(h_time, theme_color_from_rgb(c), 0);
}
static void ring_home_create(lv_obj_t *root) {
    static const player_key_t CMD[3] = {PLAYER_PREV, PLAYER_TOGGLE, PLAYER_NEXT };
    static const char *const GL[3] = { LV_SYMBOL_PREV, LV_SYMBOL_PLAY, LV_SYMBOL_NEXT };
    static lv_font_t clock_face, weather_face;
    h_tex = calloc(W * W, 4);
    h_px = calloc(W * W, 4);
    b_px = calloc(W * W, 4);
    geometry();
    image_dsc(&h_dsc, h_px);
    image_dsc(&b_dsc, b_px);
    shape_make(0, LV_SYMBOL_PREV, &font_dunkel_icons_26);
    shape_make(1, LV_SYMBOL_PLAY, &font_dunkel_icons_40);
    shape_make(2, LV_SYMBOL_PAUSE, &font_dunkel_icons_40);
    shape_make(3, LV_SYMBOL_NEXT, &font_dunkel_icons_26);
    h_root = ot_plain(root, 0, 0, W, W);
    lv_obj_set_style_bg_color(h_root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(h_root, h_px ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    h_pic = lv_image_create(h_root);
    lv_obj_remove_flag(h_pic, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(h_pic);
    if (h_px) lv_image_set_src(h_pic, &h_dsc);
    h_cover = touch(h_root, 0, 76, W, 130);
    ui_on(h_cover, field_cb, LV_EVENT_ALL, NULL, "np.cover", UI_CORE);
    h_field = touch(h_root, 30, 206, 300, 74);
    ui_on(h_field, field_cb, LV_EVENT_ALL, NULL, "np.title", UI_CORE);
    weather_face = font_weather16;
    weather_face.fallback = ui_font_cjk(16);        /* the battery symbol */
    clock_face = font_ring_21;
    clock_face.fallback = &weather_face;
    h_clock = ot_text(h_root, "", &clock_face);
    lv_obj_add_flag(h_clock, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(h_clock, 12);
    ui_on(h_clock, clock_cb, LV_EVENT_SHORT_CLICKED, NULL, "np.clock", UI_DECORATIVE);
    h_title = ot_text(h_root, "", &font_ring_36);
    send_sign_title(h_title, place);
    h_artist = ot_text(h_root, "", &font_ring_23);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = i ? h_artist : h_title;
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    }
    h_time = ot_text(h_root, "0:00", &font_ring_17);
    home_ink();
    for (int k = 0; k < 3; k++) {
        lv_obj_t *b = h_btn[k] = touch(h_root, 180 + (k - 1) * BTN_DX - 33, BTN_Y - 28, 66, 56);
        lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
        h_lbl[k] = ot_text(b, GL[k], k == 1 ? &font_dunkel_icons_40 : &font_dunkel_icons_26);
        lv_obj_center(h_lbl[k]);
        ui_on(b, press_cb, LV_EVENT_CLICKED, (void *)(intptr_t)CMD[k], k == 0 ? "np.prev" : k == 1 ? "np.pp" : "np.next", UI_CORE);
    }
    h_sun = touch(h_root, 0, 0, 60, 60);
    ui_on(h_sun, seek_cb, LV_EVENT_ALL, NULL, "np.seek", UI_CORE);
    h_sign = ot_plain(h_root, 132, 92, 96, 96);
    lv_obj_set_style_radius(h_sign, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(h_sign, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(h_sign, 190, 0);
    ot_text(h_sign, LV_SYMBOL_PLAY, &font_dunkel_icons_40);
    lv_obj_add_flag(h_sign, LV_OBJ_FLAG_HIDDEN);
    snprintf(h_ttl, sizeof h_ttl, "%s", "Not Playing");
    cover_take();
    soft_make();
    planet_bake();
    h_tick = lv_timer_create(home_tick, TICK_MS, NULL);
    ring_home_apply();
}

/* ---- sheets: the menus fill the screen; short ones rise like the horizon of another planet -------------------------------------------- */
#define HORIZON 420                                 /* how round it is */
#define RISE 22                                     /* its top above the sheet's own */
static void horizon_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box, a;
    lv_obj_get_coords(o, &box);
    if (!b_px || !layer->draw_buf || !lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    ot_settle(o, layer);
    int cy = box.y1 + HORIZON;
    uint32_t air = mix(B.sun, 0xFFFFFF, 190);
    for (int y = a.y1; y <= a.y2 && y < W; y++) {
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) - layer->buf_area.x1;
        const uint32_t *p = b_px + y * W;
        int dy = 2 * (cy - y) - 1, clear = y - box.y1 > 70;
        for (int x = LV_MAX(a.x1, 0); x <= a.x2 && x < W; x++) {
            if (clear) {
                d[x] = p[x];
                continue;
            }
            int dx = 2 * x + 1 - W, deep = HORIZON * 2 * 16 - ot_isqrt32((uint32_t)(dx * dx + dy * dy) * 256);   /* 1/32 px inside */
            if (deep < 0) continue;
            uint32_t c = p[x] & 0xFFFFFFu;
            if (deep < 14 * 32) c = mix(air, c, (14 * 32 - deep) * (14 * 32 - deep) / 1450 * (200 - abs(dx) / 2) / 256);   /* the thin air above it */
            d[x] = (deep < 32 ? mix(c, d[x] & 0xFFFFFFu, deep * 8) : c) | 0xFF000000u;
        }
    }
}
static int tall(int top) {
    return top < 60;
}
static void ring_sheet(lv_obj_t *sheet, int top) {
    bg_now();
    lv_obj_t *panel = lv_obj_get_child(sheet, 0);
    lv_obj_set_style_bg_opa(panel, LV_OPA_TRANSP, 0);
    if (tall(top)) {
        lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
        if (b_px) lv_obj_set_style_bg_image_src(sheet, &b_dsc, 0);
        lv_obj_add_flag(lv_obj_get_child(panel, 0), LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_t *o = ot_plain(sheet, 0, top - RISE, W, W - top + RISE);
        lv_obj_add_event_cb(o, horizon_draw, LV_EVENT_DRAW_MAIN, NULL);
        lv_obj_move_to_index(o, 0);
    }
    if (h_playing && h_tick) lv_timer_resume(h_tick);
}
static int sheet_edge(int top) {
    return tall(top) ? 0 : top - RISE;
}

/* ---- the menu's rows ---- */
#define ROW 60
#define FIRST 37                                    /* the first row; with it a row always rests in the middle */
#define MID 187                                     /* the middle row's middle */
static lv_obj_t *m_list;
static int m_rows, m_big;
static void row_size(lv_obj_t *b, int big) {        /* the row in the middle: a full moon, and its name a size larger */
    lv_obj_t *disc = lv_obj_get_child(b, 0), *g = lv_obj_get_child(disc, 0), *n = lv_obj_get_child(b, 1), *s = lv_obj_get_child(b, 2);
    int r = big ? 29 : 24, tx = big ? 74 : 69;
    lv_obj_set_size(disc, 2 * r, 2 * r);
    lv_obj_set_pos(disc, 33 - r, ROW / 2 - r);
    lv_obj_set_style_bg_color(disc, theme_color_from_rgb(big ? moon_lit() : mix(0x000000, g_night, 60)), 0);
    lv_obj_set_style_bg_opa(disc, big ? LV_OPA_COVER : 150, 0);
    lv_obj_set_style_border_width(disc, big ? 0 : 1, 0);
    lv_obj_set_style_text_color(g, theme_color_from_rgb(big ? moon_ink() : 0xFFFFFF), 0);
    lv_obj_center(g);
    lv_obj_set_style_text_font(n, big ? TF(UI_28) : TF(UI_24), 0);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, tx, s ? -11 : 0);
    if (s) lv_obj_align(s, LV_ALIGN_LEFT_MID, tx, 14);
}
static void menu_scrolled(lv_event_t *e) {
    lv_obj_t *l = lv_event_get_target(e);
    int y0 = lv_obj_get_scroll_y(l), big = LV_CLAMP(0, (y0 + MID - FIRST) / ROW, m_rows - 1);
    for (int k = 0; k < m_rows; k++) {
        int y = FIRST + k * ROW + ROW / 2 - y0 - 180, x;
        if (y < -240 || y > 240) continue;
        x = 147 - ot_isqrt32((uint32_t)LV_MAX(0, 152 * 152 - y * y)) * (788 + y * y * 133 / 14400) / 1024;   /* near the glass at the top and bottom, so long names end inside it */
        x = LV_MIN(x, 118);
        lv_obj_t *b = lv_obj_get_child(l, k), *s = lv_obj_get_child(b, 2);
        lv_obj_set_style_translate_x(b, x, 0);
        if (s && abs(y) < 170) lv_obj_set_width(s, LV_MAX(60, 172 + ot_isqrt32((uint32_t)(172 * 172 - y * y)) - x - lv_obj_get_x_aligned(s)));   /* to the glass, on this row */
    }
    if (big == m_big) return;
    if (m_big >= 0 && m_big < m_rows) row_size(lv_obj_get_child(l, m_big), 0);
    row_size(lv_obj_get_child(l, big), 1);
    m_big = big;
}
lv_obj_t *ring_menu_row(lv_obj_t *list, int k, const char *glyph, const lv_font_t *face, const char *name, const char *sub) {
    lv_obj_t *b = ot_plain(list, 0, FIRST + k * ROW, 330, ROW);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
    lv_obj_t *disc = ot_plain(b, 0, 0, 48, 48);
    kit_bare(disc);
    lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_color(disc, theme_color_from_rgb(mix(moon_lit(), 0x000000, 128)), 0);
    lv_obj_t *g = ot_text(disc, glyph[0] == '@' ? "" : glyph, face);
    if (glyph[0] == '@') disco_vec_icon(g, glyph, 22);
    ot_text(b, name, TF(UI_24));
    if (sub && sub[0]) {
        lv_obj_t *s = ot_text(b, sub, TF(UI_16));
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_size(s, 210, lv_font_get_line_height(TF(UI_16)));
        lv_obj_set_style_text_color(s, TC(TEXT_SECONDARY), 0);
    }
    row_size(b, 0);
    return b;
}
void ring_menu_done(lv_obj_t *list, int rows) {
    m_list = list;
    m_rows = rows;
    m_big = -1;
    lv_obj_add_event_cb(list, menu_scrolled, LV_EVENT_SCROLL, NULL);
    lv_obj_t *end = ot_plain(list, 0, FIRST + rows * ROW, 1, 97);         /* the last row can come up to the one after the middle */
    lv_obj_remove_flag(end, LV_OBJ_FLAG_SNAPPABLE);
    lv_obj_set_height(list, 2 * MID);
    lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_CENTER);
    lv_obj_update_layout(list);
    lv_obj_send_event(list, LV_EVENT_SCROLL, NULL);
}

/* ---- Quick settings: seven moons ----------------------------------------------------------------------------------------------- */
#define TILE 98
#define TILE_NAME 84
#define TILES 7                                     /* the middle one is the brightness, the rest are the chosen items */
typedef struct {
    lv_obj_t *tile, *glyph, *name, *top;
    int id, level;                                  /* 0..256 lit */
} tile_t;
static lv_obj_t *q_root, *q_batt;
static tile_t q_t[TILES];
static int q_n, q_pct = -1, q_chg, q_drag;
static void tile_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    const tile_t *t = lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    moon_t m = { a.x1 + TILE / 2, a.y1 + TILE / 2, TILE / 2 - 1, t->level, 1 };
    moon_draw(o, lv_event_get_layer(e), &m, o == t->top);
}
static int is_sleep(int id) {
    const qs_item_t *it = quicksettings_item(id);
    return it && it->code[0] == 't';
}
static void tile_level(tile_t *t, int level) {
    level = ot_clamp256(level);
    if (level == t->level) return;
    t->level = level;
    lv_obj_invalidate(t->tile);
}
static void bright_paint(int v) {
    char b[16];
    snprintf(b, sizeof b, "%d%%", v * 100 / 40);
    ot_put(q_t[0].name, b);
    tile_level(&q_t[0], v * 256 / 40);
}
static void sleep_paint(tile_t *t, int minutes) {
    char b[24];
    if (minutes > 0) snprintf(b, sizeof b, "%d min", minutes);
    else snprintf(b, sizeof b, "Sleep");
    ot_put(t->name, b);
    tile_level(t, minutes * 256 / 60);
}
static void ring_qs_refresh(void) {
    if (!q_root || !q_n || screen_current() != SCR_QUICK || (q_drag && lv_obj_has_state(q_t[0].tile, LV_STATE_PRESSED))) return;
    bright_paint(ui_get_brightness());
    int left = 0, timer = ui_sleep_state(&left);
    for (int i = 1; i < q_n; i++) {
        tile_t *t = &q_t[i];
        if (is_sleep(t->id)) {
            if (!lv_obj_has_state(t->tile, LV_STATE_PRESSED)) sleep_paint(t, timer == 1 ? (left + 59) / 60 : 0);
            if (timer == 2) tile_level(t, 256);
        } else {
            int on = t->id == 0 ? wifi_radio_live() > 0 : t->id == 1 ? bt_state() : quicksettings_item_active(t->id);
            tile_level(t, on == 1 ? 256 : on == BT_TURNING_ON ? 128 : 0);
        }
        const char *g = t->id == 4 && ui_get_source_mode() == 0 ? "\xEF\x83\xAC" : quicksettings_item_glyph(t->id);
        if (strcmp(lv_label_get_text(t->glyph), g)) {
            lv_label_set_text(t->glyph, g);
            lv_obj_set_style_text_font(t->glyph, (unsigned char)g[0] < 128 ? TF(UI_24) : TF(QS_ICON_28), 0);
            lv_obj_align(t->glyph, LV_ALIGN_CENTER, 0, -11);
        }
    }
}
/* an amount follows the finger: the moon's own height is the whole range */
static void tile_cb(lv_event_t *e) {
    static int y0, x0, v0, v;
    tile_t *t = lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);
    int bright = t == &q_t[0], timer = !bright && is_sleep(t->id);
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
        int n = v0 + (y0 - p.y) * (bright ? 40 : 60) / TILE;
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
        ring_qs_refresh();
    }
}
static void tile_new(int i, int cx, int cy, const char *glyph, const char *name, const char *action) {
    tile_t *t = &q_t[i];
    t->level = 0;
    t->tile = touch(q_root, cx - TILE / 2, cy - TILE / 2, TILE, TILE);
    lv_obj_set_style_radius(t->tile, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(t->tile, tile_draw, LV_EVENT_DRAW_MAIN, t);
    t->glyph = ot_text(t->tile, glyph, TF(QS_ICON_28));
    lv_obj_set_style_text_color(t->glyph, TC(FIXED_MEDIA_WHITE), 0);
    lv_obj_align(t->glyph, LV_ALIGN_CENTER, 0, -11);
    kit_bare(t->tile);                              /* its words stay white, the moon turns them dark */
    kit_bare(t->glyph);
    t->name = ot_text(t->tile, name, TF(UI_18));
    kit_bare(t->name);
    lv_obj_set_style_text_color(t->name, TC(FIXED_MEDIA_WHITE), 0);
    lv_label_set_long_mode(t->name, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(t->name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(t->name, TILE_NAME + 2);
    t->top = ot_plain(t->tile, 0, 0, TILE, TILE);
    lv_obj_add_event_cb(t->top, tile_draw, LV_EVENT_DRAW_MAIN, t);
    ui_on(t->tile, tile_cb, LV_EVENT_ALL, t, action, UI_CORE);
}
static void ring_qs_build(void) {
    /* honeycomb: the brightness in the middle, then top, left, bottom left, right, bottom right */
    static const int X[TILES] = { 180, 121, 239, 62, 121, 298, 239 }, Y[TILES] = { 182, 80, 80, 182, 284, 182, 284 };
    if (!q_root) return;
    for (int i = 0; i < q_n; i++) if (q_t[i].tile) lv_obj_delete(q_t[i].tile);
    memset(q_t, 0, sizeof q_t);
    int ids[QS_MAX_ITEMS], n = quicksettings_items_load(ids);
    if (n > TILES - 1) n = TILES - 1;
    q_n = n + 1;
    tile_new(0, X[0], Y[0], "\xEF\x86\x85", "", "qs.brightness");
    for (int i = 1; i < q_n; i++) {
        const qs_item_t *it = quicksettings_item(ids[i - 1]);
        tile_new(i, X[i], Y[i], "", it ? it->name : "", "simple.qs.item");
        q_t[i].id = ids[i - 1];
    }
    const lv_font_t *const F[] = { TF(UI_18), TF(UI_14), TF(UI_12) }, *f = F[0];   /* every name in one face: the largest in which the longest fits */
    for (int k = 0; k < 3; k++) {
        int widest = 0;
        f = F[k];
        for (int i = 1; i < q_n; i++) {
            const qs_item_t *it = quicksettings_item(q_t[i].id);
            const char *s = it ? it->name : "";
            widest = LV_MAX(widest, lv_text_get_width(s, (uint32_t)strlen(s), f, 0));
        }
        if (widest <= TILE_NAME) break;
    }
    for (int i = 0; i < q_n; i++) {
        lv_obj_set_style_text_font(q_t[i].name, f, 0);
        lv_obj_set_height(q_t[i].name, lv_font_get_line_height(f));
        lv_obj_align(q_t[i].name, LV_ALIGN_CENTER, 0, 22);
    }
    ring_qs_refresh();
}
static void ring_qs_battery(int pct, int charging) {
    q_pct = pct;
    q_chg = charging;
    if (!q_batt) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? "%s" : "%s %d%%", ot_batt_glyph(pct, charging), pct > 100 ? 100 : pct);
    ot_put(q_batt, b);
}
static void ring_qs_create(lv_obj_t *root) {
    q_root = root;
    q_n = 0;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    q_batt = ot_text(root, "", TF(UI_14));
    lv_obj_align(q_batt, LV_ALIGN_TOP_MID, 0, 9);
    ring_qs_battery(q_pct, q_chg);
    ring_qs_build();
}
static int ring_qs_owns(int x, int y) {
    if (screen_current() != SCR_QUICK) return 0;
    for (int i = 0; i < q_n; i++) if (q_t[i].tile && (i == 0 || is_sleep(q_t[i].id))) {
        lv_area_t a;
        lv_obj_get_coords(q_t[i].tile, &a);
        int dx = x - (a.x1 + a.x2) / 2, dy = y - (a.y1 + a.y2) / 2;
        if (dx * dx + dy * dy <= TILE * TILE / 4) return 1;
    }
    return 0;
}

/* ---- volume: one large moon ------------------------------------------------------------------------------------------------------ */
static lv_obj_t *v_hit, *v_num, *v_dark, *v_light;
static int v_val;
static void (*v_close)(void);
static void vol_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    moon_t m = { a.x1 + 180, a.y1 + 180, 180, v_val * 256 / VOL_MAX, 0 };
    moon_draw(o, lv_event_get_layer(e), &m, o == v_light);
}
static int ring_volume_get(void) {
    return v_val;
}
static void ring_volume_set(int v) {
    int was = v_val;
    char b[8];
    v_val = v < 0 ? 0 : v > VOL_MAX ? VOL_MAX : v;
    if (!v_num || v_val == was) return;
    snprintf(b, sizeof b, "%d", v_val);
    /* The number: only where its figures are. The label itself would ask for a box twice as wide and high, which is most of
     * the moon, at every step while a volume key is held. */
    lv_display_t *disp = lv_obj_get_display(v_num);
    lv_area_t n0, n1;
    lv_font_glyph_dsc_t g;
    lv_obj_update_layout(v_num);                    /* what others still have to lay out draws itself as always */
    lv_obj_get_coords(v_num, &n0);
    lv_display_enable_invalidation(disp, false);
    ot_put(v_num, b);
    lv_obj_update_layout(v_num);
    lv_display_enable_invalidation(disp, true);
    lv_obj_get_coords(v_num, &n1);
    if (lv_font_get_glyph_dsc(&font_ring_152, &g, '0', 0)) {
        int top = n1.y1 + lv_font_get_line_height(&font_ring_152) - font_ring_152.base_line - g.ofs_y - g.box_h;
        lv_area_t ink = { LV_MIN(n0.x1, n1.x1) - 2, top - 4, LV_MAX(n0.x2, n1.x2) + 2, top + g.box_h + 4 };
        lv_obj_invalidate_area(v_light, &ink);
    } else lv_obj_invalidate(v_light);
    /* only what the edge of the light swept over, in strips: it is curved, one box around it would be most of the moon */
    lv_area_t box;
    lv_obj_get_coords(v_light, &box);
    int l0 = LV_MIN(was, v_val) * 256 / VOL_MAX * 2 - 256, l1 = LV_MAX(was, v_val) * 256 / VOL_MAX * 2 - 256;
    for (int y = 0; y < W; y += 24) {
        int d0 = abs(y - 180), d1 = abs(y + 24 - 180), h[2] = { ot_isqrt32((uint32_t)(180 * 180 - LV_MIN(d0, d1) * LV_MIN(d0, d1))), ot_isqrt32((uint32_t)(180 * 180 - LV_MAX(d0, d1) * LV_MAX(d0, d1))) };
        int x0 = LV_MIN(h[0] * l0, h[1] * l0) / 256, x1 = LV_MAX(h[0] * l1, h[1] * l1) / 256;
        lv_area_t a = { box.x1 + 180 + x0 - 3, box.y1 + y, box.x1 + 180 + x1 + 3, box.y1 + y + 23 };
        lv_obj_invalidate_area(v_light, &a);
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
        ring_volume_set(v0 + (y0 - p.y) * VOL_MAX / 220);
        if (v_val != was) lv_obj_send_event(v_hit, LV_EVENT_VALUE_CHANGED, NULL);
    } else if (c == LV_EVENT_SHORT_CLICKED && !moved && abs(p.x - x0) < 20) v_close();
}
static lv_obj_t *ring_volume_build(lv_obj_t *sheet, void (*close)(void)) {
    v_close = close;
    lv_obj_set_size(sheet, W, W);
    lv_obj_set_style_bg_color(sheet, TC(FIXED_MEDIA_BLACK), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    v_dark = ot_plain(sheet, 0, 0, W, W);
    lv_obj_add_event_cb(v_dark, vol_draw, LV_EVENT_DRAW_MAIN, NULL);
    v_num = ot_text(sheet, "0", &font_ring_152);
    lv_obj_set_style_text_color(v_num, TC(FIXED_MEDIA_WHITE), 0);
    lv_obj_align(v_num, LV_ALIGN_TOP_MID, 0, 78);
    lv_obj_t *l = ot_text(sheet, "Volume", TF(UI_24));
    lv_obj_set_style_text_color(l, TC(FIXED_MEDIA_WHITE), 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 254);
    v_light = ot_plain(sheet, 0, 0, W, W);
    lv_obj_add_event_cb(v_light, vol_draw, LV_EVENT_DRAW_MAIN, NULL);
    v_hit = touch(sheet, 0, 0, W, W);
    lv_obj_add_event_cb(v_hit, vol_cb, LV_EVENT_ALL, NULL);
    return v_hit;
}

/* ---- standby: a black sky; the moon in it wanes with the battery ------------------------------------------------------------------------ */
static lv_obj_t *s_clock, *s_date, *s_batt, *s_track, *s_moon;
static int s_pct = -1, s_chg;
static void saver_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t box, a;
    lv_obj_get_coords(o, &box);
    if (!layer->draw_buf || !lv_area_intersect(&a, &box, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    if (lv_color_format_get_size(layer->color_format) != 4) return;
    ot_settle(o, layer);
    uint32_t lit = mix(0x000000, moon_lit(), 72);   /* a night moon */
    int part = 8 + 38 * (s_pct < 0 ? 50 : s_pct > 100 ? 100 : s_pct) / 100;      /* of 256: never so much that it gets in the way of the clock */
    for (int y = a.y1; y <= a.y2; y++) {
        uint32_t *d = (uint32_t *)(void *)(layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * layer->draw_buf->header.stride) - layer->buf_area.x1;
        int dy = 2 * (y - box.y1) + 1 - W, half = ot_isqrt32((uint32_t)LV_MAX(0, W * W - dy * dy) * 1024), edge = (box.x1 + 180) * 64 + half * (part * 2 - 256) / 256;
        for (int x = a.x1; x <= a.x2; x++) {
            int on = ot_clamp256((edge - x * 64) * 4);
            if (!on) break;
            d[x] = mix(lit, 0, on * (256 - LV_CLAMP(0, (edge / 64 - (x + 40)) * -1 * 2, 90)) / 256) | 0xFF000000u;
        }
    }
}
static void ring_saver_battery(int pct, int charging) {
    int other = pct != s_pct;
    s_pct = pct;
    s_chg = charging;
    if (!s_moon) return;
    char b[32];
    snprintf(b, sizeof b, pct < 0 ? " " : charging ? "Charging %d%%" : "Battery %d%%", pct > 100 ? 100 : pct);
    ot_put(s_batt, b);
    if (other) lv_obj_invalidate(s_moon);
}
static void ring_saver_clock(const char *t, const char *date) {
    if (!s_clock) return;
    ot_put(s_clock, t && t[0] ? t : "--:--");
    ot_put(s_date, date ? date : "");
}
static void ring_saver_track(const char *title, const char *artist) {
    if (!s_track) return;
    char b[256];
    snprintf(b, sizeof b, "%s%s%s", title ? title : "", title && title[0] && artist && artist[0] ? " \xE2\x80\xA2 " : "", artist ? artist : "");
    ot_put(s_track, b);
}
static void ring_saver_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(FIXED_MEDIA_BLACK), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(root, NULL, 0);
    s_moon = ot_plain(root, 0, 0, W, W);
    lv_obj_add_event_cb(s_moon, saver_draw, LV_EVENT_DRAW_MAIN, NULL);
    s_date = ot_text(root, "", TF(UI_20));
    lv_obj_align(s_date, LV_ALIGN_TOP_MID, 24, 86);
    s_clock = ot_text(root, "--:--", &font_ring_104);
    lv_obj_align(s_clock, LV_ALIGN_TOP_MID, 24, 106);
    s_track = ot_text(root, "", TF(UI_18));
    lv_label_set_long_mode(s_track, LV_LABEL_LONG_DOT);
    lv_obj_set_size(s_track, 232, lv_font_get_line_height(TF(UI_18)));
    lv_obj_set_style_text_align(s_track, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_track, LV_ALIGN_TOP_MID, 24, 232);
    s_batt = ot_text(root, " ", TF(UI_16));
    lv_obj_set_style_text_color(s_batt, TC(TEXT_SECONDARY), 0);
    lv_obj_align(s_batt, LV_ALIGN_TOP_MID, 24, 264);
    ring_saver_battery(s_pct, s_chg);
}

static void ring_colours(void) {                    /* another accent: what is drawn by hand follows */
    if (!h_root) return;
    home_ink();
    if (C.px == c_bands) {                          /* the planet without a cover wears it too */
        h_sum = 0;
        ring_home_art();
    } else day_full(now_q());
    B.sun = 0;
    if (bg_visible()) bg_now();
    if (dunkel_sheet_active() && m_list && lv_obj_is_valid(m_list) && m_big >= 0) row_size(lv_obj_get_child(m_list, m_big), 1);
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
}

const own_theme_t theme_own_ring = {
    ring_home_create, ring_home_clock, ring_home_weather, ring_home_status, ring_home_track, ring_home_art, ring_home_apply, ring_home_owns, ring_screen,
    ring_colours, NULL, ring_sheet, sheet_edge,
    ring_qs_create, ring_qs_build, ring_qs_refresh, ring_qs_battery, ring_qs_owns,
    ring_volume_build, ring_volume_get, ring_volume_set,
    ring_saver_create, ring_saver_clock, ring_saver_battery, ring_saver_track
};
