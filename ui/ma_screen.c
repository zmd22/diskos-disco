/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The Sendspin app (SCR_MA), one design in every theme's colours and faces: a disc (the cover, once there is one) between
 * two sets of waves, one button, and the way to the settings. The waves run inwards while the Disc plays Music Assistant's
 * sound, outwards while it sends its own, and are as bright as the music is loud (soundtap.h). The music itself is
 * controlled where it always is, in Music; a tap on the cover leads there.
 * What it shows comes from ma_view() (ma.c). Drawn cheaply: each wave is a small mask that is only given another opacity,
 * the timer behind them runs only while this screen shows moving waves, and the cover's copy is freed on leaving. */
#include "ma.h"
#include "screens.h"
#include "theme.h"
#include "theme_module.h"
#include "theme_kit.h"
#include "settings.h"
#include "soundtap.h"
#include "textutil.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CX 180
#define CY 143                        /* the disc's centre */
#define DISC 148                      /* its size: the decoded cover's own, so nothing is scaled */
#define NW 3                          /* waves on each side */
#define WAVE_MS 66
#define SW_W 164                      /* the switch between In and Out, under the name */
#define SW_H 28
#define SW_Y 41
#define SW_MS 180                     /* its slide */

static lv_obj_t *g_page, *g_top, *g_sw, *g_knob, *g_seg[2], *g_disc, *g_cover, *g_groove[3], *g_hub, *g_hole, *g_arc, *g_wave[2][NW];
static lv_obj_t *g_l1, *g_l2, *g_pill, *g_pill_l, *g_gear;
static lv_image_dsc_t g_wpic[2][NW], g_cpic;
static uint8_t *g_cpx;
static unsigned g_crev;
static int g_top_y;                   /* where the middle of the top line is */
static int g_send;                    /* the side that shows: 0 Receive, 1 Send */
static int g_lit[NW] = { -1, -1, -1 };
static int g_motion;                  /* 0 still, 1 looking for something, 2 with the music */
static int g_out;                     /* the waves run outwards */
static lv_timer_t *g_anim;
static void (*g_pill_act)(void);

/* ---- small helpers: only what changes is touched, as this runs twice a second */
static void txt(lv_obj_t *l, const char *t) {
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
static lv_obj_t *box(lv_obj_t *p, int cx, int cy, int w, int h, int radius) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, w, h);
    lv_obj_set_pos(o, cx - w / 2, cy - h / 2);
    lv_obj_set_style_radius(o, radius, 0);
    return o;
}
static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, lv_color_t c, int cy, int w) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, cy - 180);
    return l;
}

/* ---- the waves: pieces of three circles round the disc, on both sides */
static void wave_make(int side, int k) {
    float r = 97 + k * 17, half = 0.50f + k * 0.03f, th = 3.0f;
    int h = (int)(2 * (sinf(half) * r + th)) + 3, w = (int)(r + th - cosf(half) * (r - th)) + 4;
    uint8_t *px = calloc(1, (size_t)w * h);
    if (!px) return;
    float ox = cosf(half) * (r - th) - 1;                    /* the picture's left edge, from the centre */
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        float dx = ox + x, dy = y - (h - 1) / 2.0f, a = atan2f(dy, dx), d;
        if (fabsf(a) <= half) d = fabsf(hypotf(dx, dy) - r);
        else {                                               /* round ends */
            float e = a > 0 ? half : -half;
            d = hypotf(dx - cosf(e) * r, dy - sinf(e) * r);
        }
        float c = th + 0.5f - d;
        px[y * w + (side ? x : w - 1 - x)] = c <= 0 ? 0 : c >= 1 ? 255 : (uint8_t)(c * 255);
    }
    lv_image_dsc_t *p = &g_wpic[side][k];
    p->header.magic = LV_IMAGE_HEADER_MAGIC;
    p->header.cf = LV_COLOR_FORMAT_A8;
    p->header.w = (uint32_t)w;
    p->header.h = (uint32_t)h;
    p->header.stride = (uint32_t)w;
    p->data = px;
    p->data_size = (uint32_t)(w * h);
    lv_obj_t *o = g_wave[side][k] = lv_image_create(g_page);
    lv_image_set_src(o, p);
    lv_obj_set_pos(o, side ? CX + (int)lroundf(ox) : CX - (int)lroundf(ox) - w, CY - h / 2);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
}
static void wave_light(int k, int v, lv_color_t c) {         /* v: 0..256 */
    int o = 38 + v * 217 / 256;
    o = o >= 250 ? 255 : o & ~15;                            /* few steps: less to draw */
    for (int s = 0; s < 2; s++) {
        if (!g_wave[s][k]) continue;
        if (!lv_color_eq(lv_obj_get_style_image_recolor(g_wave[s][k], 0), c)) lv_obj_set_style_image_recolor(g_wave[s][k], c, 0);
        if (g_lit[k] != o) lv_obj_set_style_image_opa(g_wave[s][k], (lv_opa_t)o, 0);
    }
    g_lit[k] = o;
}
static void waves_step(void) {
    static int hist[2 * NW], step;
    lv_color_t c = TC(ACCENT_PRIMARY);
    int lv[4], live = 0;
    step++;
    if (g_motion == 2) {
        soundtap_look();
        live = soundtap_levels(lv, 4);
    }
    if (live) {                                              /* the sound itself, passed on from wave to wave */
        int v = (lv[0] * 2 + lv[1] * 2 + lv[2] + lv[3]) / 4;
        memmove(hist + 1, hist, sizeof hist - sizeof hist[0]);
        hist[0] = v > 256 ? 256 : v;
        for (int k = 0; k < NW; k++) wave_light(k, hist[2 * (g_out ? k : NW - 1 - k)], c);
        return;
    }
    int at = step / (g_motion == 2 ? 3 : 5) % (NW + 1);      /* no levels to be had: one wave after the other */
    for (int k = 0; k < NW; k++) {
        int d = at - (g_out ? k : NW - 1 - k);
        wave_light(k, d == 0 ? 256 : d == 1 ? 110 : 0, c);
    }
}
static void cover_free(void) {
    if (!g_cpx) return;
    lv_obj_add_flag(g_cover, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_src(g_cover, NULL);
    lv_image_cache_drop(&g_cpic);
    free(g_cpx);
    g_cpx = NULL;
    g_crev = 0;
}
static void anim_cb(lv_timer_t *t) {
    if (screen_current() != SCR_MA) {
        lv_timer_pause(t);
        cover_free();
        return;
    }
    if (!g_motion) {
        lv_timer_pause(t);
        return;
    }
    waves_step();
}
static void motion(int m, int out, int rest) {               /* rest: how bright the waves are while they stand still */
    g_motion = m;
    g_out = out;
    if (m) lv_timer_resume(g_anim);
    else for (int k = 0; k < NW; k++) wave_light(k, rest, rest ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY));
}

/* ---- the disc: the playing song's cover cut round, or a record in the theme's colours */
static int cover_make(void) {
    const lv_image_dsc_t *src = ui_current_cover_dsc();
    if (!src || src->header.cf != LV_COLOR_FORMAT_ARGB8888 || (int)src->header.w < DISC || (int)src->header.h < DISC) return 0;
    if (g_cpx && g_crev == ui_art_revision()) return 1;
    if (!g_cpx && !(g_cpx = malloc(DISC * DISC * 4))) return 0;
    int ox = ((int)src->header.w - DISC) / 2, oy = ((int)src->header.h - DISC) / 2;
    for (int y = 0; y < DISC; y++) {
        const uint8_t *s = src->data + (y + oy) * src->header.stride + ox * 4;
        uint8_t *d = g_cpx + y * DISC * 4;
        float dy = y - (DISC - 1) / 2.0f;
        for (int x = 0; x < DISC; x++, s += 4, d += 4) {
            float dx = x - (DISC - 1) / 2.0f, c = DISC / 2.0f - sqrtf(dx * dx + dy * dy);
            memcpy(d, s, 3);
            d[3] = c <= 0 ? 0 : c >= 1 ? 255 : (uint8_t)(c * 255);
        }
    }
    g_crev = ui_art_revision();
    lv_image_cache_drop(&g_cpic);
    memset(&g_cpic, 0, sizeof g_cpic);
    g_cpic.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_cpic.header.cf = LV_COLOR_FORMAT_ARGB8888;
    g_cpic.header.w = g_cpic.header.h = DISC;
    g_cpic.header.stride = DISC * 4;
    g_cpic.data = g_cpx;
    g_cpic.data_size = DISC * DISC * 4;
    lv_image_set_src(g_cover, &g_cpic);
    lv_obj_invalidate(g_cover);
    lv_timer_resume(g_anim);                                 /* it frees this copy after the screen was left */
    return 1;
}
static void disc_paint(int lit, int cover) {
    show(g_cover, cover);
    fill(g_disc, TC(SURFACE_RAISED));
    for (int i = 0; i < 3; i++) {
        show(g_groove[i], !cover);
        lv_obj_set_style_border_color(g_groove[i], TC(TEXT_MUTED), 0);
    }
    show(g_hub, !cover);
    show(g_hole, !cover);
    fill(g_hub, lit ? TC(ACCENT_PRIMARY) : TC(TEXT_MUTED));
    fill(g_hole, TC(CANVAS));
}

/* ---- what a tap does */
static void gear_cb(lv_event_t *e) {
    (void)e;
    ma_settings_load();
    setlist_open_only("Sendspin");
}
static void act_on(void) { ma_set_on(1); }
static void act_off(void) { ma_set_on(0); }
static void act_send_on(void) { ma_send_set_on(1); ma_refresh(); }
static void act_send_off(void) { ma_send_set_on(0); ma_refresh(); }
static void pill_cb(lv_event_t *e) {
    (void)e;
    if (g_pill_act) g_pill_act();
}
static void disc_cb(lv_event_t *e) {
    (void)e;
    if (g_cpx && !lv_obj_has_flag(g_cover, LV_OBJ_FLAG_HIDDEN)) disco_nav_action_run(DISCO_NAV_MUSIC);
}
static void knob_x(void *o, int32_t x) {                  /* each name changes colour as the filled half reaches it */
    lv_obj_set_x(o, x);
    for (int i = 0; i < 2; i++) ink(g_seg[i], i == (x > SW_W / 4) ? theme_on_color(TC(ACCENT_PRIMARY)) : TC(TEXT_SECONDARY));
}
/* the switch: a track with a filled half that slides to the side that shows (the equalizer's Simple / PEQ, moving) */
static void switch_paint(int slide) {
    int outline = th_null() || themed()->framed || themed()->outlined_switch, x = g_send ? SW_W / 2 : 0;
    fill(g_sw, TC(SURFACE_RAISED));
    lv_obj_set_style_bg_opa(g_sw, outline ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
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
static void seg_cb(lv_event_t *e) {                        /* one choice: whichever is on, the other takes over */
    int to = (int)(intptr_t)lv_event_get_user_data(e);
    if (to == g_send) return;
    int on = g_send ? ma_send_is_on() : ma_is_on();
    g_send = to;
    switch_paint(1);
    if (on && to) ma_send_set_on(1);
    else if (on) ma_set_on(1);
    ma_refresh();
}
/* ---- what it says in each state */
typedef struct {
    char top[72], l1[168], l2[168];
    const char *pill;
    void (*act)(void);
    int motion, rest, lit, cover, bar;   /* the waves; the disc; how far the song is */
} face_t;
static void face_receive(const ma_view_t *v, face_t *f) {
    const char *srv = v->server[0] ? v->server : "Music Assistant";
    f->pill = "Turn off";
    f->act = act_off;
    snprintf(f->top, sizeof f->top, "Sendspin");
    if (v->state != MA_OFF && !v->wifi) {                    /* say why it can't connect, not just that it's trying */
        snprintf(f->l1, sizeof f->l1, "Wi-Fi is off");
        snprintf(f->l2, sizeof f->l2, "Sendspin needs it");
        f->pill = "Wi-Fi";
        f->act = wifi_open;
        return;
    }
    switch (v->state) {
        case MA_OFF:
            snprintf(f->l1, sizeof f->l1, "Use as a speaker");
            snprintf(f->l2, sizeof f->l2, "for Music Assistant");
            f->pill = "Turn on";
            f->act = act_on;
            break;
        case MA_CONNECTING:
            snprintf(f->l1, sizeof f->l1, "Looking around...");
            snprintf(f->l2, sizeof f->l2, "%s", v->server[0] ? v->server : "for Music Assistant");
            f->motion = 1;
            break;
        case MA_WAITING:
            text_copy(f->top, sizeof f->top, srv);
            snprintf(f->l1, sizeof f->l1, "Almost there");
            text_format(f->l2, sizeof f->l2, "Allow %s there", g_ma_name_lbl);
            f->pill = "Pair";
            f->act = ma_pair_code;
            f->rest = 90;
            f->lit = 1;
            break;
        case MA_READY:
        case MA_PLAYING:
            text_copy(f->top, sizeof f->top, srv);
            f->lit = 1;
            f->rest = 130;
            if (v->title[0]) {
                text_copy(f->l1, sizeof f->l1, v->title);
                text_copy(f->l2, sizeof f->l2, v->artist);
                f->bar = v->dur > 0;
                f->cover = v->shown;
                if (v->state == MA_PLAYING) f->motion = 2;
                break;
            }
            snprintf(f->l1, sizeof f->l1, "Ready for music");
            text_format(f->l2, sizeof f->l2, "Play to %s", g_ma_name_lbl);
            break;
        default:
            if (!strcmp(v->msg, "Waiting for Wi-Fi")) {      /* on, but on no network: a new firmware doesn't know the password */
                snprintf(f->l1, sizeof f->l1, "No Wi-Fi network");
                snprintf(f->l2, sizeof f->l2, "Pick yours first");
                f->pill = "Wi-Fi";
                f->act = wifi_open;
                break;
            }
            snprintf(f->l1, sizeof f->l1, "Can't connect");
            text_copy(f->l2, sizeof f->l2, v->msg[0] ? v->msg : srv);
            f->motion = 1;
            break;
    }
}
static void face_send(face_t *f) {
    char who[96] = "";
    int s = ma_send_state(who, sizeof who);
    track_state_t t;
    ipc_get_state(&t);
    f->pill = ma_send_is_on() ? "Stop" : "Start";
    f->act = ma_send_is_on() ? act_send_off : act_send_on;
    f->lit = s >= 2 && s != 4;
    f->cover = t.have_track && s == 3;
    switch (s) {
        case 0:
            snprintf(f->l1, sizeof f->l1, "Fill the room");
            snprintf(f->l2, sizeof f->l2, "Your Disc on every speaker");
            break;
        case 1:
            snprintf(f->l1, sizeof f->l1, "Looking around...");
            snprintf(f->l2, sizeof f->l2, "for Music Assistant");
            f->motion = 1;
            break;
        case 2:
            snprintf(f->l1, sizeof f->l1, "Ready to send");
            snprintf(f->l2, sizeof f->l2, "Pick the Disc on a speaker");
            f->rest = 130;
            break;
        case 5:
            snprintf(f->l1, sizeof f->l1, "Almost there");
            text_format(f->l2, sizeof f->l2, "Allow %s there", g_ma_name_lbl);
            f->pill = "Pair";
            f->act = ma_pair_code;
            f->rest = 90;
            break;
        case 3:
            text_copy(f->l1, sizeof f->l1, t.have_track && t.title[0] ? t.title : "Play something");
            text_format(f->l2, sizeof f->l2, "On %s", who[0] ? who : "Music Assistant");
            f->rest = 130;
            f->motion = t.state == 2 ? 2 : 0;
            break;
        default:
            snprintf(f->l1, sizeof f->l1, "Can't send");
            text_copy(f->l2, sizeof f->l2, who);
            break;
    }
}
void ma_refresh(void) {
    if (!g_page) return;
    const ma_view_t *v = ma_view();
    face_t f = { 0 };
    int both = ma_send_supported();
    if (!both) g_send = 0;
    if (g_send) face_send(&f);
    else face_receive(v, &f);
    int y = both ? 15 : 33;                                  /* the server's name stands alone, the app's above the switch */
    txt(g_top, both ? "Sendspin" : f.top);
    if (g_top_y != y) lv_obj_align(g_top, LV_ALIGN_TOP_MID, 0, (g_top_y = y) - lv_font_get_line_height(lv_obj_get_style_text_font(g_top, 0)) / 2);
    ink(g_top, TC(TEXT_SECONDARY));
    show(g_sw, both);
    if (both) switch_paint(0);
    txt(g_l1, f.l1);
    txt(g_l2, f.l2);
    ink(g_l1, TC(TEXT_PRIMARY));
    ink(g_l2, TC(TEXT_SECONDARY));
    disc_paint(f.lit, f.cover && cover_make());
    motion(f.motion, g_send, f.rest);
    long pos = v->pos;
    show(g_arc, f.bar);
    if (f.bar) {
        int a = (int)((pos > v->dur ? v->dur : pos) * 1000LL / v->dur);
        if (lv_arc_get_value(g_arc) != a) lv_arc_set_value(g_arc, a);
        lv_obj_set_style_arc_color(g_arc, TC(CONTROL_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_opa(g_arc, th_null() ? LV_OPA_30 : LV_OPA_COVER, LV_PART_MAIN);   /* Null: both parts share one blue */
        lv_obj_set_style_arc_color(g_arc, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
    }
    g_pill_act = f.act;
    int quiet = f.act == act_off || f.act == act_send_off;   /* the accent is for what gets the music going */
    txt(g_pill_l, f.pill);
    lv_obj_set_style_border_width(g_pill, quiet && th_null() ? 1 : 0, 0);
    lv_obj_set_style_border_color(g_pill, TC(ACCENT_PRIMARY), 0);
    fill(g_pill, quiet ? TC(SURFACE_RAISED) : TC(ACCENT_PRIMARY));
    ink(g_pill_l, quiet ? TC(TEXT_PRIMARY) : theme_on_color(TC(ACCENT_PRIMARY)));
    ink(g_gear, TC(TEXT_SECONDARY));
}
void ma_entering(void) {                                    /* opens on the side that is on */
    if (!g_page) return;
    g_send = ma_send_supported() && ma_send_is_on();
    ma_refresh();
}
void ma_test_page(int send, int steps) {
    g_send = send;
    ma_refresh();
    for (int i = 0; i < steps; i++) waves_step();
}                                                           /* host renders */

void ma_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_t *p = g_page = box(root, CX, CX, 360, 360, 0);
    kit_bare(p);                                             /* the same shapes in every theme; colours and faces are its own */
    g_top = text(p, TF(UI_14), TC(TEXT_SECONDARY), 33, 176);
    g_top_y = 33;
    static const char *const SEG[2] = { "In", "Out" };
    int round = th_null() ? 0 : themed()->framed ? 6 : LV_RADIUS_CIRCLE;
    g_sw = box(p, CX, SW_Y, SW_W, SW_H, round);
    g_knob = box(g_sw, SW_W / 4, SW_H / 2, SW_W / 2, SW_H, round);
    lv_obj_set_style_bg_opa(g_knob, LV_OPA_COVER, 0);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *half = box(g_sw, SW_W / 4 + i * SW_W / 2, SW_H / 2, SW_W / 2, SW_H, 0);
        lv_obj_add_flag(half, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(half, 6);
        g_seg[i] = lv_label_create(half);
        lv_label_set_text(g_seg[i], SEG[i]);
        lv_obj_set_style_text_font(g_seg[i], TF(UI_16), 0);
        lv_obj_center(g_seg[i]);
        ui_on(half, seg_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, i ? "ma.send" : "ma.receive", UI_REACHABLE);
    }
    for (int s = 0; s < 2; s++) for (int k = 0; k < NW; k++) wave_make(s, k);
    g_disc = box(p, CX, CY, DISC, DISC, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(g_disc, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_disc, LV_OBJ_FLAG_CLICKABLE);
    ui_on(g_disc, disc_cb, LV_EVENT_CLICKED, NULL, "ma.music", UI_DECORATIVE);
    static const int GR[3] = { 128, 106, 84 };
    for (int i = 0; i < 3; i++) {
        g_groove[i] = box(g_disc, DISC / 2, DISC / 2, GR[i], GR[i], LV_RADIUS_CIRCLE);
        lv_obj_set_style_border_width(g_groove[i], 1, 0);
        lv_obj_set_style_border_opa(g_groove[i], LV_OPA_50, 0);
    }
    g_hub = box(g_disc, DISC / 2, DISC / 2, 56, 56, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(g_hub, LV_OPA_COVER, 0);
    g_hole = box(g_disc, DISC / 2, DISC / 2, 12, 12, LV_RADIUS_CIRCLE);
    lv_obj_set_style_bg_opa(g_hole, LV_OPA_COVER, 0);
    g_cover = lv_image_create(g_disc);
    lv_obj_remove_flag(g_cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_cover, LV_OBJ_FLAG_HIDDEN);
    g_arc = lv_arc_create(p);
    lv_obj_remove_style_all(g_arc);
    lv_obj_set_size(g_arc, DISC + 18, DISC + 18);
    lv_obj_set_pos(g_arc, CX - DISC / 2 - 9, CY - DISC / 2 - 9);
    for (int i = 0; i < 2; i++) {
        lv_obj_set_style_arc_opa(g_arc, LV_OPA_COVER, i ? LV_PART_INDICATOR : LV_PART_MAIN);
        lv_obj_set_style_arc_width(g_arc, 4, i ? LV_PART_INDICATOR : LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(g_arc, !th_null(), i ? LV_PART_INDICATOR : LV_PART_MAIN);
    }
    lv_obj_remove_flag(g_arc, LV_OBJ_FLAG_CLICKABLE);
    lv_arc_set_bg_angles(g_arc, 0, 360);
    lv_arc_set_rotation(g_arc, 270);
    lv_arc_set_range(g_arc, 0, 1000);
    g_l1 = text(p, TF(USER_20), TC(TEXT_PRIMARY), 239, 272);
    g_l2 = text(p, TF(USER_16), TC(TEXT_SECONDARY), 261, 250);
    g_pill = box(p, CX, 295, 132, 40, th_null() ? 0 : LV_RADIUS_CIRCLE);
    lv_obj_add_flag(g_pill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(g_pill, 3);
    lv_obj_set_style_bg_opa(g_pill, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(g_pill, LV_OPA_70, LV_STATE_PRESSED);
    g_pill_l = lv_label_create(g_pill);
    lv_obj_set_style_text_font(g_pill_l, TF(UI_18), 0);
    lv_label_set_text(g_pill_l, "");
    lv_obj_center(g_pill_l);
    ui_on(g_pill, pill_cb, LV_EVENT_CLICKED, NULL, "ma.main", UI_CORE);
    lv_obj_t *hit = box(p, CX, 340, 72, 40, 0);              /* larger than the glyph */
    lv_obj_add_flag(hit, LV_OBJ_FLAG_CLICKABLE);
    g_gear = lv_label_create(hit);
    lv_obj_set_style_text_font(g_gear, TF(UI_20), 0);
    lv_label_set_text(g_gear, LV_SYMBOL_SETTINGS);
    lv_obj_align(g_gear, LV_ALIGN_CENTER, 0, -4);
    ui_on(hit, gear_cb, LV_EVENT_CLICKED, NULL, "ma.settings", UI_REACHABLE);
    g_anim = lv_timer_create(anim_cb, WAVE_MS, NULL);
    lv_timer_pause(g_anim);
    ma_start_tick();
    ma_refresh();
}
