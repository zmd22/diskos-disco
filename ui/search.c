/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "theme_module.h"
#include "simple_theme.h"
/* Search, laid out for the round panel (fork rework):
 *   - the query field at the top,
 *   - a Search (check) button between the field and the keyboard: nothing is searched until it is pressed,
 *   - a big alphabetical keyboard with its own Backspace key (tap = one character, hold = clear),
 *   - the results on their own page with a back header that returns to the keyboard, query kept.
 * Tap a result to play it, hold it for the track menu. "123" swaps the letters for digits and punctuation.
 * Other text entry (Wi-Fi passwords, playlist names) keeps the full QWERTY keyboard in kbinput.c. */
#include "screens.h"
#include "theme_kit.h"
#include "classic.h"
#include "theme.h"
#include "musicdb.h"
#include "curvelist.h"
#include "config.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "zune_dial.h"
#include "textutil.h"
#include "disco.h"
#include "search.h"
#include "null_theme.h"
#include "braun.h"

#define MAX_RESULTS 80
#define KEY_H 46
#define ROW_P 50                                    /* key row pitch */
#define GRID_Y 116
#define RES_W 268
#define RES_ROW_H 56
/* keys per row, key width and gap: every key sits fully inside the circle (rows 2-4 narrow downwards) */
static const int KN[4] = { 7, 8, 7, 6 };
static const int KW[4] = { 42, 39, 40, 35 };
static const int KG[4] = {  4,  4,  4,  4 };
#define BKSP '\b'                                   /* the Backspace key's code in the key tables */
static int key_w(int row, char c) {                 /* the space key is wide enough for its word */
    return c == '_' ? 46 : c == BKSP ? 36 : KW[row];
}

static lv_obj_t *g_root, *g_field, *g_query_box, *g_query_lbl, *g_caret, *g_go, *g_go_lbl, *g_mode_btn, *g_mode_lbl;
static lv_obj_t *g_keys[4][8], *g_key_lbl[4][8];
static lv_obj_t *g_res_page, *g_res_list, *g_res_count;
static curvelist_t g_rcl;
static library_song_click_cb_t g_song_cb;
static char g_query[96];
static lv_obj_t *g_land;                                  /* Disco: the landing page over the keyboard */
static int g_land_on;
static int g_digits;                                       /* 0 = letters, 1 = digits & punctuation */

/* '_' is the space key, '\b' Backspace */
static const char *const LET[4] = { "ABCDEFG", "HIJKLMNO", "PQRSTUV", "WXYZ_\b" };
static const char *const DIG[4] = { "1234567", "890'&-.!", "?,:()/+", "#@\"*_\b" };

void search_set_song_click_cb(library_song_click_cb_t cb) {
    g_song_cb = cb;
}
lv_obj_t *search_scroller(void) {
    return (g_res_page && !lv_obj_has_flag(g_res_page, LV_OBJ_FLAG_HIDDEN)) ? g_res_list : NULL;
}

/* where the menu handle shows: on the landing page (Disco), and for Null everywhere but over the keyboard */
static void nav_sync(void) {
    disco_nav_refresh();
    null_nav_refresh();
}
int search_typing(void) {
    return !g_land_on && !search_scroller();
}

LV_FONT_DECLARE(font_zune_regular_19) LV_FONT_DECLARE(font_zune_regular_12) LV_FONT_DECLARE(font_zune_semibold_11)
static lv_obj_t *g_zq;                                         /* Zune: the query as the pivot title */
static void zcap(const char *t) {
    lv_obj_t *l = lv_label_create(g_res_list);
    kit_keep(l);
    lv_label_set_text(l, t);
    lv_obj_set_style_text_font(l, &font_zune_semibold_11, 0);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
    lv_obj_set_width(l, RES_W);
    lv_obj_set_style_pad_left(l, 14, 0);
    lv_obj_set_style_margin_top(l, 6, 0);
}
static void zrow(lv_obj_t *r, lv_obj_t *t, lv_obj_t *sub) {
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_STATE_PRESSED);
    lv_obj_set_style_opa(r, LV_OPA_60, LV_STATE_PRESSED);
    kit_keep(r);
    lv_obj_set_style_text_font(t, TF(UI_24), 0);
    lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
    kit_keep(t);
    if (sub) {
        lv_obj_set_style_text_font(sub, zune_font(&font_zune_regular_12), 0);
        lv_obj_set_style_text_color(sub, TC(TEXT_MUTED), 0);
        kit_keep(sub);
    }
}
/* ---- results page --------------------------------------------------------------------------------- */
static lv_timer_t *g_fill_tm;                                     /* builds the rows further down, then goes away */
static void fill_stop(void) {
    if (g_fill_tm) lv_timer_delete(g_fill_tm);
    g_fill_tm = NULL;
}
static void results_close(void) {
    if (!g_res_page || th_zune()) return;
    fill_stop();
    lv_obj_add_flag(g_res_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clean(g_res_list);
    nav_sync();
}
int search_back_consumed(void) {                    /* screen_back(): the results page closes first */
    if (th_zune()) return 0;
    if (!g_res_page || lv_obj_has_flag(g_res_page, LV_OBJ_FLAG_HIDDEN)) return 0;
    results_close();
    return 1;
}
int search_back_to_landing(void) {                    /* screen_back(): Disco's keyboard returns to the landing page */
    if (!g_land || g_land_on) return 0;
    search_landing_reset();
    nav_sync();                                        /* the landing page has the menu again */
    return 1;
}
static void res_back_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) results_close();
}
static void result_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
    int id = (int)(uintptr_t)lv_event_get_user_data(e);
    if (!g_song_cb || !g_song_cb(id)) return;   /* refused / not sent: already toasted, stay on the results */
    screen_show(SCR_NOWPLAYING);
}
static void result_long_cb(lv_event_t *e) {     /* hold a result: the track menu, like the Library */
    if (lv_event_get_code(e) != LV_EVENT_LONG_PRESSED) return;
    int id = (int)(uintptr_t)lv_event_get_user_data(e);
    char p[300];
    if (mdb_song_path(id, p, sizeof p) == 1) songmenu_open_song(p);
}
static void res_note(const char *msg) {
    lv_obj_t *l = lv_label_create(g_res_list);
    lv_label_set_text(l, msg);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, 220);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
    lv_obj_set_style_text_font(l, TF(UI_16), 0);
    lv_obj_set_style_pad_ver(l, 8, 0);
}
/* a large, quiet magnifier for a page with nothing on it yet; Null has square ends */
static void quiet_glass(lv_obj_t *box, int cx, int y) {
    lv_obj_t *ring = lv_obj_create(box);
    lv_obj_remove_style_all(ring);
    lv_obj_set_size(ring, 64, 64);
    lv_obj_set_pos(ring, cx - 40, y);
    lv_obj_set_style_radius(ring, th_null() ? 0 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_border_width(ring, 6, 0);
    lv_obj_set_style_border_color(ring, TC(TEXT_SECONDARY), 0);
    lv_obj_set_style_border_opa(ring, LV_OPA_30, 0);
    lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    static const lv_point_precise_t H[2] = { { 0, 0 }, { 20, 20 } };
    lv_obj_t *h = lv_line_create(box);
    lv_line_set_points(h, H, 2);
    lv_obj_set_pos(h, cx + 20, y + 56);
    lv_obj_set_style_line_width(h, 8, 0);
    lv_obj_set_style_line_rounded(h, !th_null(), 0);
    lv_obj_set_style_line_color(h, TC(TEXT_SECONDARY), 0);
    lv_obj_set_style_line_opa(h, LV_OPA_30, 0);
}
static void res_none_cb(lv_event_t *e) {
    (void)e;
    results_close();
}
static void res_none(void) {                       /* nothing fits: a tap anywhere goes back to the keyboard */
    lv_obj_t *box = lv_obj_create(g_res_list);
    lv_obj_remove_style_all(box);
    kit_keep(box);
    lv_obj_set_size(box, RES_W, 200);
    lv_obj_add_flag(box, LV_OBJ_FLAG_IGNORE_LAYOUT);                /* not a row to be styled as one */
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
    ui_on(box, res_none_cb, LV_EVENT_CLICKED, NULL, "search.none", UI_CORE);
    quiet_glass(box, RES_W / 2, 18);
    static const char *const T[2] = { "No results", "Tap to change the search" };
    for (int i = 0; i < 2; i++) {
        lv_obj_t *l = lv_label_create(box);
        lv_label_set_text(l, T[i]);
        lv_obj_set_width(l, 240);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(l, i ? (th_null() ? TF(UI_14) : TF(UI_16)) : TF(UI_20), 0);
        lv_obj_set_style_text_color(l, i ? TC(TEXT_SECONDARY) : TC(TEXT_PRIMARY), 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, 0, i ? 148 : 116);
    }
}
/* one line that ends in "..." when it is too long: eighty names scrolling at once are hard to read, and slow */
static lv_obj_t *res_label(lv_obj_t *r, const char *text, int x, int y, int w, const lv_font_t *f, lv_color_t c) {
    lv_obj_t *l = lv_label_create(r);
    lv_label_set_text(l, text);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    return l;
}
static const lv_font_t *name_font(void) {          /* the Library's faces; other scripts by fallback */
    return th_dunkel() ? TF(USER_20) : th_braun() ? br_font(20, 0) : ui_font_user(18);
}
static void res_row(const mdb_row_t *s) {
    lv_obj_t *r = lv_obj_create(g_res_list);
    lv_obj_remove_style_all(r);
    lv_obj_add_flag(r, LV_OBJ_FLAG_USER_1);                         /* curves with the circle */
    lv_obj_set_style_radius(r, TH_R_ROW, 0);
    lv_obj_set_style_bg_color(r, TC(SURFACE), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    ui_on(r, result_cb, LV_EVENT_SHORT_CLICKED, (void *)(uintptr_t)s->id, "search.result", UI_CORE);
    ui_on(r, result_long_cb, LV_EVENT_LONG_PRESSED, (void *)(uintptr_t)s->id, "search.result.long", UI_CORE);
    const lv_font_t *ft = th_zune() ? TF(UI_24) : name_font(), *fs = th_zune() ? zune_font(&font_zune_regular_12) : th_dunkel() ? TF(UI_16) : th_braun() ? br_font(14, 0) : ui_font_user(16);
    int h1 = lv_font_get_line_height(ft), h2 = lv_font_get_line_height(fs), h = h1 + h2 + 8;
    if (h < RES_ROW_H) h = RES_ROW_H;
    lv_obj_set_size(r, RES_W, h);
    char sub[2 * MDB_STR + 8];
    snprintf(sub, sizeof sub, "%s%s%s", s->artist, s->artist[0] && s->album[0] ? " \xC2\xB7 " : "", s->album);
    int y = (h - h1 - h2) / 2;
    lv_obj_t *t = res_label(r, s->title[0] ? s->title : "Untitled", 12, y, 244, ft, TC(TEXT_PRIMARY));
    lv_obj_t *a = res_label(r, sub, th_zune() ? 14 : 12, y + h1, 244, fs, TC(TEXT_LYRICS));
    if (th_zune()) zrow(r, t, a);
}
/* an artist hit: one line with the microphone; a tap opens the artist's albums */
static char g_res_art[5][MDB_STR];
static void artist_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= 5) return;
    library_open_artist(g_res_art[i]);
    screen_show(SCR_LIBRARY);
}
static void res_artist(int i) {
    lv_obj_t *r = lv_obj_create(g_res_list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, RES_W, 44);
    lv_obj_add_flag(r, LV_OBJ_FLAG_USER_1);
    lv_obj_set_style_radius(r, (th_disco_family() || th_null()) ? LV_RADIUS_CIRCLE : TH_R_ROW, 0);
    lv_obj_set_style_bg_color(r, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(r, LV_OPA_50, 0);
    lv_obj_set_style_bg_color(r, TC(SURFACE_RAISED), LV_STATE_PRESSED);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, artist_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    lv_obj_t *t = res_label(r, g_res_art[i], 42, 0, RES_W - 54, th_zune() ? TF(UI_24) : name_font(), TC(TEXT_PRIMARY));
    if (th_null()) kit_keep(t);                     /* names in yellow; blue is for its glyphs and song titles */
    lv_obj_set_y(t, (44 - lv_obj_get_style_height(t, 0)) / 2);
    lv_obj_t *slot = lv_obj_create(r);              /* the glyph in a box of its own: list styling leaves its face alone */
    lv_obj_remove_style_all(slot);
    lv_obj_set_size(slot, 24, 24);
    lv_obj_set_pos(slot, 10, 10);
    lv_obj_add_flag(slot, LV_OBJ_FLAG_USER_4);
    lv_obj_remove_flag(slot, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(slot);
    lv_obj_t *ic = lv_label_create(slot);
    lv_label_set_text(ic, "\xEF\x84\xB0");          /* microphone */
    lv_obj_set_style_text_font(ic, TF(ICON_20), 0);
    lv_obj_set_style_text_color(ic, th_dunkel() ? TC(TEXT_PRIMARY) : ui_current_accent(), 0);
    lv_obj_center(ic);
    kit_keep(ic);
    if (th_zune()) {
        zrow(r, t, NULL);
        lv_obj_set_style_text_color(ic, TC(TEXT_MUTED), 0);
    }
}
static void res_rule(void) {                                       /* the line between artists and songs */
    if (th_braun()) return;                                        /* every row has its own */
    lv_obj_t *l = lv_obj_create(g_res_list);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, RES_W - 40, 1);
    lv_obj_set_style_bg_color(l, TC(TEXT_SECONDARY), 0);
    lv_obj_set_style_bg_opa(l, 90, 0);
    lv_obj_set_style_margin_top(l, 4, 0);
    lv_obj_set_style_margin_bottom(l, 4, 0);
}
/* The first rows are built at once, the ones below the edge a few at a time right after: the page opens without a wait. */
#define FILL_FIRST 8
#define FILL_STEP 6
static const mdb_row_t *g_hit[MAX_RESULTS];
static int g_hits, g_hit_total, g_filled;
static unsigned g_hit_rev;
static void fill_rows(int to) {
    if (to > g_hits) to = g_hits;
    while (g_filled < to) res_row(g_hit[g_filled++]);
    if (g_filled == g_hits && g_hit_total > g_hits) res_note("Type more to narrow it down");
    lv_obj_update_layout(g_res_list);
    curvelist_update(&g_rcl);
}
static void fill_cb(lv_timer_t *t) {
    (void)t;
    if (g_hit_rev != mdb_songs_rev()) g_hits = g_hit_total = g_filled;   /* the library was read again meanwhile */
    if (g_filled < g_hits) fill_rows(g_filled + FILL_STEP);
    if (g_filled >= g_hits) fill_stop();
}
static void res_list_gone(lv_event_t *e) {
    (void)e;
    fill_stop();
}
static void results_open(void) {
    fill_stop();
    lv_obj_clean(g_res_list);
    lv_obj_remove_flag(g_res_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_res_page);
    int n = mdb_search(g_query, g_hit, MAX_RESULTS);
    g_hit_rev = mdb_songs_rev();
    g_hit_total = n;
    g_hits = n > MAX_RESULTS ? MAX_RESULTS : n;
    g_filled = 0;
    char cnt[160];
    if (n && th_null()) text_format(cnt, sizeof cnt, "%d/%d \xE2\x80\x9C%s\xE2\x80\x9D", g_hits, n, g_query);   /* its face is wide */
    else if (!n) text_format(cnt, sizeof cnt, "\xE2\x80\x9C%s\xE2\x80\x9D", g_query);
    else if (n > g_hits) text_format(cnt, sizeof cnt, "%d of %d for \xE2\x80\x9C%s\xE2\x80\x9D", g_hits, n, g_query);
    else text_format(cnt, sizeof cnt, "%d for \xE2\x80\x9C%s\xE2\x80\x9D", n, g_query);
    lv_label_set_text(g_res_count, cnt);
    int na = mdb_search_artists(g_query, g_res_art, 5);            /* artists first, then the songs */
    if (th_zune() && na) zcap("ARTISTS");
    for (int i = 0; i < na; i++) res_artist(i);
    if (th_zune() && n) zcap("SONGS");
    else if (na && n) res_rule();
    if (th_zune() && g_zq) {
        lv_label_set_text(g_zq, g_query[0] ? g_query : "search");
    }
    if (!n && !na && th_zune()) zune_empty(g_res_list, "nothing found", "tap the word at the top to search again.");
    else if (!n && !na) res_none();
    fill_rows(FILL_FIRST);
    if (g_filled < g_hits) g_fill_tm = lv_timer_create(fill_cb, 30, NULL);
    lv_obj_scroll_to_y(g_res_list, 0, LV_ANIM_OFF);
    nav_sync();
}

/* ---- query + keyboard ----------------------------------------------------------------------------- */
static void query_changed(void) {
    lv_label_set_text(g_query_lbl, g_query[0] ? g_query : "Search");
    lv_obj_set_style_text_color(g_query_lbl, g_query[0] ? TC(TEXT_PRIMARY) : TC(TEXT_DISABLED), 0);
    lv_obj_update_layout(g_field);
    int w = g_query[0] ? lv_obj_get_width(g_query_lbl) : 0, room = lv_obj_get_width(g_query_box) - 3;
    lv_obj_set_x(g_query_lbl, w > room ? room - w : 0);         /* a long query shows its end, where the typing happens */
    if (w > room) w = room;
    lv_obj_set_x(g_caret, g_query[0] ? 48 + w : 43);            /* the caret sits right after the text */
    int on = g_query[0] != 0;                                   /* Search is live only with something typed */
    lv_obj_set_style_bg_color(g_go, on ? ui_current_accent() : TC(SURFACE), 0);
    if (th_simple()) lv_obj_set_style_bg_color(g_go, theme_color_mix(TC(ACCENT_PRIMARY), TC(CANVAS), on ? 60 : 24), 0);
    if (th_braun()) {
        lv_obj_set_style_bg_color(g_go, on ? TC(ACCENT_PRIMARY) : TC(CONTROL_KNOB), 0);
        br_depth(g_go);
    }
    if (th_null()) lv_obj_set_style_bg_opa(g_go, LV_OPA_TRANSP, 0);
    if (th_classic()) {   /* Graphite: a framed button, filled ink once there is something to search */
        lv_obj_set_style_bg_color(g_go, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(g_go, on ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(g_go, on ? TC(TEXT_PRIMARY) : TC(TEXT_MUTED), 0);
        lv_obj_set_style_text_color(g_go_lbl, on ? TC(CANVAS) : TC(TEXT_MUTED), 0);
        return;
    }
    lv_obj_set_style_text_color(g_go_lbl, (th_null() || th_simple()) ? (on ? TC(TEXT_PRIMARY) : TC(TEXT_MUTED)) : (on ? TC(ON_ACCENT) : TC(TEXT_DISABLED)), 0);
}
static void bksp(int all) {
    size_t n = strlen(g_query);
    if (!n) return;
    if (all) n = 0;
    else do {
        n--;
    } while (n > 0 && ((unsigned char)g_query[n] & 0xC0) == 0x80);   /* whole UTF-8 character */
    g_query[n] = 0;
    query_changed();
}
static void key_press(char c) {
    if (c == BKSP) {
        bksp(0);
        return;
    }
    size_t n = strlen(g_query);
    if (n + 1 >= sizeof g_query) return;
    if (c == '_') c = ' ';
    if (c == ' ' && (n == 0 || g_query[n-1] == ' ')) return;    /* no leading or double spaces */
    g_query[n] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    g_query[n+1] = 0;
    query_changed();
}
/* ---- Disco: the landing page (Menu > Search): a big search row + recent searches; the keyboard goes full screen --- */
#define RECENT_N 3
/* one setting per search (settings values hold at most 47 bytes): search_r1 = the newest */
static void recent_get(char out[RECENT_N][96], int *n) {
    *n = 0;
    for (int i = 0; i < RECENT_N; i++) {
        char k[16];
        snprintf(k, sizeof k, "search_r%d", i + 1);
        const char *v = simple_cfg_get_str(k, "");
        if (v && v[0]) snprintf(out[(*n)++], 96, "%s", v);
    }
}
static void recent_add(const char *q) {
    char nq[48];
    size_t l = strlen(q);
    if (l > 47) l = 47;
    while (l > 0 && ((unsigned char)q[l] & 0xC0) == 0x80) l--;      /* never cut a character in half */
    memcpy(nq, q, l);
    nq[l] = 0;
    if (!nq[0]) return;
    char r[RECENT_N][96];
    int n;
    recent_get(r, &n);
    if (n && !strcmp(r[0], nq)) return;                                 /* already the newest: no settings rewrite */
    const char *list[RECENT_N];
    int m = 0;
    list[m++] = nq;
    for (int i = 0; i < n && m < RECENT_N; i++) if (strcasecmp(r[i], nq)) list[m++] = r[i];   /* the newest copy only */
    for (int i = 0; i < RECENT_N; i++) {
        char k[16];
        snprintf(k, sizeof k, "search_r%d", i + 1);
        simple_cfg_set_str_deferred(k, i < m ? list[i] : "");
    }
    cfg_flush();
}
int search_landing_active(void) {
    return g_land && g_land_on;
}
static void land_hide(void) {
    if (!g_land) return;
    g_land_on = 0;
    lv_obj_add_flag(g_land, LV_OBJ_FLAG_HIDDEN);
    nav_sync();
}
void search_landing_leave(void) {
    land_hide();
}
static void land_build(void);
static void land_go_cb(lv_event_t *e) {
    (void)e;
    land_hide();
}                            /* into the full-screen search */
static char g_recent[RECENT_N][96];                                 /* the full text (a row's label may end in an ellipsis) */
static void land_recent_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= RECENT_N || !g_recent[i][0]) return;
    snprintf(g_query, sizeof g_query, "%s", g_recent[i]);
    land_hide();
    query_changed();
    results_open();                 /* straight to the results; back = the keyboard */
}
/* the landing page's rows share one column: with round ends they all fit the circle at this width */
static void land_column(lv_obj_t *row) {
    lv_obj_set_x(row, 48);
    lv_obj_set_width(row, 264);
    lv_obj_t *n = lv_obj_get_child(row, 1);
    lv_obj_set_size(n, 264 - 52 - 18, LV_SIZE_CONTENT);
    lv_obj_align(n, LV_ALIGN_LEFT_MID, 52, 0);
}
static void land_build(void) {
    lv_obj_clean(g_land);
    lv_obj_set_style_bg_image_src(g_land, lv_obj_get_style_bg_image_src(g_root, 0), 0);   /* the same blurred cover */
    disco_title(g_land, "Search");
    lv_obj_t *big = disco_row(g_land, 74 - library_lift(), 56, TH_IC_SEARCH, &font_theme_20, th_null() ? "Search" : "Search library", land_go_cb, NULL);   /* Null: the wide face fits only the short word */
    land_column(big);
    lv_obj_set_style_border_width(big, 1, 0);
    lv_obj_set_style_border_color(big, ui_current_accent(), 0);
    lv_obj_set_style_border_opa(big, 160, 0);
    char (*r)[96] = g_recent;
    int n;
    memset(g_recent, 0, sizeof g_recent);
    recent_get(g_recent, &n);
    lv_obj_t *cap = lv_label_create(g_land);
    lv_label_set_text(cap, n ? "Recent" : "Your recent searches show up here");
    lv_obj_set_style_text_font(cap, th_simple() ? TF(UI_18) : TF(UI_14), 0);
    lv_obj_set_style_text_color(cap, TC(TEXT_SECONDARY), 0);
    lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, (th_simple() ? 142 : 146) - library_lift());
    if (library_lift()) {
        lv_label_set_long_mode(cap, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(cap, themed()->search_text_w ? themed()->search_text_w : 220);
        lv_obj_set_style_text_align(cap, LV_TEXT_ALIGN_CENTER, 0);
    }
    if (!n && library_lift()) quiet_glass(g_land, 180, th_null() ? 212 : themed()->search_glass_y ? themed()->search_glass_y : 196);   /* nothing yet: it fills the empty page */
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = disco_row(g_land, 172 - library_lift() + i * 50, 44, "\xEF\x80\x97", TF(ICON_20), r[i], land_recent_cb, (void *)(intptr_t)i);   /* a clock */
        land_column(row);
        lv_obj_t *t = lv_obj_get_child(row, 1);
        const lv_font_t *f = th_dunkel() ? TF(USER_20) : ui_font_cjk(18);
        lv_obj_set_style_text_font(t, f, 0);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_height(t, lv_font_get_line_height(f));
    }
}
void search_landing_reset(void) {                                   /* disco.c: on entry to Search */
    if (!g_land) return;
    results_close();
    g_query[0] = 0;
    query_changed();
    g_land_on = 1;
    land_build();
    lv_obj_remove_flag(g_land, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_land);
}
static void go_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    size_t n = strlen(g_query);
    while (n && g_query[n-1] == ' ') g_query[--n] = 0;          /* a trailing space never matters */
    if (!n) {
        ui_toast("Type something to search for");
        query_changed();
        return;
    }
    query_changed();
    if ((th_disco_family() || th_null())) recent_add(g_query);
    results_open();
}
static void paint_keys(void) {
    const char *const *set = g_digits ? DIG : LET;
    for (int r = 0; r < 4; r++) {
        int cnt = (int)strlen(set[r]), g = KG[r], x = 0;
        for (int c = 0; c < cnt; c++) x += key_w(r, set[r][c]) + (c ? g : 0);
        x = 180 - x / 2;
        for (int c = 0; c < 8; c++) {
            lv_obj_t *k = g_keys[r][c];
            if (!k) continue;
            if (c >= cnt) {
                lv_obj_add_flag(k, LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            char ch = set[r][c];
            lv_obj_remove_flag(k, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_user_data(k, (void *)(uintptr_t)(unsigned char)ch);
            lv_obj_set_pos(k, x, GRID_Y + r * ROW_P);
            lv_obj_set_width(k, key_w(r, ch));
            x += key_w(r, ch) + g;
            char s[2] = { ch, 0 };
            lv_obj_t *l = g_key_lbl[r][c];
            if (ch == '_') {
                lv_label_set_text(l, th_classic() ? "SPC" : "space");
                lv_obj_set_style_text_font(l, TF(UI_12), 0);
                lv_obj_set_style_text_color(l, TC(TEXT_SECONDARY), 0);
            }
            else if (ch == BKSP) {
                lv_label_set_text(l, LV_SYMBOL_BACKSPACE);
                lv_obj_set_style_text_font(l, TF(UI_18), 0);
                lv_obj_set_style_text_color(l, TC(TEXT_SECONDARY), 0);
            }
            else {
                lv_label_set_text(l, s);
                lv_obj_set_style_text_font(l, TF(UI_24), 0);
                lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
            }
        }
    }
    lv_label_set_text(g_mode_lbl, g_digits ? "ABC" : "123");
}
static void keyev_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    char ch = (char)(uintptr_t)lv_obj_get_user_data(lv_event_get_current_target(e));
    if (c == LV_EVENT_LONG_PRESSED) {
        if (ch == BKSP) bksp(1);
        return;
    }   /* hold Backspace: clear all */
    if (c == LV_EVENT_SHORT_CLICKED) key_press(ch);
}
static void mode_cb(lv_event_t *e) {
    (void)e;
    g_digits = !g_digits;
    paint_keys();
}
static void back_cb(lv_event_t *e) {
    (void)e;
    if (g_land && !g_land_on) {
        search_landing_reset();
        nav_sync();
        return;
    }
    screen_back();
}

static void key_style(lv_obj_t *k, int radius) {
    lv_obj_remove_style_all(k);
    lv_obj_set_style_radius(k, radius, 0);
    lv_obj_set_style_bg_color(k, th_dunkel() ? TC(KEY_SURFACE) : TC(SURFACE), 0);   /* Dunkel: black keys on #0D0D0D */
    if (th_dunkel()) kit_keep(k);                                   /* the kit would make it text-only */
    lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(k, TC(SURFACE_RAISED), LV_STATE_PRESSED);
}

/* Zune (Figma 33): the query is the pivot header; a tap on it opens the round keyboard; results grouped under small
 * capitals. Entering Search with nothing typed opens the keyboard straight away. */
static void zq_back_async(void *u) {
    (void)u;
    if (screen_current() == SCR_SEARCH) screen_back();
}
static void zq_done(const char *text) {
    /* cancelled (or nothing typed) with no search showing: leave Search, don't strand an empty page */
    if (!text) {
        if (!g_query[0]) lv_async_call(zq_back_async, NULL);
        return;
    }   /* cancel: keep a search that's showing */
    if (!text[0]) {
        g_query[0] = 0;
        if (g_zq) lv_label_set_text(g_zq, "search");
        lv_async_call(zq_back_async, NULL);
        return;
    }
    snprintf(g_query, sizeof g_query, "%s", text);
    for (char *c = g_query; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    if (g_query[0]) {
        recent_add(g_query);
        results_open();
    }
    else if (g_zq) lv_label_set_text(g_zq, "search");
}
static void zq_edit(lv_event_t *e) {
    (void)e;
    kbinput_open("search", g_query, zq_done);
}
static void zq_edit_async(void *u) {
    (void)u;
    if (screen_current() == SCR_SEARCH) kbinput_open("search", g_query, zq_done);
}
static void zq_back(lv_event_t *e) {
    (void)e;
    screen_back();
}
static void zsearch_build(lv_obj_t *root) {
    (void)root;
    lv_obj_clean(g_res_page);                                     /* the stock header goes; the page stays as the results */
    g_res_list = lv_obj_create(g_res_page);
    lv_obj_remove_style_all(g_res_list);
    lv_obj_set_pos(g_res_list, (360 - RES_W) / 2, 104);
    lv_obj_set_size(g_res_list, RES_W, 256);
    lv_obj_set_style_pad_bottom(g_res_list, 80, 0);
    lv_obj_set_flex_flow(g_res_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_res_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(g_res_list, 2, 0);
    lv_obj_set_scroll_dir(g_res_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_res_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_res_list, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    curvelist_attach(&g_rcl, g_res_list, g_res_page, RES_W);
    g_rcl.fit = 1;
    lv_obj_add_event_cb(g_res_list, res_list_gone, LV_EVENT_DELETE, NULL);
    g_res_count = lv_label_create(g_res_page);
    lv_obj_add_flag(g_res_count, LV_OBJ_FLAG_HIDDEN);
    g_zq = zune_pivot(g_res_page, "search", zq_back);
    lv_obj_add_flag(g_zq, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(g_zq, 10);
    lv_obj_add_event_cb(g_zq, zq_edit, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ul = lv_obj_create(g_res_page);
    lv_obj_remove_style_all(ul);
    kit_keep(ul);   /* the field line under the word */
    lv_obj_set_size(ul, 230, 1);
    lv_obj_set_pos(ul, 100, 94);
    lv_obj_set_style_bg_color(ul, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(ul, LV_OPA_COVER, 0);
    lv_obj_remove_flag(ul, LV_OBJ_FLAG_CLICKABLE);
    zune_status(g_res_page, SCR_SEARCH);
    lv_obj_remove_flag(g_res_page, LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_foreground(g_res_page);
}
int search_zune_enter(void) {                                     /* screenmgr: on entry to Search */
    if (!th_zune() || !g_res_page) return 0;
    lv_obj_remove_flag(g_res_page, LV_OBJ_FLAG_HIDDEN);
    const char *tq = getenv("ZSEARCH_Q");                          /* host renders */
    if (tq) {
        zq_done(tq);
        return 1;
    }
    if (!g_query[0]) lv_async_call(zq_edit_async, NULL);
    return 1;
}
void search_create(lv_obj_t *root) {
    g_root = root;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    /* the field: magnifier, query, caret */
    g_field = lv_obj_create(root);
    lv_obj_remove_style_all(g_field);
    lv_obj_set_size(g_field, 200, 42);                          /* its ends stay inside the circle */
    lv_obj_align(g_field, LV_ALIGN_TOP_MID, 0, 28);
    lv_obj_set_style_radius(g_field, TH_R_PILL, 0);
    lv_obj_set_style_bg_color(g_field, th_dunkel() ? TC(KEY_SURFACE) : TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(g_field, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_field, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *mg = lv_label_create(g_field);
    lv_label_set_text(mg, TH_IC_SEARCH);
    lv_obj_set_style_text_font(mg, &font_theme_20, 0);
    lv_obj_set_style_text_color(mg, TC(TEXT_SECONDARY), 0);
    lv_obj_align(mg, LV_ALIGN_LEFT_MID, 14, 0);
    g_query_box = lv_obj_create(g_field);                  /* the part of the query that is seen */
    lv_obj_remove_style_all(g_query_box);
    lv_obj_remove_flag(g_query_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(g_query_box, 140, 36);
    lv_obj_align(g_query_box, LV_ALIGN_LEFT_MID, 47, 0);   /* clear of the caret when empty */
    g_query_lbl = lv_label_create(g_query_box);
    lv_label_set_long_mode(g_query_lbl, LV_LABEL_LONG_CLIP);
    lv_obj_set_style_text_font(g_query_lbl, ui_font_cjk(18), 0);
    lv_obj_align(g_query_lbl, LV_ALIGN_LEFT_MID, 0, 0);
    g_caret = lv_obj_create(g_field);
    lv_obj_remove_style_all(g_caret);
    lv_obj_set_size(g_caret, 2, 20);
    lv_obj_set_style_bg_color(g_caret, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(g_caret, LV_OPA_COVER, 0);
    lv_obj_align(g_caret, LV_ALIGN_LEFT_MID, 42, 0);
    /* Search: the only thing that runs a search */
    g_go = lv_button_create(root);
    key_style(g_go, TH_R_PILL);
    lv_obj_set_size(g_go, 150, 36);
    lv_obj_align(g_go, LV_ALIGN_TOP_MID, 0, 75);
    lv_obj_set_ext_click_area(g_go, 4);
    ui_on(g_go, go_cb, LV_EVENT_CLICKED, NULL, "search.go", UI_CORE);
    g_go_lbl = lv_label_create(g_go);
    lv_label_set_text(g_go_lbl, th_null() ? "Search" : LV_SYMBOL_OK "  Search");
    lv_obj_set_style_text_font(g_go_lbl, TF(UI_18), 0);
    lv_obj_center(g_go_lbl);
    /* the keyboard: big keys in the wide middle of the circle */
    for (int r = 0; r < 4; r++) for (int c = 0; c < KN[r]; c++) {
        lv_obj_t *k = lv_button_create(root);
        key_style(k, 12);
        lv_obj_set_size(k, KW[r], KEY_H);
        lv_obj_add_event_cb(k, keyev_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_add_event_cb(k, keyev_cb, LV_EVENT_LONG_PRESSED, NULL);
        g_keys[r][c] = k;
        g_key_lbl[r][c] = lv_label_create(k);
        lv_obj_center(g_key_lbl[r][c]);
    }
    /* bottom: back, and the letters/digits switch */
    lv_obj_t *bk = lv_button_create(root);
    lv_obj_remove_style_all(bk);
    lv_obj_set_size(bk, 40, 28);
    lv_obj_align(bk, LV_ALIGN_TOP_MID, -28, 318);
    lv_obj_set_ext_click_area(bk, 8);
    lv_obj_add_event_cb(bk, back_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bkl = lv_label_create(bk);
    lv_label_set_text(bkl, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(bkl, TF(UI_16), 0);
    lv_obj_set_style_text_color(bkl, TC(TEXT_SECONDARY), 0);
    lv_obj_center(bkl);
    g_mode_btn = lv_button_create(root);
    key_style(g_mode_btn, 14);
    lv_obj_set_size(g_mode_btn, 48, 28);
    lv_obj_align(g_mode_btn, LV_ALIGN_TOP_MID, 26, 318);
    lv_obj_set_ext_click_area(g_mode_btn, 6);
    lv_obj_add_event_cb(g_mode_btn, mode_cb, LV_EVENT_CLICKED, NULL);
    g_mode_lbl = lv_label_create(g_mode_btn);
    lv_obj_set_style_text_font(g_mode_lbl, TF(UI_14), 0);
    lv_obj_set_style_text_color(g_mode_lbl, TC(TEXT_SECONDARY), 0);
    lv_obj_center(g_mode_lbl);
    if (th_classic()) {   /* Graphite: framed field and button, its own face */
        lv_obj_set_size(g_field, 184, 36);
        lv_obj_align(g_field, LV_ALIGN_TOP_MID, 0, 32);
        lv_obj_set_width(g_query_box, 130);
        lv_obj_set_style_radius(g_field, 4, 0);
        lv_obj_set_style_bg_opa(g_field, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(g_field, 2, 0);
        lv_obj_set_style_border_color(g_field, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_text_color(mg, TC(TEXT_PRIMARY), 0);
        lv_obj_align(mg, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_set_style_text_font(g_query_lbl, TF(UI_20), 0);
        lv_obj_set_style_bg_color(g_caret, TC(TEXT_PRIMARY), 0);
        lv_obj_set_size(g_go, 124, 32);
        lv_obj_align(g_go, LV_ALIGN_TOP_MID, 0, 77);
        lv_obj_set_style_radius(g_go, 16, 0);
        lv_obj_set_style_border_width(g_go, 2, 0);
        lv_obj_set_style_bg_color(g_go, TC(TEXT_PRIMARY), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(g_go, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_label_set_text(g_go_lbl, "Search");
        lv_obj_set_style_text_font(g_go_lbl, TF(UI_18), 0);
        kit_keep(g_go);
        kit_keep(g_go_lbl);
    }
    if (th_simple()) {
        lv_obj_set_style_text_font(g_query_lbl, TF(UI_20), 0);
        lv_obj_set_style_border_width(g_field, 1, 0);
        lv_obj_set_style_border_color(g_field, TC(ACCENT_PRIMARY), 0);
        lv_obj_set_style_border_opa(g_field, 80, 0);
        simple_keep_label(g_go_lbl);                        /* dim while there is nothing to search for */
    }
    /* the results page: covers the keyboard; its back header returns to it with the query kept */
    g_res_page = lv_obj_create(root);
    lv_obj_remove_style_all(g_res_page);
    lv_obj_set_size(g_res_page, 360, 360);
    lv_obj_set_style_bg_color(g_res_page, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_res_page, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_res_page, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_res_page, LV_OBJ_FLAG_CLICKABLE);
    if (th_braun()) kit_keep(g_res_page);               /* a page of its own, not a card */
    ui_header_cb(g_res_page, "Results", res_back_cb);
    g_res_count = lv_label_create(g_res_page);
    lv_label_set_long_mode(g_res_count, LV_LABEL_LONG_DOT);
    lv_obj_set_size(g_res_count, 230, lv_font_get_line_height(ui_font_cjk(14)));
    lv_obj_set_style_text_align(g_res_count, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_res_count, ui_font_cjk(14), 0);
    lv_obj_set_style_text_color(g_res_count, TC(TEXT_MUTED), 0);
    int drop = own_theme() ? 13 : th_classic() ? 9 : 0;   /* these headers reach lower */
    lv_obj_align(g_res_count, LV_ALIGN_TOP_MID, 0, 66 + drop);
    g_res_list = lv_obj_create(g_res_page);
    lv_obj_remove_style_all(g_res_list);
    lv_obj_set_pos(g_res_list, (360 - RES_W) / 2, 88 + drop);
    lv_obj_set_size(g_res_list, RES_W, 272 - drop);
    lv_obj_set_style_pad_bottom(g_res_list, 40, 0);   /* the last row clears the round bottom bezel */
    lv_obj_set_flex_flow(g_res_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_res_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(g_res_list, 4, 0);
    lv_obj_set_scroll_dir(g_res_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_res_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_res_list, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    curvelist_attach(&g_rcl, g_res_list, g_res_page, RES_W);
    g_rcl.fit = 1;
    lv_obj_add_event_cb(g_res_list, res_list_gone, LV_EVENT_DELETE, NULL);
    lv_obj_add_flag(g_res_page, LV_OBJ_FLAG_HIDDEN);
    g_digits = 0;
    paint_keys();
    g_query[0] = 0;
    query_changed();
    if (th_zune()) zsearch_build(root);
    if ((th_disco_family() || th_null())) {
        g_land = lv_obj_create(root);
        lv_obj_remove_style_all(g_land);
        lv_obj_set_size(g_land, 360, 360);
        lv_obj_set_style_bg_color(g_land, TC(CANVAS), 0);
        lv_obj_set_style_bg_opa(g_land, LV_OPA_COVER, 0);
        lv_obj_add_flag(g_land, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(g_land, LV_OBJ_FLAG_SCROLLABLE);
        g_land_on = 1;
        land_build();
    }
}
void search_test_query(const char *q) {
    if (th_zune()) zq_done(q);
}   /* host renders */
