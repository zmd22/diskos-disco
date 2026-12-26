/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "prof.h"
#include "fb_pan.h"
#include "controls.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stddef.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <linux/fb.h>
#include "lvgl/src/drivers/evdev/lv_evdev.h"
#include "lvgl/src/misc/lv_area_private.h"

/* The panel is mounted 180 degrees turned; we render upright into LVGL draw buffers and copy each dirty area into the
   visible fb page through ctl_blit (180 by default; stock's Screen rotation can turn it 0/90/180/270). */
typedef struct {
    int fd;
    uint8_t *map;
    size_t frame_bytes;
    size_t visible_off;     /* byte offset of the page actually on screen */
    int npages;
    int next_page;
    struct fb_var_screeninfo vinfo;
    struct fb_fix_screeninfo finfo;
} fbpan_t;

static uint32_t tick_cb(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec*1000u + t.tv_nsec/1000000u);
}

/* ---- glides (see fb_pan.h) ---- */
enum { G_IDLE, G_WAIT, G_RUN };                            /* WAIT: LVGL is still drawing the new screen off screen */
static struct {
    fbpan_t *f;
    uint32_t *cur, *old;                                   /* upright XRGB8888: the frame LVGL has drawn / the one that was showing */
    lv_timer_t *timer;
    int state, kind, edge, dim, ms, w, h, waits;
    int kx, ky, kr;                                        /* the button a disc leaves in place */
    uint32_t t0;
    int16_t half[1080];                                    /* half the width of the round glass in each row */
} G;

/* the control on top of the screens (see fb_pan.h) */
static struct {
    uint32_t *beneath;                                     /* the picture under it, box.x1.. x box.y1.. */
    lv_area_t box, at;                                     /* where it can be / where it was last drawn */
    int on, gone;                                          /* on: `at` holds for G.cur; gone: hidden from the next frame on */
} T;

static void raw_blit(fbpan_t *f, const uint32_t *px, int x1, int y1, int x2, int y2) {
    uint8_t *base = f->map + f->visible_off;               /* the page actually on screen */
    /* Turn the logical (upright) area into the raw frame: 180 by default (the panel's mounting), or the rotation
     * the player has stored (controls.c, stock's Screen rotation). */
    if (ctl_rot_get() == 0)      /* the default: the original flush loop, untouched */
        ctl_flush_default(base, f->finfo.line_length, (int)f->vinfo.xres, (int)f->vinfo.yres, px, x1, y1, x2, y2);
    else
        ctl_blit(base, f->finfo.line_length, (int)f->vinfo.xres, (int)f->vinfo.yres, ctl_rot_get(), px, x1, y1, x2, y2);
}
void fbpan_put(const uint32_t *px, int stride, int x1, int y1, int x2, int y2) {
    if (G.f) for (int y = y1; y <= y2; y++) raw_blit(G.f, px + (size_t)y * stride + x1, x1, y, x2, y);
}
int fbpan_gliding(void) {
    return G.state != G_IDLE;
}
int fbpan_direct_ok(void) {
    return G.f && G.state == G_IDLE;
}
void fbpan_direct(const uint32_t *px, int x1, int y1, int x2, int y2) {
    int n = x2 - x1 + 1;
    if (!fbpan_direct_ok() || n <= 0 || y2 < y1) return;
    if (G.cur) for (int y = y1; y <= y2; y++) memcpy(G.cur + (size_t)y * G.w + x1, px + (size_t)(y - y1) * n, (size_t)n * 4);
    raw_blit(G.f, px, x1, y1, x2, y2);
}
/* n pixels at brightness k (256 = as they are) */
static void row_dim(uint32_t *d, const uint32_t *s, int n, int k) {
    if (n <= 0) return;
    if (k >= 256) {
        memcpy(d, s, (size_t)n * 4);
        return;
    }
    for (int i = 0; i < n; i++) {
        uint32_t p = s[i];
        d[i] = (((p & 0xFF00FFu) * (uint32_t)k >> 8) & 0xFF00FFu) | (((p & 0xFF00u) * (uint32_t)k >> 8) & 0xFF00u);
    }
}
/* two pictures mixed, k (0..256) of the new one; rows that are the same in both are only copied */
static void row_mix(uint32_t *d, const uint32_t *o, const uint32_t *n, int w, int k) {
    if (!memcmp(o, n, (size_t)w * 4)) {
        memcpy(d, n, (size_t)w * 4);
        return;
    }
    uint32_t b = (uint32_t)k, a = 256 - b;
    for (int i = 0; i < w; i++) {
        uint32_t p = o[i], q = n[i];
        d[i] = ((((p & 0xFF00FFu) * a + (q & 0xFF00FFu) * b) >> 8) & 0xFF00FFu) | ((((p & 0xFF00u) * a + (q & 0xFF00u) * b) >> 8) & 0xFF00u);
    }
}
static int glide_pos(void) {                               /* 0..256, cubic ease-out: most of the way in the first frames */
    uint32_t t = tick_cb() - G.t0;
    if (t >= (uint32_t)G.ms) return 256;
    if (G.kind == FBPAN_FADE) {                            /* a dissolve goes evenly, soft at both ends */
        int s = (int)(t * 256u / (uint32_t)G.ms);
        return s * s / 256 * (768 - 2 * s) / 256;
    }
    int r = 256 - (int)(t * 256u / (uint32_t)G.ms);
    return 256 - (r * r / 256 * r) / 256;
}
static int half_chord(int r, int dy) {                     /* half the width of a circle of radius r, dy rows from its centre */
    if (dy < 0) dy = -dy;
    if (dy >= r) return 0;
    uint32_t v = (uint32_t)(r * r - dy * dy), s = 0;
    for (uint32_t b = 1u << 20; b; b >>= 2) {              /* integer square root (r < 1448) */
        if (v >= s + b) {
            v -= s + b;
            s = (s >> 1) + b;
        } else s >>= 1;
    }
    return (int)s;
}
/* `disc` holds the disc at rest, `under` the screen without it; off: how far down the disc is now. */
static void disc_row(uint32_t *d, int y, int off, const uint32_t *disc, const uint32_t *under, int k) {
    const int w = G.w, top = G.edge + off;
    int half = y < top ? 0 : half_chord(w, top + w - y);
    if (half > w / 2) half = w / 2;
    int x1 = w / 2 - half, x2 = w / 2 + half;
    const uint32_t *u = under + (size_t)y * w;
    row_dim(d, u, x1, k);
    row_dim(d + x2, u + x2, w - x2, k);
    if (half) {
        int sy = y - off;
        const uint32_t *s = disc + (size_t)sy * w;
        memcpy(d + x1, s + x1, (size_t)(x2 - x1) * 4);
        if (G.kr && sy >= G.ky - G.kr - 3) {               /* the button is in that picture too: the plain disc beside it instead */
            int a = G.kx - G.kr - 4, b = G.kx + G.kr + 4;
            if (a < x1 + 1) a = x1 + 1;
            if (b > x2) b = x2;
            for (int x = a; x < b; x++) d[x] = s[a - 1];
        }
    }
    int kh = G.kr ? half_chord(G.kr + 1, y - G.ky) : 0;
    if (kh) memcpy(d + G.kx - kh, G.cur + (size_t)y * w + G.kx - kh, (size_t)(2 * kh) * 4);
}
/* the control's pixels in row y (edge 1: with its soft edge): from *x1 to before the result; 0 = none there */
static int top_span(int y, int edge, int *x1) {
    int r = lv_area_get_height(&T.at) / 2, dy = y - T.at.y1 - r, half;
    if (y < T.box.y1 || y > T.box.y2 || y < T.at.y1 || y > T.at.y2) return 0;
    half = half_chord(r + edge, dy < 0 ? -dy - 1 : dy) + edge;
    if (!half) return 0;
    if (half > r) half = r;
    int x2 = T.at.x2 + 1 - r + half;
    *x1 = T.at.x1 + r - half;
    if (*x1 < T.box.x1) *x1 = T.box.x1;
    if (x2 > T.box.x2 + 1) x2 = T.box.x2 + 1;
    return x2 > *x1 ? x2 : 0;
}
/* row y of a picture as it is without the control on top */
static void top_lift(uint32_t *row, int y) {
    int x1, x2 = top_span(y, 1, &x1);
    if (x2) memcpy(row + x1, T.beneath + (size_t)(y - T.box.y1) * (size_t)lv_area_get_width(&T.box) + (x1 - T.box.x1), (size_t)(x2 - x1) * 4);
}
/* ... and the control itself back over the moving pictures */
static void top_row(uint32_t *d, int y) {
    int x1, x2 = top_span(y, 0, &x1);
    if (x2) memcpy(d + x1, G.cur + (size_t)y * G.w + x1, (size_t)(x2 - x1) * 4);
}
static void glide_row(uint32_t *d, int y, int p) {
    const int w = G.w, h = G.h;
    const uint32_t *o = G.old + (size_t)y * w, *n = G.cur + (size_t)y * w;
    int q = 256 - p;
    uint32_t bare[1080];
    int top = T.on && G.kind <= FBPAN_POP_LEFT && y >= T.at.y1 && y <= T.at.y2;
    if (top) {
        memcpy(bare, n, (size_t)w * 4);
        top_lift(bare, y);
        n = bare;
    }
    switch (G.kind) {
        case FBPAN_PUSH: {
            int x = w * q >> 8;                            /* over the old screen, which stays put and darkens a little */
            row_dim(d, o, x, G.dim < 0 ? 256 : 256 - (p * 36 >> 8));
            memcpy(d + x, n, (size_t)(w - x) * 4);
            break;
        }
        case FBPAN_POP: {
            int x = w * p >> 8;
            row_dim(d, n, x, G.dim < 0 ? 256 : 256 - (q * 36 >> 8));
            memcpy(d + x, o, (size_t)(w - x) * 4);
            break;
        }
        case FBPAN_PUSH_LEFT: {
            int x = w * p >> 8;
            memcpy(d, n + w - x, (size_t)x * 4);
            row_dim(d + x, o + x, w - x, G.dim < 0 ? 256 : 256 - (p * 36 >> 8));
            break;
        }
        case FBPAN_POP_LEFT: {
            int x = w * q >> 8;
            memcpy(d, o + w - x, (size_t)x * 4);
            row_dim(d + x, n + x, w - x, G.dim < 0 ? 256 : 256 - (q * 36 >> 8));
            break;
        }
        case FBPAN_DISC_UP:
            disc_row(d, y, (h - G.edge) * q >> 8, G.cur, G.old, 256 - ((256 - G.dim) * p >> 8));
            break;
        case FBPAN_DISC_DOWN:
            disc_row(d, y, (h - G.edge) * p >> 8, G.old, G.cur, 256 - ((256 - G.dim) * q >> 8));
            break;
        case FBPAN_SHEET_UP: {
            int off = (h - G.edge) * q >> 8;
            if (y >= G.edge + off) memcpy(d, n - (size_t)off * w, (size_t)w * 4);
            else row_dim(d, o, w, 256 - ((256 - G.dim) * p >> 8));
            break;
        }
        case FBPAN_SHADE_DOWN: {
            int off = G.edge * q >> 8;                     /* the part still above the screen */
            if (y < G.edge - off) memcpy(d, n + (size_t)off * w, (size_t)w * 4);
            else if (y >= G.edge && p > 232) memcpy(d, n, (size_t)w * 4);   /* what hangs below the edge */
            else row_dim(d, o, w, 256 - ((256 - G.dim) * p >> 8));
            break;
        }
        case FBPAN_SHADE_UP: {
            int off = G.edge * p >> 8;
            if (y < G.edge - off) memcpy(d, o + (size_t)off * w, (size_t)w * 4);
            else row_dim(d, n, w, 256 - ((256 - G.dim) * q >> 8));
            break;
        }
        case FBPAN_SHADE_ON: {
            int off = h * p >> 8;
            if (y < off) memcpy(d, n + (size_t)(h - off) * w, (size_t)w * 4);
            else memcpy(d, o + (size_t)(y - off) * w - (size_t)y * w, (size_t)w * 4);
            break;
        }
        case FBPAN_FADE:
            row_mix(d, o, n, w, p);
            break;
    }
    if (top) top_row(d, y);
}
static void glide_end(void) {
    G.state = G_IDLE;
    raw_blit(G.f, G.cur, 0, 0, G.w - 1, G.h - 1);          /* the corners outside the glass too */
    if (G.timer) lv_timer_pause(G.timer);
}
static void glide_tick(lv_timer_t *t) {
    (void)t;
    if (G.state == G_IDLE) return;
    if (G.state == G_WAIT) {
        if (++G.waits < 8 || tick_cb() - G.t0 < 250) return;
        G.state = G_RUN;                                   /* nothing was redrawn after all: don't hold the picture */
        G.t0 = tick_cb();
    }
    int p = glide_pos();
    if (p >= 256) {
        glide_end();
        return;
    }
    uint32_t line[1080];
    for (int y = 0; y < G.h; y++) {
        int x1 = G.w / 2 - G.half[y], x2 = G.w / 2 + G.half[y] - 1;
        glide_row(line, y, p);
        raw_blit(G.f, line + x1, x1, y, x2, y);
    }
}
void fbpan_glide_enable(int on) {
    if (!G.f) return;
    if (!on) {
        if (G.state != G_IDLE) glide_end();
        if (G.timer) lv_timer_delete(G.timer);
        free(G.cur);
        free(G.old);
        G.timer = NULL;
        G.cur = G.old = NULL;
        return;
    }
    if (G.cur) return;
    G.w = (int)G.f->vinfo.xres;
    G.h = (int)G.f->vinfo.yres;
    if (G.w != G.h || G.w > 1080) return;
    G.cur = calloc((size_t)G.w * G.h, 4);
    G.old = malloc((size_t)G.w * G.h * 4);
    G.timer = lv_timer_create(glide_tick, 8, NULL);
    if (!G.cur || !G.old || !G.timer) {                    /* no memory: the ordinary transitions */
        fbpan_glide_enable(0);
        return;
    }
    lv_timer_pause(G.timer);
    int r = G.w / 2, x = r;
    for (int y = 0; y < r; y++) {                          /* from the top row to the middle one */
        int dy = r - y - 1;
        for (x = r; x > 1 && x * x + dy * dy > (r + 1) * (r + 1); x--) { }
        G.half[y] = G.half[G.h - 1 - y] = (int16_t)x;
    }
    lv_obj_invalidate(lv_screen_active());                 /* fills the copy */
}
void fbpan_glide_keep(int x, int y, int r) {
    G.kx = x;
    G.ky = y;
    G.kr = r;
}
void fbpan_top_box(int x1, int y1, int x2, int y2) {
    if (!G.f || T.beneath || x1 < 0 || y1 < 0 || x2 >= (int)G.f->vinfo.xres || y2 >= (int)G.f->vinfo.yres) return;
    lv_area_set(&T.box, x1, y1, x2, y2);
    T.beneath = calloc((size_t)lv_area_get_width(&T.box) * (size_t)lv_area_get_height(&T.box), 4);   /* without it, it moves along */
}
void fbpan_top_beneath(lv_layer_t *layer, const lv_area_t *control) {
    lv_area_t a;
    if (!T.beneath || !layer->draw_buf || layer->color_format != LV_COLOR_FORMAT_XRGB8888) return;
    T.at = *control;
    T.on = 1;
    if (!lv_area_intersect(&a, control, &T.box) || !lv_area_intersect(&a, &a, &layer->_clip_area) || !lv_area_intersect(&a, &a, &layer->buf_area)) return;
    size_t stride = layer->draw_buf->header.stride, w = (size_t)lv_area_get_width(&T.box);
    for (int y = a.y1; y <= a.y2; y++)
        memcpy(T.beneath + (size_t)(y - T.box.y1) * w + (a.x1 - T.box.x1),
               layer->draw_buf->data + (size_t)(y - layer->buf_area.y1) * stride + (size_t)(a.x1 - layer->buf_area.x1) * 4, (size_t)lv_area_get_width(&a) * 4);
}
void fbpan_top_shown(int on) {
    T.gone = !on;
}
int fbpan_glide(int kind, int edge, int dim, int ms) {
    if (!G.cur || ms <= 0) return 0;
    if (kind == FBPAN_FADE && G.state != G_IDLE) return 0;
    /* still waiting for the first picture: the same change goes on. Moving: that move is over, start from its end. */
    if (G.state != G_WAIT) {
        memcpy(G.old, G.cur, (size_t)G.w * G.h * 4);
        /* the control is drawn once, over both pictures. A screen without it slides over the old one's instead. */
        if (T.on && kind <= FBPAN_POP_LEFT && !(T.gone && (kind == FBPAN_PUSH || kind == FBPAN_PUSH_LEFT)))
            for (int y = 0; y < G.h; y++) top_lift(G.old + (size_t)y * G.w, y);
    }
    if (kind != FBPAN_FADE) T.on = T.gone = 0;             /* the new screen says whether it has it, as it is drawn */
    if (edge < 0) edge = 0;
    if (edge > G.h) edge = G.h;
    G.kind = kind;
    G.edge = edge;
    G.dim = dim;
    G.ms = ms;
    G.state = G_WAIT;
    G.waits = 0;
    G.t0 = tick_cb();
    lv_timer_resume(G.timer);
    lv_timer_ready(lv_display_get_refr_timer(lv_display_get_default()));         /* draw it now, not at the next period */
    return 1;
}

void fbpan_fast(int on, lv_indev_t *touch) {
    static int cur;
    if (!on == !cur || !touch) return;
    cur = on;
    int ms = on ? 16 : LV_DEF_REFR_PERIOD;
    lv_timer_set_period(lv_display_get_refr_timer(lv_display_get_default()), ms);
    lv_timer_set_period(lv_anim_get_timer(), ms);
    lv_timer_set_period(lv_indev_get_read_timer(touch), ms);
    lv_indev_set_fine_steps(touch, on);
}

/* PARTIAL mode: LVGL hands us only the dirty rectangle(s); we rotate-copy each
 * one into the single persistent visible page (page 0, panned once at init). Cost is
 * proportional to the dirty area, not the whole 360x360 frame - a 1Hz time/arc update
 * touches a few KB instead of ~1MB. Direct write to the shown page can tear on huge
 * (full-screen) updates, but those are rare (screen changes) and already flash. */
static void fbpan_flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
    fbpan_t *f = lv_display_get_driver_data(disp);
    if (G.cur) {
        const uint32_t *src = (const uint32_t *)px_map;
        int n = area->x2 - area->x1 + 1;
        for (int y = area->y1; y <= area->y2; y++, src += n) memcpy(G.cur + (size_t)y * G.w + area->x1, src, (size_t)n * 4);
    }
    if (G.state == G_IDLE) raw_blit(f, (const uint32_t *)px_map, area->x1, area->y1, area->x2, area->y2);
    else if (G.state == G_WAIT && lv_display_flush_is_last(disp)) {              /* the new screen is complete: move */
        G.state = G_RUN;
        G.t0 = tick_cb();
        lv_timer_ready(G.timer);
    }
    if (T.gone && lv_display_flush_is_last(disp)) T.on = T.gone = 0;
#ifdef DISKOS_PROFILE
    prof_flush((area->x2 - area->x1 + 1) * (area->y2 - area->y1 + 1));
#endif
    lv_display_flush_ready(disp);
}

/* Touch follows the picture: the evdev swap + calibration is the inverse of the frame's rotation (controls.c). */
static lv_indev_t *g_touch_indev;
static void fbpan_touch_cal(void) {
    if (!g_touch_indev) return;
    int swap, x0, y0, x1, y1;
    ctl_rot_touch_cal(ctl_rot_get(), lv_display_get_horizontal_resolution(lv_display_get_default()), &swap, &x0, &y0, &x1, &y1);
    lv_evdev_set_swap_axes(g_touch_indev, swap != 0);
    lv_evdev_set_calibration(g_touch_indev, x0, y0, x1, y1);
}
void fbpan_bind_touch(lv_indev_t *indev) {
    g_touch_indev = indev;
    fbpan_touch_cal();
}
void fbpan_set_rotation(int v) {
    ctl_rot_set(v);
    fbpan_touch_cal();
    if (lv_display_get_default()) {                     /* redraw everything through the new mapping */
        lv_obj_invalidate(lv_screen_active());
        lv_obj_invalidate(lv_layer_top());
        lv_obj_invalidate(lv_layer_sys());
    }
}

static int g_keep;
void fbpan_keep_picture(void) {
    g_keep = 1;
}
lv_display_t *fbpan_create(const char *dev) {
    fbpan_t *f = calloc(1, sizeof(*f));
    if (!f) {
        perror("fbpan calloc");
        return NULL;
    }
    f->fd = open(dev, O_RDWR);
    if (f->fd < 0) {
        perror("open fb");
        free(f);
        return NULL;
    }
    if (ioctl(f->fd, FBIOGET_VSCREENINFO, &f->vinfo) < 0) {
        perror("vinfo");
        close(f->fd);
        free(f);
        return NULL;
    }
    if (ioctl(f->fd, FBIOGET_FSCREENINFO, &f->finfo) < 0) {
        perror("finfo");
        close(f->fd);
        free(f);
        return NULL;
    }
    f->frame_bytes = (size_t)f->vinfo.xres * f->vinfo.yres * (f->vinfo.bits_per_pixel/8);
    f->npages = f->finfo.smem_len / f->frame_bytes;
    if (f->npages < 1) f->npages = 1;
    f->next_page = 0;
    f->map = mmap(NULL, f->finfo.smem_len, PROT_READ|PROT_WRITE, MAP_SHARED, f->fd, 0);
    if (f->map == MAP_FAILED) {
        perror("mmap");
        close(f->fd);
        free(f);
        return NULL;
    }
    /* Clear the whole framebuffer (all pages) to black up front. On a switch from stock (or our
     * own relaunch) the fb still holds the stock boot splash; partial rendering only touches
     * widget-dirty areas, so background regions would show the stale splash until a full redraw.
     * Starting black means any not-yet-rendered pixel is black, not leftover splash. */
    size_t kept = g_keep && f->vinfo.yoffset == 0 && f->vinfo.xoffset == 0 ? f->frame_bytes : 0;   /* page 0 is the one showing */
    if (kept > f->finfo.smem_len) kept = f->finfo.smem_len;
    memset(f->map + kept, 0, f->finfo.smem_len - kept);
    controls_boot_rotation();                       /* the player's stored Screen rotation, from the first frame */
    fprintf(stderr, "fbpan: %ux%u bpp=%u frame=%zu pages=%d (rot=%d, PARTIAL)\n",
            f->vinfo.xres, f->vinfo.yres, f->vinfo.bits_per_pixel, f->frame_bytes, f->npages, ctl_rot_get());

    /* Render into one persistent visible page (no page flipping). Try to pan to page 0
     * for determinism, then re-read vinfo and use whatever page is actually visible -
     * so even if the pan is rejected we write the page on screen, not a hidden one. */
    f->next_page = 0;
    f->vinfo.xoffset = 0;
    f->vinfo.yoffset = 0;
    f->vinfo.activate = FB_ACTIVATE_NOW;
    if (ioctl(f->fd, FBIOPAN_DISPLAY, &f->vinfo) < 0) perror("fbpan: pan to 0");
    if (ioctl(f->fd, FBIOGET_VSCREENINFO, &f->vinfo) < 0) perror("fbpan: re-read vinfo");
    f->visible_off = (size_t)f->vinfo.yoffset * f->finfo.line_length;
    fprintf(stderr, "fbpan: visible yoffset=%u off=%zu line=%u\n",
            f->vinfo.yoffset, f->visible_off, f->finfo.line_length);

    /* PARTIAL mode: two small banded draw buffers (~60 rows) instead of two full
     * 518KB frames - ~1MB less RAM and the renderer only touches dirty regions. */
    #define FBPAN_BAND_ROWS 120   /* 2 x 173 KB: ~10% faster full redraws (transitions, screen changes) than 60 */
    size_t bufsz = (size_t)f->vinfo.xres * FBPAN_BAND_ROWS * 4;
    uint8_t *b1 = aligned_alloc(64, bufsz);
    uint8_t *b2 = aligned_alloc(64, bufsz);
    if (!b1 || !b2) {
        perror("fbpan: aligned_alloc");
        free(b1);
        free(b2);
        munmap(f->map, f->finfo.smem_len);
        close(f->fd);
        free(f);
        return NULL;
    }

    lv_tick_set_cb(tick_cb);
    G.f = f;
    lv_display_t *disp = lv_display_create(f->vinfo.xres, f->vinfo.yres);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_driver_data(disp, f);
    lv_display_set_flush_cb(disp, fbpan_flush_cb);
    lv_display_set_buffers(disp, b1, b2, bufsz, LV_DISPLAY_RENDER_MODE_PARTIAL);
    return disp;
}
