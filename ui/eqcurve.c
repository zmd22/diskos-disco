/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The equalizer on discfw: four screens around one curve.
 *   SCR_EQ         the preset in use: its curve, Simple or PEQ, Edit, Rename, On / Off
 *   SCR_EQ_LIST    the ten own presets and the ten built-in ones (also a PEQ band's type and other choices)
 *   SCR_EQ_EDITOR  Simple: five faders, each a point the curve runs through. PEQ: the real response, a dot for each band
 *   SCR_EQ_BAND    one PEQ band exactly: a scale to slide, - and +, or typed on a number pad
 * Changes are heard while the finger moves. Built-in presets are never changed: the first change makes an own copy.
 * The presets themselves are eqstore.c's. The normal Disco build keeps eqpreset.c and eqcustom.c. */
#ifdef DISKOS_DISCFW
#include "screens.h"
#include "braun.h"
#include "config.h"
#include "disco.h"
#include "eqcurve.h"
#include "eqstore.h"
#include "simple_theme.h"
#include "textutil.h"
#include "theme.h"
#include "theme_kit.h"
#include "zune_dial.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================================ the look, theme by theme ================================ */
static struct {
    lv_color_t bg, fg, mut, line, acc, on, surf;
    int water, eyes, hair, dither, pix, sq, knob, rain, invert;
    int fill;                              /* opacity between the curve and 0 dB */
    float lw;                              /* the curve's thickness */
} K;
static const uint32_t RAINBOW[10] = { 0xFF5AA0, 0xFF8A78, 0xFFB45A, 0xFFE070, 0x9AF07A, 0x62F2B0, 0x4AD8FF, 0x5AA8FF, 0x7A8CFF, 0xB36BFF };

static void look(void) {
    memset(&K, 0, sizeof K);
    K.bg = TC(CANVAS);
    K.fg = TC(TEXT_PRIMARY);
    K.mut = TC(TEXT_SECONDARY);
    K.acc = th_null() || th_classic() ? K.fg : th_ring() ? TC(ACCENT_PRIMARY) : ui_current_accent();
    K.on = th_null() || th_classic() ? K.bg : theme_on_color(K.acc);
    K.surf = TC(SURFACE);
    if (abs(K.surf.green - K.bg.green) < 12 || th_disco()) K.surf = theme_color_mix(K.fg, K.bg, 28);   /* a theme without cards */
    K.line = theme_color_mix(K.fg, K.bg, th_zune() ? 45 : th_classic() ? 90 : 55);
    K.fill = 56;
    K.lw = 4;
    if (th_tide()) {
        K.water = 1;
        K.acc = K.fg = TC(ACCENT_PRIMARY);
        K.mut = K.fg;
        K.on = K.bg;
        K.line = theme_color_mix(K.fg, K.bg, 60);
    } else if (th_blink()) {
        K.eyes = 1;
        K.lw = 6;
    } else if (th_squash()) K.lw = 5;
    else if (th_disco()) K.rain = !simple_cfg_get_int("disco_eq", 0);   /* Display > Equalizer: Disco / Accent */
    else if (th_zune()) {
        K.hair = 1;
        K.fill = 0;
        K.lw = 2;
    } else if (th_classic()) {
        K.dither = K.sq = 1;
        K.lw = 3;
    } else if (th_null()) {
        K.pix = K.sq = 1;
        K.fill = 0;
    } else if (th_braun()) {
        K.knob = 1;
        K.fill = 30;
        K.lw = 4;
        K.line = TC(EQ_ZERO);
    }
    K.invert = K.water || K.dither || K.pix;
}
static lv_color_t rain(int x, int w) {
    float u = (float)(x - 24 * w / 360) / (312.0f * (float)w / 360) * 9;
    int i = u < 0 ? 0 : u > 8.99f ? 8 : (int)u, m = (int)((u < 0 ? 0 : u > 9 ? 1 : u - (float)i) * 255);
    return theme_color_mix(theme_color_from_rgb(RAINBOW[i + 1]), theme_color_from_rgb(RAINBOW[i]), (uint8_t)m);
}

/* ================================ a small canvas and its brush ================================ */
typedef struct {
    lv_obj_t *cv;
    uint8_t *mem;
    int w, h;
} plot_t;
typedef struct {
    int fill, water;                       /* between the curve and zero; or everything below the curve */
    float zero, lw;
    lv_color_t ink;
    int rainbow;
} brush_t;

static void plot_make(plot_t *p, lv_obj_t *parent, int x, int y, int w, int h) {
    p->w = w;
    p->h = h;
    p->mem = malloc(LV_CANVAS_BUF_SIZE(w, h, 32, LV_DRAW_BUF_STRIDE_ALIGN));
    p->cv = lv_canvas_create(parent);
    lv_obj_remove_flag(p->cv, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(p->cv, x, y);
    if (!p->mem) return;
    lv_canvas_set_buffer(p->cv, p->mem, w, h, LV_COLOR_FORMAT_ARGB8888);
    memset(p->mem, 0, (size_t)lv_canvas_get_draw_buf(p->cv)->header.stride * (size_t)h);
}
static void plot_free(plot_t *p) {         /* after its widget is gone */
    free(p->mem);
    memset(p, 0, sizeof *p);
}
static uint8_t *row_of(const plot_t *p, int y) {
    lv_draw_buf_t *b = lv_canvas_get_draw_buf(p->cv);
    return b->data + (size_t)y * b->header.stride;
}
static void dab(uint8_t *px, lv_color_t c, int a) {        /* paint c at opacity a over what is there */
    if (a <= 0) return;
    if (a >= 255 || !px[3]) {
        px[0] = c.blue;
        px[1] = c.green;
        px[2] = c.red;
        px[3] = (uint8_t)(a > 255 ? 255 : a);
        return;
    }
    int keep = px[3] * (255 - a) / 255, out = a + keep;
    px[0] = (uint8_t)((c.blue * a + px[0] * keep) / out);
    px[1] = (uint8_t)((c.green * a + px[1] * keep) / out);
    px[2] = (uint8_t)((c.red * a + px[2] * keep) / out);
    px[3] = (uint8_t)out;
}
static float seg_dist(float px, float py, float ax, float ay, float bx, float by) {   /* squared */
    float dx = bx - ax, dy = by - ay, t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy);
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    dx = px - ax - t * dx;
    dy = py - ay - t * dy;
    return dx * dx + dy * dy;
}
static void plot_clear(plot_t *p) {
    if (p->mem) memset(p->mem, 0, (size_t)lv_canvas_get_draw_buf(p->cv)->header.stride * (size_t)p->h);
}
/* y[]: the curve's height for each column. Fractions of a pixel are kept, so slow drags move smoothly. */
static void plot_draw(plot_t *p, const float *in, const brush_t *b) {
    if (!p->mem) return;
    int w = p->w, h = p->h, step = K.pix ? 6 : 1;
    float y[360];
    for (int x = 0; x < w; x++) {
        float v = in[K.pix ? (x / step * step + 3 < w ? x / step * step + 3 : w - 1) : x];
        y[x] = K.pix ? roundf(v / 6) * 6 : v;
    }
    if (b->fill || b->water) {
        for (int x = 0; x < w; x++) {
            float a = b->water ? y[x] : fminf(y[x], b->zero), z = b->water ? (float)h : fmaxf(y[x], b->zero);
            if (a < 0) a = 0;
            if (z > h) z = (float)h;
            lv_color_t c = b->rainbow ? rain(x, w) : b->ink;
            for (int r = (int)a; r < h && (float)r < z; r++) {
                float cov = fminf(z, (float)r + 1) - fmaxf(a, (float)r);
                if (K.dither) {
                    if (((x >> 1) + (r >> 1)) & 1) continue;
                    cov = 1;
                }
                dab(row_of(p, r) + x * 4, c, (int)(cov * (float)(b->water || K.dither ? 255 : b->fill)));
            }
        }
    }
    if (b->lw <= 0) return;
    if (K.pix) {                                           /* Null: whole pixels, in steps */
        int t = (int)(b->lw + 0.5f);
        for (int x = 0; x < w; x++) {
            int a = (int)y[x] - t / 2, z = a + t;
            if (x % step < t && x >= step) {
                int prev = (int)y[x - x % step - 1] - t / 2;
                if (prev < a) a = prev;
                if (prev + t > z) z = prev + t;
            }
            for (int r = a < 0 ? 0 : a; r < z && r < h; r++) dab(row_of(p, r) + x * 4, b->ink, 255);
        }
        return;
    }
    float half = b->lw / 2;
    int reach = (int)half + 2;
    for (int x = 0; x < w; x++) {
        int from = x - reach < 0 ? 0 : x - reach, to = x + reach > w - 1 ? w - 1 : x + reach;
        float lo = y[x], hi = y[x];
        for (int i = from; i <= to; i++) {
            lo = fminf(lo, y[i]);
            hi = fmaxf(hi, y[i]);
        }
        int r = (int)(lo - half - 1), last = (int)(hi + half + 1);
        lv_color_t c = b->rainbow ? rain(x, w) : b->ink;
        for (r = r < 0 ? 0 : r; r <= last && r < h; r++) {
            float d = 1e9f;
            for (int i = from; i < to; i++) d = fminf(d, seg_dist((float)x, (float)r + 0.5f, (float)i, y[i], (float)i + 1, y[i + 1]));
            float cov = half + 0.5f - sqrtf(d);
            if (cov > 0) dab(row_of(p, r) + x * 4, c, (int)(fminf(cov, 1) * 255));
        }
    }
}
static brush_t brush(float zero) {
    return (brush_t){ K.fill, K.water, zero, K.lw, K.hair || th_braun() ? K.fg : K.acc, K.rain };
}

/* ================================ the curve ================================ */
#define GRID 181                                           /* one value for every second pixel */
static float g_hz[GRID];
static float hz_x(double hz) {
    return (float)(24 + 104 * log10(hz / 20));
}
static double x_hz(double x) {
    return 20 * pow(10, (x - 24) / 104);
}
static void grid_init(void) {
    if (!g_hz[0]) for (int i = 0; i < GRID; i++) g_hz[i] = (float)fmin(23000, x_hz(i * 2));
}
static void sum_of(const eqset_t *s, float *db) {
    eqb_t b[EQ_NB];
    float one[GRID];
    grid_init();
    memset(db, 0, GRID * sizeof *db);
    for (int k = 0, n = eqset_bands(s, b); k < n; k++) {
        eqb_curve(&b[k], g_hz, one, GRID);
        for (int i = 0; i < GRID; i++) db[i] += one[i];
    }
}
static float db_at(const float *db, float x) {             /* x on the 360 wide graph */
    float u = x / 2;
    int i = u < 0 ? 0 : u > GRID - 2 ? GRID - 2 : (int)u;
    u -= (float)i;
    return db[i] + (db[i + 1] - db[i]) * (u < 0 ? 0 : u > 1 ? 1 : u);
}
/* the graph squeezed into w columns: zero line at y0, k pixels per dB, at most lim pixels away from it */
static void trace(const float *db, int w, float y0, float k, float lim, float *y) {
    for (int x = 0; x < w; x++) {
        float d = db_at(db, (float)x * 360 / (float)w) * k;
        y[x] = y0 - (d > lim ? lim : d < -lim ? -lim : d);
    }
}
/* Simple's curve: a soft line through the five points, level outside them */
static const int FX[EQ_NS] = { 50, 115, 180, 245, 310 };
static void smooth(const short *v, int w, float y0, float k, float *y) {
    for (int x = 0; x < w; x++) {
        float at = (float)x * 360 / (float)w;
        int i = at < FX[0] ? -1 : at >= FX[EQ_NS - 1] ? EQ_NS - 1 : (int)((at - 50) / 65);
        float a = v[i < 0 ? 0 : i], b = v[i < 0 ? 0 : i + 1 < EQ_NS ? i + 1 : EQ_NS - 1], u = i < 0 ? 0 : (at - (float)FX[i]) / 65;
        if (u > 1) u = 1;
        y[x] = y0 - (a + (b - a) * u * u * (3 - 2 * u)) / 10 * k;
    }
}

/* ================================ words and small widgets ================================ */
static const char *const FADER[EQ_NS] = { "Bass", "Warmth", "Voice", "Detail", "Air" };
static const char *const TYPE[EQT_COUNT] = { "Bell", "Low shelf", "High shelf", "Low cut", "High cut" };

static const lv_font_t *face(int px) {
    if (px <= 14) return TF(UI_14);
    if (px <= 16) return TF(UI_16);
    if (px <= 18) return TF(UI_18);
    if (px <= 20) return TF(UI_20);
    if (px <= 22) return TF(UI_22);
    if (px <= 24) return TF(UI_24);
    if (px <= 28) return TF(UI_28);
    return TF(UI_36);
}
static void say(lv_obj_t *l, const char *text) {           /* in the theme's own case */
    char b[96];
    if (th_zune()) text_lower(b, sizeof b, text);
    else if (th_null()) theme_upper(b, sizeof b, text);
    else snprintf(b, sizeof b, "%s", text);
    if (strcmp(lv_label_get_text(l), b)) lv_label_set_text(l, b);
}
static void put(lv_obj_t *l, const char *text) {           /* numbers with their unit: as they are */
    if (strcmp(lv_label_get_text(l), text)) lv_label_set_text(l, text);
}
static lv_obj_t *text(lv_obj_t *p, const char *s, int cx, int cy, const lv_font_t *f, lv_color_t c) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, cx - 180, cy - 180);
    say(l, s);
    return l;
}
/* an invisible touch area around text or a sign */
static lv_obj_t *touch(lv_obj_t *p, int cx, int cy, int w, int h, lv_event_cb_t cb, lv_event_code_t code, int arg, const char *action) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, cx - w / 2, cy - h / 2);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    ui_on(o, cb, code, (void *)(intptr_t)arg, action, UI_CORE);
    return o;
}
static void ink_rect(lv_layer_t *layer, float x1, float y1, float x2, float y2, lv_color_t c, int radius, int border, lv_color_t bc) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.radius = radius;
    d.border_width = border;
    d.border_color = bc;
    lv_area_t a = { (int32_t)lroundf(x1), (int32_t)lroundf(y1), (int32_t)lroundf(x2) - 1, (int32_t)lroundf(y2) - 1 };
    lv_draw_rect(layer, &d, &a);
}
static void ink_text(lv_layer_t *layer, float cx, float cy, const char *s, const lv_font_t *f, lv_color_t c) {
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = c;
    d.align = LV_TEXT_ALIGN_CENTER;
    d.text = s;
    d.text_local = 1;
    int lh = lv_font_get_line_height(f), y = (int)lroundf(cy) - lh / 2;
    lv_area_t a = { (int32_t)cx - 30, y, (int32_t)cx + 30, y + lh };
    lv_draw_label(layer, &d, &a);
}
/* a point on the curve: the theme's idea of a handle */
static void handle(lv_layer_t *layer, float x, float y, float r, int sel, int off, const char *num, lv_color_t c) {
    if (off) c = K.mut;
    if (K.water) {
        ink_rect(layer, x - r, y - r, x + r, y + r, sel ? K.fg : K.bg, LV_RADIUS_CIRCLE, r > 12 ? 4 : 3, sel ? K.bg : K.fg);
        if (num && sel) ink_text(layer, x, y, num, face(16), K.bg);
        return;
    }
    if (K.knob && r > 12 && !num) {                        /* Braun: a fader's cap with its line */
        ink_rect(layer, x - 16, y - 12, x + 16, y + 12, sel ? K.acc : TC(CONTROL_KNOB), 4, 0, K.bg);
        ink_rect(layer, x - 11, y - 1, x + 11, y + 1, sel ? K.on : TC(ON_CONTROL), 0, 0, K.bg);
        return;
    }
    if (K.sq) {
        float s = K.pix ? (r > 12 ? 12 : r > 8 ? 9 : 6) : r * 0.85f;
        ink_rect(layer, x - s, y - s, x + s, y + s, sel ? c : K.bg, 0, sel ? 0 : 3, c);
    } else if (K.eyes && r > 12 && !num) {                 /* Blink: they look where the finger is */
        ink_rect(layer, x - r - 1, y - r - 1, x + r + 1, y + r + 1, sel ? K.acc : TC(FIXED_MEDIA_WHITE), LV_RADIUS_CIRCLE, 0, c);
        float py = y - (sel ? 2 : 0);
        ink_rect(layer, x - 8, py - 8, x + 8, py + 8, TC(FIXED_MEDIA_BLACK), LV_RADIUS_CIRCLE, 0, c);
        ink_rect(layer, x + 1, py - 6, x + 6, py - 1, TC(FIXED_MEDIA_WHITE), LV_RADIUS_CIRCLE, 0, c);
    } else if (K.hair) {
        float s = r > 12 && !sel ? 11 : r > 12 ? 14 : r > 8 ? 9 : 6;
        ink_rect(layer, x - s, y - s, x + s, y + s, sel ? c : off ? K.mut : K.fg, LV_RADIUS_CIRCLE, 0, c);
    } else ink_rect(layer, x - r, y - r, x + r, y + r, sel ? c : K.bg, LV_RADIUS_CIRCLE, r > 12 && sel ? 0 : 3, sel ? K.fg : c);
    if (num && sel) ink_text(layer, x, y, num, face(16), off ? K.bg : K.rain ? theme_on_color(c) : K.on);
}
static void fmt_gain(char *b, size_t n, int t, int unit, int tenth) {
    const char *sign = t > 0 ? "+" : t < 0 ? "-" : "";
    int a = abs(t);
    if (a % 10 || tenth) snprintf(b, n, "%s%d.%d%s", sign, a / 10, a % 10, unit ? " dB" : "");
    else snprintf(b, n, "%s%d%s", sign, a / 10, unit ? " dB" : "");
}
static void fmt_hz(char *b, size_t n, int hz) {
    if (hz < 1000) snprintf(b, n, "%d Hz", hz);
    else if (hz < 10000) snprintf(b, n, hz % 100 ? "%.2f kHz" : "%.1f kHz", hz / 1000.0);
    else snprintf(b, n, "%.1f kHz", hz / 1000.0);
}
static void fmt_q(char *b, size_t n, int q, int name) {
    snprintf(b, n, q % 10 || !name ? "%s%.2f" : "%s%.1f", name ? "Q " : "", q / 100.0);
}
static void sign_draw(lv_event_t *e) {                     /* a chevron, - or + , drawn so that every theme has it */
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    char s = (char)(intptr_t)lv_event_get_user_data(e);
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    int cx = (a.x1 + a.x2 + 1) / 2, cy = (a.y1 + a.y2 + 1) / 2, step = s == '-' || s == '+';
    lv_color_t c = K.water && step ? K.bg : K.knob && step ? TC(ON_CONTROL) : lv_obj_get_style_text_color(o, 0);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = K.pix ? 4 : 3;
    d.round_start = d.round_end = !K.sq;
    if (step) {
        d.p1.x = cx - 9;
        d.p2.x = cx + 9;
        d.p1.y = d.p2.y = cy;
        lv_draw_line(layer, &d);
        if (s == '+') {
            d.p1.x = d.p2.x = cx;
            d.p1.y = cy - 9;
            d.p2.y = cy + 9;
            lv_draw_line(layer, &d);
        }
        return;
    }
    int k = s == '<' ? -1 : 1, down = s == 'v', r = down ? 5 : 9;
    d.p1.x = down ? cx - 6 : cx - k * r / 2;
    d.p1.y = down ? cy - 3 : cy - r;
    d.p2.x = down ? cx : cx + k * r / 2;
    d.p2.y = down ? cy + 3 : cy;
    lv_draw_line(layer, &d);
    d.p1.x = down ? cx + 6 : cx - k * r / 2;
    d.p1.y = down ? cy - 3 : cy + r;
    lv_draw_line(layer, &d);
}
static lv_obj_t *sign(lv_obj_t *p, char s, int cx, int cy, int w, int h, lv_color_t c, lv_event_cb_t cb, int arg, const char *action) {
    lv_obj_t *o = touch(p, cx, cy, w, h, cb, LV_EVENT_CLICKED, arg, action);
    lv_obj_set_style_text_color(o, c, 0);
    lv_obj_add_event_cb(o, sign_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)s);
    return o;
}
static lv_obj_t *stepper(lv_obj_t *p, char s, int cx, int cy, int r, lv_event_cb_t cb, const char *action) {   /* the round - and + */
    lv_obj_t *o = touch(p, cx, cy, 2 * r, 2 * r, cb, LV_EVENT_SHORT_CLICKED, s == '+' ? 1 : -1, action);
    lv_obj_add_event_cb(o, cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)(s == '+' ? 1 : -1));
    lv_obj_add_event_cb(o, cb, LV_EVENT_LONG_PRESSED_REPEAT, (void *)(intptr_t)(s == '+' ? 1 : -1));
    lv_obj_set_ext_click_area(o, 10);
    lv_obj_set_style_text_color(o, K.fg, 0);
    if (!K.hair && !K.water) {
        lv_obj_set_style_bg_opa(o, K.sq ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, K.knob ? TC(CONTROL_KNOB) : K.surf, 0);
    }
    lv_obj_set_style_radius(o, K.pix ? 0 : K.sq ? 8 : LV_RADIUS_CIRCLE, 0);
    if (K.sq || K.water) {
        lv_obj_set_style_border_width(o, K.sq && !K.pix ? 2 : 3, 0);
        lv_obj_set_style_border_color(o, K.water ? K.bg : K.pix ? K.mut : K.fg, 0);
    }
    lv_obj_set_style_opa(o, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_add_event_cb(o, sign_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)s);
    return o;
}

/* ================================ the four screens and what they share ================================ */
enum { V_PAGE, V_EDIT, V_BAND, V_LIST, V_COUNT };
static const int SCREEN[V_COUNT] = { SCR_EQ, SCR_EQ_EDITOR, SCR_EQ_BAND, SCR_EQ_LIST };
static lv_obj_t *g_root[V_COUNT], *g_box[V_COUNT], *g_title[V_COUNT];
#define ROWS EQ_LAST_ID
static plot_t g_plot[V_COUNT], g_mini[ROWS];               /* a screen's graph; the list has one small one for each row */
static lv_timer_t *g_wait, *g_clean, *g_live;
static int g_live_more;

static struct {
    int p;                                 /* the preset on show, 1..20 */
    eqset_t s;
    int sel;                               /* the fader or band */
    int par;                               /* SCR_EQ_BAND: 0 frequency, 1 gain, 2 Q */
    float db[EQ_NB][GRID];                 /* each band's own curve, worked out again only when it changes */
    float sum[GRID];
} E;

static int preset_on(void) {
    int p = simple_cfg_get_int("eq_preset", 0);
    return p < 0 || p > EQ_LAST_ID ? 0 : p;
}
static int preset_shown(void) {                            /* the one in use, or while it is off the one it goes back to */
    int p = preset_on();
    if (!p) p = simple_cfg_get_int("eq_last", 1);
    return p < 1 || p > EQ_LAST_ID ? 1 : p;
}
static void live_now(void) {
    g_live_more = 0;
    char f[16];
    snprintf(f, sizeof f, "0689000C%04X", 0x100 | E.p);
    ipc_send_cmd(f);
}
static void live_tick(lv_timer_t *t) {
    if (g_live_more) live_now();
    else lv_timer_pause(t);
}
/* what changed is heard at once, and again every 100 ms while a finger is moving */
static void hear(void) {
    if (preset_on() != E.p) {
        if (ui_eq_select(E.p) < 0) ui_toast("Couldn't switch EQ");
        return;
    }
    g_live_more = 1;
    if (!g_live) g_live = lv_timer_create(live_tick, 100, NULL);
    else if (!lv_timer_get_paused(g_live)) return;
    live_now();
    lv_timer_reset(g_live);
    lv_timer_resume(g_live);
}
static void retitle(int v, const char *t);
/* before the first change to a built-in preset: an own copy, which takes its place */
static int make_own(void) {
    if (E.p >= EQ_OWN) return 1;
    int slot = eqstore_free_slot();
    if (!slot) {
        ui_toast("Your ten presets are full.\nHold one in the list to clear it.");
        return 0;
    }
    char name[64], key[24], msg[90];
    snprintf(name, sizeof name, "My %s", ui_eq_name(E.p));
    snprintf(key, sizeof key, "eq_name%d", slot);
    simple_cfg_set_str(key, name);
    E.p = slot;
    snprintf(msg, sizeof msg, "Saved as %s", name);
    ui_toast(msg);
    if (screen_current() == SCR_EQ_EDITOR) retitle(V_EDIT, name);
    return 1;
}
static void changed(void) {
    if (E.s.peq) {
        E.s.peq_own = 1;
        E.s.has_pre = 0;                                   /* from here on the level is worked out */
    } else E.s.simple_own = 1;
    E.s.used = 1;
    eqstore_put(E.p, &E.s);
    hear();
}
static void curve_sum(void) {
    memset(E.sum, 0, sizeof E.sum);
    for (int k = 0; k < E.s.nb; k++) for (int i = 0; i < GRID; i++) E.sum[i] += E.db[k][i];
}
static void curve_band(int k) {
    grid_init();
    if (k >= 0 && k < E.s.nb) eqb_curve(&E.s.b[k], g_hz, E.db[k], GRID);
    curve_sum();
}
static int by_hz(const void *a, const void *b) {
    return ((const eqb_t *)a)->hz - ((const eqb_t *)b)->hz;
}
static int load(void) {                                    /* E from the store; bands in order of frequency */
    int p = preset_shown(), other = p != E.p;
    if (eqstore_get(p, &E.s) != 0) return -1;
    E.p = p;
    if (E.s.peq) {
        eqb_t keep = E.sel >= 0 && E.sel < E.s.nb ? E.s.b[E.sel] : E.s.b[0];
        qsort(E.s.b, (size_t)E.s.nb, sizeof *E.s.b, by_hz);
        for (int i = 0; i < E.s.nb && !other; i++) if (!memcmp(&E.s.b[i], &keep, sizeof keep)) E.sel = i;
        for (int k = 0; k < E.s.nb; k++) eqb_curve(&E.s.b[k], (grid_init(), g_hz), E.db[k], GRID);
        curve_sum();
    }
    int n = E.s.peq ? E.s.nb : EQ_NS;
    if (other || E.sel >= n) E.sel = 0;
    return 0;
}
static void retitle(int v, const char *t) {
    if (g_title[v] && th_zune()) say(g_title[v], t);
    else if (g_title[v]) theme_title_text(g_title[v], t);
}
static void zune_back(lv_event_t *e) {
    (void)e;
    screen_back();
}
/* a screen from nothing: header, and one box the theme's styling pass leaves alone */
static lv_obj_t *fresh(int v, const char *title, lv_event_cb_t back) {
    lv_obj_t *root = g_root[v];
    look();
    lv_obj_clean(root);
    plot_free(&g_plot[v]);
    if (v == V_LIST) for (int i = 0; i < ROWS; i++) plot_free(&g_mini[i]);
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    if (th_braun()) br_face(root);
    lv_obj_t *box = g_box[v] = lv_obj_create(root);
    lv_obj_remove_style_all(box);
    kit_bare(box);
    lv_obj_set_size(box, 360, 360);
    lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    if (th_zune()) {                                       /* its big header would cover the graph */
        g_title[v] = text(root, title, 188, 42, face(24), K.fg);
        kit_keep(g_title[v]);
        lv_point_t sz;
        lv_text_get_size(&sz, lv_label_get_text(g_title[v]), face(24), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x > 176) lv_obj_set_style_text_font(g_title[v], face(18), 0);
        lv_label_set_long_mode(g_title[v], LV_LABEL_LONG_DOT);
        lv_obj_set_size(g_title[v], sz.x > 176 ? 176 : sz.x + 2, lv_font_get_line_height(face(sz.x > 176 ? 18 : 24)));
        lv_obj_update_layout(g_title[v]);
        lv_obj_t *b = touch(root, 180 - lv_obj_get_width(g_title[v]) / 2 - 12, 42, 44, 44, zune_back, LV_EVENT_CLICKED, 0, "nav.back");
        lv_obj_set_style_text_color(b, K.fg, 0);
        lv_obj_add_event_cb(b, sign_draw, LV_EVENT_DRAW_MAIN, (void *)(intptr_t)'<');
        kit_keep(b);
    } else g_title[v] = ui_header_cb(root, title, back);
    return box;
}
static void wait_tick(lv_timer_t *t) {
    int cur = screen_current(), v = -1;
    for (int i = 0; i < V_COUNT; i++) if (SCREEN[i] == cur) v = i;
    if (v >= 0 && !eqstore_ready()) return;
    lv_timer_pause(t);
    if (v >= 0) eqcurve_refresh(cur);
}
static int loading(int v) {                                /* the presets are still being read: come back in a moment */
    if (eqstore_ready() && load() == 0) return 0;
    text(fresh(v, "Equalizer", NULL), "Loading...", 180, 180, face(20), K.mut);
    if (!g_wait) g_wait = lv_timer_create(wait_tick, 150, NULL);
    lv_timer_resume(g_wait);
    return 1;
}
/* left the equalizer: its pictures give their memory back once nothing slides any more */
static void clean_tick(lv_timer_t *t) {
    int cur = screen_current(), keep = 0;
    for (int i = 0; i < V_COUNT; i++) if (SCREEN[i] == cur) keep = 1;
    if (cur == SCR_QUICK || cur == SCR_SAVER || keep) return;
    for (int i = 0; i < V_COUNT; i++) {
        if (!g_box[i]) continue;
        lv_obj_clean(g_root[i]);
        g_box[i] = g_title[i] = NULL;
        plot_free(&g_plot[i]);
    }
    for (int i = 0; i < ROWS; i++) plot_free(&g_mini[i]);
    lv_timer_pause(t);
}
static void entered(void) {
    if (!g_clean) g_clean = lv_timer_create(clean_tick, 1500, NULL);
    lv_timer_resume(g_clean);
    if (eqstore_take_error()) ui_toast("Couldn't save the equalizer");
}

/* ================================ the page ================================ */
static lv_obj_t *g_name;
static void page_show(void);
static void page_later(void *u) {
    (void)u;
    if (screen_current() == SCR_EQ) page_show();
}
static void page_pick(int p) {
    if (ui_eq_select(p) < 0) ui_toast("Couldn't switch EQ");
    lv_async_call(page_later, NULL);
}
static void page_step(lv_event_t *e) {                     /* the next preset, past empty ones */
    int d = (int)(intptr_t)lv_event_get_user_data(e), p = E.p;
    eqset_t s;
    for (int i = 0; i < EQ_LAST_ID; i++) {
        p = (p - 1 + d + EQ_LAST_ID) % EQ_LAST_ID + 1;
        if (eqstore_get(p, &s) == 0 && s.used) break;
    }
    page_pick(p);
}
static void page_toggle(lv_event_t *e) {
    (void)e;
    page_pick(preset_on() ? 0 : E.p);
}
static void page_mode(lv_event_t *e) {
    int peq = (int)(intptr_t)lv_event_get_user_data(e);
    if (E.s.peq == peq || !make_own()) return;
    if (peq) eqset_to_peq(&E.s);
    else eqset_to_simple(&E.s);
    E.s.used = 1;
    E.sel = 0;
    eqstore_put(E.p, &E.s);
    hear();
    lv_async_call(page_later, NULL);
}
static void page_edit(lv_event_t *e) {
    (void)e;
    screen_show(SCR_EQ_EDITOR);
}
static int g_list_types;
static void page_list(lv_event_t *e) {
    (void)e;
    g_list_types = 0;
    screen_show(SCR_EQ_LIST);
}
static void renamed(const char *name) {
    char key[24];
    if (!name || !*name) return;
    snprintf(key, sizeof key, "eq_name%d", E.p);
    if (simple_cfg_set_str(key, name)) ui_toast("Couldn't save the name");
    lv_async_call(page_later, NULL);
}
static void page_rename(lv_event_t *e) {
    (void)e;
    if (E.p < EQ_OWN) ui_toast("Built-in presets keep their name");
    else kbinput_open("Preset name", ui_eq_name(E.p), renamed);
}
static void curve_of(const eqset_t *s, int w, float y0, float k, float lim, float *y) {
    if (!s->peq) {
        smooth(s->simple, w, y0, k, y);
        return;
    }
    float db[GRID];
    sum_of(s, db);
    trace(db, w, y0, k, lim, y);
}
static void segment(lv_obj_t *box, int x, int w, int y, int h, const char *t, int on, int arg) {
    lv_obj_t *o = touch(box, x, y, w, h, page_mode, LV_EVENT_CLICKED, arg, arg ? "eq.mode.peq" : "eq.mode.simple");
    if (on && !K.hair) {
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, K.acc, 0);
        lv_obj_set_style_radius(o, K.pix ? 0 : K.sq ? 6 : LV_RADIUS_CIRCLE, 0);
    }
    text(box, t, x, y, face(20), on ? (K.hair ? K.acc : K.on) : K.mut);
}
static void page_show(void) {
    if (loading(V_PAGE)) return;
    lv_obj_t *box = fresh(V_PAGE, "Equalizer", NULL);
    int on = preset_on() != 0, sh = th_disco() ? (disco_mirror() ? 14 : -14) : 0;   /* Disco keeps its circle on the rim */
    float y[360];
    plot_t *p = &g_plot[V_PAGE];
    plot_make(p, box, 66 + sh, 78, 228, 96);
    if (p->mem) {
        curve_of(&E.s, 228, 48, 3.7f, 44, y);
        brush_t b = brush(48);
        b.water = 0;
        if (K.water) b.fill = 90;
        b.lw = fminf(b.lw, 4);
        if (!on) {
            b.ink = K.mut;
            b.rainbow = 0;
            b.fill /= 2;
        }
        plot_draw(p, y, &b);
    }
    touch(box, 180 + sh, 126, 220, 92, page_edit, LV_EVENT_CLICKED, 0, "eq.curve");
    sign(box, '<', 34 + (sh > 0 ? sh : 0), 150, 56, 110, K.fg, page_step, -1, "eq.previous");
    sign(box, '>', 326 + (sh < 0 ? sh * 2 : 0), 150, 56, 110, K.fg, page_step, 1, "eq.next");
    lv_obj_t *n = g_name = text(box, ui_eq_name(E.p), 180 + sh, 192, face(28), on ? K.fg : K.mut);
    lv_obj_set_width(n, 236);
    lv_obj_set_style_text_align(n, LV_TEXT_ALIGN_CENTER, 0);
    const lv_font_t *f = face(28);
    for (int k = 0; k < 2; k++) {                          /* a long name gets smaller before it has to scroll */
        lv_point_t sz;
        lv_text_get_size(&sz, lv_label_get_text(n), f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= 236) break;
        f = k ? face(20) : face(24);
    }
    lv_obj_set_style_text_font(n, f, 0);
    lv_label_set_long_mode(n, LV_LABEL_LONG_SCROLL_CIRCULAR);
    touch(box, 180 + sh, 192, 200, 40, page_list, LV_EVENT_CLICKED, 0, "eq.presets");
    if (!K.hair) {                                         /* the switch between the two modes */
        lv_obj_t *t = lv_obj_create(box);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, 212, 44);
        lv_obj_set_pos(t, 74 + sh, 216);
        lv_obj_remove_flag(t, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_radius(t, K.pix ? 0 : K.sq ? 8 : LV_RADIUS_CIRCLE, 0);
        if (K.sq || K.water) {
            lv_obj_set_style_border_width(t, K.pix ? 3 : 2, 0);
            lv_obj_set_style_border_color(t, K.mut, 0);
        } else {
            lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(t, th_braun() ? TC(SURFACE_STRONG) : K.surf, 0);
        }
    }
    segment(box, 127 + sh, 106, 238, 44, "Simple", !E.s.peq, 0);
    segment(box, 233 + sh, 106, 238, 44, "PEQ", E.s.peq, 1);
    text(box, "Edit", 122 + sh, 284, face(20), K.fg);
    touch(box, 118 + sh, 284, 104, 44, page_edit, LV_EVENT_CLICKED, 0, "eq.edit");
    text(box, "Rename", 222 + sh, 284, face(20), E.p < EQ_OWN ? theme_color_mix(K.mut, K.bg, 130) : K.fg);
    touch(box, 226 + sh, 284, 112, 44, page_rename, LV_EVENT_CLICKED, 0, "eq.rename");
    text(box, on ? "On" : "Off", 180 + sh / 2, 328, face(22), on ? K.acc : K.mut);
    touch(box, 180 + sh / 2, 330, 120, 48, page_toggle, LV_EVENT_CLICKED, 0, "eq.toggle");
    entered();
}

/* ================================ the editor ================================ */
#define GX 0
#define GY 70                                              /* the graph: 0 dB in its middle, 6 pixels per dB */
#define GH 156
#define G0 78
#define GK 6.0f
#define GLIM 70.0f
static lv_obj_t *g_val, *g_flab[EQ_NS], *g_bandl, *g_bv[3], *g_hit, *g_reset;

static float fader_y(int i) {
    return G0 - (float)E.s.simple[i] / 10 * GK;
}
static float band_y(int i) {                               /* a band's dot sits on the whole curve */
    float d = db_at(E.sum, hz_x(E.s.b[i].hz)) * GK;
    return G0 - (d > GLIM ? GLIM : d < -GLIM ? -GLIM : d);
}
static void graph_back(lv_event_t *e) {                    /* what lies behind the curve */
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x0 = (float)a.x1, y0 = (float)a.y1 + G0, t = K.pix ? 3 : K.knob && !E.s.peq ? 4 : 2;
    if (!E.s.peq && !K.water) for (int i = 0; i < EQ_NS; i++)
        ink_rect(layer, x0 + (float)FX[i] - t / 2, y0 - 62, x0 + (float)FX[i] + t / 2, y0 + 62, K.line, K.sq ? 0 : 2, 0, K.line);
    if (E.s.peq) for (int f = 100; f <= 10000; f *= 10) {
        float x = x0 + hz_x(f);
        ink_rect(layer, x - (K.pix ? 1.5f : 0.5f), y0 - 70, x + (K.pix ? 1.5f : 0.5f), y0 + 70, K.line, 0, 0, K.line);
    }
    if (K.water || K.pix || K.dither) {
        for (int x = 0; x < 360; x += K.pix ? 12 : 8) ink_rect(layer, x0 + (float)x, y0 - 1, x0 + (float)x + (K.pix ? 6 : 3), y0 + (K.pix ? 2 : 1), K.line, 0, 0, K.line);
    } else ink_rect(layer, x0, y0, x0 + 360, y0 + 1, K.line, 0, 0, K.line);
}
static void graph_front(lv_event_t *e) {
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x0 = (float)a.x1, y0 = (float)a.y1;
    int n = E.s.peq ? E.s.nb : EQ_NS;
    for (int k = 0; k <= n; k++) {                         /* the chosen one last, above the others */
        int i = k < n ? k : E.sel, sel = i == E.sel;
        if ((k < n && sel) || i < 0 || i >= n) continue;
        float x = E.s.peq ? hz_x(E.s.b[i].hz) : (float)FX[i];
        lv_color_t c = K.rain ? rain((int)x, 360) : K.acc;
        char num[12];
        snprintf(num, sizeof num, "%d", i + 1);
        handle(layer, x0 + x, y0 + (E.s.peq ? band_y(i) : fader_y(i)), !E.s.peq || sel ? 17 : 7, sel, E.s.peq && !E.s.b[i].on, E.s.peq ? num : NULL, c);
    }
}
static void graph_paint(void) {
    plot_t *p = &g_plot[V_EDIT];
    float y[360];
    if (!p->cv) return;
    if (p->mem) {
        plot_clear(p);
        brush_t b = brush(G0);
        if (E.s.peq) {
            if (!K.water && E.sel < E.s.nb) {              /* the chosen band's own part */
                trace(E.db[E.sel], 360, G0, GK, GLIM, y);
                brush_t own = b;
                own.fill = K.pix ? 90 : 76;
                own.lw = K.dither ? 1.2f : 0;
                if (K.dither) own.fill = 0;
                if (K.pix) own.ink = K.mut;
                if (K.hair) own.ink = K.acc;
                plot_draw(p, y, &own);
            }
            trace(E.sum, 360, G0, GK, GLIM, y);
        } else smooth(E.s.simple, 360, G0, GK, y);
        plot_draw(p, y, &b);
    }
    lv_obj_invalidate(p->cv);
}
static void values_paint(void) {
    char b[40];
    lv_color_t back = K.water ? K.fg : K.bg, ink = K.water ? K.bg : K.mut;
    lv_obj_set_style_text_color(g_reset, eqset_level(&E.s) ? theme_color_mix(ink, back, 110) : ink, 0);   /* faint: nothing to reset */
    if (!E.s.peq) {
        fmt_gain(b, sizeof b, E.s.simple[E.sel], 1, 0);
        put(g_val, b);
        for (int i = 0; i < EQ_NS; i++) lv_obj_set_style_text_color(g_flab[i], K.water ? K.bg : i == E.sel ? K.acc : K.mut, 0);
        return;
    }
    if (!E.s.nb) return;
    const eqb_t *d = &E.s.b[E.sel];
    snprintf(b, sizeof b, d->on ? "Band %d of %d" : "Band %d of %d, off", E.sel + 1, E.s.nb);
    say(g_bandl, b);
    fmt_hz(b, sizeof b, d->hz);
    put(g_bv[0], b);
    if (eqt_has_gain(d->type)) {
        fmt_gain(b, sizeof b, d->gain, 1, 0);
        put(g_bv[1], b);
    } else say(g_bv[1], TYPE[d->type]);
    fmt_q(b, sizeof b, d->q, 1);
    put(g_bv[2], b);
}
static int clampi(int v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : v;
}
static int nice_hz(double hz) {                            /* three digits are plenty */
    int v = (int)lround(hz);
    if (v >= 10000) v = (v + 50) / 100 * 100;
    else if (v >= 1000) v = (v + 5) / 10 * 10;
    return clampi(v, EQ_HZ_MIN, EQ_HZ_MAX);
}
static struct {
    lv_point_t at;
    int moved, edge, gain;
    double hz, q;
} g_drag;
static void graph_hit(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t pt;
    if (c != LV_EVENT_PRESSED && c != LV_EVENT_PRESSING) return;
    lv_indev_get_point(lv_indev_active(), &pt);
    int n = E.s.peq ? E.s.nb : EQ_NS;
    if (!n) return;
    if (c == LV_EVENT_PRESSED) {
        int best = 0;
        float near = 1e9f;
        for (int i = 0; i < n; i++) {
            float dx = (float)pt.x - (E.s.peq ? hz_x(E.s.b[i].hz) : (float)FX[i]);
            float dy = E.s.peq ? ((float)pt.y - GY - band_y(i)) * 0.6f : 0, d = dx * dx + dy * dy;
            if (i == E.sel && E.s.peq) d *= 0.4f;          /* the big one is easier to catch again */
            if (d < near) {
                near = d;
                best = i;
            }
        }
        g_drag.at = pt;
        g_drag.moved = 0;
        g_drag.edge = disco_mirror() ? pt.x > 296 : pt.x < 64;   /* a swipe back may start here */
        g_drag.gain = E.s.peq ? E.s.b[best].gain : E.s.simple[best];
        g_drag.hz = E.s.peq ? E.s.b[best].hz : 0;
        g_drag.q = E.s.peq ? E.s.b[best].q : 0;
        if (best != E.sel) {
            E.sel = best;
            graph_paint();
            values_paint();
        }
        return;
    }
    int dx = pt.x - g_drag.at.x, dy = pt.y - g_drag.at.y;
    if (!g_drag.moved) {
        if (abs(dx) < 7 && abs(dy) < 7) return;
        if (g_drag.edge && abs(dx) > abs(dy)) return;
        if (!make_own()) {
            lv_indev_wait_release(lv_indev_active());
            return;
        }
        g_drag.moved = 1;
        g_drag.at = pt;                                    /* no jump when it lets go of its place */
        return;
    }
    if (!E.s.peq) {
        int v = clampi(g_drag.gain - (int)lroundf((float)dy / GK * 10), -EQ_GAIN_MAX, EQ_GAIN_MAX);
        v = (int)lround(v / 5.0) * 5;
        if (v == E.s.simple[E.sel]) return;
        E.s.simple[E.sel] = (short)v;
    } else {
        eqb_t *b = &E.s.b[E.sel], was = *b;
        b->hz = nice_hz(x_hz(hz_x(g_drag.hz) + dx));
        if (eqt_has_gain(b->type)) b->gain = (short)clampi(g_drag.gain - (int)lroundf((float)dy / GK * 10), -EQ_GAIN_MAX, EQ_GAIN_MAX);
        else b->q = (short)clampi((int)lround(g_drag.q * pow(2, -dy / 30.0)), EQ_Q_MIN, EQ_Q_MAX);   /* a cut has no gain: up is steeper */
        if (!memcmp(&was, b, sizeof was)) return;
        curve_band(E.sel);
    }
    graph_paint();
    values_paint();
    changed();
}
static void fader_step(lv_event_t *e) {
    int d = (int)(intptr_t)lv_event_get_user_data(e), v = clampi(E.s.simple[E.sel] + d * 5, -EQ_GAIN_MAX, EQ_GAIN_MAX);
    if (v == E.s.simple[E.sel] || !make_own()) return;
    E.s.simple[E.sel] = (short)v;
    graph_paint();
    values_paint();
    changed();
}
static void band_step(lv_event_t *e) {
    if (E.s.nb < 1) return;
    E.sel = (E.sel + (int)(intptr_t)lv_event_get_user_data(e) + E.s.nb) % E.s.nb;
    graph_paint();
    values_paint();
}
static void band_open(lv_event_t *e) {
    E.par = (int)(intptr_t)lv_event_get_user_data(e);
    if (E.sel < E.s.nb) screen_show(SCR_EQ_BAND);
}
static void editor_show(void);
static void editor_later(void *u) {
    (void)u;
    if (screen_current() == SCR_EQ_EDITOR) editor_show();
}
static void band_add(lv_event_t *e) {                      /* a new band in the widest gap; it does nothing until it is moved */
    (void)e;
    if (E.s.nb >= EQ_NB || !make_own()) return;
    double lo = 40, hi = 16000, wide = 0, at = 1000, from = lo;
    for (int i = 0; i <= E.s.nb; i++) {
        double to = i < E.s.nb ? E.s.b[i].hz : hi;
        if (to > lo && from < hi && to / from > wide) {
            wide = to / from;
            at = sqrt(to * from);
        }
        if (i < E.s.nb && to > from) from = to;
    }
    int k = 0;
    while (k < E.s.nb && E.s.b[k].hz < at) k++;
    memmove(&E.s.b[k + 1], &E.s.b[k], (size_t)(E.s.nb - k) * sizeof *E.s.b);
    E.s.b[k] = (eqb_t){ EQT_BELL, 1, nice_hz(at), 0, 100 };
    E.s.nb++;
    E.sel = k;
    changed();
    lv_async_call(editor_later, NULL);
}
static struct {
    int p, peq;
} g_ask;                                                   /* what the question was about */
static void reset_yes(void) {
    if (screen_current() != SCR_EQ_EDITOR || E.p != g_ask.p || E.s.peq != g_ask.peq || !make_own()) return;
    eqset_reset(&E.s);
    for (int k = 0; E.s.peq && k < E.s.nb; k++) curve_band(k);
    graph_paint();
    values_paint();
    changed();
}
static void reset_ask(lv_event_t *e) {                     /* it is saved at once, so it asks first */
    (void)e;
    if (eqset_level(&E.s)) return;
    g_ask.p = E.p;
    g_ask.peq = E.s.peq;
    fileops_confirm(E.s.peq ? "Reset all bands?" : "Reset all sliders?", E.p < EQ_OWN ? "In a copy of this preset" : "Sets everything to 0 dB", "Reset", reset_yes);
}
static void reset_button(lv_obj_t *box, int cx, int cy, int w, lv_color_t c) {
    g_reset = text(box, E.s.peq ? "Reset" : "Reset all", cx, cy, face(K.pix ? 14 : 18), c);
    touch(box, cx, 340, w, 36, reset_ask, LV_EVENT_CLICKED, 0, "eq.reset");
}
static void pad_open(lv_event_t *e);
static void editor_show(void) {
    if (loading(V_EDIT)) return;
    lv_obj_t *box = fresh(V_EDIT, ui_eq_name(E.p), NULL);
    plot_t *p = &g_plot[V_EDIT];
    plot_make(p, box, GX, GY, 360, GH);
    lv_obj_add_event_cb(p->cv, graph_back, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    lv_obj_add_event_cb(p->cv, graph_front, LV_EVENT_DRAW_POST, NULL);
    if (K.water) {                                         /* Tide: below the curve the page is under water */
        lv_obj_t *w = lv_obj_create(box);
        lv_obj_remove_style_all(w);
        lv_obj_set_size(w, 360, 360 - GY - GH);
        lv_obj_set_pos(w, 0, GY + GH);
        lv_obj_remove_flag(w, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(w, K.fg, 0);
        lv_obj_set_style_bg_opa(w, LV_OPA_COVER, 0);
    }
    lv_color_t fg = K.water ? K.bg : K.fg, mut = K.water ? K.bg : K.mut, acc = K.water ? K.bg : K.acc;
    g_hit = lv_obj_create(box);
    lv_obj_remove_style_all(g_hit);
    lv_obj_set_size(g_hit, 360, GH + 8);
    lv_obj_set_pos(g_hit, 0, GY - 4);
    lv_obj_remove_flag(g_hit, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_set_style_bg_opa(g_hit, LV_OPA_TRANSP, 0);
    ui_on(g_hit, graph_hit, LV_EVENT_ALL, NULL, "eq.graph", UI_CORE);
    if (!E.s.peq) {
        static const int NX[EQ_NS] = { -4, -3, 2, 3, 0 };   /* room between the longer names */
        for (int i = 0; i < EQ_NS; i++) g_flab[i] = text(box, FADER[i], FX[i] + NX[i], 239, face(K.pix ? 14 : 16), mut);
        stepper(box, '-', 84, 286, 25, fader_step, "eq.minus");
        stepper(box, '+', 276, 286, 25, fader_step, "eq.plus");
        g_val = text(box, "", 180, 284, face(36), acc);
        touch(box, 180, 284, 120, 50, pad_open, LV_EVENT_CLICKED, 1, "eq.type");
        reset_button(box, 180, 332, 110, mut);   /* at the rim, away from the faders, - and + */
    } else {
        static const char *const TICK[3] = { "100", "1k", "10k" };
        for (int i = 0; i < 3; i++) put(text(box, "", (int)hz_x(100 * pow(10, i)), 234, face(14), mut), TICK[i]);
        if (E.s.nb) {
            sign(box, '<', 62, 264, 64, 44, fg, band_step, -1, "eq.band.previous");
            sign(box, '>', 298, 264, 64, 44, fg, band_step, 1, "eq.band.next");
            g_bandl = text(box, "", 180, 264, face(20), acc);
            touch(box, 180, 262, 160, 36, band_open, LV_EVENT_CLICKED, 0, "eq.band");
            static const int VX[3] = { 98, 192, 272 };
            for (int i = 0; i < 3; i++) {
                g_bv[i] = text(box, "", VX[i] - (K.pix && !i ? 6 : 0), 297, face(K.pix ? 14 : 20), fg);
                touch(box, VX[i], 299, 86, 36, band_open, LV_EVENT_CLICKED, i, i == 0 ? "eq.band.frequency" : i == 1 ? "eq.band.gain" : "eq.band.q");
            }
        } else text(box, "No bands yet", 180, 280, face(20), mut);
        if (E.s.nb < EQ_NB) {                              /* "of 10" above says it when there is no room */
            text(box, "+ Band", 142, 334, face(K.pix ? 14 : 18), mut);
            touch(box, 132, 340, 84, 36, band_add, LV_EVENT_CLICKED, 0, "eq.band.add");
        }
        reset_button(box, E.s.nb < EQ_NB ? 220 : 180, 334, 84, mut);
    }
    values_paint();
    graph_paint();
    entered();
}

/* ================================ one band exactly ================================ */
#define MY 72                                              /* the small curve above */
#define MH 56
#define M0 28
static lv_obj_t *g_ruler, *g_big, *g_tab[3], *g_tabl[3], *g_type;
static double g_rpos;                                      /* where the scale stood when the finger came down */
static int g_rx;

static eqb_t *cur(void) {
    return &E.s.b[E.sel];
}
/* the scale: 1/24 octave, 0.1 dB, or 1/24 of a doubling of Q for each line */
static double scale_pos(void) {
    return E.par == 0 ? 24 * log2(cur()->hz / 20.0) : E.par == 1 ? cur()->gain : 24 * log2(cur()->q / 10.0);
}
static int value_get(void) {
    return E.par == 0 ? cur()->hz : E.par == 1 ? cur()->gain : cur()->q;
}
static int value_at(double pos) {
    if (E.par == 0) return nice_hz(20 * pow(2, pos / 24));
    if (E.par == 1) return clampi((int)lround(pos), -EQ_GAIN_MAX, EQ_GAIN_MAX);
    return clampi((int)lround(10 * pow(2, pos / 24)), EQ_Q_MIN, EQ_Q_MAX);
}
static void mini_front(lv_event_t *e) {
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    float x = hz_x(cur()->hz), d = db_at(E.sum, x) * 2.4f;
    d = d > 25 ? 25 : d < -25 ? -25 : d;
    handle(lv_event_get_layer(e), (float)a.x1 + x, (float)a.y1 + M0 - d, 10, 1, !cur()->on, NULL, K.rain ? rain((int)x, 360) : K.acc);
}
static void mini_back(lv_event_t *e) {
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    if (!K.water) ink_rect(lv_event_get_layer(e), (float)a.x1, (float)a.y1 + M0, (float)a.x2 + 1, (float)a.y1 + M0 + 1, K.line, 0, 0, K.line);
}
static void ruler_draw(lv_event_t *e) {
    lv_area_t a;
    lv_obj_get_coords(lv_event_get_target(e), &a);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_color_t ink = K.water ? K.bg : K.fg, back = K.water ? K.fg : K.bg;
    double pos = scale_pos(), lo = E.par == 1 ? -EQ_GAIN_MAX : 0, hi = E.par == 0 ? 24 * log2(1000) : E.par == 1 ? EQ_GAIN_MAX : 24 * log2(100);
    float cx = (float)(a.x1 + a.x2 + 1) / 2, y = (float)a.y2 + 1, half = (float)(a.x2 - a.x1) / 2;
    int big = E.par == 1 ? 10 : 8;
    for (int i = (int)ceil(pos - half / 11); i <= (int)floor(pos + half / 11); i++) {
        if (i < lo || i > hi + 0.01) continue;
        float x = cx + (float)(i - pos) * 11, fade = 1 - fabsf(x - cx) / (half + 14), t = K.pix ? 3 : i % big ? 2 : 3;
        ink_rect(layer, x - t / 2, y - (i % big ? 24 : 34), x + t / 2, y - 2, theme_color_mix(ink, back, (uint8_t)(255 * (K.sq ? 1 : fade))), 0, 0, ink);
    }
    float t = K.pix ? 6 : 5;
    ink_rect(layer, cx - t / 2, (float)a.y1, cx + t / 2, y + 2, K.water || K.invert ? ink : K.acc, K.sq ? 0 : 3, 0, ink);
}
static void band_values(void) {
    char b[32];
    const eqb_t *d = cur();
    if (E.par == 0) fmt_hz(b, sizeof b, d->hz);
    else if (E.par == 1) fmt_gain(b, sizeof b, d->gain, 1, 1);
    else fmt_q(b, sizeof b, d->q, 0);
    if (E.par == 0 && d->hz >= 1000 && d->hz < 10000) snprintf(b, sizeof b, "%.2f kHz", d->hz / 1000.0);
    put(g_big, b);
    snprintf(b, sizeof b, d->on ? "%s" : "%s, off", TYPE[d->type]);
    say(g_type, b);
}
static void band_paint(void) {
    plot_t *p = &g_plot[V_BAND];
    float y[360];
    if (p->mem) {
        plot_clear(p);
        brush_t b = brush(M0);
        b.lw = fminf(b.lw, 3);
        trace(E.sum, 360, M0, 2.4f, 25, y);
        plot_draw(p, y, &b);
    }
    lv_obj_invalidate(p->cv);
    lv_obj_invalidate(g_ruler);
    band_values();
}
static void value_set(int v) {
    if (v == value_get() || !make_own()) return;
    if (E.par == 0) cur()->hz = v;
    else if (E.par == 1) cur()->gain = (short)v;
    else cur()->q = (short)v;
    curve_band(E.sel);
    band_paint();
    changed();
}
static void ruler_hit(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t pt;
    if (c != LV_EVENT_PRESSED && c != LV_EVENT_PRESSING) return;
    lv_indev_get_point(lv_indev_active(), &pt);
    if (c == LV_EVENT_PRESSED) {
        g_rx = pt.x;
        g_rpos = scale_pos();
    } else if (abs(pt.x - g_rx) >= 4) value_set(value_at(g_rpos + (g_rx - pt.x) / 11.0));
}
static void value_step(lv_event_t *e) {
    int d = (int)(intptr_t)lv_event_get_user_data(e), was = value_get(), v = value_at(round(scale_pos()) + d);
    if (v == was || (v > was) != (d > 0)) {                /* where a line is less than one unit */
        v = was + d * (E.par != 0 || was < 1000 ? 1 : was < 10000 ? 10 : 100);
        v = E.par == 0 ? clampi(v, EQ_HZ_MIN, EQ_HZ_MAX) : E.par == 1 ? clampi(v, -EQ_GAIN_MAX, EQ_GAIN_MAX) : clampi(v, EQ_Q_MIN, EQ_Q_MAX);
    }
    value_set(v);
}
static void band_show(void);
static void band_later(void *u) {
    (void)u;
    if (screen_current() == SCR_EQ_BAND) band_show();
}
static void tab_pick(lv_event_t *e) {
    E.par = (int)(intptr_t)lv_event_get_user_data(e);
    lv_async_call(band_later, NULL);
}
static void types_open(lv_event_t *e) {
    (void)e;
    g_list_types = 1;
    screen_show(SCR_EQ_LIST);
}
static void band_show(void) {
    if (loading(V_BAND)) return;
    char t[24];
    if (!E.s.peq || !E.s.nb) {                             /* nothing to show (the preset changed meanwhile) */
        screen_back();
        return;
    }
    snprintf(t, sizeof t, "Band %d", E.sel + 1);
    lv_obj_t *box = fresh(V_BAND, t, NULL);
    lv_color_t fg = K.water ? K.bg : K.fg, mut = K.water ? K.bg : K.mut;
    int gain = eqt_has_gain(cur()->type);
    if (E.par == 1 && !gain) E.par = 0;
    plot_t *p = &g_plot[V_BAND];
    plot_make(p, box, 0, MY, 360, MH);
    lv_obj_add_event_cb(p->cv, mini_back, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    if (K.water) {
        lv_obj_t *w = lv_obj_create(box);
        lv_obj_remove_style_all(w);
        lv_obj_set_size(w, 360, 360 - MY - MH);
        lv_obj_set_pos(w, 0, MY + MH);
        lv_obj_remove_flag(w, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(w, K.fg, 0);
        lv_obj_set_style_bg_opa(w, LV_OPA_COVER, 0);
    }
    lv_obj_add_event_cb(p->cv, mini_front, LV_EVENT_DRAW_POST, NULL);
    static const char *const TAB[3] = { "Freq", "Gain", "Q" };
    for (int i = 0; i < 3; i++) {
        if (i == 1 && !gain) continue;
        int x = gain ? 88 + i * 92 : i ? 230 : 130, on = i == E.par;
        g_tab[i] = touch(box, x, 151, 84, 40, tab_pick, LV_EVENT_CLICKED, i, i == 0 ? "eq.tab.frequency" : i == 1 ? "eq.tab.gain" : "eq.tab.q");
        if (on && !K.hair) {
            lv_obj_set_style_bg_opa(g_tab[i], LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(g_tab[i], K.water ? K.bg : K.acc, 0);
            lv_obj_set_style_radius(g_tab[i], K.pix ? 0 : K.sq ? 6 : LV_RADIUS_CIRCLE, 0);
        }
        g_tabl[i] = text(box, "", x, 151, face(20), on ? (K.hair ? K.acc : K.water ? K.fg : K.on) : mut);
        if (i == 2) put(g_tabl[i], TAB[i]);
        else say(g_tabl[i], TAB[i]);
    }
    g_big = text(box, "", 180, 203, face(36), fg);
    touch(box, 180, 203, 230, 54, pad_open, LV_EVENT_CLICKED, 0, "eq.type");
    g_ruler = lv_obj_create(box);
    lv_obj_remove_style_all(g_ruler);
    lv_obj_set_size(g_ruler, 320, 44);
    lv_obj_set_pos(g_ruler, 20, 232);
    lv_obj_set_ext_click_area(g_ruler, 4);
    lv_obj_remove_flag(g_ruler, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(g_ruler, ruler_draw, LV_EVENT_DRAW_MAIN, NULL);
    ui_on(g_ruler, ruler_hit, LV_EVENT_ALL, NULL, "eq.scale", UI_CORE);
    stepper(box, '-', 100, 304, 22, value_step, "eq.minus");
    stepper(box, '+', 260, 304, 22, value_step, "eq.plus");
    g_type = text(box, "", 180, 308, face(20), fg);
    lv_obj_t *o = sign(box, 'v', 180, 330, 20, 14, fg, types_open, 0, "eq.band.shape");
    (void)o;
    touch(box, 180, 316, 124, 56, types_open, LV_EVENT_CLICKED, 0, "eq.band.shape");
    band_paint();
    entered();
}

/* ---- typing a value ---- */
static lv_obj_t *g_pad, *g_padl;
static char g_typed[10];
static void pad_close(void) {
    if (g_pad) lv_obj_delete(g_pad);
    g_pad = g_padl = NULL;
}
void eqcustom_pad_close(void) {
    pad_close();
}
static void pad_paint(void) {
    put(g_padl, g_typed[0] ? g_typed : "0");
}
static void pad_key(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    size_t n = strlen(g_typed);
    if (k == 'x') {
        if (n) g_typed[n - 1] = 0;
        else {
            lv_obj_delete_async(g_pad);
            g_pad = g_padl = NULL;
            return;
        }
    } else if (n < 6 && (k != '.' || !strchr(g_typed, '.'))) {
        g_typed[n] = (char)k;
        g_typed[n + 1] = 0;
    }
    pad_paint();
}
static void pad_set(lv_event_t *e) {
    int m = (int)(intptr_t)lv_event_get_user_data(e);
    double v = atof(g_typed);
    if (g_typed[0]) {
        int edit = screen_current() == SCR_EQ_EDITOR;
        if (edit) {
            int t = (int)lround(clampi((int)lround(v * 10) * m, -EQ_GAIN_MAX, EQ_GAIN_MAX) / 5.0) * 5;
            if (t != E.s.simple[E.sel] && make_own()) {
                E.s.simple[E.sel] = (short)t;
                graph_paint();
                values_paint();
                changed();
            }
        } else if (E.par == 0) value_set(clampi((int)lround(v * m), EQ_HZ_MIN, EQ_HZ_MAX));
        else if (E.par == 1) value_set(clampi((int)lround(v * 10) * m, -EQ_GAIN_MAX, EQ_GAIN_MAX));
        else value_set(clampi((int)lround(v * 100), EQ_Q_MIN, EQ_Q_MAX));
    }
    lv_obj_delete_async(g_pad);
    g_pad = g_padl = NULL;
}
static void pad_btn(int cx, int cy, int w, int h, const char *s, int strong, lv_event_cb_t cb, int arg, const char *action) {
    lv_obj_t *o = touch(g_pad, cx, cy, w, h, cb, LV_EVENT_CLICKED, arg, action);
    lv_obj_set_style_radius(o, K.pix ? 0 : K.sq ? 6 : 14, 0);
    if (strong || !(K.hair || K.sq || K.water)) {
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(o, strong ? K.acc : th_braun() ? TC(SURFACE_STRONG) : K.surf, 0);
    }
    lv_obj_set_style_opa(o, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, face(strong ? 20 : 24), 0);
    lv_obj_set_style_text_color(l, strong ? K.on : K.fg, 0);
    lv_obj_center(l);
}
static void pad_open(lv_event_t *e) {
    int gain = (int)(intptr_t)lv_event_get_user_data(e) || E.par == 1, q = !gain && E.par == 2;
    lv_obj_t *box = g_box[screen_current() == SCR_EQ_EDITOR ? V_EDIT : V_BAND];
    pad_close();
    g_typed[0] = 0;
    g_pad = lv_obj_create(box);
    lv_obj_remove_style_all(g_pad);
    lv_obj_set_size(g_pad, 360, 360);
    lv_obj_remove_flag(g_pad, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(g_pad, K.bg, 0);
    lv_obj_set_style_bg_opa(g_pad, LV_OPA_COVER, 0);
    lv_obj_move_foreground(box);                           /* above the header */
    g_padl = text(g_pad, "", 180, 50, face(36), K.fg);
    for (int i = 0; i < 12; i++) {
        char s[8] = { "123456789.0x"[i], 0 };
        if (s[0] == 'x') snprintf(s, sizeof s, "%s", LV_SYMBOL_BACKSPACE);
        pad_btn(98 + i % 3 * 82, 102 + i / 3 * 49, 74, 44, s, 0, pad_key, "123456789.0x"[i], "eq.pad.key");
    }
    if (q) pad_btn(180, 304, 130, 46, "Set", 1, pad_set, 1, "eq.pad.set");
    else {
        pad_btn(128, 304, 96, 46, gain ? "- dB" : "Hz", 1, pad_set, gain ? -1 : 1, "eq.pad.set");
        pad_btn(232, 304, 96, 46, gain ? "+ dB" : "kHz", 1, pad_set, gain ? 1 : 1000, "eq.pad.set");
    }
    pad_paint();
}

/* ================================ the lists ================================ */
#define ROW_H 54
static lv_obj_t *g_list;
static int g_clear;

static void list_curve(lv_event_t *e) {                    /* rows follow the round screen */
    (void)e;
    int n = (int)lv_obj_get_child_count(g_list);
    for (int i = 0; i < n; i++) {
        lv_obj_t *r = lv_obj_get_child(g_list, i);
        lv_area_t a;
        lv_obj_get_coords(r, &a);
        if (a.y2 < 40 || a.y1 > 380) continue;
        float d = fmaxf(fabsf((float)a.y1 + 8 - 180), fabsf((float)a.y2 - 8 - 180));
        int in = d >= 176 ? 110 : (int)(180 - sqrtf(180 * 180 - d * d)) + 8;
        if (in > 110) in = 110;
        in &= ~1;
        if (lv_obj_get_style_pad_left(r, 0) != in + 14) {
            lv_obj_set_style_pad_left(r, in + 14, 0);
            lv_obj_set_style_pad_right(r, in + 14, 0);
            lv_obj_t *l = lv_obj_get_child(r, 0);
            lv_obj_t *pic = lv_obj_get_child(r, 1);
            int has = pic && lv_obj_check_type(pic, &lv_canvas_class), room = in < 76;
            if (has) lv_obj_set_style_opa(pic, room ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
            lv_obj_set_width(l, 360 - 2 * (in + 14) - (has && room ? 82 : 0));
        }
    }
}
static void row_back(lv_event_t *e) {                      /* the chosen row where a colour alone wouldn't tell */
    lv_obj_t *r = lv_event_get_target(e);
    lv_area_t a;
    lv_obj_get_coords(r, &a);
    float in = (float)lv_obj_get_style_pad_left(r, 0) - 12;
    ink_rect(lv_event_get_layer(e), (float)a.x1 + in, (float)a.y1 + 2, (float)a.x2 + 1 - in, (float)a.y2 - 1, K.fg, K.pix ? 0 : K.sq ? 6 : 18, 0, K.fg);
}
static lv_obj_t *list_row(const char *name, const char *sub, int state, const float *y, plot_t *p, lv_event_cb_t cb, int arg, const char *action) {
    int sel = state == 1, inv = sel && K.invert;           /* state: 1 chosen, 2 quiet */
    lv_color_t c = inv ? K.bg : sel ? K.acc : state == 2 ? K.mut : K.fg;
    lv_obj_t *r = lv_obj_create(g_list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, 360, ROW_H);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_opa(r, LV_OPA_60, LV_STATE_PRESSED);
    if (inv) lv_obj_add_event_cb(r, row_back, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    ui_on(r, cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)arg, action, UI_CORE);
    lv_obj_t *l = lv_label_create(r);
    lv_obj_set_style_text_font(l, face(20), 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text(l, "");
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_height(l, lv_font_get_line_height(face(20)));
    lv_obj_set_width(l, 180);
    say(l, name);
    if (y) {
        plot_make(p, r, 0, 0, 72, 30);
        lv_obj_align(p->cv, LV_ALIGN_RIGHT_MID, 0, 0);
        brush_t b = { 0, 0, 15, K.pix ? 3 : K.hair ? 2 : 3, inv ? K.bg : sel ? K.acc : state == 2 ? K.mut : K.rain ? K.fg : K.fg, 0 };
        plot_draw(p, y, &b);
    }
    if (!sub) {
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
        return r;
    }
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, -10);
    l = lv_label_create(r);
    lv_label_set_text(l, "");
    say(l, sub);
    lv_obj_set_style_text_font(l, face(14), 0);
    lv_obj_set_style_text_color(l, inv ? K.bg : K.mut, 0);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 13);
    return r;
}
static void preset_pick(lv_event_t *e) {
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    eqset_t s;
    if (eqstore_get(p, &s) != 0) return;
    if (!s.used) {                                         /* an empty one: a new preset, ready to edit */
        eqset_flat(&s);
        eqstore_put(p, &s);
    }
    if (ui_eq_select(p) < 0) {
        ui_toast("Couldn't switch EQ");
        return;
    }
    int fresh_one = !s.simple_own && !s.peq_own && !s.peq;
    screen_back();
    if (fresh_one) screen_show(SCR_EQ_EDITOR);
}
static void list_show(void);
static void list_later(void *u) {
    (void)u;
    if (screen_current() != SCR_EQ_LIST) return;
    int y = g_list ? lv_obj_get_scroll_y(g_list) : 0;
    list_show();
    lv_obj_scroll_to_y(g_list, y, LV_ANIM_OFF);
    list_curve(NULL);
}
static void preset_clear(void) {
    eqset_t s;
    char key[24];
    memset(&s, 0, sizeof s);
    if (g_clear < EQ_OWN || eqstore_put(g_clear, &s) != 0) return;
    snprintf(key, sizeof key, "eq_name%d", g_clear);
    simple_cfg_set_str(key, "");
    if (preset_on() == g_clear) ui_eq_select(0);
    if (simple_cfg_get_int("eq_last", 1) == g_clear) simple_cfg_set_int("eq_last", 1);
    lv_async_call(list_later, NULL);
}
static void preset_hold(lv_event_t *e) {
    int p = (int)(intptr_t)lv_event_get_user_data(e);
    eqset_t s;
    if (p < EQ_OWN || eqstore_get(p, &s) != 0 || !s.used) return;
    g_clear = p;
    lv_indev_wait_release(lv_indev_active());
    fileops_confirm("Clear preset?", ui_eq_name(p), "Clear", preset_clear);
}
static void type_pick(lv_event_t *e) {
    int t = (int)(intptr_t)lv_event_get_user_data(e);
    if (!make_own() || E.sel >= E.s.nb) return;
    if (t < EQT_COUNT) {
        if (cur()->type != t && (t == EQT_LOW_CUT || t == EQT_HIGH_CUT)) cur()->q = 71;   /* a cut starts even, without a bump */
        cur()->type = (short)t;
        cur()->on = 1;
    } else if (t == EQT_COUNT) cur()->on = !cur()->on;
    else {
        memmove(cur(), cur() + 1, (size_t)(E.s.nb - E.sel - 1) * sizeof *E.s.b);
        E.s.nb--;
        if (E.sel >= E.s.nb && E.sel) E.sel--;
    }
    changed();
    screen_back();
    if (t > EQT_COUNT) screen_back();                      /* the band is gone, and its screen with it */
}
static void list_show(void) {
    if (loading(V_LIST)) return;
    char t[24];
    snprintf(t, sizeof t, "Band %d", E.sel + 1);
    if (g_list_types && (!E.s.peq || E.sel >= E.s.nb)) g_list_types = 0;
    lv_obj_t *box = fresh(V_LIST, g_list_types ? t : "Presets", NULL);
    int top = K.dither ? 78 : K.eyes || th_braun() ? 68 : 62;
    g_list = lv_obj_create(box);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_size(g_list, 360, 360 - top);
    lv_obj_set_pos(g_list, 0, top);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_top(g_list, 14, 0);
    lv_obj_set_style_pad_bottom(g_list, 70, 0);
    float y[72];
    if (g_list_types) {
        for (int i = 0; i < EQT_COUNT; i++) {
            eqset_t s;                                     /* its picture: that type, as it does its thing */
            eqset_flat(&s);
            s.peq = 1;
            s.nb = 1;
            s.b[0] = (eqb_t){ (short)i, 1, i == EQT_LOW_CUT ? 160 : i == EQT_HIGH_CUT ? 2500 : 640, 90, i ? 71 : 100 };
            curve_of(&s, 72, i < EQT_LOW_CUT ? 21 : 12, i < EQT_LOW_CUT ? 1.5f : 1, i < EQT_LOW_CUT ? 13 : 16, y);
            list_row(TYPE[i], NULL, cur()->type == i, y, &g_mini[i], type_pick, i, "eq.shape");
        }
        list_row(cur()->on ? "Turn band off" : "Turn band on", NULL, 0, NULL, NULL, type_pick, EQT_COUNT, "eq.band.toggle");
        list_row("Delete band", NULL, 0, NULL, NULL, type_pick, EQT_COUNT + 1, "eq.band.delete");
    } else {
        int at = 0;
        for (int i = 0; i < EQ_LAST_ID; i++) {             /* the own ones first */
            int p = i < 10 ? EQ_OWN + i : i - 9;
            eqset_t s;
            if (eqstore_get(p, &s) != 0) continue;
            if (s.used) curve_of(&s, 72, 15, 1.3f, 13, y);
            lv_obj_t *r = list_row(ui_eq_name(p), !s.used ? "Empty" : p < EQ_OWN ? "Built in" : s.peq ? "PEQ" : "Simple",
                                   p == E.p ? 1 : s.used ? 0 : 2, s.used ? y : NULL, &g_mini[i], preset_pick, p, "eq.preset");
            lv_obj_add_event_cb(r, preset_hold, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)p);
            if (p == E.p) at = i;
        }
        lv_obj_update_layout(g_list);
        lv_obj_scroll_to_y(g_list, at > 1 ? (at - 1) * ROW_H : 0, LV_ANIM_OFF);
    }
    lv_obj_update_layout(g_list);
    lv_obj_add_event_cb(g_list, list_curve, LV_EVENT_SCROLL, NULL);
    list_curve(NULL);
    entered();
}

/* ================================ what the rest of Disco calls ================================ */
static void root_set(int v, lv_obj_t *root) {
    g_root[v] = root;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
}
void eqpreset_create(lv_obj_t *root) {
    root_set(V_PAGE, root);
}
void eqcustom_create(lv_obj_t *root) {
    root_set(V_EDIT, root);
}
void eqband_create(lv_obj_t *root) {
    root_set(V_BAND, root);
}
void eqlist_create(lv_obj_t *root) {
    root_set(V_LIST, root);
}
void eqcurve_refresh(int scr) {
    if (scr == SCR_EQ) page_show();
    else if (scr == SCR_EQ_EDITOR) editor_show();
    else if (scr == SCR_EQ_BAND) band_show();
    else if (scr == SCR_EQ_LIST) list_show();
}
void eqpreset_refresh(void) {
    page_show();
}
void eqcustom_refresh(void) {
    editor_show();
}
void eqcustom_style_apply(void) {                          /* Settings > Display > Equalizer: every entry draws afresh */
}
int eqcustom_owns_point(int x, int y) {                    /* a drag here is the equalizer's, not a swipe */
    int scr = screen_current();
    if (disco_mirror() ? x > 296 : x < 64) return 0;
    if (g_pad) return 1;
    return (scr == SCR_EQ_EDITOR && y >= GY - 4 && y < GY + GH + 4) || (scr == SCR_EQ_BAND && y >= 226 && y < 280);
}
/* at the start, before anything asks for a preset: presets that are named or in use are kept even when they are flat */
void eqcurve_init(void) {
    unsigned keep = 1u << preset_shown();
    for (int p = EQ_OWN; p <= EQ_LAST_ID; p++) {
        char key[24];
        snprintf(key, sizeof key, "eq_name%d", p);
        const char *s = simple_cfg_get_str(key, NULL);
        if (s && *s) keep |= 1u << p;
    }
    eqstore_init(keep);
}
void eqcustom_test_select(int b) {                         /* host renders only */
    if (b < 0 || b >= (E.s.peq ? E.s.nb : EQ_NS)) return;
    E.sel = b;
    if (screen_current() == SCR_EQ_EDITOR) editor_show();
}
#endif
