/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Album Roulette's wheel: one object that paints the ring of covers, the ball and the cover in the middle straight into
 * the frame. No picture of the whole wheel is kept anywhere. */
#pragma once
#include "lvgl/lvgl.h"
#include "roulette_backend.h"
#define TABLE_POCKETS 48
#define RIM_R 178                   /* the pockets: from here ... */
#define POCKET_R 142                /* ... to here */
#define TRACK_R 125                 /* where the ball runs */
#define BALL_R 7.5f
typedef struct {
    uint8_t in, dim, glow;          /* 0..255: how far its cover is in, how far it steps back, how bright it lights up */
} pocket_t;
typedef struct {
    lv_obj_t *obj;
    void *arc;                      /* for each pixel of a quarter of the ring: angle and depth */
    const tile_t *tile;
    int albums, pockets;            /* pocket k shows album k % albums */
    pocket_t p[TABLE_POCKETS];
    float turn;                     /* the wheel: where pocket 0 is, clockwise from the top, in turns */
    int lifted;                     /* this pocket reaches `lift` px further in, -1 = none */
    float lift;
    float ball, ball_r, tail;       /* angle in turns, distance from the middle, length of the tail in turns (+ = clockwise) */
    int ball_on;
    const uint16_t *cover;          /* COVER x COVER, NULL = none */
    float cx, cy, cr;
    int cover_fade;                 /* 0..256: into the background */
} table_t;
int  table_create(table_t *t, lv_obj_t *parent);        /* 0 = no memory */
void table_release(table_t *t);                         /* the object may stay: it is plain background then */
void table_dirty_ring(table_t *t);                      /* repaint: the ring with the ball's track */
void table_dirty_disc(table_t *t, float x, float y, float r);
void table_ball_at(const table_t *t, float *x, float *y);
float table_wrap(float turns);                          /* into -0.5 .. 0.5 */
