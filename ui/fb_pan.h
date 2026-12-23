/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef FB_PAN_H
#define FB_PAN_H
#include "lvgl/lvgl.h"
/* Custom triple-buffered framebuffer pan display driver for /dev/fb0 (XRGB8888, 360x360, vyres=1080). */
lv_display_t *fbpan_create(const char *dev);
/* Call before fbpan_create: what is on the panel (discfw's boot picture) stays until the first frame, instead of black.
 * That frame must cover the whole screen. */
void fbpan_keep_picture(void);
/* Part of a picture `stride` pixels wide straight to the panel, past LVGL. Only while LVGL draws nothing (the splash's
 * glitter during startup); any thread. */
void fbpan_put(const uint32_t *px, int stride, int x1, int y1, int x2, int y2);
/* Screen rotation (stock values 0..3, controls.c): fbpan_set_rotation turns the picture now and re-aims the touch bound
 * with fbpan_bind_touch (the evdev pointer; call it right after lv_evdev_create). */
void fbpan_set_rotation(int v);
void fbpan_bind_touch(lv_indev_t *indev);

/* Glides (Dunkel, Squash, Zune): a screen change is drawn once, off screen, and then only moved. LVGL's output goes into a copy of the
 * frame; the picture that was showing and the finished new one are slid against each other straight into the panel. A
 * frame costs one copy, however full the screens are, and the new screen takes touches from the first one. */
enum {
    FBPAN_PUSH,        /* the new screen comes in from the right */
    FBPAN_POP,         /* the old one leaves to the right */
    FBPAN_DISC_UP,     /* Squash's launcher: a disc as wide as two screens rises until its top is at `edge`; the rest ends at `dim` */
    FBPAN_DISC_DOWN,   /* ... and sinks again */
    FBPAN_SHEET_UP     /* a sheet rises from the bottom to `edge`; what is above it ends at brightness `dim` (of 256) */
};
void fbpan_glide_enable(int on);                           /* allocates / frees the two frames (1 MB) */
/* Call it just before changing the screen. 1: the change will be animated here, so show the end state at once.
 * 0: not available, animate as before. */
int  fbpan_glide(int kind, int edge, int dim, int ms);     /* PUSH and POP darken the screen beneath a little; dim -1: not */
/* A round button (centre x, y; radius r) that stays where it is while a disc moves behind it. */
void fbpan_glide_keep(int x, int y, int r);

/* 1 while a finger is down or something scrolls: touch, animations and drawing run every 16 ms instead of every 33.
 * Flicks go as far as before (lv_indev_set_fine_steps). */
void fbpan_fast(int on, lv_indev_t *touch);
#endif
