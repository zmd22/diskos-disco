/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Music in Braun. The body with the grille above, the white panel below; on the panel a tuning scale with an orange
 * needle (drag it to seek) and the keys, play in orange. Two layouts:
 *   Record - the cover round, in a white ring on the grille, with favourite and play mode either side; title and artist
 *            centred under the scale;
 *   Radio  - the cover square, title, artist and album beside it; no grille behind the text.
 * Everything else (P.cover, labels, buttons, their handlers) is the shared screen's. */
#include "themes/braun/braun.h"
#include "disco_home.h"
#include "screens.h"
#include "simple_theme.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define SHOW(o, on) do { if (o) { if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN); else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN); } } while (0)
static np_parts_t P;                      /* the shared screen's parts, from the first layout on */
static lv_obj_t *g_seg, *g_disc, *g_scale;   /* the white panel, the ring around the cover, the tuning scale */
static int g_radio;                       /* Layout: 0 Record, 1 Radio */
static void root_hold_cb(lv_event_t *e) {   /* a hold on the screen itself */
    if (ui_np_seek_pending()) return;                    /* a finger on the scale is looking for a place in the song */
    if (lv_event_get_target(e) == lv_event_get_current_target(e)) ui_np_hold();
}
#define COVER_D 148                        /* the shared cover's size (ui.c) */
#define BR_REC_Y 97                       /* Record: the cover's centre, the seam, the scale */
#define BR_REC_SEAM 184
#define BR_REC_SCALE 201
#define BR_RADIO_SEAM 206                 /* Radio */
#define BR_RADIO_SCALE 223
#define BR_RADIO_ART 118
static char g_src[3][256];   /* the text last laid out (labels in "..." mode rewrite theirs) */
/* Layout "Radio": the artwork at the 40 px safe edge, the text left-aligned beside it, both standing on the white panel
 * and kept below y 70, where the upper-left corner would leave the circle. Lines wrap (title three, artist and
 * album two); longer text scrolls on one line; fonts step down before anything is dropped to one line. */
static void radio_text(const char *src[3], lv_obj_t *o[3]) {
    const int TOP = 70, BOT = BR_RADIO_SEAM - 10, gap = 4, maxl[3] = { 3, 2, 2 };
    int tx = 40 + BR_RADIO_ART + 14, tw = 324 - tx;
    const lv_font_t *F[3][3] = { { br_font(24, 1), br_font(22, 1), br_font(18, 1) },
                                 { br_font(20, 0), br_font(16, 0), br_font(16, 0) },
                                 { br_font(16, 0), br_font(14, 0), br_font(14, 0) } };
    int hh[3] = { 0 }, sc[3] = { 0 }, total = 0, step = 0;
    const lv_font_t *use[3];
    for (; step < 3; step++) {
        total = 0;
        for (int k = 0; k < 3; k++) {
            hh[k] = 0;
            sc[k] = 0;
            use[k] = F[k][step];
            if (!src[k] || !src[k][0]) continue;
            for (int st = step; st < 3; st++) {   /* wrap at this size or a smaller one before scrolling */
                lv_point_t sz;
                lv_text_get_size(&sz, src[k], F[k][st], 0, 0, tw, LV_TEXT_FLAG_NONE);
                int lh = lv_font_get_line_height(F[k][st]), n = (sz.y + lh - 1) / lh;
                if (n < 1) n = 1;
                if (n <= maxl[k]) {
                    use[k] = F[k][st];
                    hh[k] = n * lh;
                    sc[k] = 0;
                    break;
                }
                if (st == step) {
                    use[k] = F[k][step];
                    hh[k] = lh;
                    sc[k] = 1;
                }   /* none fits: one scrolling line at this size */
            }
            total += hh[k] + (total ? gap : 0);
        }
        if (total <= BOT - TOP) break;
    }
    if (step == 3) {
        step = 2;
        for (int k = 2; k >= 0 && total > BOT - TOP; k--) {
            int lh = lv_font_get_line_height(use[k]);
            if (hh[k] > lh) {
                total -= hh[k] - lh;
                hh[k] = lh;
                sc[k] = 1;
            }
        }
    }
    int y = BOT - total;
    if (y < TOP) y = TOP;
    for (int k = 0; k < 3; k++) {
        lv_label_set_long_mode(o[k], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(o[k], use[k], 0);
        lv_obj_set_style_text_align(o[k], LV_TEXT_ALIGN_LEFT, 0);
        if (!hh[k]) {
            lv_obj_set_height(o[k], 0);
            continue;
        }
        lv_obj_set_size(o[k], tw, hh[k]);
        lv_obj_set_align(o[k], LV_ALIGN_TOP_LEFT);
        lv_obj_set_pos(o[k], tx, y);
        y += hh[k] + gap;
        if (sc[k]) {
            lv_obj_set_style_anim(o[k], disco_scroll5(), 0);
            lv_label_set_long_mode(o[k], LV_LABEL_LONG_SCROLL_CIRCULAR);
        }
        else lv_label_set_long_mode(o[k], LV_LABEL_LONG_DOT);
    }
    if (P.middle) {
        int h = hh[0] + hh[1] + gap;
        lv_obj_set_size(P.middle, tw, h > 44 ? h : 44);
        lv_obj_align_to(P.middle, P.title, LV_ALIGN_TOP_LEFT, 0, 0);
    }
}
/* one centred line: stepped down once before it scrolls (five times after a song change, then it rests) */
static void line(lv_obj_t *o, const char *t, const lv_font_t *f, const lv_font_t *smaller, int w, int y) {
    lv_point_t sz;
    lv_text_get_size(&sz, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int h = lv_font_get_line_height(f);
    if (sz.x > w) {
        lv_text_get_size(&sz, t, smaller, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        f = smaller;
        y += (h - lv_font_get_line_height(f)) / 2;
    }
    lv_label_set_long_mode(o, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(o, f, 0);
    lv_obj_set_style_text_align(o, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(o, w, lv_font_get_line_height(f));
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, y);
    if (sz.x > w) {
        lv_obj_set_style_anim(o, disco_scroll5(), 0);
        lv_label_set_long_mode(o, LV_LABEL_LONG_SCROLL_CIRCULAR);
    }
}
/* the text for this track; NULL = what the labels show. Runs only when it changed (or a new layout forgot it). */
void braun_np_text(const char *t, const char *a, const char *al) {
    if (!P.title || !P.artist || !P.album) return;
    lv_obj_t *o[3] = { P.title, P.artist, P.album };
    char cur[3][256];
    const char *src[3] = { t, a, al };
    for (int k = 0; k < 3; k++) if (!src[k]) {
        lv_label_set_long_mode(o[k], LV_LABEL_LONG_WRAP);
        snprintf(cur[k], sizeof cur[k], "%s", lv_label_get_text(o[k]));
        src[k] = cur[k];
    }
    int same = 1;
    for (int k = 0; k < 3; k++) if (strncmp(g_src[k], src[k], sizeof g_src[k] - 1)) same = 0;
    if (same) return;
    for (int k = 0; k < 3; k++) snprintf(g_src[k], sizeof g_src[k], "%s", src[k]);
    if (g_radio) {
        radio_text(src, o);
        return;
    }
    line(P.title, src[0], br_font(24, 1), br_font(20, 1), 256, 223);
    line(P.artist, src[1], br_font(18, 0), br_font(16, 0), 236, 250);
    if (P.middle) {
        lv_obj_set_size(P.middle, 230, 50);
        lv_obj_align(P.middle, LV_ALIGN_TOP_MID, 0, 226);
    }
}
/* Braun Music, Controls = Gestures: the lower panel is a touch zone instead of the buttons - double tap play/pause,
 * swipe right next, left previous - with faint hints and a glyph that flashes for what was done (as Disco's). */
static lv_obj_t *g_gz, *g_gz_hint[3], *g_gz_fx, *g_gz_dot[2];
static int g_gz_px, g_gz_py;
static uint32_t g_gz_t0, g_gz_last;
static void fx_opa(void *o, int32_t v) {
    lv_obj_set_style_opa(o, (lv_opa_t)v, 0);
}
static void gz_flash(const char *glyph) {
    if (!g_gz_fx) return;
    lv_label_set_text(g_gz_fx, glyph);
    lv_obj_remove_flag(g_gz_fx, LV_OBJ_FLAG_HIDDEN);
    lv_anim_delete(g_gz_fx, fx_opa);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_gz_fx);
    lv_anim_set_exec_cb(&a, fx_opa);
    lv_anim_set_values(&a, 255, 0);
    lv_anim_set_delay(&a, 250);
    lv_anim_set_duration(&a, 450);
    lv_anim_start(&a);
}
static void gz_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    lv_indev_t *in = lv_indev_active();
    lv_point_t p = {0, 0};
    if (in) lv_indev_get_point(in, &p);
    if (c == LV_EVENT_PRESSED) {
        g_gz_px = p.x;
        g_gz_py = p.y;
        g_gz_t0 = lv_tick_get();
        return;
    }
    if (c != LV_EVENT_RELEASED) return;
    int dx = p.x-g_gz_px, dy = p.y-g_gz_py, adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    uint32_t now = lv_tick_get();
    if (adx >= 40 && adx > 2*ady && now-g_gz_t0 < 700) {
        g_gz_last = 0;   /* a swipe: right = next, left = previous */
        if (dx > 0) {
            ui_transport_command(PLAYER_NEXT);
            gz_flash(LV_SYMBOL_NEXT);
        } else {
            ui_transport_command(PLAYER_PREV);
            gz_flash(LV_SYMBOL_PREV);
        }
        return;
    }
    if (adx > 18 || ady > 18 || now-g_gz_t0 > 400) return;   /* not a tap */
    if (g_gz_last && now-g_gz_last < 400) {
        g_gz_last = 0;
        gz_flash(ui_is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
        ui_transport_command(PLAYER_TOGGLE);
    }
    else g_gz_last = now;
}
int braun_np_owns(int x, int y) {
    if (!g_gz || lv_obj_has_flag(g_gz, LV_OBJ_FLAG_HIDDEN)) return 0;
    lv_area_t a;
    lv_obj_get_coords(g_gz, &a);
    return x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2;
}
static void gestures(int on) {
    if (on && !g_gz) {
        g_gz = lv_obj_create(P.root);
        lv_obj_remove_style_all(g_gz);
        lv_obj_set_pos(g_gz, 64, 278);
        lv_obj_set_size(g_gz, 232, 76);
        lv_obj_add_flag(g_gz, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_gz, LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_GESTURE_BUBBLE);
        lv_obj_add_event_cb(g_gz, gz_cb, LV_EVENT_ALL, NULL);
        kit_keep(g_gz);
        static const char *const H[3] = {LV_SYMBOL_LEFT "  " LV_SYMBOL_PREV, LV_SYMBOL_PAUSE, LV_SYMBOL_NEXT "  " LV_SYMBOL_RIGHT};
        static const int HX[3] = {104, 180, 256}, HY[3] = {306, 302, 306};
        for (int k = 0; k < 3; k++) {
            lv_obj_t *l = g_gz_hint[k] = lv_label_create(P.root);
            lv_label_set_text(l, H[k]);
            lv_obj_set_style_text_font(l, theme_font_original(16), 0);
            lv_obj_set_style_text_color(l, TC(TEXT_SECONDARY), 0);
            lv_obj_set_style_text_opa(l, 150, 0);
            lv_obj_update_layout(l);
            lv_obj_set_pos(l, HX[k]-lv_obj_get_width(l)/2, HY[k]-lv_obj_get_height(l)/2);
            lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
            kit_keep(l);
        }
        for (int k = 0; k < 2; k++) {
            lv_obj_t *d = lv_obj_create(P.root);
            lv_obj_remove_style_all(d);
            lv_obj_set_size(d, 5, 5);
            lv_obj_set_pos(d, 172+k*11, 316);   /* two dots: tap twice */
            lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(d, TC(TEXT_SECONDARY), 0);
            lv_obj_set_style_bg_opa(d, 150, 0);
            lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
            kit_keep(d);
            g_gz_dot[k] = d;
        }
        g_gz_fx = lv_label_create(P.root);
        lv_obj_set_style_text_font(g_gz_fx, theme_font_original(28), 0);
        lv_obj_set_style_text_color(g_gz_fx, TC(ACCENT_PRIMARY), 0);
        lv_obj_set_width(g_gz_fx, 80);
        lv_obj_set_style_text_align(g_gz_fx, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(g_gz_fx, 140, 330);
        lv_obj_clear_flag(g_gz_fx, LV_OBJ_FLAG_CLICKABLE);
        kit_keep(g_gz_fx);
        lv_obj_add_flag(g_gz_fx, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_gz) {
        lv_obj_t *o[6] = {g_gz, g_gz_hint[0], g_gz_hint[1], g_gz_hint[2], g_gz_dot[0], g_gz_dot[1]};
        for (int i = 0; i < 6; i++) {
            if (on) lv_obj_remove_flag(o[i], LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(o[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    lv_obj_t *t[3] = {P.prev, P.pp, P.next};
    for (int i = 0; i < 3; i++) if (t[i]) {
        if (on) lv_obj_add_flag(t[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(t[i], LV_OBJ_FLAG_HIDDEN);
    }
}
/* a label that is a key itself: its glyph (or "-15") centred by padding, on what is drawn rather than on the text line */
static void key_glyph(lv_obj_t *b, const lv_font_t *f) {
    lv_obj_set_style_text_font(b, f, 0);
    if (!lv_obj_check_type(b, &lv_label_class)) return;
    const unsigned char *u = (const unsigned char *)lv_label_get_text(b);
    uint32_t ch = u[0] < 0xE0 ? (u[0] && u[1] ? u[1] : u[0]) : (u[0] & 15u) << 12 | (u[1] & 63u) << 6 | (u[2] & 63u);   /* symbols: 3 bytes */
    lv_font_glyph_dsc_t g;
    int mid = lv_font_get_line_height(f) / 2;
    if (lv_font_get_glyph_dsc(f, &g, ch, 0)) mid = lv_font_get_line_height(f) - f->base_line - g.ofs_y - g.box_h / 2;
    lv_obj_set_style_text_align(b, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(b, lv_obj_get_style_height(b, 0) / 2 - mid, 0);
}
lv_obj_t *braun_np_layout(const np_parts_t *parts) {
    P = *parts;
    static lv_obj_t *band;                        /* Radio: the loudspeaker grille across the top */
    static lv_obj_t *track[2], *scale[2];         /* per layout: the scale, and the bar the seek recognizer measures */
    g_radio = simple_cfg_get_int("braun_layout", 0) == 1;
    int R = g_radio, seam = R ? BR_RADIO_SEAM : BR_REC_SEAM, sy = R ? BR_RADIO_SCALE : BR_REC_SCALE;
    if (!g_seg) {
        g_disc = br_disc(P.root, 180, BR_REC_Y, 82, BR_PANEL);
        lv_obj_set_style_border_width(g_disc, 1, 0);
        lv_obj_set_style_border_color(g_disc, TC(BORDER), 0);
        g_seg = br_segment(P.root, seam);
        band = lv_obj_create(P.root);
        lv_obj_remove_style_all(band);
        lv_obj_set_size(band, 360, 65);
        lv_obj_remove_flag(band, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        br_grille(band);
        lv_obj_set_style_border_side(band, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(band, 1, 0);
        lv_obj_set_style_border_color(band, TC(BORDER), 0);
        kit_keep(band);
        lv_obj_move_to_index(band, 0);
        lv_obj_move_to_index(g_disc, 0);
        lv_obj_move_to_index(g_seg, 1);        /* the body, below everything else */
        for (int k = 0; k < 2; k++) {
            int y = k ? BR_RADIO_SCALE : BR_REC_SCALE;
            scale[k] = br_scale_line(P.root, 40, 320, y, 41, 5);
            lv_obj_t *b = track[k] = lv_bar_create(P.root);   /* unpainted: the scale is what shows */
            lv_obj_remove_style_all(b);
            lv_obj_set_pos(b, 40, y - 3);
            lv_obj_set_size(b, 281, 6);
            lv_obj_remove_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            kit_keep(b);
        }
        kit_keep(g_disc);
        kit_keep(g_seg);
        lv_obj_add_flag(P.root, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(P.root, root_hold_cb, LV_EVENT_LONG_PRESSED, NULL);
    }
    if (R) lv_obj_set_style_bg_image_src(P.root, NULL, 0);
    else br_grille(P.root);
    lv_obj_set_y(g_seg, seam);
    lv_obj_set_height(g_seg, 360 - seam);
    SHOW(g_disc, !R);
    SHOW(band, R);
    SHOW(scale[R], 1);
    SHOW(scale[!R], 0);
    g_scale = scale[R];
    br_scale_set(g_scale, P.ring ? lv_arc_get_value(P.ring) : 0, 0);
    lv_obj_t *gone[] = {P.ring, P.backdrop, P.dots[0], P.dots[1], P.sep, P.sleep, P.queue, P.badge};
    for (unsigned i = 0; i < sizeof gone/sizeof *gone; i++) if (gone[i]) {
        lv_obj_add_flag(gone[i], LV_OBJ_FLAG_HIDDEN);   /* the queue is a swipe away (hub), sleep in Quick Settings */
        kit_keep(gone[i]);
    }
    if (P.cover) {
        int d = R ? BR_RADIO_ART : COVER_D;
        lv_obj_remove_flag(P.cover, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(P.cover, d, d);
        lv_obj_set_style_clip_corner(P.cover, true, 0);
        lv_obj_set_style_radius(P.cover, R ? 6 : LV_RADIUS_CIRCLE, 0);
        if (R) lv_obj_align(P.cover, LV_ALIGN_TOP_LEFT, 40, BR_RADIO_SEAM - 10 - d);
        else lv_obj_align(P.cover, LV_ALIGN_TOP_MID, 0, BR_REC_Y - d / 2);
        if (P.cover_img) {
            lv_obj_set_size(P.cover_img, COVER_D, COVER_D);
            lv_obj_center(P.cover_img);
            lv_image_set_scale(P.cover_img, R ? (uint32_t)(256 * d / COVER_D) + 1 : 256);
        }
        if (P.cover_note) lv_obj_set_style_text_color(P.cover_note, TC(TEXT_SECONDARY), 0);
        kit_keep(P.cover);
    }
    lv_obj_t *info[3] = {P.title, P.artist, P.album};    /* braun_np_text() places them */
    for (int k = 0; k < 3; k++) if (info[k]) {
        SHOW(info[k], R || k < 2);
        lv_obj_set_style_text_color(info[k], k ? TC(TEXT_SECONDARY) : TC(TEXT_PRIMARY), 0);
        kit_keep(info[k]);
    }
    if (P.middle) kit_keep(P.middle);
    g_src[0][0] = 1;                            /* place the text again */
    braun_np_text(NULL, NULL, NULL);
    lv_obj_t *tm[2] = {P.elapsed, P.remain};       /* under the ends of the scale */
    for (int k = 0; k < 2; k++) if (tm[k]) {
        lv_obj_remove_flag(tm[k], LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_width(tm[k], 72);
        lv_obj_set_style_text_align(tm[k], k ? LV_TEXT_ALIGN_RIGHT : LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_font(tm[k], br_font(12, 0), 0);
        lv_obj_set_style_text_color(tm[k], TC(TEXT_SECONDARY), 0);
        lv_obj_align(tm[k], k ? LV_ALIGN_TOP_RIGHT : LV_ALIGN_TOP_LEFT, k ? -40 : 40, sy + 13);
        kit_keep(tm[k]);
    }
    int ky = R ? 300 : 313;                        /* the keys' centre line */
    lv_obj_t *controls[] = {P.prev, P.pp, P.next};
    for (int i = 0; i < 3; i++) if (controls[i]) {
        lv_obj_t *b = controls[i];
        int d = i == 1 ? 56 : 46;
        const lv_font_t *gf = theme_font_original(i == 1 ? 24 : 20);
        lv_obj_set_size(b, d, d);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        for (uint32_t k = 0; k < lv_obj_get_child_count(b); k++) {
            lv_obj_t *c = lv_obj_get_child(b, k);
            if (lv_obj_check_type(c, &lv_label_class)) lv_obj_set_style_text_font(c, gf, 0);
            lv_obj_center(c);
        }
        lv_obj_set_style_text_font(b, gf, 0);
        key_glyph(b, gf);
        lv_obj_set_style_bg_color(b, i == 1 ? TC(ACCENT_PRIMARY) : TC(SURFACE), 0);
        lv_obj_set_style_bg_color(b, i == 1 ? TC(PRIMARY_PRESSED) : TC(SURFACE_PRESSED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_text_color(b, i == 1 ? TC(ON_ACCENT) : TC(TEXT_PRIMARY), 0);
        lv_obj_align(b, LV_ALIGN_TOP_MID, (i - 1) * 64, ky - d / 2);
        br_keep_tree(b);
    }
    gestures(simple_cfg_get_int("braun2_controls", 0) == 1);
    lv_obj_t *beside[2] = {P.fav, P.mode};     /* their shared handlers are unchanged */
    for (int k = 0; k < 2; k++) if (beside[k]) {
        lv_obj_t *b = beside[k];
        lv_obj_set_size(b, 44, 44);
        lv_obj_set_align(b, LV_ALIGN_TOP_LEFT);
        if (R) lv_obj_set_pos(b, k ? 280 : 36, ky - 36);
        else lv_obj_set_pos(b, k ? 283 : 33, BR_REC_Y - 6);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(b, 0, 0);
        lv_obj_set_style_shadow_width(b, 0, 0);
        lv_obj_set_style_pad_all(b, 0, 0);
        lv_obj_set_ext_click_area(b, 4);
        br_keep_tree(b);
    }
    if (P.mode_icon) lv_obj_center(P.mode_icon);
    if (P.fav_icon) lv_obj_center(P.fav_icon);
    return track[R];                               /* the bar a seek is measured on */
}
/* the keys left and right of play: a glyph, or "-15" and "+30" in a book */
void braun_np_glyphs(int book) {
    const lv_font_t *f = book ? br_font(16, 1) : theme_font_original(20);
    key_glyph(P.prev, f);
    key_glyph(P.next, f);
}
void braun_np_seek(int v) {
    br_scale_set(g_scale, v, 0);
}
