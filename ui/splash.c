/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* splash.c - the Disco! boot splash: the name glitters, then spins up towards you and opens onto the music screen.
 *
 * "Disco!" (Monoton, the "!" in the accent colour) stands on black for a moment with a few sparkles on it. It then
 * spins and flies at the viewer; at speed its strokes smear into the grooves of a disc, and the disc's hole grows until
 * only Home (Disco's Music screen) is left. The name is up from the moment the theme is known. 1.9 s, once per boot, on lv_layer_top; it swallows taps and deletes itself.
 * Zune and Graphite have their own splashes, at the end of this file.
 *
 * Cost on the GPU-less renderer: one opaque 360 px picture per frame, filled here. The word is kept unrolled (1024
 * angles x 180 radii), so spinning is an offset, coming closer is a radius table and the blur is a running sum along
 * the angle: whole numbers only per pixel, no LVGL transforms or blending. Home is drawn once into a picture just
 * before the spin and stays hidden until the end, or LVGL would redraw it under every frame. About 2.5 MB, freed after. */
#include "screens.h"
#include "theme.h"
#include "theme_fonts.h"
#include "theme_kit.h"
#include "textutil.h"
#include "zune_dial.h"
#include "fb_pan.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SP_MS   1900            /* the whole splash */
#define SP_LIST_MS 2600         /* Zune and Graphite */
#define T_SNAP  880             /* Home is drawn into its picture (the name is standing still) */
#define T_STILL 200             /* where the glitter starts when the name has been up since splash_early */
#define T_SPIN  960             /* the name starts to turn */
#define T_OPEN  1330            /* the hole starts to open */
#define NANG    1024            /* the unrolled word: angles, radii */
#define NRAD    180
#define NR4     1024            /* screen radii in quarter pixels */

typedef struct {
    uint32_t px[360 * 360];             /* the frame, XRGB8888 */
    uint8_t word[360 * 360], bang[360 * 360];   /* coverage of "Disco" and of its "!" */
    uint16_t src[NRAD][NANG], pol[NRAD][NANG];  /* both unrolled (word low byte, "!" high): sharp, and this frame's blur */
    uint16_t qa[180 * 180], qr[180 * 180];      /* one quarter of the screen: each pixel's angle and quarter-pixel radius */
} spin_t;

static struct {
    lv_obj_t *root, *img;
    lv_obj_t *under;            /* the screen hidden meanwhile */
    lv_draw_buf_t *home;        /* its picture */
    int early;                  /* splash_early put the name up: no fade-in */
    int ms, len;                /* where the animation is, and its end */
    uint32_t last;              /* the tick it got there */
    int ahead;                  /* the glitter's clock runs this far ahead of ms */
    lv_timer_t *timer;
    int frames;
    uint32_t t0;
} g_sp;
static spin_t *g_w;
static lv_image_dsc_t g_dsc;
static lv_obj_t *g_cover;

static float clampf(float v) {
    return v < 0 ? 0 : v > 1 ? 1 : v;
}
static float seg(float t, float a, float b) {
    return clampf((t - a) / (b - a));
}
static float smooth(float t) {
    t = clampf(t);
    return t * t * (3 - 2 * t);
}
static float ease(float t) {
    t = clampf(t);
    float r = 1 - t;
    return 1 - r * r * r;
}

/* ---- the name, once ---- */
static lv_obj_t *plain(lv_obj_t *parent);
static lv_obj_t *word_label(lv_obj_t *parent, const char *s) {
    lv_obj_t *l = lv_label_create(parent);
    kit_keep(l);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, &diskos_splash_disco_72, 0);
    lv_obj_set_style_text_color(l, TC(FIXED_SPLASH_3), 0);
    lv_obj_update_layout(l);
    return l;
}
static int word_cover(lv_obj_t *l, uint8_t *to, int x) {     /* a label's coverage, at x and centred in height */
    lv_draw_buf_t *b = lv_snapshot_take(l, LV_COLOR_FORMAT_ARGB8888);
    if (!b) return 0;
    int w = b->header.w, h = b->header.h, y = 180 - h / 2;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++)
        if (x + i >= 0 && x + i < 360 && y + j >= 0 && y + j < 360)
            to[(y + j) * 360 + x + i] = b->data[(size_t)j * b->header.stride + (size_t)i * 4 + 3];
    lv_draw_buf_destroy(b);
    return 1;
}
static uint32_t sample(const uint8_t *m, float x, float y) {   /* between four pixels, 0..255 */
    int i = (int)x, j = (int)y;
    if (i < 0 || j < 0 || i > 358 || j > 358) return 0;
    int fx = (int)((x - i) * 256), fy = (int)((y - j) * 256);
    const uint8_t *p = m + j * 360 + i;
    return (uint32_t)((p[0] * (256 - fx) + p[1] * fx) * (256 - fy) + (p[360] * (256 - fx) + p[361] * fx) * fy) >> 16;
}
/* The tables for the spin: a few hundred thousand sines and roots, which the standing name doesn't need. They are made
 * by a thread of their own while Disco loads. */
static pthread_t g_unroll;
static int g_unroll_on;
static void *unroll(void *arg) {
    (void)arg;
    for (int k = 0; k < NANG; k++) {
        float c = cosf(k * 6.2831853f / NANG), s = sinf(k * 6.2831853f / NANG);
        for (int r = 0; r < NRAD; r++) {
            float px = 179.5f + r * c, py = 179.5f + r * s;
            g_w->src[r][k] = (uint16_t)(sample(g_w->word, px, py) | sample(g_w->bang, px, py) << 8);
        }
    }
    for (int j = 0; j < 180; j++) for (int i = 0; i < 180; i++) {
        float dx = i + 0.5f, dy = j + 0.5f;
        g_w->qa[j * 180 + i] = (uint16_t)(atan2f(dy, dx) * (NANG / 6.2831853f) + 0.5f);
        g_w->qr[j * 180 + i] = (uint16_t)(sqrtf(dx * dx + dy * dy) * 4);
    }
    return NULL;
}
static void unroll_wait(void) {
    if (g_unroll_on) pthread_join(g_unroll, NULL);
    g_unroll_on = 0;
}
static int word_make(void) {
    g_w = calloc(1, sizeof *g_w);
    if (!g_w) return 0;
    lv_obj_t *a = word_label(g_sp.root, "Disco"), *b = word_label(g_sp.root, "!");
    int wa = lv_obj_get_width(a), x = 180 - (wa + lv_obj_get_width(b)) / 2;
    int ok = word_cover(a, g_w->word, x) && word_cover(b, g_w->bang, x + wa);
    lv_obj_delete(a);
    lv_obj_delete(b);
    if (!ok) return 0;
    g_unroll_on = pthread_create(&g_unroll, NULL, unroll, NULL) == 0;
    if (!g_unroll_on) unroll(NULL);
    memset(&g_dsc, 0, sizeof g_dsc);
    g_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
    g_dsc.header.w = g_dsc.header.h = 360;
    g_dsc.header.stride = 360 * 4;
    g_dsc.data = (const uint8_t *)g_w->px;
    g_dsc.data_size = sizeof g_w->px;
    return 1;
}

/* ---- drawing into the frame ---- */
static uint32_t rgb_of(lv_color_t c) {
    return (uint32_t)lv_color_to_u32(c) & 0xFFFFFF;
}
static uint32_t scale_rgb(uint32_t c, uint32_t k) {     /* k 0..256 */
    return ((((c & 0xFF00FF) * k) >> 8) & 0xFF00FF) | ((((c & 0xFF00) * k) >> 8) & 0xFF00);
}
static uint32_t add_rgb(uint32_t a, uint32_t b) {       /* light on light, each channel stopping at full */
    uint32_t rb = (a & 0xFF00FF) + (b & 0xFF00FF), g = (a & 0xFF00) + (b & 0xFF00);
    rb |= 0x1000100 - ((rb >> 8) & 0x10001);
    g |= 0x10000 - ((g >> 8) & 0x100);
    return (rb & 0xFF00FF) | (g & 0xFF00);
}
/* a four-pointed sparkle: long thin arms and a bright heart */
static void star(float cx, float cy, float len, float k, uint32_t c) {
    if (k <= 0.02f || len < 1) return;
    int x0 = (int)(cx - len), x1 = (int)(cx + len) + 1, y0 = (int)(cy - len), y1 = (int)(cy + len) + 1;
    for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < 360; y++) for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < 360; x++) {
        float dx = fabsf(x - cx) / len, dy = fabsf(y - cy) / len;
        float v = 1 - sqrtf(dx) - sqrtf(dy) + 0.25f * (1 - dx - dy);
        if (v <= 0) continue;
        v = clampf(v * 1.8f) * k;
        uint32_t *p = &g_w->px[y * 360 + x];
        *p = add_rgb(*p, scale_rgb(c, (uint32_t)(256 * v)));
    }
}
/* the unrolled word smeared over `n` angles */
static void smear(int n) {
    if (n < 2) {
        memcpy(g_w->pol, g_w->src, sizeof g_w->pol);
        return;
    }
    uint32_t inv = 65536u / (uint32_t)n;
    for (int r = 0; r < NRAD; r++) {
        const uint16_t *s = g_w->src[r];
        uint32_t w = 0, b = 0;
        for (int k = -(n / 2); k < n - n / 2; k++) {
            w += s[k & (NANG - 1)] & 255;
            b += s[k & (NANG - 1)] >> 8;
        }
        for (int k = 0; k < NANG; k++) {
            g_w->pol[r][k] = (uint16_t)(((w * inv) >> 16) | (((b * inv) >> 16) << 8));
            uint32_t in = s[(k + n - n / 2) & (NANG - 1)], out = s[(k - n / 2) & (NANG - 1)];
            w += (in & 255) - (out & 255);
            b += (in >> 8) - (out >> 8);
        }
    }
}
/* the word turned by `ang` (in 1/1024 turns) at `scale`, `gain` bright, a hole of radius `hole` in it showing Home */
static void spin_draw(int ang, float scale, float gain, float hole, float sheen) {
    static uint32_t tint[NANG];
    static struct {
        const uint16_t *a, *b;
        uint16_t f, g, m;
    } rad[NR4];
    static const int band[6] = { THEME_CLR_FIXED_SPLASH_BAND_1, THEME_CLR_FIXED_SPLASH_BAND_2, THEME_CLR_FIXED_SPLASH_BAND_3,
                                 THEME_CLR_FIXED_SPLASH_BAND_4, THEME_CLR_FIXED_SPLASH_BAND_5, THEME_CLR_FIXED_SPLASH_BAND_1 };
    uint32_t ink = rgb_of(TC(FIXED_SPLASH_3)), acc = rgb_of(ui_current_accent()), bg = rgb_of(TC(FIXED_SPLASH_BG));
    /* a CD's colours: they stay with the light while the disc turns, twice round the circle */
    for (int k = 0; k < NANG; k++) {
        float h = (float)(k & (NANG / 2 - 1)) / (NANG / 2) * 5;
        int i = (int)h;
        uint32_t c = add_rgb(scale_rgb(rgb_of(theme_color(band[i])), (uint32_t)(256 * (1 - (h - i)))),
                             scale_rgb(rgb_of(theme_color(band[i + 1])), (uint32_t)(256 * (h - i))));
        tint[k] = add_rgb(scale_rgb(ink, (uint32_t)(256 * (1 - sheen))), scale_rgb(c, (uint32_t)(256 * sheen)));
    }
    for (int q = 0; q < NR4; q++) {
        float r = q / 4.0f, s = r / scale;
        int k = (int)s;
        rad[q].a = g_w->pol[k < NRAD ? k : NRAD - 1];
        rad[q].b = g_w->pol[k + 1 < NRAD ? k + 1 : NRAD - 1];
        rad[q].f = (uint16_t)((s - k) * 256);
        float soft = 14 + hole * 0.25f, in = hole > 0 ? smooth((hole - r) / soft + 0.5f) : 0;
        rad[q].m = g_sp.home ? (uint16_t)(256 * in) : 0;
        rad[q].g = k < NRAD - 1 ? (uint16_t)(256 * gain * (1 - in)) : 0;
    }
    for (int j = 0; j < 360; j++) {
        int y = j < 180 ? 179 - j : j - 180;
        const uint16_t *qa = g_w->qa + y * 180, *qr = g_w->qr + y * 180;
        const uint32_t *un = g_sp.home ? (const uint32_t *)(const void *)(g_sp.home->data + (size_t)j * g_sp.home->header.stride) : NULL;
        uint32_t *o = g_w->px + j * 360;
        for (int i = 0; i < 360; i++) {
            int x = i < 180 ? 179 - i : i - 180, q = qr[x], a = qa[x];
            if (i < 180) a = NANG / 2 - a;                         /* the quarter, mirrored into place */
            if (j < 180) a = -a;
            uint32_t m = rad[q].m, c = m ? add_rgb(scale_rgb(un[i], m), scale_rgb(bg, 256 - m)) : bg, g = rad[q].g;
            if (g) {
                int t = (a - ang) & (NANG - 1);
                uint32_t v0 = rad[q].a[t], v1 = rad[q].b[t], f = rad[q].f;
                if (v0 | v1) {
                    uint32_t w = ((v0 & 255) * (256 - f) + (v1 & 255) * f) >> 8, b = ((v0 >> 8) * (256 - f) + (v1 >> 8) * f) >> 8;
                    w = (w * g) >> 8;
                    b = (b * g) >> 8;
                    c = add_rgb(c, scale_rgb(tint[a & (NANG - 1)], w > 256 ? 256 : w));
                    if (b) c = add_rgb(c, scale_rgb(acc, b > 256 ? 256 : b));
                }
            }
            o[i] = c;
        }
    }
}
/* the colours, read on the UI thread: the glitter may draw from its own */
static struct {
    uint32_t bg, ink, acc, band[5];
} g_col;
static void colours_take(void) {
    g_col.bg = rgb_of(TC(FIXED_SPLASH_BG));
    g_col.ink = rgb_of(TC(FIXED_SPLASH_3));
    g_col.acc = rgb_of(ui_current_accent());
    for (int i = 0; i < 5; i++) g_col.band[i] = rgb_of(theme_color(THEME_CLR_FIXED_SPLASH_BAND_1 + i));
}
typedef struct {
    int x1, y1, x2, y2;
} box_t;
static void still_draw(float k, box_t b) {                         /* the word standing, k of the way faded in */
    uint32_t in = (uint32_t)(256 * k);
    for (int y = b.y1; y <= b.y2; y++) for (int p = y * 360 + b.x1; p <= y * 360 + b.x2; p++) {
        uint32_t w = (g_w->word[p] * in) >> 8, e = (g_w->bang[p] * in) >> 8, c = g_col.bg;
        if (w) c = add_rgb(scale_rgb(c, 255 - w), scale_rgb(g_col.ink, w + 1));
        if (e) c = add_rgb(scale_rgb(c, 255 - e), scale_rgb(g_col.acc, e + 1));
        g_w->px[p] = c;
    }
}

/* ---- the glitter ---- */
#define NSPARK  9
#define SPARK_LIFE 340          /* ms */
#define SPARK_ROUND 1000        /* they come round again as long as it takes */
static const struct {           /* where, when (ms), how long the arms are, and the colour (0 white) */
    int16_t x, y, at;
    uint8_t len, col;
} spark[NSPARK] = { { 78, 154, 210, 17, 0 }, { 262, 146, 330, 12, 4 }, { 172, 210, 430, 14, 0 }, { 118, 205, 540, 10, 1 },
                    { 228, 160, 600, 20, 0 }, { 150, 150, 690, 11, 5 }, { 286, 204, 740, 15, 0 }, { 60, 196, 800, 12, 2 }, { 200, 143, 850, 13, 0 } };
static int spark_draw(int i, int clock, float k) {                 /* 1 if it shows at this time */
    if (clock < T_STILL) return 0;
    float v = seg(T_STILL + (clock - T_STILL) % SPARK_ROUND, spark[i].at, spark[i].at + SPARK_LIFE);
    if (v <= 0 || v >= 1) return 0;
    float s = sinf(3.14159f * v);
    star(spark[i].x, spark[i].y, spark[i].len * (0.4f + 0.6f * s), s * k, spark[i].col ? g_col.band[spark[i].col - 1] : g_col.ink);
    return 1;
}
/* While Disco builds its screens the UI thread has no time for frames, so the glitter has a thread of its own, which
 * draws only the few sparkles and puts them on the panel itself. LVGL draws nothing meanwhile. */
static pthread_t g_glit;
static int g_glit_on;
static atomic_int g_glit_stop, g_glit_clock;
static void *glitter(void *arg) {
    (void)arg;
    int shown[NSPARK] = { 0 };
    box_t b[NSPARK];
    struct timespec t0, t;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < NSPARK; i++) {
        int n = spark[i].len + 1;
        b[i] = (box_t){ spark[i].x - n, spark[i].y - n, spark[i].x + n, spark[i].y + n };
    }
    while (!atomic_load(&g_glit_stop)) {
        clock_gettime(CLOCK_MONOTONIC, &t);
        int clock = T_STILL + (int)((t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000), was[NSPARK];
        for (int i = 0; i < NSPARK; i++) if (shown[i]) still_draw(1, b[i]);
        for (int i = 0; i < NSPARK; i++) {
            was[i] = shown[i];
            shown[i] = spark_draw(i, clock, 1);
        }
        for (int i = 0; i < NSPARK; i++) if (was[i] || shown[i]) fbpan_put(g_w->px, 360, b[i].x1, b[i].y1, b[i].x2, b[i].y2);
        atomic_store(&g_glit_clock, clock);
        struct timespec w = { 0, 33000000 };
        nanosleep(&w, NULL);
    }
    return NULL;
}
static void glitter_start(void) {
    atomic_store(&g_glit_stop, 0);
    atomic_store(&g_glit_clock, T_STILL);
    g_glit_on = pthread_create(&g_glit, NULL, glitter, NULL) == 0;
}
static int glitter_stop(void) {                                    /* the time it had reached */
    if (g_glit_on) {
        atomic_store(&g_glit_stop, 1);
        pthread_join(g_glit, NULL);
        g_glit_on = 0;
    }
    return atomic_load(&g_glit_clock);
}
int splash_loading(void) {
    return g_glit_on;
}

/* ---- the timeline ---- */
static void zframe(float t);
static void cframe(float t);
static void splash_frame(int ms) {
    float t = ms / (float)(th_zune() || th_classic() ? SP_LIST_MS : SP_MS);
    if (th_zune()) {
        zframe(t);
        return;
    }
    if (th_classic()) {
        cframe(t);
        return;
    }
    colours_take();
    if (ms >= T_SPIN) unroll_wait();
    if (ms < T_SPIN) still_draw(g_sp.early ? 1 : smooth(seg(ms, 0, 320)), (box_t){ 0, 0, 359, 359 });
    else {
        float u = seg(ms, T_SPIN, SP_MS), turn = 2.6f * u * u;       /* turns so far; speeding up all the way */
        float speed = 5.2f * u / (SP_MS - T_SPIN);                  /* turns per ms */
        float scale = (1 - 0.07f * sinf(3.14159f * clampf(u / 0.3f))) * expf(2 * u * u);   /* a small step back, then at you */
        smear((int)(NANG * speed * (50 + 60 * u)));                 /* the exposure: 50 ms, longer as it nears */
        float open = seg(ms, T_OPEN, SP_MS);
        spin_draw((int)(turn * NANG), scale, 1 + 1.3f * smooth(u * 1.6f), 300 * open * open, 0.5f * smooth(u * 2));
        /* a few flecks thrown off it, each a short trail */
        for (int i = 0; i < 12; i++) {
            float v = seg(ms, T_SPIN + 130 + i * 37 % 260, T_SPIN + 560 + i * 37 % 260);
            if (v <= 0 || v >= 1) continue;
            for (int k = 0; k < 4; k++) {
                float w = v - k * 0.035f, a = i * 2.4f + 3.2f * w, r = 50 + 190 * w * w + i % 3 * 22;
                star(180 + r * cosf(a), 180 + r * sinf(a), (3 + 6 * w) * (1 - 0.15f * k), (1 - v) * (1 - 0.24f * k), i % 3 ? g_col.ink : g_col.band[3]);
            }
        }
    }
    for (int i = 0; i < NSPARK; i++) spark_draw(i, ms + g_sp.ahead, 1 - seg(ms, T_SPIN, T_SPIN + 90));
    lv_image_cache_drop(&g_dsc);
    lv_obj_invalidate(g_sp.img);
}

/* Home, drawn once into a picture and then hidden, so LVGL does not redraw it under every frame */
static void under_hide(int hide) {
    if (g_sp.under && lv_obj_is_valid(g_sp.under)) lv_obj_remove_flag(g_sp.under, LV_OBJ_FLAG_HIDDEN);
    g_sp.under = hide ? lv_screen_active() : NULL;
    if (g_sp.under) lv_obj_add_flag(g_sp.under, LV_OBJ_FLAG_HIDDEN);
}
static void under_snap(void) {
    under_hide(0);
    lv_obj_update_layout(lv_screen_active());
    g_sp.home = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_XRGB8888);
    under_hide(1);
}

static void splash_drawn_cb(lv_event_t *e) {
    (void)e;
    g_sp.frames++;
}   /* a frame actually drawn to the screen */
static void splash_free(void) {
    glitter_stop();
    unroll_wait();
    if (g_sp.timer) lv_timer_delete(g_sp.timer);
    if (g_sp.under) under_hide(0);
    if (g_sp.root) lv_obj_delete(g_sp.root);
    if (g_sp.home) lv_draw_buf_destroy(g_sp.home);
    memset(&g_sp, 0, sizeof g_sp);
    free(g_w);
    g_w = NULL;
}
static void splash_done(void) {
    lv_display_remove_event_cb_with_user_data(lv_display_get_default(), splash_drawn_cb, NULL);
    struct timespec b;
    clock_gettime(CLOCK_BOOTTIME, &b);
    fprintf(stderr, "splash: %d frames drawn in %u ms, up %ld.%02ld s\n", g_sp.frames, (unsigned)lv_tick_elaps(g_sp.t0), (long)b.tv_sec, b.tv_nsec / 10000000);   /* how smoothly this Disc drew it */
    splash_free();
}
/* One frame. The first moments after startup are busy, and a loop held up for half a second would jump over the spin:
 * a frame moves the animation on by 90 ms at most, so then it waits instead. */
static void splash_tick(lv_timer_t *t) {
    (void)t;
    uint32_t d = lv_tick_elaps(g_sp.last);
    g_sp.last = lv_tick_get();
    g_sp.ms += d < 90 ? (int)d : 90;
    if (g_sp.ms >= g_sp.len) {
        splash_done();
        return;
    }
    if (g_w) {
        if (g_sp.under != lv_screen_active()) under_hide(1);        /* another screen came up meanwhile */
        if (g_sp.ms >= T_SNAP && !g_sp.home) under_snap();
        lv_obj_move_foreground(g_sp.root);                          /* a hint or toast waits underneath */
    }
    splash_frame(g_sp.ms);
}
static lv_obj_t *plain(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    kit_keep(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static lv_obj_t *bare_arc(lv_obj_t *parent, int r, int w, lv_color_t c, lv_opa_t opa) {
    lv_obj_t *a = lv_arc_create(parent);
    lv_obj_remove_style_all(a);
    kit_keep(a);
    lv_obj_remove_flag(a, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(a, 2 * r, 2 * r);
    lv_obj_set_pos(a, 180 - r, 180 - r);
    lv_obj_set_style_arc_width(a, w, LV_PART_MAIN);
    lv_obj_set_style_arc_color(a, c, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, opa, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(a, 0, LV_PART_MAIN);
    lv_obj_set_style_arc_opa(a, LV_OPA_TRANSP, LV_PART_INDICATOR);
    return a;
}
static int zbuild(void);
static int cbuild(void);
static int build(void) {
    if (th_zune()) return zbuild();
    if (th_classic()) return cbuild();
    g_sp.root = plain(lv_layer_top());
    lv_obj_set_size(g_sp.root, 360, 360);
    lv_obj_set_style_bg_color(g_sp.root, TC(FIXED_SPLASH_BG), 0);
    lv_obj_set_style_bg_opa(g_sp.root, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_sp.root, LV_OBJ_FLAG_CLICKABLE);             /* swallow taps during the splash */
    kit_bare(g_sp.root);
    if (!word_make()) return 0;
    g_sp.img = lv_image_create(g_sp.root);
    kit_keep(g_sp.img);
    lv_image_set_src(g_sp.img, &g_dsc);
    return 1;
}

/* A plain cover in the splash's colour, put up before the first frame is drawn: Home is built and painted during
 * startup, well before the splash can start (the loop isn't running yet), and showed for a moment without it. */
void splash_cover(void) {
    if (g_sp.root) lv_obj_move_foreground(g_sp.root);       /* over what was built since splash_early */
    if (g_cover || g_sp.root) return;
    g_cover = plain(lv_layer_top());
    kit_bare(g_cover);          /* or a theme makes it a dialog's see-through scrim, and Home shows through */
    lv_obj_set_size(g_cover, 360, 360);
    lv_obj_set_style_bg_color(g_cover, th_classic() ? TC(CANVAS) : TC(FIXED_SPLASH_BG), 0);
    lv_obj_set_style_bg_opa(g_cover, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_cover, LV_OBJ_FLAG_CLICKABLE);
}
static void cover_off(void) {
    if (g_cover) {
        lv_obj_delete(g_cover);
        g_cover = NULL;
    }
}
/* Building the screens and connecting to the player takes seconds on a Disc: the name is up meanwhile, glittering. */
void splash_early(void) {
    if (g_sp.root || th_zune() || th_classic()) return;     /* those two keep the boot picture until splash_cover */
    if (!build()) {
        splash_free();
        return;
    }                           /* no memory: a cover and another try later */
    g_sp.early = 1;
    g_sp.t0 = lv_tick_get();
    splash_frame(0);
    lv_refr_now(NULL);
    glitter_start();
}
int splash_active(void) {
    return g_sp.root || g_cover;
}
void splash_start(void) {
    if (g_sp.root && !g_sp.early) {
        cover_off();
        return;
    }                           /* one splash at a time */
    int from = 0;
    if (g_sp.early) {                                               /* seen long enough already: straight to the spin, the glitter going on */
        int clock = glitter_stop();
        from = clock < T_SNAP ? clock : T_SNAP;
        g_sp.ahead = clock - from;
        fprintf(stderr, "splash: the name stood for %u ms while Disco loaded\n", (unsigned)lv_tick_elaps(g_sp.t0));
    }
    else if (!build()) {
        splash_free();
        cover_off();
        return;
    }   /* no memory for it: straight to Home */
    cover_off();                                                    /* the splash's own black takes over from here */
    g_sp.t0 = lv_tick_get();
    lv_display_add_event_cb(lv_display_get_default(), splash_drawn_cb, LV_EVENT_RENDER_READY, NULL);
    g_sp.ms = from;
    g_sp.len = g_w ? SP_MS : SP_LIST_MS;
    splash_frame(from);
    g_sp.last = lv_tick_get();
    g_sp.timer = lv_timer_create(splash_tick, LV_DEF_REFR_PERIOD, NULL);
    if (!g_sp.timer) splash_done();
}
/* host renders: the splash standing at `ms` (no animation, nothing deleted) */
void splash_test_frame(int ms) {
    if (!g_sp.root && !build()) return;
    if (g_w && ms >= T_SNAP && !g_sp.home) under_snap();
    splash_frame(ms);
}

/* ==== Zune (Figma 01): "disc" in Light 64 with an accent dot, "snowsky" small and spaced under it, a hairline ring on
 * the rim with an accent loader sweeping round it; in, a turn or two, out to Home ==== */
LV_FONT_DECLARE(font_zune_light_64) LV_FONT_DECLARE(font_zune_semibold_11) LV_FONT_DECLARE(font_zune_regular_12)
static lv_obj_t *g_zword, *g_zdot, *g_zsub, *g_zload;
static int zbuild(void) {
    g_sp.root = plain(lv_layer_top());
    lv_obj_set_size(g_sp.root, 360, 360);
    lv_obj_set_style_bg_color(g_sp.root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_sp.root, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_sp.root, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *tr = bare_arc(g_sp.root, 176, 2, TC(CONTROL_TRACK), LV_OPA_COVER);
    lv_arc_set_bg_angles(tr, 0, 360);
    g_zload = bare_arc(g_sp.root, 176, 3, ui_current_accent(), LV_OPA_COVER);
    lv_obj_set_style_arc_rounded(g_zload, true, LV_PART_MAIN);
    lv_arc_set_bg_angles(g_zload, 270, 330);
    g_zword = lv_label_create(g_sp.root);
    kit_keep(g_zword);
    lv_label_set_text(g_zword, "disc");
    lv_obj_set_style_text_font(g_zword, &font_zune_light_64, 0);
    lv_obj_set_style_text_color(g_zword, TC(TEXT_PRIMARY), 0);
    lv_obj_update_layout(g_zword);
    int w = lv_obj_get_width(g_zword), h = lv_obj_get_height(g_zword);
    lv_obj_set_pos(g_zword, 180 - (w + 14) / 2, 174 - h / 2 - 8);
    g_zdot = plain(g_sp.root);
    lv_obj_set_size(g_zdot, 10, 10);
    lv_obj_set_style_radius(g_zdot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_zdot, ui_current_accent(), 0);
    lv_obj_set_style_bg_opa(g_zdot, LV_OPA_COVER, 0);
    lv_obj_set_pos(g_zdot, 180 - (w + 14) / 2 + w + 4, 174 - h / 2 - 8 + h - 18);
    g_zsub = lv_label_create(g_sp.root);
    kit_keep(g_zsub);
    lv_label_set_text(g_zsub, "snowsky");
    lv_obj_set_style_text_font(g_zsub, &font_zune_semibold_11, 0);
    lv_obj_set_style_text_letter_space(g_zsub, 3, 0);
    lv_obj_set_style_text_color(g_zsub, TC(TEXT_MUTED), 0);
    lv_obj_align(g_zsub, LV_ALIGN_TOP_MID, 0, 222);
    /* which build booted: VERSION from the launcher's run record ("2.6.1-zune27" -> "zune27"), so an update can be confirmed */
    char ver[48] = "";
    const char *ev = getenv("ZSPLASH_VER");
    if (ev) snprintf(ver, sizeof ver, "%s", ev);
    else {
        FILE *f = fopen("/tmp/.diskos_run", "r");
        char ln[160];
        if (f) {
            while (fgets(ln, sizeof ln, f)) if (!strncmp(ln, "VERSION=", 8)) {
                ln[strcspn(ln, "\r\n")] = 0;
                text_copy(ver, sizeof ver, ln + 8);
                break;
            }
            fclose(f);
        }
    }
    if (ver[0] && strcmp(ver, "flashed")) {
        const char *v = strchr(ver, '-');
        v = v ? v + 1 : ver;
        lv_obj_t *vl = lv_label_create(g_sp.root);
        kit_keep(vl);
        lv_label_set_text(vl, v);
        lv_obj_set_style_text_font(vl, zune_font(&font_zune_regular_12), 0);
        lv_obj_set_style_text_color(vl, TC(TEXT_MUTED), 0);
        lv_obj_align(vl, LV_ALIGN_TOP_MID, 0, 290);
    }
    return 1;
}
static void zframe(float t) {
    float in = smooth(seg(t, 0, 0.18f));
    lv_obj_set_style_opa(g_zword, (lv_opa_t)(255 * in), 0);
    lv_obj_set_style_opa(g_zsub, (lv_opa_t)(255 * smooth(seg(t, 0.1f, 0.3f))), 0);
    lv_obj_set_style_opa(g_zdot, (lv_opa_t)(255 * smooth(seg(t, 0.22f, 0.32f))), 0);
    int a = 270 + (int)(720 * ease(t));                                   /* two turns, easing out */
    int len = 40 + (int)(80 * smooth(seg(t, 0, 0.5f)));
    lv_arc_set_bg_angles(g_zload, a % 360, (a + len) % 360);
    lv_obj_set_style_opa(g_sp.root, (lv_opa_t)(255 * (1 - seg(t, 0.9f, 1))), 0);
}

/* ==== Graphite: a seal - its ring drawing itself round the screen edge, the GR mark and the wordmark coming up,
 * a pill bar between two dots filling; then Home ==== */
LV_IMAGE_DECLARE(img_classic_mark);
LV_IMAGE_DECLARE(img_classic_word);
static lv_obj_t *g_cring, *g_cmark, *g_cword, *g_cbar, *g_cdot[2];
static lv_obj_t *cimage(const lv_image_dsc_t *src, int y) {
    lv_obj_t *o = lv_image_create(g_sp.root);
    kit_keep(o);
    lv_image_set_src(o, src);                                      /* A8 coverage: drawn in the recolour (ink) */
    lv_obj_set_style_image_recolor(o, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, y);
    return o;
}
static int cbuild(void) {
    g_sp.root = plain(lv_layer_top());
    lv_obj_set_size(g_sp.root, 360, 360);
    lv_obj_set_style_bg_color(g_sp.root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_sp.root, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_sp.root, LV_OBJ_FLAG_CLICKABLE);
    g_cring = lv_arc_create(g_sp.root);
    kit_keep(g_cring);
    lv_obj_remove_style(g_cring, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(g_cring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_cring, 336, 336);
    lv_obj_center(g_cring);
    lv_arc_set_rotation(g_cring, 270);
    lv_arc_set_bg_angles(g_cring, 0, 360);
    lv_arc_set_angles(g_cring, 0, 0);
    lv_obj_set_style_arc_opa(g_cring, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_cring, 7, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_cring, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_cring, false, LV_PART_INDICATOR);
    g_cmark = cimage(&img_classic_mark, 74);
    g_cword = cimage(&img_classic_word, 208);
    g_cbar = lv_bar_create(g_sp.root);
    lv_obj_remove_style_all(g_cbar);
    kit_keep(g_cbar);
    lv_obj_set_size(g_cbar, 110, 14);
    lv_obj_align(g_cbar, LV_ALIGN_TOP_MID, 0, 270);
    lv_bar_set_range(g_cbar, 0, 1000);
    lv_obj_set_style_border_width(g_cbar, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(g_cbar, TC(TEXT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_radius(g_cbar, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(g_cbar, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_cbar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_cbar, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_cbar, 4, LV_PART_INDICATOR);
    for (int i = 0; i < 2; i++) {                                    /* the dots either side of the bar */
        g_cdot[i] = plain(g_sp.root);
        kit_keep(g_cdot[i]);
        lv_obj_set_size(g_cdot[i], 8, 8);
        lv_obj_set_style_radius(g_cdot[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(g_cdot[i], TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(g_cdot[i], LV_OPA_COVER, 0);
        lv_obj_align(g_cdot[i], LV_ALIGN_TOP_MID, i ? 71 : -71, 273);
    }
    return 1;
}
static void cframe(float t) {
    lv_arc_set_angles(g_cring, 0, (int)(360 * ease(seg(t, 0, 0.36f))));   /* the ring draws itself clockwise */
    lv_obj_set_style_image_opa(g_cmark, (lv_opa_t)(255 * smooth(seg(t, 0.15f, 0.42f))), 0);
    lv_obj_set_style_image_opa(g_cword, (lv_opa_t)(255 * smooth(seg(t, 0.3f, 0.5f))), 0);
    lv_opa_t b = (lv_opa_t)(255 * smooth(seg(t, 0.28f, 0.38f)));
    lv_obj_set_style_opa(g_cbar, b, 0);
    lv_obj_set_style_bg_opa(g_cdot[0], b, 0);
    lv_obj_set_style_bg_opa(g_cdot[1], b, 0);
    lv_bar_set_value(g_cbar, (int32_t)(1000 * ease(seg(t, 0.3f, 0.88f))), LV_ANIM_OFF);
    lv_obj_set_style_opa(g_sp.root, (lv_opa_t)(255 * (1 - seg(t, 0.9f, 1))), 0);
}
