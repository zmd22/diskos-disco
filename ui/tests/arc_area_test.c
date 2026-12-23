/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* lv_draw_sw_arc.c only visits the part of the circle an arc can touch. The pixels must be those of the whole circle.
 * After `make CROSS= DISCFW=1 mq_ui`:
 * cd ui && gcc -O2 -Wall -DLV_CONF_INCLUDE_SIMPLE -I. -o /tmp/arc_area_test tests/arc_area_test.c $(find lvgl/src -name '*.o') -lm -lpthread && /tmp/arc_area_test */
#include "lvgl/lvgl.h"
#include "lvgl/src/lvgl_private.h"
#include "lvgl/src/draw/sw/lv_draw_sw.h"
#define lv_draw_sw_arc ref_arc
#define lv_draw_arc_get_area(x, y, r, s, e, w, rd, out) lv_area_set(out, -2000, -2000, 2000, 2000)
#include "lvgl/src/draw/sw/lv_draw_sw_arc.c"
#undef lv_draw_sw_arc
#undef lv_draw_arc_get_area
void lv_draw_sw_arc(lv_draw_unit_t *u, const lv_draw_arc_dsc_t *dsc, const lv_area_t *coords);
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { N = 360 };
static uint32_t px[2][N * N];
static void draw(int k, const lv_draw_arc_dsc_t *d, lv_area_t clip) {
    lv_draw_buf_t b;
    lv_draw_buf_init(&b, N, N, LV_COLOR_FORMAT_XRGB8888, N * 4, px[k], sizeof px[k]);
    lv_layer_t l = { 0 };
    l.draw_buf = &b;
    l.color_format = LV_COLOR_FORMAT_XRGB8888;
    l.buf_area = (lv_area_t){ 0, 0, N - 1, N - 1 };
    lv_draw_sw_unit_t u = { 0 };
    u.base_unit.target_layer = &l;
    u.base_unit.clip_area = &clip;
    lv_area_t a = { d->center.x - d->radius, d->center.y - d->radius, d->center.x + d->radius - 1, d->center.y + d->radius - 1 };
    memset(px[k], 0, sizeof px[k]);
    (k ? lv_draw_sw_arc : ref_arc)(&u.base_unit, d, &a);
}
static int check(int s, int e, int r, int w, int rounded, int y1, int y2) {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = d.center.y = 180;
    d.radius = (uint16_t)r;
    d.width = w;
    d.start_angle = s;
    d.end_angle = e;
    d.rounded = rounded != 0;
    d.color = lv_color_white();
    lv_area_t clip = { 0, y1, N - 1, y2 };
    draw(0, &d, clip);
    draw(1, &d, clip);
    if (!memcmp(px[0], px[1], sizeof px[0])) return 0;
    printf("arc %d..%d radius %d width %d rounded %d differs\n", s, e, r, w, rounded);
    return 1;
}
int main(void) {
    int bad = 0;
    long n = 0;
    lv_init();
    srand(1);
    for (int s = 0; s < 360; s += 3)                 /* every quarter to every quarter, on the quarter lines and beside them */
        for (int e = 0; e <= 360 && bad < 20; e += 6, n += 2) {
            bad += check(s, e, 176, 3, 0, 0, N - 1);
            bad += check(s / 45 * 45 + s % 5 - 2 < 0 ? 0 : s / 45 * 45 + s % 5 - 2, e, 176, 4, 1, 0, N - 1);
        }
    for (int i = 0; i < 12000 && bad < 20; i++, n++) {
        int s = rand() % 361, r = 3 + rand() % 178, w = 1 + rand() % (rand() % 4 ? 12 : r), y = rand() % N;
        bad += check(s, s + 1 + rand() % 359, r, w, rand() & 1, y, y + rand() % (N - y));
    }
    printf("arc_area: %s, %ld arcs\n", bad ? "FAIL" : "OK", n);
    return bad != 0;
}
