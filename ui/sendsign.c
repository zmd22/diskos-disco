/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The sign in front of the title while the Disc sends its sound - see sendsign.h. The title keeps a margin for it, so the
 * two stay centred together and a long title scrolls beside it; the title draws it itself, in its own colour. */
#include "sendsign.h"
#include "ma.h"
#include "theme.h"

#define SIGN 22
#define ROOM (pixels() ? 32 : SIGN + 7)
#define TITLES 8
static struct {
    lv_obj_t *l;
    void (*refit)(void);
} g_t[TITLES];
static int g_on, g_test = -1;

/* Null and Graphite have pixel faces: there the sign is made of squares too */
static const char *const PIX[9] = {
    "..........#.",
    "..###......#",
    ".#...#..#..#",
    "#.....#..#.#",
    "#..#..#..#.#",
    "#.....#..#.#",
    ".#...#..#..#",
    "..###......#",
    "..........#.",
};
static int pixels(void) {
    return th_null() || th_classic();
}
static void box(lv_layer_t *layer, int x, int y, int w, int h, int radius, lv_color_t c, lv_opa_t opa) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.bg_opa = opa;
    d.radius = radius;
    lv_area_t a = { x, y, x + w - 1, y + h - 1 };
    lv_draw_rect(layer, &d, &a);
}
static void arc(lv_layer_t *layer, int cx, int cy, int r, int w, int half, lv_color_t c, lv_opa_t opa) {   /* half: degrees up and down from the right, 0 = all round */
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = cx;
    d.center.y = cy;
    d.radius = (uint16_t)r;
    d.width = (uint16_t)w;
    d.start_angle = half ? 360 - half : 0;
    d.end_angle = half ? half : 360;
    d.color = c;
    d.opa = opa;
    d.rounded = half != 0;
    lv_draw_arc(layer, &d);
}
/* a small disc sending two waves to the right; `size` is the width, everything is in twentieths of it */
void send_sign_draw(lv_layer_t *layer, int cx, int cy, int size, lv_color_t c, lv_opa_t opa) {
    if (pixels()) {
        int b = (size + 6) / 12;
        for (int y = 0; y < 9; y++) for (int x = 0; x < 12; x++) if (PIX[y][x] == '#') {
            int n = 1;
            while (x + n < 12 && PIX[y][x + n] == '#') n++;
            box(layer, cx - 6 * b + x * b, cy - 9 * b / 2 + y * b, n * b, b, 0, c, opa);
            x += n;
        }
        return;
    }
#define U(tenths) ((size * (tenths) + 100) / 200)
    int x = cx - size / 2, w = size >= 56 ? U(18) : U(20) < 2 ? 2 : U(20), dot = U(13) < 1 ? 1 : U(13);
    arc(layer, x + U(60), cy, U(60), w, 0, c, opa);
    box(layer, x + U(60) - dot, cy - dot, 2 * dot, 2 * dot, LV_RADIUS_CIRCLE, c, opa);
    arc(layer, x + U(100), cy, U(60), w, 37, c, opa);
    arc(layer, x + U(90), cy, U(110), w, 37, c, opa);
#undef U
}
static void title_draw(lv_event_t *e) {
    lv_obj_t *l = lv_event_get_target(e);
    if (!g_on) return;
    lv_area_t a;
    lv_obj_get_content_coords(l, &a);
    const lv_font_t *f = lv_obj_get_style_text_font(l, 0);
    lv_text_align_t al = lv_obj_get_style_text_align(l, 0);
    lv_label_long_mode_t m = lv_label_get_long_mode(l);
    int w = lv_area_get_width(&a), one = m == LV_LABEL_LONG_SCROLL_CIRCULAR || m == LV_LABEL_LONG_SCROLL;
    lv_point_t p;
    lv_text_get_size(&p, lv_label_get_text(l), f, lv_obj_get_style_text_letter_space(l, 0), 0, one ? LV_COORD_MAX : w, LV_TEXT_FLAG_NONE);
    int tw = p.x < w ? p.x : w, x = a.x1 + (al == LV_TEXT_ALIGN_CENTER ? (w - tw) / 2 : al == LV_TEXT_ALIGN_RIGHT ? w - tw : 0);
    send_sign_draw(lv_event_get_layer(e), x - ROOM + (pixels() ? 12 : SIGN / 2), a.y1 + lv_font_get_line_height(f) / 2 + !pixels(), SIGN,
                   lv_obj_get_style_text_color(l, 0), lv_obj_get_style_text_opa(l, 0));
}
static void pad(lv_obj_t *l) {
    if (lv_obj_get_style_pad_left(l, 0) != (g_on ? ROOM : 0)) lv_obj_set_style_pad_left(l, g_on ? ROOM : 0, 0);
}
static void title_gone(lv_event_t *e) {
    for (int i = 0; i < TITLES; i++) if (g_t[i].l == lv_event_get_target(e)) g_t[i].l = NULL;
}
void send_sign_title(lv_obj_t *l, void (*refit)(void)) {
    for (int i = 0; i < TITLES; i++) if (!g_t[i].l) {
        g_t[i].l = l;
        g_t[i].refit = refit;
        lv_obj_add_event_cb(l, title_draw, LV_EVENT_DRAW_MAIN_END, NULL);
        lv_obj_add_event_cb(l, title_gone, LV_EVENT_DELETE, NULL);
        pad(l);
        return;
    }
}
int send_sign_room(void) {
    return g_on ? ROOM : 0;
}
void send_sign_sync(void) {
    char who[64];
    int on = g_test >= 0 ? g_test : ma_send_supported() && ma_send_is_on() && ma_send_state(who, sizeof who) == 3;
    if (on == g_on) return;
    g_on = on;
    for (int i = 0; i < TITLES; i++) if (g_t[i].l) {
        pad(g_t[i].l);
        if (g_t[i].refit) g_t[i].refit();
        lv_obj_invalidate(g_t[i].l);
    }
}
void send_sign_test(int on) {
    g_test = on;
    send_sign_sync();
}
