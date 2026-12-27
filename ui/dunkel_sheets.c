/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Dunkel's sheets: menus rise from the bottom over Now Playing, and a sub-menu stacks on top of the menu it came
 * from (a little lower, so the one below still shows its title). A tap outside, a swipe down or the back swipe
 * closes the top one. Rows are 42 px and the lists are short enough to need no scrolling on the round glass.
 *
 *   track menu   the playing song: Add to playlist (a stacked sheet), Go to album / artist, Lyrics, Song info
 *   browse       swipe up on Now Playing: the Disco menu's sections (Library, Search, Settings, ...)
 *   browse music from Up Next: Songs, Albums, Artists, Playlists, Folders, Library
 * Also here: the bar at the foot of Up Next (Shuffle, Browse, Repeat). */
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
#include "peek.h"
#include "ring.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

LV_FONT_DECLARE(font_dunkel_semibold_18)
#define NAME_FACE (own_theme() ? TF(QS_BOLD_18) : ui_face_cjk(&font_dunkel_semibold_18, 18))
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
    int own = own_theme() && !th_peek();                        /* Peek's sheets look like Dunkel's */
    /* the dimming matches the scrims below: 200 and 150 of 255 */
    int moved = !screen_get_anim() || fbpan_glide(FBPAN_SHEET_UP, own_theme() ? own_theme()->sheet_edge(top) : top, own ? 256 : g_n ? 106 : 56, 140);
    lv_obj_t *s = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s);
    lv_obj_set_size(s, 360, 360);
    lv_obj_set_style_bg_color(s, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(s, own ? 0 : g_n ? 150 : 200, 0);   /* Tide, Blink: what is above the sheet stays clear. the first dims Music; a stacked one, the sheet below */
    lv_obj_add_flag(s, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s, scrim_cb, LV_EVENT_CLICKED, NULL);
    kit_bare(s);                                                /* styled here: no kit pass, not even a forced one */
    lv_obj_t *p = lv_obj_create(s);
    lv_obj_remove_style_all(p);
    lv_obj_set_pos(p, 0, top);
    lv_obj_set_size(p, 360, 360 - top + 40);                    /* past the bottom: only the top corners round */
    lv_obj_set_style_radius(p, own ? 0 : 28, 0);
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
    const lv_font_t *f = TF(UI_18);                             /* one line: a wide word takes a smaller face, then "..." */
    int room = g_row_right - (x - 12) - tx - 8;
    if (lv_text_get_width(s, (uint32_t)strlen(s), f, 0) > room) f = TF(UI_16);
    if (lv_text_get_width(s, (uint32_t)strlen(s), f, 0) > room) f = TF(UI_14);
    lv_obj_t *l = text(r, s, f, ink, tx, 0, room);
    lv_obj_set_height(l, lv_font_get_line_height(f));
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
static char g_song[TRACK_PATH];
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
#define TM_TOP 40                                               /* with a sixth row: TM_TOP_MOOD, the rows a little closer; a seventh scrolls */
#define TM_TOP_MOOD 22
enum { TM_MIX, TM_ADD, TM_MOOD, TM_ALBUM, TM_ARTIST, TM_LYRICS, TM_INFO };
static void pair_paint(lv_obj_t **pair) {                       /* Shuffle, Repeat: on = the accent and a dot */
    int wm = simple_cfg_get_int("work_mode", 0);                /* 0 in order, 1 shuffle, 3 repeat all, 2 repeat one */
    int on[2] = { wm == 1, wm == 2 || wm == 3 };
    for (int k = 0; k < 2; k++) if (pair[k]) {
        lv_obj_t *b = pair[k];
        lv_color_t c = on[k] ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY);
        lv_obj_set_style_text_color(lv_obj_get_child(b, 0), c, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(b, 1), on[k] ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY), 0);
        if (k == 1) lv_label_set_text(lv_obj_get_child(b, 1), wm == 2 ? "Repeat 1" : "Repeat");
        lv_obj_set_style_bg_color(lv_obj_get_child(b, 2), TC(ACCENT_PRIMARY), 0);
        if (on[k]) lv_obj_remove_flag(lv_obj_get_child(b, 2), LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(lv_obj_get_child(b, 2), LV_OBJ_FLAG_HIDDEN);
    }
}
static void pair_tap(int k) {
    int wm = simple_cfg_get_int("work_mode", 0);
    int to = k == 0 ? (wm == 1 ? 0 : 1)                            /* Shuffle: on / off */
                    : (wm == 3 ? 2 : wm == 2 ? 0 : 3);          /* Repeat: off -> all -> one -> off */
    ui_np_mode_set(to);
    dhome_mode_changed();
}
static void tm_mode_gone(void) {
    g_tm_mode[0] = g_tm_mode[1] = NULL;
}
static void tm_mode_cb(lv_event_t *e) {
    pair_tap((int)(intptr_t)lv_event_get_user_data(e));
    pair_paint(g_tm_mode);
}
/* an icon over its name, no fill until pressed; the dot is hidden until pair_paint */
static lv_obj_t *icon_cell(lv_obj_t *p, int x, int y, int w, int h, const char *gl, const char *name, const lv_font_t *f, int name_y, int dot_y) {
    lv_obj_t *b = lv_obj_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(b);
    lv_obj_align(glyph(b, gl, TC(TEXT_PRIMARY), 22), LV_ALIGN_TOP_MID, 0, name_y - 30);
    lv_obj_align(text(b, name, f, TC(TEXT_SECONDARY), 0, 0, 0), LV_ALIGN_TOP_MID, 0, name_y);
    if (!dot_y) return b;
    lv_obj_t *d = lv_obj_create(b);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, 4, 4);
    lv_obj_align(d, LV_ALIGN_TOP_MID, 0, dot_y);
    lv_obj_set_style_radius(d, 2, 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(d);
    return b;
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
        case TM_MIX: instant_mix(); break;
        case TM_MOOD: ipc_get_state(&st); sphere_ui_tag(0, st.path, st.title); break;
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
    int mix = instant_mix_shown(), mood = sphere_ui_enabled(), rows = 5 + mix + mood, top = rows > 5 ? TM_TOP_MOOD : TM_TOP;
    lv_obj_t *p = sheet_new(top);
    /* the song: its cover, title and artist, the heart */
    lv_obj_t *art = lv_image_create(p);
    const char *th = ui_current_thumb_src();
    if (th) lv_image_set_src(art, th);
    lv_obj_set_pos(art, 60, 26);
    lv_obj_set_size(art, 42, 42);
    lv_obj_set_style_radius(art, 4, 0);
    lv_obj_set_style_clip_corner(art, true, 0);
    lv_obj_set_style_bg_color(art, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(art, th ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    kit_keep(art);
    lv_obj_t *tl = text(p, st.title[0] ? st.title : "Unknown", NAME_FACE, TC(TEXT_PRIMARY), 114, 26, 164);
    lv_obj_set_height(tl, lv_font_get_line_height(NAME_FACE));   /* one line each, cut with "..." */
    lv_obj_t *al = text(p, st.artist, TF(UI_14), TC(TEXT_SECONDARY), 114, 50, 164);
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
    static const char *const N[7] = { "Mix", "Add to playlist", "Mood", "Go to album", "Go to artist", "Lyrics", "Song info" };
    static const char *const G[7] = { "@mix", LV_SYMBOL_PLUS, "@sphere", "@vinyl", "@mic", LV_SYMBOL_LIST, LV_SYMBOL_FILE };
    static const char *const A[7] = { "npmenu.mix", "npmenu.addpl", "npmenu.mood", "npmenu.album", "npmenu.artist", "npmenu.lyrics", "npmenu.info" };
    lv_obj_t *list = lv_obj_create(p);                          /* the rows, between Shuffle (left) and Repeat (right) */
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 66, 82);
    lv_obj_set_size(list, 228, 360 - top - 82);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    if (rows > 6) lv_obj_set_style_pad_bottom(list, 40, 0);     /* the last row comes up to where the glass is wide */
    else lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(list);
    g_row_right = 224;
    for (int k = 0, y = 4; k < 7; k++) {
        if ((k == TM_MOOD && !mood) || (k == TM_MIX && !mix)) continue;
        const char *name = N[k];
        char named[40];
        lv_color_t ink = TC(TEXT_PRIMARY);
        float mx, my;
        if (k == TM_MOOD && sphere_ui_song_spot(st.path, NULL, NULL, &mx, &my)) {   /* the mood it has, in its colour */
            snprintf(named, sizeof named, "Mood: %s", sphere_ui_mood_name(mx, my));
            name = named;
            ink = sphere_ui_mood_ink(mx, my, TC(SURFACE));
        }
        lv_obj_t *r = row(list, y, 16, G[k], NULL, name, ink, NULL, NULL);
        if (rows == 6) lv_obj_set_height(r, 39);
        y += rows == 6 ? 39 : ROW_H;
        ui_on(r, tm_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, A[k], UI_REACHABLE);
    }
    g_row_right = 300;
    for (int k = 0; k < 2; k++) {                               /* play mode, beside the list: shuffle left, repeat right */
        lv_obj_t *b = g_tm_mode[k] = icon_cell(p, k ? 294 : 0, 180 - top - 34, 66, 72,   /* where the glass is widest */
                                               k ? LV_SYMBOL_LOOP : LV_SYMBOL_SHUFFLE, k ? "Repeat" : "Shuffle", TF(UI_12), 40, 60);
        ui_on(b, tm_mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, k ? "npmenu.repeat" : "npmenu.shuffle", UI_REACHABLE);
    }
    pair_paint(g_tm_mode);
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
    { "Queue",     LV_SYMBOL_LIST,      "dunkel.menu.queue",    queue_open },
    { "Library",   LV_SYMBOL_AUDIO,     "dunkel.menu.music",    go_music },
    { "Search",    "\xEF\x80\x82",   "dunkel.menu.search",   go_search },
    { "Shuffle Songs", LV_SYMBOL_SHUFFLE, "dunkel.menu.shuffle", go_shuffle },
    { "Equalizer", "\xEF\x87\x9E",   "dunkel.menu.eq",       go_eq },
    { "Modes",     LV_SYMBOL_USB,       "dunkel.menu.modes",    modes_open },
    { "Sendspin",  "@sendspin", "dunkel.menu.sendspin", go_ma },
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
    int peek = th_peek(), tx = peek ? 66 : 56;
    lv_obj_t *cover = peek ? peek_strip(l, -12, y + 3, 116, 50) : NULL;    /* Peek: the cover beside the row, the glyph on it */
    lv_obj_t *b = menu_hit(l, 48, y, 264, 56);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    if (cover) {
        lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, LV_STATE_PRESSED);
        lv_obj_t *disc = lv_obj_create(b);
        lv_obj_remove_style_all(disc);
        lv_obj_set_size(disc, 40, 40);
        lv_obj_align(disc, LV_ALIGN_LEFT_MID, 6, 0);
        lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(disc, TC(SURFACE), 0);
        lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
        lv_obj_remove_flag(disc, LV_OBJ_FLAG_CLICKABLE);
        kit_keep(disc);
    }
    lv_obj_t *g = text(b, glyph, &font_dunkel_icons_22, gc, 0, 0, 0);
    lv_obj_set_width(g, 28);
    lv_obj_set_style_text_align(g, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g, LV_ALIGN_LEFT_MID, 12, 0);
    if (glyph[0] == '@') {
        disco_vec_icon(g, glyph, 22);
        lv_obj_align(g, LV_ALIGN_LEFT_MID, 15, 0);                 /* centred in the same 28 px slot */
    }
    lv_obj_t *n = text(b, name, TF(USER_20), TC(TEXT_PRIMARY), 0, 0, 0);
    if (sub && sub[0]) {
        lv_obj_align(n, LV_ALIGN_TOP_LEFT, tx, 6);
        lv_obj_t *c = text(b, sub, TF(UI_14), TC(TEXT_SECONDARY), tx, 31, 252 - tx);
        lv_obj_set_height(c, lv_font_get_line_height(TF(UI_14)));
    } else lv_obj_align(n, LV_ALIGN_LEFT_MID, tx, 0);
    return b;
}
static void menu_list(void) {
    int blink = th_blink(), ring = th_ring(), top = blink ? 104 : ring ? 0 : 26, head = blink ? 4 : ring ? 0 : 46;    /* Blink: the eyes are above, looking at the rows */
    lv_obj_t *p = sheet_new(top);
    lv_obj_t *status = blink ? NULL : menu_status(p, ring ? 14 : 20);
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
    if (th_ring()) {
        menu_np_hit(ring_menu_row(l, 0, LV_SYMBOL_PLAY, &font_dunkel_icons_22, "Now Playing", song));
        for (int i = 0; i < NMENU; i++)
            ui_on(ring_menu_row(l, i + 1, MENU[i].glyph, &font_dunkel_icons_22, MENU[i].name, MENU[i].open == weather_app_open ? w : NULL),
                  menu_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, MENU[i].action, UI_DECORATIVE);
        ring_menu_done(l, NMENU + 1);
        ring_veil(p, 0, 34, 1);
        ring_veil(p, 360 - top - 40, 40, 0);
        lv_obj_move_foreground(status);
        return;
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

/* ---- Up Next: the bar at its foot, and where to browse from ---------------------------------------------------- */
static void src_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    dunkel_sheet_close_all();
    switch (k) {
        case 0: library_open_pivot(0); break;
        case 1: library_open_pivot(1); break;
        case 2: library_open_pivot(2); break;
        case 3: library_open_playlists(); break;
        case 4: folderbrowser_open(); break;
        case 5: library_open_overview(); break;
    }
}
void dunkel_browse_sheet(void) {
    static const char *const N[6] = { "Songs", "Albums", "Artists", "Playlists", "Folders", "Library" };
    static const char *const G[6] = { LV_SYMBOL_AUDIO, "@vinyl", "@mic", LV_SYMBOL_LIST, LV_SYMBOL_DIRECTORY, "\xEF\x80\x89" };
    static const char *const A[6] = { "dunkel.browse.songs", "dunkel.browse.albums", "dunkel.browse.artists",
                                      "dunkel.browse.playlists", "dunkel.browse.folders", "dunkel.browse.library" };
    lv_obj_t *p = sheet_new(112);
    lv_obj_align(text(p, "Browse", NAME_FACE, TC(TEXT_PRIMARY), 0, 0, 0), LV_ALIGN_TOP_MID, 0, 24);
    for (int k = 0; k < 6; k++) {
        lv_obj_t *b = icon_cell(p, 180 - 138 + k % 3 * 92, 54 + k / 3 * 74, 92, 72, G[k], N[k], TF(UI_16), 42, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(b, 1), TC(TEXT_PRIMARY), 0);
        ui_on(b, src_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k, A[k], UI_DECORATIVE);
    }
}
static lv_obj_t *g_un_mode[2];
static void un_mode_cb(lv_event_t *e) {
    pair_tap((int)(intptr_t)lv_event_get_user_data(e));
    pair_paint(g_un_mode);
    upnext_mode_changed();
}
static void un_browse_cb(lv_event_t *e) {
    (void)e;
    dunkel_browse_sheet();
}
void dunkel_next_up_bar(lv_obj_t *root) {
    lv_obj_t *bar = lv_obj_create(root);
    lv_obj_remove_style_all(bar);
    lv_obj_set_pos(bar, 0, UN_BAR_Y);
    lv_obj_set_size(bar, 360, 360 - UN_BAR_Y);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
    kit_bare(bar);                                              /* styled here, also when the theme restyles the screen */
    if (th_ring()) ring_veil(root, UN_BAR_Y - 22, 22, 0);       /* the last row fades out instead of ending at the icons */
    else {
        lv_obj_t *f = lv_obj_create(root);
        lv_obj_remove_style_all(f);
        lv_obj_set_pos(f, 0, UN_BAR_Y - 22);
        lv_obj_set_size(f, 360, 22);
        lv_obj_set_style_bg_color(f, TC(CANVAS), 0);
        lv_obj_set_style_bg_grad_color(f, TC(CANVAS), 0);
        lv_obj_set_style_bg_grad_dir(f, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_main_opa(f, 0, 0);
        lv_obj_set_style_bg_grad_opa(f, 255, 0);
        lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
        lv_obj_clear_flag(f, LV_OBJ_FLAG_CLICKABLE);
        kit_bare(f);
    }
    int dot = 37 + lv_font_get_line_height(TF(UI_12));
    g_un_mode[0] = icon_cell(bar, 50, 0, 84, 62, LV_SYMBOL_SHUFFLE, "Shuffle", TF(UI_12), 36, dot);   /* along the rim: the sides sit higher */
    g_un_mode[1] = icon_cell(bar, 226, 0, 84, 62, LV_SYMBOL_LOOP, "Repeat", TF(UI_12), 36, dot);
    lv_obj_t *m = icon_cell(bar, 138, 14, 84, 62, LV_SYMBOL_AUDIO, "Browse", TF(UI_12), 36, 0);
    ui_on(g_un_mode[0], un_mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)0, "upnext.shuffle", UI_REACHABLE);
    ui_on(g_un_mode[1], un_mode_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1, "upnext.repeat", UI_REACHABLE);
    ui_on(m, un_browse_cb, LV_EVENT_CLICKED, NULL, "upnext.browse", UI_DECORATIVE);
    pair_paint(g_un_mode);
}
void dunkel_next_up_bar_paint(void) {
    pair_paint(g_un_mode);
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
    if (th_ring()) {                                                   /* a small moon, along the glass */
        float a = (-42.0f + 84.0f * (float)position / (float)total) * 3.14159265f / 180;
        lv_obj_set_size(t, 12, 12);
        lv_obj_set_pos(t, (int)(174 + 166 * cosf(a)), (int)(174 + 166 * sinf(a)));
        lv_obj_set_style_bg_color(t, TC(ACCENT_PRIMARY), 0);
    } else {
        lv_obj_set_size(t, W, H);
        lv_obj_set_pos(t, X, y);
    }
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
