/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Dunkel's sheets: menus rise from the bottom over Now Playing, and a sub-menu stacks on top of the menu it came
 * from (a little lower, so the one below still shows its title). A tap outside, a swipe down or the back swipe
 * closes the top one. Rows are 42 px and the lists are short enough to need no scrolling on the round glass.
 *
 *   track menu   the playing song: Add to playlist (a stacked sheet), Go to album / artist, Lyrics, Song info
 *   browse       swipe up on Now Playing: the Disco menu's sections (Library, Search, Settings, ...)
 *   play mode    from Next up: In order / Shuffle / Repeat, then where to browse from */
#include "dunkel.h"
#include "own_theme.h"
#include "disco.h"
#include "fb_pan.h"
#include "folderbrowser.h"
#include "ipc.h"
#include "library.h"
#include "musicdb.h"
#include "screens.h"
#include "simple_theme.h"
#include "theme.h"
#include "theme_kit.h"
#include "ui.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(font_dunkel_semibold_18)
#define NAME_FACE (own_theme() ? TF(QS_BOLD_18) : &font_dunkel_semibold_18)
LV_FONT_DECLARE(font_dunkel_icons_22)   /* every sheet glyph: FontAwesome, Montserrat for the rest */

#define DK_MAX   3          /* sheets open at once */
#define ROW_H    42
#define ROW_X    96         /* rows' text column: clear of the rim down to the last row */
#define IC_MIC   "\xEF\x84\xB0"
#define IC_HEART "\xEF\x80\x84"
#define IC_HEART_O "\xEF\x82\x8A"

static lv_obj_t *g_scrim[DK_MAX], *g_panel[DK_MAX];
static int g_n;
static lv_obj_t *g_hdr_fav;                 /* the track menu's heart */
static lv_obj_t *g_tm_mode[2];              /* the track menu's Shuffle / Repeat */

int dunkel_sheet_active(void) {
    return g_n > 0;
}
int dunkel_sheet_top_y(void) {
    return g_n > 0 && g_panel[g_n - 1] ? lv_obj_get_y(g_panel[g_n - 1]) : 360;
}
void dunkel_sheet_pop(void) {
    if (g_n <= 0) return;
    g_n--;
    if (g_scrim[g_n]) {
        lv_obj_add_flag(g_scrim[g_n], LV_OBJ_FLAG_HIDDEN);  /* off the picture now, even if a glide draws it first */
        lv_obj_delete_async(g_scrim[g_n]);                  /* async: a row's own click may be closing it */
    }
    if (g_n == 0) g_hdr_fav = g_tm_mode[0] = g_tm_mode[1] = NULL;
    g_scrim[g_n] = g_panel[g_n] = NULL;
}
void dunkel_sheet_close_all(void) {
    while (g_n > 0) dunkel_sheet_pop();
}
static void scrim_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && lv_event_get_target(e) == lv_event_get_current_target(e)) dunkel_sheet_pop();
}
static void slide_cb(void *o, int32_t v) {
    lv_obj_set_style_translate_y(o, v, 0);
}
/* a new sheet whose panel starts at y = top; returns the panel */
static lv_obj_t *sheet_new(int top) {
    if (g_n >= DK_MAX) dunkel_sheet_pop();
    /* the dimming matches the scrims below: 200 and 150 of 255 */
    int moved = !screen_get_anim() || fbpan_glide(FBPAN_SHEET_UP, own_theme() ? own_theme()->sheet_edge(top) : top, own_theme() ? 256 : g_n ? 106 : 56, 140);
    lv_obj_t *s = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, 360, 360);
    lv_obj_set_style_bg_color(s, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(s, own_theme() ? 0 : g_n ? 150 : 200, 0);   /* Tide, Blink: what is above the sheet stays clear. the first dims Music; a stacked one, the sheet below */
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s, scrim_cb, LV_EVENT_CLICKED, NULL);
    kit_bare(s);                                                /* styled here: no kit pass, not even a forced one */
    lv_obj_t *p = lv_obj_create(s);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, 0, top);
    lv_obj_set_size(p, 360, 360 - top + 40);                    /* past the bottom: only the top corners round */
    lv_obj_set_style_radius(p, own_theme() ? 0 : 28, 0);
    lv_obj_set_style_bg_color(p, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_add_flag(p, LV_OBJ_FLAG_CLICKABLE);                  /* a tap on the sheet itself stays on it */
    lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(p);
    lv_obj_t *grab = lv_obj_create(p);                          /* the grabber */
    lv_obj_remove_style_all(grab);
    lv_obj_set_size(grab, 32, 4);
    lv_obj_align(grab, LV_ALIGN_TOP_MID, 0, 10);
    lv_obj_set_style_radius(grab, 2, 0);
    lv_obj_set_style_bg_color(grab, TC(BORDER_STRONG), 0);
    lv_obj_set_style_bg_opa(grab, LV_OPA_COVER, 0);
    lv_obj_clear_flag(grab, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(grab);
    if (own_theme()) own_theme()->sheet(s, top);
    if (th_blink()) lv_obj_add_flag(grab, LV_OBJ_FLAG_HIDDEN);  /* the lip says it can be pulled */
    g_scrim[g_n] = s;
    g_panel[g_n] = p;
    g_n++;
    if (moved) return p;                                        /* fb_pan.c slides the finished picture */
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, p);
    lv_anim_set_exec_cb(&a, slide_cb);
    lv_anim_set_values(&a, 360 - top, 0);
    lv_anim_set_duration(&a, 220);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
    return p;
}
static lv_obj_t *text(lv_obj_t *p, const char *s, const lv_font_t *f, lv_color_t c, int x, int y, int w) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    if (w > 0) lv_obj_set_width(l, w);
    lv_obj_set_pos(l, x, y);
    lv_obj_clear_flag(l, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(l);
    return l;
}
static void rule(lv_obj_t *p, int y) {
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_remove_style_all(r);
    lv_obj_set_pos(r, 44, y);
    lv_obj_set_size(r, 272, 1);
    lv_obj_set_style_bg_color(r, TC(BORDER), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(r);
}
/* a sheet glyph: an icon-font character, or "@vinyl" / "@mic" (the album / artist vectors, the same everywhere) */
static lv_obj_t *glyph(lv_obj_t *p, const char *g, lv_color_t c, int size) {
    int vec = g && g[0] == '@';
    lv_obj_t *l = text(p, vec ? "" : g, &font_dunkel_icons_22, c, 0, 0, 0);
    if (vec) disco_vec_icon(l, g, size);
    return l;
}
static int g_row_right = 300;                                   /* where rows end (the track menu keeps its flanks clear) */
/* a 42 px row: an optional glyph, then the text; y is the row's top inside the panel */
static lv_obj_t *row(lv_obj_t *p, int y, int x, const char *gl, const lv_font_t *gf, const char *s, lv_color_t ink,
                     lv_event_cb_t cb, void *ud) {
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_remove_style_all(r);
    lv_obj_set_pos(r, x - 12, y);
    lv_obj_set_size(r, g_row_right - (x - 12), ROW_H);          /* to x 300: clear of the rim on every row */
    lv_obj_set_style_radius(r, 10, 0);
    lv_obj_set_style_bg_color(r, TC(SURFACE_PRESSED), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    if (cb) lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, ud);
    kit_keep(r);
    int tx = 12;
    (void)gf;
    if (gl) {
        lv_obj_t *g = glyph(r, gl, TC(TEXT_SECONDARY), 20);
        if (gl[0] != '@') {
            lv_obj_set_width(g, 26);
            lv_obj_set_style_text_align(g, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_align(g, LV_ALIGN_LEFT_MID, 11, 0);
        } else lv_obj_align(g, LV_ALIGN_LEFT_MID, 14, 0);
        tx = 48;
    }
    lv_obj_t *l = text(r, s, TF(UI_18), ink, tx, 0, lv_obj_get_width(r) - tx - 8);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, tx, 0);
    return r;
}
/* a sheet's title row with a back arrow (stacked sheets) */
static void title_row(lv_obj_t *p, const char *t) {
    lv_obj_t *b = lv_obj_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, 44, 20);
    lv_obj_set_size(b, 48, 48);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
    kit_keep(b);
    lv_obj_t *g = text(b, LV_SYMBOL_LEFT, TF(UI_20), TC(TEXT_PRIMARY), 0, 0, 0);
    lv_obj_center(g);
    lv_obj_add_event_cb(b, scrim_cb, LV_EVENT_CLICKED, NULL);   /* target == current target: closes this sheet */
    lv_obj_t *l = text(p, t, TF(UI_20), TC(TEXT_PRIMARY), 104, 30, 200);
    lv_obj_set_style_text_font(l, TF(HEADER_SM), 0);
}

/* ---- Add to playlist (stacked) ---------------------------------------------------------------------------- */
static char g_song[256];
static void addpl_new_cb(lv_event_t *e) {
    (void)e;
    dunkel_sheet_close_all();
    plpick_song_new(g_song);
}
static void addpl_cb(lv_event_t *e) {
    long pid = (long)(intptr_t)lv_event_get_user_data(e);
    dunkel_sheet_close_all();
    plpick_song_to(g_song, pid);
}
static void addpl_open(void) {
    lv_obj_t *p = sheet_new(76);
    title_row(p, "Add to playlist");
    lv_obj_t *list = lv_obj_create(p);                          /* five rows fit; more scroll, under the title */
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 0, 70);
    lv_obj_set_size(list, 360, 360 - 76 - 70);
    lv_obj_set_style_pad_bottom(list, 40, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    kit_keep(list);
    int y = 0;
    row(list, y, 116, LV_SYMBOL_PLUS, TF(UI_16), "New playlist", TC(ACCENT_PRIMARY), addpl_new_cb, NULL);
    int num = mdb_playlist_num();
    if (num > 64) num = 64;
    char (*names)[MDB_STR] = num > 0 ? malloc((size_t)num * MDB_STR) : NULL;
    long *ids = num > 0 ? malloc((size_t)num * sizeof(long)) : NULL;
    int n = (names && ids) ? mdb_playlists(names, ids, num) : 0;
    for (int i = 0; i < n; i++) {
        y += ROW_H;
        row(list, y, 116 + 32, NULL, NULL, names[i], TC(TEXT_PRIMARY), addpl_cb, (void *)(intptr_t)ids[i]);
    }
    free(names);
    free(ids);
}

void dunkel_test_addpl(void) {
    addpl_open();
}

/* ---- the track menu (A) ------------------------------------------------------------------------------------- */
enum { TM_ADD, TM_ALBUM, TM_ARTIST, TM_LYRICS, TM_INFO };
static void tm_mode_paint(void) {
    int wm = simple_cfg_get_int("work_mode", 0);                /* 0 in order, 1 shuffle, 3 repeat all, 2 repeat one */
    int on[2] = { wm == 1, wm == 2 || wm == 3 };
    for (int k = 0; k < 2; k++) if (g_tm_mode[k]) {
        lv_obj_t *b = g_tm_mode[k];
        lv_color_t c = on[k] ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY);
        lv_obj_set_style_text_color(lv_obj_get_child(b, 0), c, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(b, 1), on[k] ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY), 0);
        if (k == 1) lv_label_set_text(lv_obj_get_child(b, 1), wm == 2 ? "Repeat 1" : "Repeat");
        lv_obj_set_style_bg_color(lv_obj_get_child(b, 2), TC(ACCENT_PRIMARY), 0);
        if (on[k]) lv_obj_remove_flag(lv_obj_get_child(b, 2), LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(lv_obj_get_child(b, 2), LV_OBJ_FLAG_HIDDEN);
    }
}
static void tm_mode_gone(void) {
    g_tm_mode[0] = g_tm_mode[1] = NULL;
}
static void tm_mode_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int wm = simple_cfg_get_int("work_mode", 0);
    int to = k == 0 ? (wm == 1 ? 0 : 1)                            /* Shuffle: on / off */
                    : (wm == 3 ? 2 : wm == 2 ? 0 : 3);          /* Repeat: off -> all -> one -> off */
    ui_np_mode_set(to);
    tm_mode_paint();
    dhome_mode_changed();
}
static void fav_paint(void) {
    if (!g_hdr_fav) return;
    int on = ui_np_fav_state() == 1;
    lv_obj_t *g = lv_obj_get_child(g_hdr_fav, 0);
    lv_label_set_text(g, on ? IC_HEART : IC_HEART_O);
    lv_obj_set_style_text_color(g, on ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), 0);
}
static void fav_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    ui_np_fav_toggle();
    fav_paint();
}
static void tm_cb(lv_event_t *e) {
    int a = (int)(intptr_t)lv_event_get_user_data(e);
    if (a == TM_ADD) {
        addpl_open();
        return;
    }
    dunkel_sheet_close_all();
    track_state_t st;
    switch (a) {
        case TM_ALBUM: ui_np_open_album(); break;
        case TM_ARTIST: ui_np_open_artist(); break;
        case TM_LYRICS: lyrics_open(); break;
        case TM_INFO:
            ipc_get_state(&st);
            songinfo_unpin();
            songinfo_set(&st);
            screen_show(SCR_SONGINFO);
            break;
    }
}
/* PROTOTYPE: three layouts to choose from */
enum { TB_FAV, TB_ADD, TB_SHUF, TB_REP, TB_ALBUM, TB_ARTIST, TB_LYR, TB_INFO, TB_N };
static lv_obj_t *g_tb[TB_N], *g_tbc[TB_N];
static void tb_paint(void) {
    int wm = simple_cfg_get_int("work_mode", 0), fav = ui_np_fav_state() == 1;
    int on[TB_N] = { [TB_FAV] = fav, [TB_SHUF] = wm == 1, [TB_REP] = wm == 2 || wm == 3 };
    for (int k = 0; k < TB_N; k++) if (g_tb[k]) {
        lv_obj_set_style_bg_color(g_tb[k], on[k] ? TC(ACCENT_PRIMARY) : TC(SURFACE_RAISED), 0);
        lv_obj_t *g = lv_obj_get_child(g_tb[k], 0);
        if (k == TB_FAV) lv_label_set_text(g, on[k] ? IC_HEART : IC_HEART_O);
        if (k <= TB_REP) lv_obj_set_style_text_color(g, on[k] ? TC(ON_ACCENT) : TC(TEXT_PRIMARY), 0);
        if (k == TB_REP && g_tbc[k]) lv_label_set_text(g_tbc[k], wm == 2 ? "Repeat 1" : "Repeat");
    }
}
static void tb_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k == TB_FAV) ui_np_fav_toggle();
    else if (k == TB_SHUF || k == TB_REP) {
        int wm = simple_cfg_get_int("work_mode", 0);
        ui_np_mode_set(k == TB_SHUF ? (wm == 1 ? 0 : 1) : (wm == 3 ? 2 : wm == 2 ? 0 : 3));
        dhome_mode_changed();
    }
    tb_paint();
}
static const char *const TBG[TB_N] = { IC_HEART_O, LV_SYMBOL_PLUS, LV_SYMBOL_SHUFFLE, LV_SYMBOL_LOOP, "@vinyl", "@mic", LV_SYMBOL_LIST, LV_SYMBOL_FILE };
static const char *const TBN[TB_N] = { "Favourite", "Playlist", "Shuffle", "Repeat", "Album", "Artist", "Lyrics", "Info" };
/* a filled button; words: beside the glyph (a card), cap: below it */
static void tb_new(lv_obj_t *p, int k, int x, int y, int w, int h, const char *words, const char *cap, int mid) {
    lv_obj_t *b = g_tb[k] = lv_obj_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(b);
    lv_obj_t *g = glyph(b, TBG[k], TC(TEXT_PRIMARY), 22);
    if (words) {
        lv_obj_align(g, LV_ALIGN_LEFT_MID, mid ? 16 : 18, 0);
        lv_obj_t *l = text(b, words, TF(UI_18), TC(TEXT_PRIMARY), 0, 0, w - 52 - 14);
        lv_obj_set_height(l, lv_font_get_line_height(TF(UI_18)));
        lv_obj_align(l, LV_ALIGN_LEFT_MID, mid ? 48 : 52, 0);
    } else lv_obj_center(g);
    if (cap) {
        lv_obj_t *c = g_tbc[k] = text(p, cap, TF(UI_14), TC(TEXT_SECONDARY), 0, 0, 0);
        lv_obj_set_width(c, 84);
        lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_pos(c, x + w / 2 - 42, y + h + 3);
    }
    ui_on(b, k == TB_ADD || k > TB_REP ? tm_cb : tb_cb, LV_EVENT_CLICKED,
          (void *)(intptr_t)(k == TB_ADD ? TM_ADD : k > TB_REP ? TM_ALBUM + k - TB_ALBUM : k), TBN[k], UI_REACHABLE);
}
static lv_obj_t *mid_text(lv_obj_t *p, const char *s, const lv_font_t *f, lv_color_t c, int y, int w) {
    lv_obj_t *l = text(p, s, f, c, 180 - w / 2, y, w);
    lv_obj_set_height(l, lv_font_get_line_height(f));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    return l;
}
static lv_obj_t *tm_art(lv_obj_t *p, int x, int y, int size) {
    lv_obj_t *a = lv_image_create(p);
    const char *th = size > 42 ? ui_current_cover_src() : ui_current_thumb_src();
    if (th) lv_image_set_src(a, th);
    lv_obj_set_pos(a, x, y);
    lv_obj_set_size(a, size, size);
    lv_image_set_inner_align(a, LV_IMAGE_ALIGN_STRETCH);
    lv_obj_set_style_radius(a, size > 42 ? 8 : 6, 0);
    lv_obj_set_style_clip_corner(a, true, 0);
    kit_keep(a);
    return a;
}
static void tm_proto(int v, const track_state_t *st) {
    memset(g_tb, 0, sizeof g_tb);
    memset(g_tbc, 0, sizeof g_tbc);
    const char *title = st->title[0] ? st->title : "Unknown";
    if (v == 1) {                                               /* eight round buttons, two rows */
        int top = 48;
        lv_obj_t *p = sheet_new(top);
        mid_text(p, title, TF(HEADER_SM), TC(TEXT_PRIMARY), 72 - top, 230);
        mid_text(p, st->artist, TF(UI_14), TC(TEXT_SECONDARY), 100 - top, 250);
        for (int k = 0; k < TB_N; k++) tb_new(p, k, 180 - 29 + (2 * (k % 4) - 3) * (k < 4 ? 40 : 35), (k < 4 ? 130 : 226) - top, 58, 58, NULL, TBN[k], 0);
    } else if (v == 2) {                                        /* round the rim, the cover in the middle */
        lv_obj_t *p = sheet_new(0);
        lv_obj_add_flag(lv_obj_get_child(p, 0), LV_OBJ_FLAG_HIDDEN);
        static const int AT[TB_N] = { TB_FAV, TB_ADD, TB_REP, TB_ARTIST, TB_LYR, TB_ALBUM, TB_SHUF, TB_INFO };
        for (int i = 0; i < TB_N; i++) {
            double a = i * 3.14159265 / 4;
            int cx = 180 + (int)lround(sin(a) * 134), cy = 172 - (int)lround(cos(a) * 132);
            tb_new(p, AT[i], cx - 26, cy - 26, 52, 52, NULL, TBN[AT[i]], 0);
        }
        tm_art(p, 180 - 39, 108, 78);
        mid_text(p, title, NAME_FACE, TC(TEXT_PRIMARY), 192, 150);
        mid_text(p, st->artist, TF(UI_14), TC(TEXT_SECONDARY), 216, 150);
    } else {                                                    /* cards that say where they go */
        int top = 40;
        lv_obj_t *p = sheet_new(top);
        int tw = lv_text_get_width(title, (uint32_t)strlen(title), NAME_FACE, 0);
        if (tw > 160) tw = 160;
        int x = 180 - (36 + 10 + tw) / 2;
        tm_art(p, x, 58 - top, 36);
        lv_obj_t *t = text(p, title, NAME_FACE, TC(TEXT_PRIMARY), x + 46, 0, tw + 4);
        lv_obj_set_height(t, lv_font_get_line_height(NAME_FACE));
        lv_obj_set_y(t, 76 - top - lv_font_get_line_height(NAME_FACE) / 2);
        tb_new(p, TB_ADD, 44, 102 - top, 222, 44, "Add to playlist", NULL, 0);
        tb_new(p, TB_FAV, 272, 102 - top, 44, 44, NULL, NULL, 0);
        tb_new(p, TB_ALBUM, 44, 152 - top, 272, 44, st->album[0] ? st->album : "Go to album", NULL, 0);
        tb_new(p, TB_ARTIST, 44, 202 - top, 272, 44, st->artist[0] ? st->artist : "Go to artist", NULL, 0);
        tb_new(p, TB_LYR, 48, 252 - top, 130, 44, "Lyrics", NULL, 1);
        tb_new(p, TB_INFO, 184, 252 - top, 128, 44, "Info", NULL, 1);
        tb_new(p, TB_SHUF, 104, 302 - top, 73, 40, NULL, NULL, 0);
        tb_new(p, TB_REP, 183, 302 - top, 73, 40, NULL, NULL, 0);
    }
    tb_paint();
}
void dunkel_track_menu(void) {
    tm_mode_gone();
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track) {                                        /* nothing playing: browse instead */
        dunkel_nav_sheet();
        return;
    }
    snprintf(g_song, sizeof g_song, "%s", st.path);
    dunkel_sheet_close_all();
    if (getenv("DISCO_TM")) { tm_proto(atoi(getenv("DISCO_TM")), &st); return; }
    lv_obj_t *p = sheet_new(52);
    /* the song: its cover, title and artist, the heart */
    lv_obj_t *art = lv_image_create(p);
    const char *th = ui_current_thumb_src();
    if (th) lv_image_set_src(art, th);
    lv_obj_set_pos(art, 70, 26);
    lv_obj_set_size(art, 42, 42);
    lv_obj_set_style_radius(art, 4, 0);
    lv_obj_set_style_clip_corner(art, true, 0);
    lv_obj_set_style_bg_color(art, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(art, th ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    kit_keep(art);
    lv_obj_t *tl = text(p, st.title[0] ? st.title : "Unknown", NAME_FACE, TC(TEXT_PRIMARY), 124, 26, 150);
    lv_obj_set_height(tl, lv_font_get_line_height(NAME_FACE));   /* one line each, cut with "..." */
    lv_obj_t *al = text(p, st.artist, TF(UI_14), TC(TEXT_SECONDARY), 124, 50, 150);
    lv_obj_set_height(al, lv_font_get_line_height(TF(UI_14)));
    g_hdr_fav = lv_obj_create(p);
    lv_obj_remove_style_all(g_hdr_fav);
    lv_obj_set_pos(g_hdr_fav, 280, 22);
    lv_obj_set_size(g_hdr_fav, 48, 48);
    lv_obj_add_flag(g_hdr_fav, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(g_hdr_fav, 150, LV_STATE_PRESSED);
    kit_keep(g_hdr_fav);
    lv_obj_center(glyph(g_hdr_fav, IC_HEART_O, TC(TEXT_PRIMARY), 22));
    ui_on(g_hdr_fav, fav_cb, LV_EVENT_CLICKED, NULL, "npmenu.fav", UI_REACHABLE);
    fav_paint();
    rule(p, 80);
    static const char *const N[5] = { "Add to playlist", "Go to album", "Go to artist", "Lyrics", "Song info" };
    static const char *const G[5] = { LV_SYMBOL_PLUS, "@vinyl", "@mic", LV_SYMBOL_LIST, LV_SYMBOL_FILE };
    static const char *const A[5] = { "npmenu.addpl", "npmenu.album", "npmenu.artist", "npmenu.lyrics", "npmenu.info" };
    g_row_right = 266;                                          /* the list between Shuffle (left) and Repeat (right) */
    for (int k = 0; k < 5; k++) {
        lv_obj_t *r = row(p, 86 + k * ROW_H, ROW_X + 4, G[k], NULL, N[k], TC(TEXT_PRIMARY), NULL, NULL);
        ui_on(r, tm_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, A[k], UI_REACHABLE);
    }
    g_row_right = 300;
    for (int k = 0; k < 2; k++) {                               /* play mode, beside the list: shuffle left, repeat right */
        lv_obj_t *b = g_tm_mode[k] = lv_obj_create(p);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 56, 72);
        lv_obj_set_pos(b, k ? 270 : 30, 86 + 2 * ROW_H + ROW_H / 2 - 36);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        kit_keep(b);
        lv_obj_t *g = glyph(b, k ? LV_SYMBOL_LOOP : LV_SYMBOL_SHUFFLE, TC(TEXT_PRIMARY), 22);
        lv_obj_align(g, LV_ALIGN_TOP_MID, 0, 10);
        lv_obj_t *c = text(b, k ? "Repeat" : "Shuffle", TF(UI_12), TC(TEXT_SECONDARY), 0, 0, 0);
        lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 40);
        lv_obj_t *d = lv_obj_create(b);                         /* on: the accent, and a dot */
        lv_obj_remove_style_all(d);
        lv_obj_set_size(d, 4, 4);
        lv_obj_align(d, LV_ALIGN_TOP_MID, 0, 60);
        lv_obj_set_style_radius(d, 2, 0);
        lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
        lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
        kit_keep(d);
        ui_on(b, tm_mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, k ? "npmenu.repeat" : "npmenu.shuffle", UI_REACHABLE);
    }
    tm_mode_paint();
}

/* ---- the menu: everything Zune's main menu has, as a grid that fits without scrolling ------------------------- */
static void go_music(void) { screen_show(SCR_LIBRARY); }
static void go_search(void) { screen_show(SCR_SEARCH); }
static void go_shuffle(void) { disco_nav_action_run(DISCO_NAV_SHUFFLE); }
static void go_eq(void) { screen_show(SCR_EQ); }
static void go_ma(void) { screen_show(SCR_MA); }
static void go_apps(void) { apps_reload(); screen_show(SCR_APPS); }
static void go_settings(void) { screen_show(SCR_SETTINGS); }
typedef struct {
    const char *name, *glyph, *action;
    void (*open)(void);
} dk_item_t;
static const dk_item_t MENU[] = {
    { "Library",   LV_SYMBOL_AUDIO,     "dunkel.menu.music",    go_music },
    { "Queue",     LV_SYMBOL_LIST,      "dunkel.menu.queue",    queue_open },
    { "Search",    "\xEF\x80\x82",   "dunkel.menu.search",   go_search },
    { "Shuffle Songs", LV_SYMBOL_SHUFFLE, "dunkel.menu.shuffle", go_shuffle },
    { "Equalizer", "\xEF\x87\x9E",   "dunkel.menu.eq",       go_eq },
    { "Modes",     LV_SYMBOL_USB,       "dunkel.menu.modes",    modes_open },
    { "Sendspin",  "\xEF\x83\x82",   "dunkel.menu.sendspin", go_ma },
    { "Bluetooth", LV_SYMBOL_BLUETOOTH, "dunkel.menu.bt",       bt_open },
    { "Wi-Fi",     LV_SYMBOL_WIFI,      "dunkel.menu.wifi",     wifi_open },
    { "Weather",   "\xEF\x86\x85",   "dunkel.menu.weather",  weather_app_open },
    { "Shortcuts", "\xEF\x80\x89",   "dunkel.menu.apps",     go_apps },
    { "Apps",      "@apps",             "dunkel.menu.appshelf", appshelf_open },
    { "Settings",  LV_SYMBOL_SETTINGS,  "dunkel.menu.settings", go_settings },
};
#define NMENU ((int)(sizeof MENU / sizeof MENU[0]))
static void menu_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    dunkel_sheet_close_all();
    MENU[i].open();
}
static void menu_np_cb(lv_event_t *e) {
    (void)e;
    dunkel_sheet_close_all();
    if (screen_current() != SCR_HOME) screen_show(SCR_HOME);   /* Dunkel's Home is Now Playing */
}
/* Zune's status line: the time, the battery, the temperature (its weather glyph left off: text only here) */
static void menu_status_text(char *b, size_t bn) {
    char t[24], wx[96];
    int batt, chg;
    home_status_now(t, sizeof t, &batt, &chg, wx, sizeof wx);
    const char *w = wx;
    while (*w && ((unsigned char)*w >= 0x80 || *w == ' ')) {       /* skip a leading icon glyph */
        if ((unsigned char)*w >= 0xF0) w += 4; else if ((unsigned char)*w >= 0xE0) w += 3;
        else if ((unsigned char)*w >= 0xC0) w += 2; else w++;
    }
    int n = snprintf(b, bn, "%s", t);
    if (batt >= 0 && n < (int)bn) n += snprintf(b + n, bn - n, "%s%d%%%s", n ? "  \xC2\xB7  " : "", batt, chg ? "+" : "");
    if (*w && n < (int)bn) snprintf(b + n, bn - n, "%s%s", n ? "  \xC2\xB7  " : "", w);
}
static lv_obj_t *menu_status(lv_obj_t *p, int y) {
    char b[160];
    menu_status_text(b, sizeof b);
    lv_obj_t *l = text(p, b, TF(UI_14), TC(TEXT_SECONDARY), 0, 0, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
static void menu_song(char *b, size_t n, int both) {
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || !st.title[0]) snprintf(b, n, "Nothing playing");
    else if (both && st.artist[0]) snprintf(b, n, "%.120s \xC2\xB7 %.120s", st.title, st.artist);
    else snprintf(b, n, "%s", st.title);
}
/* a plain tappable area (no fill until pressed) */
static lv_obj_t *menu_hit(lv_obj_t *p, int x, int y, int w, int h) {
    lv_obj_t *b = lv_obj_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(b);
    return b;
}
static void menu_np_hit(lv_obj_t *b) {
    ui_on(b, menu_np_cb, LV_EVENT_CLICKED, NULL, "dunkel.menu.nowplaying", UI_DECORATIVE);
}
/* the menu: one scrolling column of 56 px rows: the glyph in a fixed slot, the name, a live line where there is one */
static lv_obj_t *g_menu_list;
static lv_obj_t *list_row(lv_obj_t *l, int y, const char *glyph, lv_color_t gc, const char *name, const char *sub) {
    lv_obj_t *b = menu_hit(l, 48, y, 264, 56);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_t *g = text(b, glyph, &font_dunkel_icons_22, gc, 0, 0, 0);
    lv_obj_set_width(g, 28);
    lv_obj_set_style_text_align(g, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g, LV_ALIGN_LEFT_MID, 12, 0);
    if (glyph[0] == '@') {
        disco_vec_icon(g, glyph, 22);
        lv_obj_align(g, LV_ALIGN_LEFT_MID, 15, 0);                 /* centred in the same 28 px slot */
    }
    lv_obj_t *n = text(b, name, TF(UI_20), TC(TEXT_PRIMARY), 0, 0, 0);
    if (sub && sub[0]) {
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, 56, 6);
        lv_obj_t *c = text(b, sub, TF(UI_14), TC(TEXT_SECONDARY), 56, 31, 196);
        lv_obj_set_height(c, lv_font_get_line_height(TF(UI_14)));
    } else lv_obj_align(n, LV_ALIGN_LEFT_MID, 56, 0);
    return b;
}
static void menu_list(void) {
    int blink = th_blink(), top = blink ? 104 : 26, head = blink ? 4 : 46;    /* Blink: the eyes are above, looking at the rows */
    lv_obj_t *p = sheet_new(top);
    if (!blink) menu_status(p, 20);
    lv_obj_t *l = g_menu_list = lv_obj_create(p);
    lv_obj_remove_style_all(l);
    lv_obj_set_pos(l, 0, head);
    lv_obj_set_size(l, 360, 360 - top - head);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(l);
    char song[300];
    menu_song(song, sizeof song, 1);
    char wx[96], t[24];
    int batt, chg;
    home_status_now(t, sizeof t, &batt, &chg, wx, sizeof wx);
    const char *w = wx;
    while (*w && ((unsigned char)*w >= 0x80 || *w == ' ')) {
        if ((unsigned char)*w >= 0xF0) w += 4; else if ((unsigned char)*w >= 0xE0) w += 3;
        else if ((unsigned char)*w >= 0xC0) w += 2; else w++;
    }
    int y = 0;
    lv_obj_t *np = list_row(l, y, LV_SYMBOL_PLAY, TC(ACCENT_PRIMARY), "Now Playing", song);
    if (blink) {                                                      /* the song sits on the tongue */
        lv_obj_set_style_radius(np, 27, 0);
        lv_obj_set_style_bg_color(np, TC(ACCENT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(np, LV_OPA_COVER, 0);
        for (uint32_t i = 0; i < lv_obj_get_child_count(np); i++) lv_obj_set_style_text_color(lv_obj_get_child(np, (int32_t)i), TC(ON_ACCENT), 0);
    }
    menu_np_hit(np);
    y += 58;
    for (int i = 0; i < NMENU; i++, y += 58) {
        lv_obj_t *b = list_row(l, y, MENU[i].glyph, TC(TEXT_PRIMARY), MENU[i].name, MENU[i].open == weather_app_open ? w : NULL);
        ui_on(b, menu_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, MENU[i].action, UI_DECORATIVE);
    }
    lv_obj_t *pad = lv_obj_create(l);                                 /* room to lift the last row clear of the round foot */
    lv_obj_remove_style_all(pad);
    lv_obj_set_pos(pad, 0, y);
    lv_obj_set_size(pad, 1, 60);
    kit_keep(pad);
    for (int k = blink; k < 2; k++) {                                 /* soft edges: rows fade in and out, so it reads as scrolling */
        lv_obj_t *f = lv_obj_create(p);
        lv_obj_remove_style_all(f);
        lv_obj_set_size(f, 360, k ? 44 : 14);
        lv_obj_set_pos(f, 0, k ? 360 - top - 44 : 46);
        lv_obj_set_style_bg_color(f, TC(SURFACE), 0);
        lv_obj_set_style_bg_grad_color(f, TC(SURFACE), 0);
        lv_obj_set_style_bg_grad_dir(f, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_opa(f, k ? 0 : 255, 0);
        lv_obj_set_style_bg_grad_opa(f, k ? 255 : 0, 0);
        lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
        lv_obj_clear_flag(f, LV_OBJ_FLAG_CLICKABLE);
        kit_keep(f);
    }
}
void dunkel_test_menu_scroll(int px) {
    if (g_menu_list) lv_obj_scroll_to_y(g_menu_list, px, LV_ANIM_OFF);
}

void dunkel_nav_sheet(void) {
    dunkel_sheet_close_all();
    g_menu_list = NULL;
    menu_list();
}

/* ---- a library item's actions (long press on a song, album, artist, folder...) ---------------------------------
 * Up to five as rows under the item's name; more as a grid of four across, so nothing scrolls */
static void (*g_act_cb)(int);
static void act_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    void (*cb)(int) = g_act_cb;
    dunkel_sheet_close_all();
    if (cb) cb(i);
}
void dunkel_action_sheet(const char *title, const char *sub, const void *cover, const char *const *names,
                         const char *const *glyphs, const int *accent, int n, void (*cb)(int)) {
    if (n > 12) n = 12;
    dunkel_sheet_close_all();
    g_act_cb = cb;
    int grid = n > 5, rows = grid ? (n + 3) / 4 : n;
    int top;
    if (grid) {   /* as low as it can sit with every cell's icon and name inside the round glass (a 180 px radius) */
        for (top = 150; top > 0; top--) {
            int ok = 1;
            for (int r = 0; r < rows && ok; r++) {
                int inrow = r < n / 4 ? 4 : n % 4 ? n % 4 : 4, half = inrow * 76 / 2 - 6;
                for (int e = 0; e < 2 && ok; e++) {
                    int y = top + 88 + r * 66 + (e ? 58 : 8), dy = y - 180;
                    ok = dy * dy + half * half <= 176 * 176;
                }
            }
            if (ok) break;
        }
    } else {
        top = 360 - 36 - 86 - rows * ROW_H;
        if (top > 150) top = 150;
    }
    if (top < 16) top = 16;
    lv_obj_t *p = sheet_new(top);
    int tx = 70;
    if (cover) {
        lv_obj_t *art = lv_image_create(p);
        lv_obj_set_size(art, 42, 42);
        lv_image_set_inner_align(art, LV_IMAGE_ALIGN_STRETCH);
        lv_image_set_src(art, cover);
        lv_obj_set_pos(art, 70, 26);
        lv_obj_set_style_radius(art, 4, 0);
        lv_obj_set_style_clip_corner(art, true, 0);
        kit_keep(art);
        tx = 124;
    }
    lv_obj_t *t = text(p, title && title[0] ? title : "Unknown", NAME_FACE, TC(TEXT_PRIMARY), tx, sub && sub[0] ? 26 : 36, 290 - tx);
    lv_obj_set_height(t, lv_font_get_line_height(NAME_FACE));
    if (sub && sub[0]) {
        lv_obj_t *l = text(p, sub, TF(UI_14), TC(TEXT_SECONDARY), tx, 50, 290 - tx);
        lv_obj_set_height(l, lv_font_get_line_height(TF(UI_14)));
    }
    rule(p, 80);
    for (int i = 0; i < n; i++) {
        lv_color_t ink = accent && accent[i] ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY);
        if (!grid) {
            lv_obj_t *r = row(p, 86 + i * ROW_H, ROW_X, glyphs[i], TF(UI_16), names[i], ink, NULL, NULL);
            if (accent && accent[i]) lv_obj_set_style_text_color(lv_obj_get_child(r, 0), TC(ACCENT_PRIMARY), 0);
            ui_on(r, act_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "dunkel.act", UI_DECORATIVE);
            continue;
        }
        int r = i / 4, c = i % 4, inrow = r < n / 4 ? 4 : n % 4;
        int cw = 76, x = 180 - inrow * cw / 2 + c * cw, y = 88 + r * 66;
        lv_obj_t *b = lv_obj_create(p);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, cw, 64);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        kit_keep(b);
        lv_obj_t *g = glyph(b, glyphs[i], accent && accent[i] ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), 22);
        lv_obj_align(g, LV_ALIGN_TOP_MID, 0, 10);
        lv_obj_t *l = text(b, names[i], TF(UI_14), accent && accent[i] ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY), 0, 0, 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 40);
        ui_on(b, act_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "dunkel.act", UI_DECORATIVE);
    }
}

/* ---- play mode + where to browse (from Next up) --------------------------------------------------------------- */
static lv_obj_t *g_mode_seg[3], *g_mode_dot[3];
static void mode_paint(void) {
    int wm = simple_cfg_get_int("work_mode", 0);
    int on = wm == 1 ? 1 : (wm == 2 || wm == 3) ? 2 : 0;
    for (int k = 0; k < 3; k++) if (g_mode_seg[k]) {
        lv_obj_t *l = lv_obj_get_child(g_mode_seg[k], 0);
        if (k == 2) lv_label_set_text(l, wm == 2 ? "Repeat 1" : "Repeat");
        lv_obj_set_style_text_color(l, k == on ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), 0);
        if (k == on) lv_obj_remove_flag(g_mode_dot[k], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_mode_dot[k], LV_OBJ_FLAG_HIDDEN);
    }
}
static void mode_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    int wm = simple_cfg_get_int("work_mode", 0);
    int to = k == 0 ? 0 : k == 1 ? 1 : (wm == 3 ? 2 : 3);       /* Repeat again: repeat one */
    ui_np_mode_set(to);
    mode_paint();
    dhome_mode_changed();
}
static void src_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    dunkel_sheet_close_all();
    switch (k) {
        case 0: screen_show(SCR_LIBRARY); break;
        case 1: library_open_pivot(1); break;
        case 2: library_open_pivot(2); break;
        case 3: library_open_pivot(0); break;
        case 4: folderbrowser_open(); break;
    }
}
void dunkel_mode_sheet(void) {
    lv_obj_t *p = sheet_new(40);
    lv_obj_t *c = text(p, "PLAY MODE", TF(UI_12), TC(TEXT_SECONDARY), 0, 24, 0);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 24);
    static const char *const M[3] = { "In order", "Shuffle", "Repeat" };
    static const char *const MA[3] = { "dunkel.mode.order", "dunkel.mode.shuffle", "dunkel.mode.repeat" };
    for (int k = 0; k < 3; k++) {
        lv_obj_t *b = lv_obj_create(p);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 84, 48);
        lv_obj_set_pos(b, 180 - 126 + k * 84, 42);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_opa(b, 150, LV_STATE_PRESSED);
        kit_keep(b);
        lv_obj_t *l = text(b, M[k], TF(UI_18), TC(TEXT_PRIMARY), 0, 0, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, -4);
        g_mode_dot[k] = lv_obj_create(b);
        lv_obj_remove_style_all(g_mode_dot[k]);
        lv_obj_set_size(g_mode_dot[k], 5, 5);
        lv_obj_align(g_mode_dot[k], LV_ALIGN_CENTER, 0, 14);
        lv_obj_set_style_radius(g_mode_dot[k], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(g_mode_dot[k], TC(ACCENT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(g_mode_dot[k], LV_OPA_COVER, 0);
        kit_keep(g_mode_dot[k]);
        g_mode_seg[k] = b;
        ui_on(b, mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, MA[k], UI_DECORATIVE);
    }
    mode_paint();
    rule(p, 96);
    c = text(p, "BROWSE", TF(UI_12), TC(TEXT_SECONDARY), 0, 106, 0);
    lv_obj_align(c, LV_ALIGN_TOP_MID, 0, 106);
    static const char *const S[5] = { "Library", "Albums", "Artists", "Songs", "Folders" };
    for (int k = 0; k < 5; k++) {
        char act[32];
        snprintf(act, sizeof act, "dunkel.browse.%d", k);
        lv_obj_t *r = row(p, 124 + k * 38, ROW_X + 4, NULL, NULL, S[k], TC(TEXT_PRIMARY), NULL, NULL);
        lv_obj_set_height(r, 38);
        ui_on(r, src_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, act, UI_DECORATIVE);
    }
}
void dunkel_next_up_open(void) {
    dunkel_sheet_close_all();
    upnext_open();
}

/* ---- the list position: no dots, a slim grey pill that moves straight up and down by the right rim while the list moves and fades soon after
 * (the fast-scroll handle of streaming apps, reduced to a hint). parts[0] is the pill; the rest stay hidden. */
static void thumb_opa_cb(void *o, int32_t v) {
    lv_obj_set_style_opa(o, (lv_opa_t)v, 0);
}
void dunkel_scroll_thumb(lv_obj_t **parts, int count, int position, int total) {
    if (count < 1 || !parts[0]) return;
    if (th_tide()) {                                                    /* the water level says where the list is */
        for (int i = 0; i < count; i++) if (parts[i] && !lv_obj_has_flag(parts[i], LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(parts[i], LV_OBJ_FLAG_HIDDEN);
        own_theme()->list(lv_obj_get_parent(parts[0]), position, total);
        return;
    }
    for (int i = 1; i < count; i++) if (parts[i] && !lv_obj_has_flag(parts[i], LV_OBJ_FLAG_HIDDEN)) lv_obj_add_flag(parts[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *t = parts[0];
    intptr_t key = (intptr_t)position + 1;
    intptr_t last = (intptr_t)lv_obj_get_user_data(t);
    lv_obj_set_user_data(t, (void *)key);
    if (total <= 24 || !last || last == key) {   /* fits on one screen, or the list was only (re)built: nothing to show */
        if (total <= 24 || !last) lv_obj_add_flag(t, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (position < 0) position = 0;
    if (position > total) position = total;
    enum { TOP = 100, TRAVEL = 120, H = 40, W = 5, X = 330 };          /* a straight vertical track inside the rim */
    int y = TOP + (int)((long long)position * TRAVEL / total);
    kit_keep(t);
    lv_obj_set_style_radius(t, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(t, th_blink() ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY), 0);
    lv_obj_set_size(t, W, H);
    lv_obj_set_pos(t, X, y);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(t);
    lv_anim_delete(t, thumb_opa_cb);
    lv_obj_set_style_opa(t, 200, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, t);
    lv_anim_set_exec_cb(&a, thumb_opa_cb);
    lv_anim_set_values(&a, 200, 0);
    lv_anim_set_delay(&a, 900);
    lv_anim_set_duration(&a, 350);
    lv_anim_start(&a);
}
