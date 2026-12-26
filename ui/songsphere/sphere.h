/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SS_SPHERE_H
#define SS_SPHERE_H
#include "lvgl/lvgl.h"
#include "mood.h"

/* The mood sphere: a lit ball drawn once (its picture never changes), with a glow, a marker and the two great circles
 * through the chosen point laid over it. Only those small pieces move while the marker is dragged. A drag anywhere
 * on the ball moves the marker by the delta. Coordinates are the 2D circle: x = Dark (-1) .. Bright (+1),
 * y = Calm (-1) .. Energetic (+1). */
typedef void (*sphere_cb_t)(int phase, float x, float y, void *ud);   /* phase 0 drag start, 1 moving, 2 released */

/* the marker / line white and edge black: content colours, made by the program the sphere is in (mq_ui: the theme's
 * runtime colour; the add-on: plain LVGL) */
lv_color_t sphere_rgb(uint32_t rgb);
lv_obj_t *sphere_create(lv_obj_t *parent, int cx, int cy, lv_color_t canvas);
void sphere_set(float x, float y, int faded);     /* faded: an inherited / not-yet-placed point */
void sphere_get(float *x, float *y);
void sphere_set_cb(sphere_cb_t cb, void *ud);
void sphere_free(void);
const lv_image_dsc_t *sphere_picture(lv_color_t canvas, int small);   /* the ball as a picture (small: 118 px, for the hand-over frame) */
#endif
