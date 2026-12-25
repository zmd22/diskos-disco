/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Album Roulette's wheel. For a quarter of the ring a table holds each pixel's angle and depth (48 KB); the other three
 * are its mirror images. Turning the wheel is then an addition and one look into a pocket's small picture per pixel, with
 * no image to rotate. Everything opaque is written once per frame. */
#include "roulette_table.h"
#include "own_theme.h"
#include "theme.h"
#include "theme_kit.h"
#include "lvgl/src/misc/lv_area_private.h"
#include "lvgl/src/draw/lv_draw_private.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define W 360
#define H 180                                        /* half of it: the wheel's middle */
#define DEEP (RIM_R - TILE_H)                        /* as far in as a lifted pocket can reach */
#define TAU 6.283185307f

typedef struct {
    uint16_t angle;                                  /* 0 = straight up .. 16384 = to the right */
    uint8_t depth, cover;                            /* 1/4 px from the rim; how much of the pixel is inside it (255 = all) */
} arcpx_t;
typedef struct {
    int32_t row[H];                                  /* px[row[y] + x], x and y from the middle */
    uint8_t from[H], to[H];                          /* x of the first pixel, and after the last */
    arcpx_t px[];
} arc_t;

static arc_t *arc_make(void) {
    arc_t *a = NULL;
    for (int pass = 0; pass < 2; pass++) {
        int n = 0;
        for (int y = 0; y < H; y++) {
            float v = y + 0.5f, in = DEEP * (float)DEEP - v * v, out = (RIM_R + 0.5f) * (RIM_R + 0.5f) - v * v;
            int x0 = in > 0 ? (int)sqrtf(in) : 0, x1 = out > 0 ? (int)(sqrtf(out) + 0.5f) : 0;
            if (x1 < x0) x1 = x0;
            if (pass) {
                a->row[y] = n - x0;
                a->from[y] = (uint8_t)x0;
                a->to[y] = (uint8_t)x1;
                for (int x = x0; x < x1; x++) {
                    float u = x + 0.5f, r = sqrtf(u * u + v * v), d = (RIM_R - r) * 4, c = (RIM_R + 0.5f - r) * 255;
                    a->px[n + x - x0] = (arcpx_t){ (uint16_t)(atan2f(u, v) * (65536 / TAU)), (uint8_t)(d < 0 ? 0 : d > 255 ? 255 : d), (uint8_t)(c < 0 ? 0 : c > 255 ? 255 : c) };
                }
            }
            n += x1 - x0;
        }
        if (!pass && !(a = malloc(sizeof *a + (size_t)n * sizeof *a->px))) return NULL;
    }
    return a;
}

/* ---- drawing ---- */
typedef struct {
    lv_area_t a;                                     /* what may be painted */
    uint8_t *data;
    int stride;
    uint32_t bg, slot, line, ink;
    const uint16_t *tile[TABLE_POCKETS];             /* each pocket's picture, */
    int deep[TABLE_POCKETS];                         /* down to this depth, 1/4 px */
} pen_t;
static uint32_t *at(const pen_t *p, int x, int y) {
    return (uint32_t *)(void *)(p->data + (ptrdiff_t)(y - p->a.y1) * p->stride) + (x - p->a.x1);
}
static inline uint32_t mix(uint32_t to, uint32_t c, int k) {   /* k of 256 of c */
    if (k >= 256) return c;
    if (k <= 0) return to;
    uint32_t rb = to & 0xFF00FFu, g = to & 0xFF00u;
    rb += ((c & 0xFF00FFu) - rb) * (uint32_t)k >> 8;
    g += ((c & 0xFF00u) - g) * (uint32_t)k >> 8;
    return 0xFF000000u | (rb & 0xFF00FFu) | (g & 0xFF00u);
}
static inline uint32_t wide(unsigned p) {                   /* RGB565 to 8 bits a channel */
    unsigned r = p >> 11, g = p >> 5 & 63, b = p & 31;
    return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 2 | g >> 4) << 8 | (b << 3 | b >> 2);
}
static int clamp256(float v) {
    return v <= 0 ? 0 : v >= 256 ? 256 : (int)v;
}
static void ring_row(const table_t *t, const pen_t *p, int y) {
    const arc_t *a = t->arc;
    int below = y >= H, qy = below ? y - H : H - 1 - y, n = t->pockets;
    uint32_t turn = 65536u - (uint32_t)(int)((t->turn - floorf(t->turn)) * 65536) + 32768u / (unsigned)n;   /* half a pocket: 0 is its middle */
    uint32_t gap = (uint32_t)(TAU * 160 * 256 / (float)n);                    /* a pocket's width, 1/256 px */
    int lift = (int)(t->lift * 4);
    for (int side = 0; side < 2; side++) {                                    /* left, right */
        int x0 = side ? H + a->from[qy] : H - a->to[qy], x1 = side ? H + a->to[qy] : H - a->from[qy];
        if (x0 < p->a.x1) x0 = p->a.x1;
        if (x1 > p->a.x2 + 1) x1 = p->a.x2 + 1;
        if (x0 >= x1) continue;
        uint32_t *q = at(p, x0, y);
        const arcpx_t *s = a->px + a->row[qy] + (side ? x0 - H : H - 1 - x0);
        for (int x = x0; x < x1; x++, q++, s += side ? 1 : -1) {
            uint32_t g = side ? (below ? 32768u - s->angle : s->angle) : (below ? 32768u + s->angle : 65536u - s->angle);
            uint32_t f = ((g + turn) & 0xFFFFu) * (uint32_t)n;
            int k = (int)(f >> 16), in = (RIM_R - POCKET_R) * 4 + (k == t->lifted ? lift : 0) - s->depth;
            if (in <= -4) continue;                                           /* further in than this pocket */
            f &= 0xFFFFu;
            uint32_t edge = (f < 32768u ? f : 65535u - f) * gap >> 16;        /* to the wall between two pockets, 1/256 px */
            if (edge <= 90) continue;
            int cover = edge < 346 ? (int)edge - 90 : 256;
            if (in < 0) cover = cover * (in + 4) >> 2;
            if (s->cover < 255) cover = cover * s->cover >> 8;
            uint32_t c = p->slot;
            if (s->depth <= p->deep[k]) {
                const pocket_t *o = &t->p[k];
                c = wide(p->tile[k][(s->depth >> 2) * TILE_W + (int)(f * TILE_W >> 16)]);
                if (o->glow) c = mix(c, 0xFFFFFFFFu, o->glow);
                if (o->dim) c = mix(c, p->bg, o->dim);
            }
            *q = cover == 256 ? c : mix(*q, c, cover);
        }
    }
}
/* a disc with soft edges, one colour or a picture; fade: how much of it is background */
static void disc(const pen_t *p, float cx, float cy, float r, uint32_t c, int alpha, const uint16_t *pic, int fade) {
    int y0 = (int)floorf(cy - r - 0.5f), y1 = (int)ceilf(cy + r + 0.5f);
    if (r <= 0 || alpha <= 0) return;
    if (y0 < p->a.y1) y0 = p->a.y1;
    if (y1 > p->a.y2 + 1) y1 = p->a.y2 + 1;
    int same = pic && r == COVER / 2 && cx == floorf(cx) && cy == floorf(cy);
    int step = (int)(COVER * 32768.0f / r), tap = step / 4;                   /* picture per screen pixel, 1/65536 */
    for (int y = y0; y < y1; y++) {
        float dy = y + 0.5f - cy, out = (r + 0.5f) * (r + 0.5f) - dy * dy, in = (r - 0.5f) * (r - 0.5f) - dy * dy;
        if (out <= 0) continue;
        float far = sqrtf(out), full = r > 0.5f && in > 0 ? sqrtf(in) : 0;
        int x0 = (int)floorf(cx - far), x1 = (int)ceilf(cx + far), f0 = (int)ceilf(cx - full), f1 = (int)floorf(cx + full);
        if (x0 < p->a.x1) x0 = p->a.x1;
        if (x1 > p->a.x2 + 1) x1 = p->a.x2 + 1;
        if (x0 >= x1) continue;
        uint32_t *q = at(p, x0, y);
        int v = (int)((dy + r) * step), u = (int)((x0 + 0.5f - cx + r) * step);
        for (int x = x0; x < x1; x++, q++, u += step) {
            int k = alpha;
            if (x < f0 || x >= f1) {
                float dx = x + 0.5f - cx;
                k = (int)(alpha * clamp256((r + 0.5f - sqrtf(dx * dx + dy * dy)) * 256)) >> 8;
                if (k <= 0) continue;
            }
            uint32_t s = c;
            if (same) s = wide(pic[(y - (int)(cy - r)) * COVER + x - (int)(cx - r)]);
            else if (pic) {                                                   /* four looks into it: smooth when it is smaller or larger */
                uint32_t rb = 0, g = 0;
                for (int i = 0; i < 4; i++) {
                    int a = (u + (i & 1 ? tap : -tap)) >> 16, b = (v + (i & 2 ? tap : -tap)) >> 16;
                    if (a < 0) a = 0;
                    if (b < 0) b = 0;
                    if (a >= COVER) a = COVER - 1;
                    if (b >= COVER) b = COVER - 1;
                    uint32_t w = wide(pic[b * COVER + a]);
                    rb += w & 0xFF00FFu;
                    g += w & 0xFF00u;
                }
                s = 0xFF000000u | (rb >> 2 & 0xFF00FFu) | (g >> 2 & 0xFF00u);
            }
            if (fade) s = mix(s, p->bg, fade);
            *q = mix(*q, s, k);
        }
    }
}
static void circle(const pen_t *p, float r, uint32_t c) {                     /* a line round the middle, 1.5 px */
    for (int y = p->a.y1; y <= p->a.y2; y++) {
        float dy = y + 0.5f - H, out = (r + 1.3f) * (r + 1.3f) - dy * dy, in = (r - 1.3f) * (r - 1.3f) - dy * dy;
        if (out <= 0) continue;
        int far = (int)ceilf(sqrtf(out)), near = in > 0 ? (int)sqrtf(in) : 0;
        for (int x = near; x < far; x++) {
            float d = fabsf(sqrtf((x + 0.5f) * (x + 0.5f) + dy * dy) - r);
            int k = clamp256((1.25f - d) * 256), l = H - 1 - x, g = H + x;
            if (k <= 0) continue;
            if (l >= p->a.x1 && l <= p->a.x2) *at(p, l, y) = mix(*at(p, l, y), c, k);
            if (g >= p->a.x1 && g <= p->a.x2) *at(p, g, y) = mix(*at(p, g, y), c, k);
        }
    }
}
static void ball(const pen_t *p, float bx, float by) {
    int x0 = (int)(bx - BALL_R - 1), x1 = (int)(bx + BALL_R + 2), y0 = (int)(by - BALL_R - 1), y1 = (int)(by + BALL_R + 2);
    if (x0 < p->a.x1) x0 = p->a.x1;
    if (x1 > p->a.x2 + 1) x1 = p->a.x2 + 1;
    if (y0 < p->a.y1) y0 = p->a.y1;
    if (y1 > p->a.y2 + 1) y1 = p->a.y2 + 1;
    for (int y = y0; y < y1; y++) for (int x = x0; x < x1; x++) {
        float dx = x + 0.5f - bx, dy = y + 0.5f - by;
        int k = clamp256((BALL_R + 0.5f - sqrtf(dx * dx + dy * dy)) * 256);
        if (k <= 0) continue;
        float d = sqrtf((dx + 2.4f) * (dx + 2.4f) + (dy + 2.8f) * (dy + 2.8f)) / (BALL_R * 1.6f);   /* light from the upper left */
        uint32_t v = 255 - (uint32_t)(86 * d * d);
        *at(p, x, y) = mix(*at(p, x, y), 0xFF000000u | v << 16 | v << 8 | (v + 6 > 255 ? 255 : v + 6), k);
    }
}
void table_ball_at(const table_t *t, float *x, float *y) {
    *x = H + t->ball_r * sinf(t->ball * TAU);
    *y = H - t->ball_r * cosf(t->ball * TAU);
}
static uint32_t rgb(lv_color_t c) {
    return 0xFF000000u | (lv_color_to_u32(c) & 0xFFFFFFu);
}
static void paint(const table_t *t, pen_t *p) {
    p->bg = rgb(TC(CANVAS));
    p->line = rgb(TC(BORDER));
    p->ink = rgb(TC(TEXT_PRIMARY));
    p->slot = mix(p->bg, p->ink, 28);                /* an empty pocket shows in every theme */
    for (int k = 0; k < t->pockets && t->tile; k++) {
        p->tile[k] = t->tile[k % t->albums];
        p->deep[k] = t->p[k].in ? t->p[k].in * (RIM_R - DEEP) * 4 / 255 : -1;
    }
    for (int y = p->a.y1; y <= p->a.y2; y++) {
        uint32_t *q = at(p, p->a.x1, y);
        for (int n = p->a.x2 - p->a.x1 + 1; n > 0; n--) *q++ = p->bg;
        if (t->arc && t->tile) ring_row(t, p, y);
    }
    if (!t->arc) return;
    circle(p, POCKET_R - 7, p->line);
    if (t->cover) disc(p, t->cx, t->cy, t->cr, 0, 256, t->cover, t->cover_fade);
    if (!t->ball_on) return;
    if (t->tail != 0) for (int i = 20; i > 0; i--) {
        float a = (t->ball - t->tail * (float)i / 20) * TAU;
        disc(p, H + t->ball_r * sinf(a), H - t->ball_r * cosf(a), BALL_R - 0.21f * (float)i, p->ink, 46 - 2 * i, NULL, 0);
    }
    float x, y;
    table_ball_at(t, &x, &y);
    disc(p, x + 1, y + 2, BALL_R + 0.5f, 0xFF000000u, 100, NULL, 0);
    ball(p, x, y);
}
static void draw_cb(lv_event_t *e) {
    table_t *t = lv_event_get_user_data(e);
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *l = lv_event_get_layer(e);
    lv_area_t box;
    pen_t p;
    lv_obj_get_coords(o, &box);
    int bpp = lv_color_format_get_size(l->color_format);
    if (!l->draw_buf || bpp < 3) return;
    if (!lv_area_intersect(&p.a, &box, &l->_clip_area) || !lv_area_intersect(&p.a, &p.a, &l->buf_area)) return;
    ot_settle(o, l);
    int w = lv_area_get_width(&p.a), h = lv_area_get_height(&p.a), stride = (int)l->draw_buf->header.stride;
    uint8_t *out = l->draw_buf->data + (size_t)(p.a.y1 - l->buf_area.y1) * (size_t)stride + (size_t)(p.a.x1 - l->buf_area.x1) * (size_t)bpp;
    lv_area_move(&p.a, -box.x1, -box.y1);
    p.data = bpp == 4 ? out : malloc((size_t)w * (size_t)h * 4);   /* the Disc always has 4; the test pictures 3 */
    p.stride = bpp == 4 ? stride : w * 4;
    if (!p.data) return;
    paint(t, &p);
    if (bpp == 4) return;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) memcpy(out + (size_t)y * (size_t)stride + x * 3, p.data + ((size_t)y * (size_t)w + (size_t)x) * 4, 3);
    free(p.data);
}
static void solid_cb(lv_event_t *e) {
    lv_event_set_cover_res(e, LV_COVER_RES_COVER);
}

/* ---- */
float table_wrap(float turns) {
    return turns - floorf(turns + 0.5f);
}
static void dirty(table_t *t, int x0, int y0, int x1, int y1) {
    lv_area_t box, a = { x0 < 0 ? 0 : x0, y0 < 0 ? 0 : y0, x1 > W - 1 ? W - 1 : x1, y1 > W - 1 ? W - 1 : y1 };
    if (a.x1 > a.x2 || a.y1 > a.y2) return;
    lv_obj_get_coords(t->obj, &box);
    lv_area_move(&a, box.x1, box.y1);
    lv_obj_invalidate_area(t->obj, &a);
}
void table_dirty_disc(table_t *t, float x, float y, float r) {
    dirty(t, (int)(x - r) - 2, (int)(y - r) - 2, (int)(x + r) + 3, (int)(y + r) + 4);
}
void table_dirty_ring(table_t *t) {                  /* all but the largest square the ball never touches */
    enum { S = 82 };
    dirty(t, 0, 0, W - 1, H - S - 1);
    dirty(t, 0, H - S, H - S - 1, H + S);
    dirty(t, H + S + 1, H - S, W - 1, H + S);
    dirty(t, 0, H + S + 1, W - 1, W - 1);
}
int table_create(table_t *t, lv_obj_t *parent) {
    memset(t, 0, sizeof *t);
    t->lifted = -1;
    t->ball_r = TRACK_R;
    t->obj = ot_plain(parent, 0, 0, W, W);
    kit_bare(t->obj);
    lv_obj_add_event_cb(t->obj, draw_cb, LV_EVENT_DRAW_MAIN, t);
    lv_obj_add_event_cb(t->obj, solid_cb, LV_EVENT_COVER_CHECK, NULL);
    return (t->arc = arc_make()) != NULL;
}
void table_release(table_t *t) {
    free(t->arc);
    t->arc = NULL;
    t->tile = NULL;
    t->cover = NULL;
}
