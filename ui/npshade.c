/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Quick settings style 2, "Shade" (Display > Menus & gestures > Quick Settings style; one setting for all themes).
 *
 * A pull down from the top edge on any screen but Music lowers a now-playing shade over three quarters of the screen,
 * in bands as wide as the glass ("Caps", as on the Wi-Fi and Bluetooth screens): clock and battery, cover with title
 * and artist, and previous / play / next. What is behind dims. A tab with two arrows hangs from its lower edge and
 * nudges down, with "Quick Settings" under it: a second pull (or a tap on the tab) pulls them in from above. A pull up
 * or a tap on the dimmed part closes the shade. Style 1, "Classic" (the default): the pull opens Quick settings.
 * Every theme draws the same shape in its own colours and type.
 *
 * Opening, closing and pulling further are glides (fb_pan.h): drawn once, then moved as finished pictures. */
#include "npshade.h"
#include "screens.h"
#include "state.h"
#include "theme.h"
#include "theme_kit.h"
#include "ipc.h"
#include "simple_theme.h"
#include "musicdb.h"
#include "fb_pan.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SHADE_H   270      /* three quarters of the screen */
#define OPEN_MS   170
#define CLOSE_MS  120
#define GROW_MS   200
#define SCRIM     200      /* what is behind: dim enough that the words under the shade read over any screen */
#define SONG_Y     50      /* the bands: status, song, buttons */
#define KEYS_Y    174
#define COVER     100
#define COVER_X    46
#define COVER_Y    62
#define TEXT_X    158
#define TEXT_W    180
#define TAB_W      76
#define TAB_H      42

static lv_obj_t *g_ov, *g_clock, *g_batt, *g_cover, *g_title, *g_artist, *g_bar, *g_play, *g_tab;
static lv_timer_t *g_tick;

int npshade_style(void) {
    return simple_cfg_get_int("qs_style", 0) == 1;
}
int npshade_active(void) {
    return g_ov != NULL;
}

static void text_for_theme(char *out, int cap, const char *s) {
    if (th_null()) theme_upper(out, cap, s);
    else snprintf(out, (size_t)cap, "%s", s);
}
static char g_cover_path[TRACK_PATH];   /* the song the cover was set for: the cover buffer is reused, so a new song (or a
                                  * decode that landed after a gap) sets it again */
static char g_title_s[192];   /* as set: a label cut with "..." keeps the short text */
static int set_text(lv_obj_t *l, const char *t) {   /* only a real change redraws */
    const char *now = l == g_title ? g_title_s : lv_label_get_text(l);
    if (!strcmp(now, t)) return 0;
    if (l == g_title) snprintf(g_title_s, sizeof g_title_s, "%s", t);
    lv_label_set_text(l, t);
    return 1;
}
/* the title on one or two lines, the artist on one, together in the middle of the cover's height */
static void place_text(void) {
    const lv_font_t *ft = lv_obj_get_style_text_font(g_title, 0), *fa = lv_obj_get_style_text_font(g_artist, 0);
    lv_point_t z;
    lv_text_get_size(&z, g_title_s, ft, 0, 0, TEXT_W, LV_TEXT_FLAG_NONE);
    int lh = lv_font_get_line_height(ft), ah = lv_font_get_line_height(fa), th = z.y > lh ? 2 * lh : lh;
    int y = COVER_Y + (COVER - th - ah - 2) / 2;
    lv_obj_set_size(g_title, TEXT_W, th);
    lv_obj_set_pos(g_title, TEXT_X, y);
    lv_obj_set_size(g_artist, TEXT_W, ah);
    lv_obj_set_pos(g_artist, TEXT_X, y + th + 2);
}
static void refresh(void) {
    if (!g_ov) return;
    track_state_t st;
    ipc_get_state(&st);
    char b[192];
    text_for_theme(b, sizeof b, st.have_track && st.title[0] ? st.title : "Not playing");
    int moved = set_text(g_title, b);
    text_for_theme(b, sizeof b, st.have_track ? st.artist : "");
    if (set_text(g_artist, b) || moved) place_text();
    long dur = st.duration_ms > 0 ? st.duration_ms : 1;
    int32_t prog = st.have_track ? (int32_t)((long long)st.position_ms * 1000 / dur) : 0;   /* 64-bit: a 32-bit long overflows past 35 min */
    if (prog < 0) prog = 0;
    if (prog > 1000) prog = 1000;
    if (lv_bar_get_value(g_bar) != prog) lv_bar_set_value(g_bar, prog, LV_ANIM_OFF);
    const void *cv = ui_current_cover_dsc();
    if (cv) {
        const lv_image_dsc_t *d = cv;
        if (lv_image_get_src(g_cover) != cv || strcmp(g_cover_path, st.path)) {
            snprintf(g_cover_path, sizeof g_cover_path, "%s", st.path);
            lv_image_set_src(g_cover, cv);
            if (d->header.w) lv_image_set_scale(g_cover, 256 * COVER / d->header.w);
            lv_obj_invalidate(g_cover);
        }
        lv_obj_remove_flag(g_cover, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_add_flag(g_cover, LV_OBJ_FLAG_HIDDEN);
        g_cover_path[0] = 0;
    }
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    char c[16];
    if (simple_cfg_get_int("time_24h", 1)) snprintf(c, sizeof c, "%d:%02d", lt.tm_hour, lt.tm_min);   /* the clock setting, as everywhere */
    else snprintf(c, sizeof c, "%d:%02d %s", lt.tm_hour % 12 ? lt.tm_hour % 12 : 12, lt.tm_min, lt.tm_hour < 12 ? "AM" : "PM");
    set_text(g_clock, c);
    int chg = state_status()->charging, pct = state_status()->batt;   /* the battery beside the clock */
    const char *bg = chg ? LV_SYMBOL_CHARGE : pct < 0 ? LV_SYMBOL_BATTERY_3 : pct > 80 ? LV_SYMBOL_BATTERY_FULL : pct > 55 ? LV_SYMBOL_BATTERY_3
                   : pct > 30 ? LV_SYMBOL_BATTERY_2 : pct > 12 ? LV_SYMBOL_BATTERY_1 : LV_SYMBOL_BATTERY_EMPTY;
    if (pct >= 0) {
        char bb[24];
        snprintf(bb, sizeof bb, "%s %d%%", bg, pct);
        set_text(g_batt, bb);
    }
    else set_text(g_batt, bg);
    set_text(g_play, ui_is_playing() ? LV_SYMBOL_PAUSE : LV_SYMBOL_PLAY);
    lv_color_t bc = pct >= 0 && pct <= 12 && !chg ? TC(STATUS_DANGER) : TC(TEXT_PRIMARY);
    if (!lv_color_eq(lv_obj_get_style_text_color(g_batt, 0), bc)) lv_obj_set_style_text_color(g_batt, bc, 0);
}
static void tick_cb(lv_timer_t *t) {
    (void)t;
    if (!ui_display_is_off()) refresh();
}   /* nothing to see with the panel off */


static void destroy(void) {
    if (g_tick) lv_timer_delete(g_tick);
    if (g_ov) lv_obj_delete(g_ov);
    g_tick = NULL;
    g_ov = NULL;
}
void npshade_close(void) {
    if (!g_ov) return;
    if (screen_get_anim()) fbpan_glide(FBPAN_SHADE_UP, SHADE_H, 256 - SCRIM, CLOSE_MS);
    destroy();
}
/* the second pull: the shade goes on down and the theme's Quick settings follow it from above */
void npshade_grow(void) {
    if (!g_ov) return;
    int anim_was = screen_get_anim();
    if (anim_was) fbpan_glide(FBPAN_SHADE_ON, SHADE_H, 0, GROW_MS);
    screen_set_anim(0);
    screen_show(SCR_QUICK);
    quicksettings_refresh(ui_is_playing());
    screen_set_anim(anim_was);
    destroy();
}
void npshade_dismiss(void) {
    destroy();
}   /* gone at once (the Home gesture) */
static lv_point_t g_down;
static void down_ev(lv_event_t *e) {
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &g_down);
    (void)e;
}
static int was_swipe(void) {   /* a tap that travelled is a swipe the gesture code handles: no tap action */
    lv_indev_t *in = lv_indev_active();
    if (!in) return 0;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    return abs(p.x - g_down.x) > 16 || abs(p.y - g_down.y) > 16;
}
static void album_ev(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED || was_swipe()) return;
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || !st.path[0]) return;
    char dbal[160] = "", dbar[160] = "";
    const char *album = st.album;
    if (mdb_song_meta_by_path(st.path, dbal, sizeof dbal, dbar, sizeof dbar) && dbal[0]) album = dbal;   /* the library's own album name */
    if (!album[0]) {
        ui_toast("No album info");
        return;
    }
    destroy();
    library_open_album_focus(album, dbar[0] ? dbar : st.artist, st.path);
    screen_show(SCR_LIBRARY);
}
static void tab_ev(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED && !was_swipe()) npshade_grow();
}
static void scrim_ev(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED && !was_swipe()) npshade_close();
}
static void transport_ev(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED || was_swipe()) return;
    ui_transport_command((player_key_t)(intptr_t)lv_event_get_user_data(e));
    refresh();
}

static lv_obj_t *box(lv_obj_t *p, int x, int y, int w, int h, lv_color_t c) {
    lv_obj_t *o = lv_obj_create(p);
    lv_obj_remove_style_all(o);
    kit_keep(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, c, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(o, down_ev, LV_EVENT_PRESSED, NULL);
    return o;
}
static lv_obj_t *text(lv_obj_t *p, const lv_font_t *f, lv_color_t c, const char *s) {
    lv_obj_t *l = lv_label_create(p);
    kit_keep(l);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    return l;
}
/* one of the three buttons; gx: where the glyph sits from the button's middle (the outer two lean inwards, off the rim) */
static lv_obj_t *key(int x, int w, int gx, const char *glyph, player_key_t cmd, lv_color_t bg, lv_color_t ink) {
    lv_obj_t *b = box(g_ov, x, KEYS_Y + 6, w, SHADE_H - KEYS_Y - 6, bg);
    lv_obj_set_style_bg_color(b, theme_color_mix(ink, bg, 50), LV_STATE_PRESSED);
    lv_obj_add_event_cb(b, transport_ev, LV_EVENT_SHORT_CLICKED, (void *)cmd);
    lv_obj_t *l = text(b, theme_font_default(THEME_FONT_UI_36), ink, glyph);
    lv_obj_align(l, LV_ALIGN_CENTER, gx, -3);
    return l;
}
static void nudge(void *o, int32_t v) {
    lv_obj_set_style_translate_y((lv_obj_t *)o, v, 0);
}
/* "pull further": a tab hanging from the shade with two arrows that dip down, twice and then a rest */
static void tab(lv_color_t ink) {
    lv_obj_t *b = box(g_ov, 180 - TAB_W / 2, SHADE_H - TAB_H / 2, TAB_W, TAB_H + TAB_H / 2, TC(SURFACE_RAISED));
    lv_obj_move_to_index(b, 1);   /* behind the buttons: only its lower part shows */
    lv_obj_set_style_radius(b, th_null() ? 0 : TAB_H / 2, 0);
    lv_obj_set_ext_click_area(b, 24);
    lv_obj_add_event_cb(b, tab_ev, LV_EVENT_SHORT_CLICKED, NULL);
    g_tab = lv_obj_create(b);
    lv_obj_remove_style_all(g_tab);
    kit_keep(g_tab);
    lv_obj_remove_flag(g_tab, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_tab, 40, 34);
    lv_obj_align(g_tab, LV_ALIGN_TOP_MID, 0, TAB_H / 2 + 2);
    for (int i = 0; i < 2; i++) {
        static const lv_point_precise_t v[3] = { {0, 0}, {13, 9}, {26, 0} };
        lv_obj_t *l = lv_line_create(g_tab);
        kit_keep(l);
        lv_line_set_points(l, v, 3);
        lv_obj_set_pos(l, 7, 5 + i * 11);
        lv_obj_set_style_line_width(l, 4, 0);
        lv_obj_set_style_line_rounded(l, !th_null(), 0);
        lv_obj_set_style_line_color(l, i ? ink : theme_color_mix(ink, TC(SURFACE_RAISED), 130), 0);
    }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, g_tab);
    lv_anim_set_exec_cb(&a, nudge);
    lv_anim_set_values(&a, 0, 7);
    lv_anim_set_duration(&a, 260);
    lv_anim_set_playback_duration(&a, 340);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_early_apply(&a, false);
    lv_anim_set_delay(&a, OPEN_MS + 200);
    lv_anim_set_repeat_delay(&a, 900);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}

void npshade_open(void) {
    if (g_ov) return;
    if (screen_get_anim()) fbpan_glide(FBPAN_SHADE_DOWN, SHADE_H, 256 - SCRIM, OPEN_MS);
    lv_color_t acc = ui_current_accent(), tx = TC(TEXT_PRIMARY), gap = TC(CANVAS);
    g_ov = box(lv_layer_top(), 0, 0, 360, 360, TC(FIXED_MEDIA_BLACK));   /* what is behind, dimmed */
    lv_obj_set_style_bg_opa(g_ov, LV_OPA_TRANSP, 0);
    lv_obj_t *dim = box(g_ov, 0, SHADE_H, 360, 360 - SHADE_H, TC(FIXED_MEDIA_BLACK));
    lv_obj_set_style_bg_opa(dim, SCRIM, 0);
    lv_obj_add_event_cb(dim, scrim_ev, LV_EVENT_SHORT_CLICKED, NULL);
    tab(acc);
    box(g_ov, 0, 0, 360, SHADE_H, gap);   /* the lines between the bands */
    lv_obj_t *top = box(g_ov, 0, 0, 360, SONG_Y - 3, TC(SURFACE));
    lv_obj_t *song = box(g_ov, 0, SONG_Y, 360, KEYS_Y - SONG_Y, TC(SURFACE));
    lv_obj_add_event_cb(song, album_ev, LV_EVENT_SHORT_CLICKED, NULL);   /* tap: the album */

    /* clock and battery either side of a gap at the middle, each box wide enough for any theme's type */
    g_clock = text(top, TF(UI_20), tx, "");
    g_batt = text(top, TF(UI_18), tx, "");
    lv_label_set_long_mode(g_clock, LV_LABEL_LONG_CLIP);
    lv_label_set_long_mode(g_batt, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(g_clock, 100);
    lv_obj_set_width(g_batt, 90);
    lv_obj_set_style_text_align(g_clock, LV_TEXT_ALIGN_RIGHT, 0);
    lv_obj_align(g_clock, LV_ALIGN_LEFT_MID, 72, 4);
    lv_obj_align(g_batt, LV_ALIGN_LEFT_MID, 184, 4);

    lv_obj_t *fr = box(g_ov, COVER_X, COVER_Y, COVER, COVER, TC(SURFACE_RAISED));   /* an image's own radius does not clip it */
    lv_obj_set_style_radius(fr, th_null() ? 0 : 10, 0);
    lv_obj_set_style_clip_corner(fr, !th_null(), 0);
    lv_obj_remove_flag(fr, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_center(text(fr, theme_font_default(THEME_FONT_UI_36), TC(TEXT_DISABLED), LV_SYMBOL_AUDIO));   /* no cover: a note */
    g_cover = lv_image_create(fr);
    kit_keep(g_cover);
    lv_obj_set_size(g_cover, COVER, COVER);
    lv_image_set_inner_align(g_cover, LV_IMAGE_ALIGN_CENTER);
    g_cover_path[0] = 0;

    g_title_s[0] = 0;
    /* the default faces stop at ASCII: names need the chain behind them (a theme's own faces carry it) */
    const lv_font_t *ft = TF(UI_24), *fa = TF(UI_18);
    if (ft->dsc == theme_font_default(THEME_FONT_UI_24)->dsc) ft = ui_font_cjk(24);
    if (fa->dsc == theme_font_default(THEME_FONT_UI_18)->dsc) fa = ui_font_cjk(18);
    g_title = text(g_ov, th_null() ? TF(UI_20) : ft, tx, "");
    g_artist = text(g_ov, fa, TC(TEXT_SECONDARY), "");
    place_text();

    /* the progress is the upper edge of the buttons */
    g_bar = lv_bar_create(g_ov);
    kit_keep(g_bar);
    lv_obj_remove_style_all(g_bar);
    lv_obj_set_pos(g_bar, 0, KEYS_Y);
    lv_obj_set_size(g_bar, 360, 6);
    lv_bar_set_range(g_bar, 0, 1000);
    lv_obj_set_style_bg_color(g_bar, theme_color_mix(tx, TC(SURFACE), 60), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(g_bar, acc, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(g_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    key(0, 116, 10, LV_SYMBOL_PREV, PLAYER_PREV, TC(SURFACE_RAISED), tx);
    g_play = key(119, 122, 0, LV_SYMBOL_PLAY, PLAYER_TOGGLE, acc, theme_on_color(acc));
    key(244, 116, -10, LV_SYMBOL_NEXT, PLAYER_NEXT, TC(SURFACE_RAISED), tx);

    char q[32];
    text_for_theme(q, sizeof q, "Quick Settings");
    lv_obj_t *l = text(g_ov, TF(UI_18), TC(FIXED_MEDIA_WHITE), q);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, SHADE_H + TAB_H + 6);
    refresh();
    g_tick = lv_timer_create(tick_cb, 1000, NULL);
}
