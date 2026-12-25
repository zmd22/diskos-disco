/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SongSphere's pictures (mood_draw.c), each drawn once so that nothing but plain copies is left to do while a card moves. */
#ifndef MOOD_DRAW_H
#define MOOD_DRAW_H
#include "lvgl/lvgl.h"
typedef struct {
    lv_image_dsc_t dsc;
    int x, y;                 /* where it goes on the screen */
    uint8_t *px;
} mood_pic_t;
void mood_pic_free(mood_pic_t *p);
/* mood `k`'s name (0 Bright .. 7 Relaxed, anticlockwise), curved along the rim: a mask, coloured by the image's recolour */
int  mood_name_pic(mood_pic_t *p, int k, const char *text, const lv_font_t *font);
/* the rim's piece for mood `k`, thin or lit up as a broad band: a mask too. p may hold an earlier one (same size). */
int  mood_band_pic(mood_pic_t *p, int k, int lit);
/* a cover (RGB565, sw square) with round corners, as a picture of size px */
int  mood_card_pic(mood_pic_t *p, const uint16_t *src, int sw, int px, int radius);
/* covers lying on each other, turned a little: the first one is on top; dimmed towards `bg`. src NULL = blank. */
typedef struct {
    const uint16_t *src;
    int sw, size;
    float cx, cy, turn;       /* centre in the picture, radians */
    int keep;                 /* 0..256: how much of its light is left */
} mood_card_t;
int  mood_pile_pic(mood_pic_t *p, int w, int h, lv_color_t bg, lv_color_t blank, const mood_card_t *c, int n);
#endif
