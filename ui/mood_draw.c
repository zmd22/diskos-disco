/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SongSphere's pictures - see mood_draw.h. The rim is eight small masks (about 10 KB each), so lighting up a mood
 * redraws one eighth of it; covers are turned once, when they arrive. */
#include "mood_draw.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define C 180.0f
#define R_OUT 179.0f          /* the rim's outer edge */
#define R_THIN 174.5f
#define R_IN 145.0f           /* a lit band's inner edge */
#define R_TEXT 159.0f         /* the middle of the names */
#define HALF 0.3727f          /* half a piece: 22.5 degrees less a gap */

void mood_pic_free(mood_pic_t *p) {
    if (p->px) lv_image_cache_drop(&p->dsc);
    free(p->px);
    memset(p, 0, sizeof *p);
}
static int pic(mood_pic_t *p, int w, int h, lv_color_format_t cf, int bpp, size_t extra) {
    size_t n = (size_t)w * h * bpp + extra;
    if (!p->px || p->dsc.data_size != n) {
        mood_pic_free(p);
        p->px = malloc(n);
        if (!p->px) return 0;
    }
    else lv_image_cache_drop(&p->dsc);
    memset(&p->dsc, 0, sizeof p->dsc);
    p->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    p->dsc.header.cf = cf;
    p->dsc.header.w = (uint32_t)w;
    p->dsc.header.h = (uint32_t)h;
    p->dsc.header.stride = (uint32_t)(w * bpp);
    p->dsc.data = p->px;
    p->dsc.data_size = (uint32_t)n;
    return 1;
}
/* the box round mood k's eighth of the rim */
static void piece_box(int k, int *x0, int *y0, int *x1, int *y1) {
    float a0 = 999, b0 = 999, a1 = 0, b1 = 0;
    for (int i = 0; i <= 8; i++) for (int j = 0; j < 2; j++) {
        float t = (float)k * 0.785398f + 0.3927f * (float)(i - 4) / 4, r = j ? R_OUT + 1 : R_IN - 2;
        float x = C + cosf(t) * r, y = C - sinf(t) * r;
        a0 = fminf(a0, x);
        a1 = fmaxf(a1, x);
        b0 = fminf(b0, y);
        b1 = fmaxf(b1, y);
    }
    *x0 = a0 < 0 ? 0 : (int)a0;
    *y0 = b0 < 0 ? 0 : (int)b0;
    *x1 = a1 > 359 ? 359 : (int)a1 + 1;
    *y1 = b1 > 359 ? 359 : (int)b1 + 1;
    if (*x1 > 359) *x1 = 359;
    if (*y1 > 359) *y1 = 359;
}
int mood_band_pic(mood_pic_t *p, int k, int lit) {
    int x0, y0, x1, y1;
    piece_box(k, &x0, &y0, &x1, &y1);
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (!pic(p, w, h, LV_COLOR_FORMAT_A8, 1, 0)) return 0;
    p->x = x0;
    p->y = y0;
    float mid = (float)k * 0.785398f, in = lit ? R_IN : R_THIN;
    float ex = -sinf(mid + HALF), ey = cosf(mid + HALF), fx = sinf(mid - HALF), fy = -cosf(mid - HALF);   /* outward normals of the two sides */
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        float x = (float)(x0 + i) + 0.5f - C, y = C - ((float)(y0 + j) + 0.5f), r = sqrtf(x * x + y * y);
        float d = fmaxf(fmaxf(in - r, r - R_OUT), fmaxf(x * ex + y * ey, x * fx + y * fy));                /* distance outside */
        float a = 0.5f - d;
        p->px[(size_t)j * w + i] = a <= 0 ? 0 : a >= 1 ? 255 : (uint8_t)(a * 255);
    }
    return 1;
}
int mood_name_pic(mood_pic_t *p, int k, const char *text, const lv_font_t *font) {
    /* the name, straight, as a mask of its own ... */
    int tw = lv_text_get_width(text, (uint32_t)strlen(text), font, 0) + 4, th = lv_font_get_line_height(font), pen = 2;
    uint8_t *t = calloc(1, (size_t)tw * th);
    if (!t) return 0;
    for (const char *c = text; *c; c++) {                                      /* the names are plain letters */
        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(font, &g, (uint8_t)*c, (uint8_t)c[1])) continue;
        if (g.box_w && g.box_h) {
            lv_draw_buf_t *b = lv_draw_buf_create(g.box_w, g.box_h, LV_COLOR_FORMAT_A8, LV_STRIDE_AUTO);
            const lv_draw_buf_t *m = b ? lv_font_get_glyph_bitmap(&g, b) : NULL;
            int top = th - font->base_line - g.box_h - g.ofs_y;
            if (m) for (int y = 0; y < g.box_h; y++) for (int x = 0; x < g.box_w; x++) {
                int X = pen + g.ofs_x + x, Y = top + y;
                if (X < 0 || Y < 0 || X >= tw || Y >= th) continue;
                uint8_t v = m->data[(size_t)y * m->header.stride + x], *o = &t[(size_t)Y * tw + X];
                if (v > *o) *o = v;
            }
            lv_font_glyph_release_draw_data(&g);
            if (b) lv_draw_buf_destroy(b);
        }
        pen += g.adv_w;
    }
    /* ... then bent: each pixel of the rim looks up its place along the line and across it */
    int x0, y0, x1, y1, low = k >= 5;
    piece_box(k, &x0, &y0, &x1, &y1);
    int w = x1 - x0 + 1, h = y1 - y0 + 1;
    if (!pic(p, w, h, LV_COLOR_FORMAT_A8, 1, 0)) {
        free(t);
        return 0;
    }
    p->x = x0;
    p->y = y0;
    float mid = (float)k * 0.785398f, cs = cosf(mid), sn = sinf(mid), half = (float)th / 2;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        float x = (float)(x0 + i) + 0.5f - C, y = C - ((float)(y0 + j) + 0.5f), r = sqrtf(x * x + y * y);
        uint8_t *o = &p->px[(size_t)j * w + i];
        *o = 0;
        float v = low ? r - (R_TEXT - half) : R_TEXT + half - r;
        if (v < 0.5f || v > (float)th - 0.5f) continue;
        float a = atan2f(y * cs - x * sn, x * cs + y * sn);                    /* from the piece's middle, anticlockwise */
        float u = (float)tw / 2 + (low ? a : -a) * R_TEXT - 0.5f;
        v -= 0.5f;
        if (u < 0 || u >= (float)(tw - 1) || v >= (float)(th - 1)) continue;
        int iu = (int)u, iv = (int)v;
        float fu = u - (float)iu, fv = v - (float)iv;
        const uint8_t *q = &t[(size_t)iv * tw + iu];
        *o = (uint8_t)((q[0] * (1 - fu) + q[1] * fu) * (1 - fv) + (q[tw] * (1 - fu) + q[tw + 1] * fu) * fv);
    }
    free(t);
    return 1;
}

/* ---- covers ---- */
static float round_box(float x, float y, float half, float r) {                /* distance outside a rounded square */
    float dx = fabsf(x) - (half - r), dy = fabsf(y) - (half - r);
    if (dx <= 0 && dy <= 0) return fmaxf(dx, dy) - r;
    dx = fmaxf(dx, 0);
    dy = fmaxf(dy, 0);
    return sqrtf(dx * dx + dy * dy) - r;
}
int mood_card_pic(mood_pic_t *p, const uint16_t *src, int sw, int px, int radius) {
    if (!pic(p, px, px, LV_COLOR_FORMAT_RGB565A8, 2, (size_t)px * px)) return 0;
    uint16_t *o = (uint16_t *)p->px;
    uint8_t *a = p->px + (size_t)px * px * 2;
    for (int y = 0; y < px; y++) for (int x = 0; x < px; x++) {
        o[(size_t)y * px + x] = src[(size_t)(y * sw / px) * sw + x * sw / px];
        float d = 0.5f - round_box((float)x + 0.5f - (float)px / 2, (float)y + 0.5f - (float)px / 2, (float)px / 2, (float)radius);
        a[(size_t)y * px + x] = d <= 0 ? 0 : d >= 1 ? 255 : (uint8_t)(d * 255);
    }
    return 1;
}
static void rgb_of(uint16_t v, float c[3]) {
    c[0] = (float)((v >> 11) << 3);
    c[1] = (float)(((v >> 5) & 63) << 2);
    c[2] = (float)((v & 31) << 3);
}
int mood_pile_pic(mood_pic_t *p, int w, int h, lv_color_t bg, lv_color_t blank, const mood_card_t *cd, int n) {
    if (!pic(p, w, h, LV_COLOR_FORMAT_RGB565A8, 2, (size_t)w * h)) return 0;
    uint16_t *o = (uint16_t *)p->px;
    uint8_t *mask = p->px + (size_t)w * h * 2;
    memset(mask, 0, (size_t)w * h);
    float bc[3] = { bg.red, bg.green, bg.blue };
    for (int k = n - 1; k >= 0; k--) {                                         /* the lowest first */
        const mood_card_t *c = &cd[k];
        float cs = cosf(c->turn), sn = sinf(c->turn), hf = (float)c->size / 2, reach = hf * (fabsf(cs) + fabsf(sn)) + 2, keep = (float)c->keep / 256;
        int xa = (int)fmaxf(0, c->cx - reach), xb = (int)fminf((float)w - 1, c->cx + reach), ya = (int)fmaxf(0, c->cy - reach), yb = (int)fminf((float)h - 1, c->cy + reach);
        for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) {
            float dx = (float)x + 0.5f - c->cx, dy = (float)y + 0.5f - c->cy, u = dx * cs + dy * sn, v = dy * cs - dx * sn;
            float out = round_box(u, v, hf, 7);
            uint16_t *q = &o[(size_t)y * w + x];
            uint8_t *m8 = &mask[(size_t)y * w + x];
            float under[3], col[3];
            rgb_of(*q, under);
            float a = 0.5f - out;
            if (a <= 0) {                                                      /* a soft edge of shade keeps the cards apart */
                if (out > 7) continue;
                float s = 1 - 0.45f * (1 - out / 7) * (1 - out / 7);
                if (!*m8) continue;
                for (int i = 0; i < 3; i++) col[i] = under[i] * s;
            } else {
                if (a > 1) a = 1;
                float below = (float)*m8 / 255, cover = a + below * (1 - a);
                *m8 = (uint8_t)(cover * 255 + 0.5f);
                a /= cover;                                                    /* its share of the colour */
                if (c->src) {
                    float fu = (u + hf) * (float)c->sw / (float)c->size - 0.5f, fv = (v + hf) * (float)c->sw / (float)c->size - 0.5f, m = (float)c->sw - 1.01f;
                    fu = fmaxf(0, fminf(m, fu));
                    fv = fmaxf(0, fminf(m, fv));
                    int iu = (int)fu, iv = (int)fv;
                    const uint16_t *s = &c->src[(size_t)iv * c->sw + iu];
                    float e[4][3], tu = fu - (float)iu, tv = fv - (float)iv;
                    rgb_of(s[0], e[0]);
                    rgb_of(s[1], e[1]);
                    rgb_of(s[c->sw], e[2]);
                    rgb_of(s[c->sw + 1], e[3]);
                    for (int i = 0; i < 3; i++) col[i] = (e[0][i] * (1 - tu) + e[1][i] * tu) * (1 - tv) + (e[2][i] * (1 - tu) + e[3][i] * tu) * tv;
                } else {
                    col[0] = blank.red;
                    col[1] = blank.green;
                    col[2] = blank.blue;
                }
                for (int i = 0; i < 3; i++) col[i] = under[i] + (bc[i] + (col[i] - bc[i]) * keep - under[i]) * a;
            }
            *q = (uint16_t)(((int)col[0] >> 3) << 11 | ((int)col[1] >> 2) << 5 | (int)col[2] >> 3);
        }
    }
    return 1;
}
