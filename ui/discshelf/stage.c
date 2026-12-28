/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Disc Shelf's one-disc page in every theme's colours and faces: a disc on a shelf between records, one button, and the
 * switch between the two sources (the pill of the Sendspin screen and the equalizer). The start page, a running download
 * and its result are the same page with other words. Drawn cheaply: plain shapes, and the timer behind the records runs
 * only while they move and the page is on the panel. */
#include "stage.h"
#include "shelf.h"
#include "../screenmgr.h"
#include "../screens.h"
#include "../theme.h"
#include "../theme_kit.h"
#include "../theme_module.h"
#include <string.h>

#define CX 180
#define BASE 218                      /* the shelf */
#define DISC 140
#define LIFT 14                       /* how far the picture and its words move up when the switch isn't there */
#define SW_W 192
#define SW_H 28
#define SW_Y 59                       /* clear of the top 40, where a touch pulls the shade down */
#define SW_MS 180
#define STEP_MS 160

/* ---- small helpers: only what changes is touched, as this runs five times a second */
static void txt(lv_obj_t *l, const char *t) {
    if (!t) t = "";
    if (strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}
static void show(lv_obj_t *o, int on) {
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static void ink(lv_obj_t *o, lv_color_t c) {
    if (!lv_color_eq(lv_obj_get_style_text_color(o, 0), c)) lv_obj_set_style_text_color(o, c, 0);
}
static void fill(lv_obj_t *o, lv_color_t c) {
    if (!lv_color_eq(lv_obj_get_style_bg_color(o, 0), c)) lv_obj_set_style_bg_color(o, c, 0);
}
static void opa(lv_obj_t *o, int v) {
    if (lv_obj_get_style_bg_opa(o, 0) != v) lv_obj_set_style_bg_opa(o, (lv_opa_t)v, 0);
}
static lv_obj_t *box(lv_obj_t *p, int cx, int cy, int w, int h, int radius) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, cx-w/2, cy-h/2);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, int cy, int w) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    lv_obj_set_pos(l, CX-w/2, cy-lv_font_get_line_height(f)/2);
    return l;
}

/* ---- the picture */
static const struct { short x, w, h; } SPINE[ART_SPINES] = {   /* from the disc outwards, four on each side */
    {-84, 13, 98}, {-100, 10, 84}, {-114, 14, 91}, {-129, 9, 70},
    {84, 11, 88}, {99, 14, 99}, {115, 10, 78}, {129, 12, 66},
};
static const unsigned char REST[4] = {150, 105, 70, 40};       /* fainter towards the rim */
static void spines(shelf_art_t *a, int lit, int step) {       /* step < 0: at rest */
    for (int i = 0; i < ART_SPINES; i++) {
        int k = i%4, v = REST[k];
        if (step >= 0) {                                      /* towards the disc: the music comes in */
            int d = (step+k)%5;
            v = d == 4 ? 255 : d == 0 ? 130 : 40;
        }
        fill(a->spine[i], lit ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY));
        opa(a->spine[i], v);
    }
}
void shelf_art_create(shelf_art_t *a, lv_obj_t *parent, int cx, int base) {
    int square = blocks() != NULL;
    memset(a, 0, sizeof *a);
    lv_obj_t *g = a->group = box(parent, 180, 180, 360, 360, 0);
    for (int i = 0; i < ART_SPINES; i++) {
        a->spine[i] = box(g, cx+SPINE[i].x, base-SPINE[i].h/2, SPINE[i].w, SPINE[i].h, square ? 0 : 3);
        for (int k = 0; k < 2; k++) {                         /* the bands on its back */
            lv_obj_t *band = box(a->spine[i], SPINE[i].w/2, k ? SPINE[i].h-12 : 12, SPINE[i].w, 2, 0);
            lv_obj_set_style_bg_opa(band, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_color(band, TC(CANVAS), 0);
        }
    }
    a->plank = box(g, cx, base+2, 284, 3, square ? 0 : 2);
    lv_obj_set_style_bg_opa(a->plank, LV_OPA_COVER, 0);
    int cy = base-DISC/2;
    a->disc = box(g, cx, cy, DISC, DISC, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(a->disc, LV_OPA_COVER, 0);
    static const int GR[3] = {122, 102, 82};
    for (int i = 0; i < 3; i++) {
        a->groove[i] = box(a->disc, DISC/2, DISC/2, GR[i], GR[i], LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(a->groove[i], 1, 0);
        lv_obj_set_style_border_opa(a->groove[i], LV_OPA_50, 0);
    }
    a->hub = box(a->disc, DISC/2, DISC/2, 54, 54, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(a->hub, LV_OPA_COVER, 0);
    a->hole = box(a->disc, DISC/2, DISC/2, 12, 12, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(a->hole, LV_OPA_COVER, 0);
    a->mid = lv_label_create(a->disc);
    lv_label_set_text(a->mid, "");
    lv_obj_set_style_text_font(a->mid, TF(UI_28), 0);
    lv_obj_center(a->mid);
    shelf_art_paint(a, 1, NULL);
    spines(a, 1, -1);
}
void shelf_art_paint(shelf_art_t *a, int lit, const char *mid) {
    int words = mid && *mid;
    fill(a->disc, TC(SURFACE_RAISED));
    fill(a->plank, TC(TEXT_MUTED));
    for (int i = 0; i < 3; i++) lv_obj_set_style_border_color(a->groove[i], TC(TEXT_MUTED), 0);
    show(a->groove[2], !words);
    show(a->hub, !words);
    show(a->hole, !words);
    show(a->mid, words);
    fill(a->hub, lit ? TC(ACCENT_PRIMARY) : TC(TEXT_MUTED));
    fill(a->hole, TC(CANVAS));
    txt(a->mid, mid);
    ink(a->mid, TC(TEXT_PRIMARY));
}

/* ---- the page */
static shelf_art_t g_art;
static lv_obj_t *g_page, *g_body, *g_top, *g_sw, *g_knob, *g_seg[2], *g_arc, *g_line[3], *g_pill, *g_pill_l, *g_foot;
static shelf_stage_cb_t g_cb;
static lv_timer_t *g_anim;
static int g_side, g_lit, g_moving, g_step;

static void anim_cb(lv_timer_t *t) {
    if (!g_page || !g_moving || screen_current() != SCR_SHELF || lv_obj_has_flag(g_page, LV_OBJ_FLAG_HIDDEN)) {
        lv_timer_pause(t);
        return;
    }
    spines(&g_art, g_lit, ++g_step);
}
static void pill_cb(lv_event_t *e) {
    (void)e;
    if (g_cb.button) g_cb.button();
}
static void foot_cb(lv_event_t *e) {
    (void)e;
    if (g_cb.foot) g_cb.foot();
}
static void knob_x(void *o, int32_t x) {                      /* each name changes colour as the filled half reaches it */
    lv_obj_set_x(o, x);
    for (int i = 0; i < 2; i++) ink(g_seg[i], i == (x > SW_W/4) ? theme_on_color(TC(ACCENT_PRIMARY)) : TC(TEXT_SECONDARY));
}
static void switch_paint(int slide) {
    int outline = blocks() || themed()->framed || themed()->outlined_switch, x = g_side ? SW_W/2 : 0;
    fill(g_sw, TC(SURFACE_RAISED));
    opa(g_sw, outline ? LV_OPA_TRANSP : LV_OPA_COVER);
    lv_obj_set_style_outline_width(g_sw, outline ? 2 : 0, 0);
    lv_obj_set_style_outline_pad(g_sw, -2, 0);
    lv_obj_set_style_outline_color(g_sw, themed()->framed ? TC(TEXT_SECONDARY) : TC(ACCENT_PRIMARY), 0);
    fill(g_knob, TC(ACCENT_PRIMARY));
    if (slide) {
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_knob);
        lv_anim_set_exec_cb(&a, knob_x);
        lv_anim_set_values(&a, lv_obj_get_style_x(g_knob, 0), x);
        lv_anim_set_duration(&a, SW_MS);
        lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
        lv_anim_start(&a);
    } else if (!lv_anim_get(g_knob, knob_x)) knob_x(g_knob, x);
}
static void seg_cb(lv_event_t *e) {
    int to = (int)(intptr_t)lv_event_get_user_data(e);
    if (to != g_side && g_cb.source) g_cb.source(to);
}
void shelf_stage_show(const shelf_face_t *f) {
    if (!g_page) return;
    int slide = f->sources && f->side != g_side && !lv_obj_has_flag(g_sw, LV_OBJ_FLAG_HIDDEN);
    g_side = f->side;
    show(g_sw, f->sources);
    if (f->sources) switch_paint(slide);
    int top_w = f->sources ? 150 : 210;
    if (lv_obj_get_style_width(g_top, 0) != top_w) {
        lv_obj_set_width(g_top, top_w);
        lv_obj_set_x(g_top, CX-top_w/2);
    }
    txt(g_top, f->top);
    ink(g_top, TC(TEXT_SECONDARY));
    lv_obj_set_y(g_top, 30-lv_font_get_line_height(lv_obj_get_style_text_font(g_top, 0))/2);
    lv_obj_set_y(g_body, f->sources ? 2 : -LIFT);
    for (int i = 0; i < 3; i++) {
        txt(g_line[i], f->line[i]);
        ink(g_line[i], i ? TC(TEXT_SECONDARY) : TC(TEXT_PRIMARY));
    }
    shelf_art_paint(&g_art, f->lit, f->mid);
    if (!f->moving) spines(&g_art, f->lit, -1);
    g_lit = f->lit;
    g_moving = f->moving;
    if (g_moving) lv_timer_resume(g_anim);
    show(g_arc, f->done >= 0);
    if (f->done >= 0) {
        if (lv_arc_get_value(g_arc) != f->done) lv_arc_set_value(g_arc, f->done);
        lv_obj_set_style_arc_color(g_arc, TC(CONTROL_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(g_arc, blocks() ? LV_OPA_30 : LV_OPA_COVER, LV_PART_MAIN);   /* Null: both parts share one blue */
        lv_obj_set_style_arc_color(g_arc, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
    }
    show(g_pill, f->button != NULL);
    txt(g_pill_l, f->button);
    lv_obj_set_style_border_width(g_pill, f->quiet && blocks() ? 1 : 0, 0);
    lv_obj_set_style_border_color(g_pill, TC(ACCENT_PRIMARY), 0);
    fill(g_pill, f->quiet ? TC(SURFACE_RAISED) : TC(ACCENT_PRIMARY));
    ink(g_pill_l, f->quiet ? TC(TEXT_PRIMARY) : theme_on_color(TC(ACCENT_PRIMARY)));
    show(lv_obj_get_parent(g_foot), f->foot != NULL);
    txt(g_foot, f->foot);
    ink(g_foot, TC(TEXT_SECONDARY));
}
void shelf_stage_visible(int on) {
    if (g_page) show(g_page, on);
}
void shelf_stage_closed(void) {
    if (g_anim) lv_timer_delete(g_anim);
    g_anim = NULL;
    g_page = NULL;
    g_moving = 0;
}
lv_obj_t *shelf_stage_create(lv_obj_t *parent, const shelf_stage_cb_t *cb) {
    shelf_stage_closed();
    g_cb = *cb;
    g_side = atomic_load(&ds_source);
    lv_obj_t *p = g_page = box(parent, CX, CX, 360, 360, 0);
    kit_bare(p);                                              /* the same shapes in every theme; colours and faces are its own */
    g_body = box(p, CX, CX, 360, 360, 0);
    shelf_art_create(&g_art, g_body, CX, BASE);
    g_lit = 1;
    g_arc = lv_arc_create(g_body);
    lv_obj_remove_style_all(g_arc);
    lv_obj_set_size(g_arc, DISC, DISC);
    lv_obj_set_pos(g_arc, CX-DISC/2, BASE-DISC);
    for (int i = 0; i < 2; i++) {
        lv_part_t part = i ? LV_PART_INDICATOR : LV_PART_MAIN;
        lv_obj_set_style_arc_opa(g_arc, LV_OPA_COVER, part);
        lv_obj_set_style_arc_width(g_arc, 6, part);
        lv_obj_set_style_arc_rounded(g_arc, !blocks(), part);
    }
    lv_obj_remove_flag(g_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_bg_angles(g_arc, 0, 360);
    lv_arc_set_rotation(g_arc, 270);
    lv_arc_set_range(g_arc, 0, 1000);
    g_line[0] = text(g_body, TF(USER_20), 238, 276);
    g_line[1] = text(g_body, TF(USER_16), 261, 254);
    g_line[2] = text(g_body, TF(USER_14), 281, 270);
    g_top = text(p, TF(UI_14), 16, 150);
    int round = blocks() ? 0 : themed()->framed ? 6 : LV_RADIUS_CIRCLE;
    g_sw = box(p, CX, SW_Y, SW_W, SW_H, round);
    g_knob = box(g_sw, SW_W/4, SW_H/2, SW_W/2, SW_H, round);
    lv_obj_set_style_bg_opa(g_knob, LV_OPA_COVER, 0);
    static const char *const SEG[2] = {"Navidrome", "SMB"};
    for (int i = 0; i < 2; i++) {
        lv_obj_t *half = box(g_sw, SW_W/4+i*SW_W/2, SW_H/2, SW_W/2, SW_H, 0);
        lv_obj_add_flag(half, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(half, 6);
        g_seg[i] = lv_label_create(half);
        lv_label_set_text(g_seg[i], SEG[i]);
        lv_obj_set_style_text_font(g_seg[i], TF(UI_14), 0);
        if (blocks()) lv_obj_set_style_text_letter_space(g_seg[i], -1, 0);
        lv_obj_center(g_seg[i]);
        lv_obj_add_event_cb(half, seg_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    lv_obj_set_x(g_knob, g_side ? SW_W/2 : 0);
    g_pill = box(p, CX, 298, 148, 38, blocks() ? 0 : LV_RADIUS_CIRCLE);
    lv_obj_add_flag(g_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(g_pill, 3);
    lv_obj_set_style_bg_opa(g_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(g_pill, LV_OPA_70, LV_STATE_PRESSED);
    g_pill_l = lv_label_create(g_pill);
    lv_obj_set_style_text_font(g_pill_l, TF(UI_18), 0);
    lv_label_set_text(g_pill_l, "");
    lv_obj_center(g_pill_l);
    lv_obj_add_event_cb(g_pill, pill_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *hit = box(p, CX, 340, 150, 38, 0);              /* larger than the glyph */
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    g_foot = lv_label_create(hit);
    lv_label_set_text(g_foot, "");
    lv_obj_set_style_text_font(g_foot, TF(UI_16), 0);
    lv_obj_align(g_foot, LV_ALIGN_CENTER, 0, -5);
    lv_obj_add_event_cb(hit, foot_cb, LV_EVENT_CLICKED, NULL);
    g_anim = lv_timer_create(anim_cb, STEP_MS, NULL);
    lv_timer_pause(g_anim);
    return p;
}
