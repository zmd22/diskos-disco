/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screens.h"
#include "dunkel.h"
#include "i18n.h"
#include "own_theme.h"
#include "theme.h"
#include "zune_dial.h"
#include "textutil.h"
#include "theme_kit.h"
#include "braun.h"
#include "curvelist.h"
#include "config.h"
#include "musicdb.h"
#include "ipc.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* ---- Up Next (SCR_UPNEXT): reached from the Now Playing right-hub. The stock player owns the queue (LIST_SONG_0,
 * shuffle order in LIST_SONG_3); this screen only reads it (mdb_upnext) and jumps within it (ui_queue_jump). It
 * shows the current song and what plays after it, follows track changes while open, and never shows a guessed
 * order: while the player is rebuilding the queue it says so and retries. */
#define UN_SHOW   100                  /* upcoming rows shown; the rest is summarised in a footer */
#define UN_FIRST  12                   /* rows built at once (a screenful), the rest a few per tick */
#define UN_RETRY  8                    /* 1 s retries while the queue is being rebuilt */
static lv_obj_t   *g_un_list;
static lv_timer_t *g_un_fill, *g_un_watch;
static mdb_qrow_t  g_un_rows[UN_SHOW + 1];
static int         g_un_n, g_un_fill_i, g_un_more, g_un_retries, g_un_retry;   /* g_un_retry: last read was transient */
static int         g_un_mode = -1;     /* the play mode the list was read in */
static char        g_un_path[TRACK_PATH];     /* the song that was current when the list was read */
static int         g_un_pos;           /* its pos_id then (0 = unknown) */
static unsigned    g_un_rev;           /* queue_rev then: the user's queue is part of the list on discfw */
static unsigned    g_un_seq;           /* its path_seq then: a track change since means the list is stale */

static void un_rebuild(void);

static void un_fmt_dur(int ms, char *out, size_t n) {
    if (ms <= 0) {
        out[0] = 0;
        return;
    }
    long long t = ((long long)ms + 500) / 1000;
    snprintf(out, n, "%lld:%02lld", t / 60, t % 60);   /* no int overflow near INT32_MAX */
}

static void un_note(const char *msg) {
    lv_obj_t *l = lv_label_create(g_un_list);
    char low[96];
    if (th_zune()) {
        text_lower(low, sizeof low, msg);
        msg = low;
    }
    lv_label_set_text(l, msg);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, 260);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
    lv_obj_set_style_text_font(l, th_simple() ? TF(UI_20) : TF(UI_14), 0);
    if (th_simple() && (!th_dunkel() || !g_un_n)) lv_obj_set_style_margin_top(l, 70, 0);   /* alone on the screen: towards the middle */
}

/* The list must still describe what is playing: same track (identity epoch), same queue row (an unknown pos_id on
 * either side counts only if it is unknown on both - a zero-to-known change means the list was read blind), same
 * play mode. */
static int un_still_current(void) {
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || st.path_seq != g_un_seq || strcmp(st.path, g_un_path) != 0) return 0;
    return st.pos_id == g_un_pos && ui_play_mode_now() == g_un_mode && queue_rev() == g_un_rev;
}
#ifdef DISKOS_DISCFW
/* The song that plays, the user's queue, then the list from where it goes on. Same results as mdb_upnext. */
static int un_read(int mode, const track_state_t *st) {
    static mdb_qrow_t q[UN_SHOW];
    int nq = queue_rows(q, UN_SHOW), n = MDB_UPNEXT_EMPTY, all = queue_count();
    if (st->list_id > 0 || !st->queued) n = mdb_upnext(mode == 1, st->list_id, st->path, g_un_rows, UN_SHOW + 1, &g_un_more);
    if (n < 1 && !st->queued) return n;
    if (n < 1) {
        if (n != MDB_UPNEXT_EMPTY) return n;
        n = 1;
    }
    if (st->queued) {
        mdb_qrow_t *r = &g_un_rows[0];
        memset(r, 0, sizeof *r);
        snprintf(r->title, sizeof r->title, "%s", st->title);
        snprintf(r->artist, sizeof r->artist, "%s", st->artist);
        snprintf(r->path, sizeof r->path, "%s", st->path);
        r->dur_ms = (int)st->duration_ms;
    }
    int keep = n - 1 < UN_SHOW - nq ? n - 1 : UN_SHOW - nq;
    memmove(&g_un_rows[1 + nq], &g_un_rows[1], (size_t)keep * sizeof *q);
    memcpy(&g_un_rows[1], q, (size_t)nq * sizeof *q);
    g_un_more += n - 1 - keep + all - nq;
    return 1 + nq + keep;
}
#else
static int un_read(int mode, const track_state_t *st) {
    return mdb_upnext(mode == 1, st->pos_id, st->path, g_un_rows, UN_SHOW + 1, &g_un_more);
}
#endif

static void un_row_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= g_un_n) return;
    if (i == 0) {
        screen_show(SCR_NOWPLAYING);
        return;
    }             /* the current song */
    if (!un_still_current()) {
        un_rebuild();
        ui_toast("Queue changed");
        return;
    }   /* never jump from a stale list */
    if (g_un_rows[i].base_id < 0) {                               /* from the user's queue */
        if (queue_play_row(g_un_rows[i].base_id)) screen_show(SCR_NOWPLAYING);
        return;
    }
    /* and the target row itself must still be that song at that position (a rebuild can keep the current song) */
    int ord = mdb_queue_ord(g_un_rows[i].base_id, g_un_rows[i].path);       /* shuffle rows get theirs only now */
    if (ord < 0) {
        ui_toast("Queue is busy - try again");
        return;
    }
    if (ord == 0 || (g_un_rows[i].ord && ord != g_un_rows[i].ord)) {
        un_rebuild();
        ui_toast("Queue changed");
        return;
    }
    if (ui_queue_jump(ord) == 0) screen_show(SCR_NOWPLAYING);
}

/* Dunkel, Tide, Blink: as wide as the glass, four songs on the screen, and the one that plays in the accent */
static void un_dunkel_row(int i) {
    const mdb_qrow_t *q = &g_un_rows[i];
    int cur = (i == 0), own = own_theme() != NULL;
    const lv_font_t *tf = TF(USER_20), *sf = TF(UI_16);   /* the Library's row faces */
    int th = lv_font_get_line_height(tf), sh = lv_font_get_line_height(sf);
    lv_obj_t *r = lv_obj_create(g_un_list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, 304, th + sh + 2);
    lv_obj_set_style_radius(r, own ? LV_RADIUS_CIRCLE : 12, 0);
    lv_obj_set_style_bg_color(r, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(r, cur && own ? (th_ring() ? LV_OPA_50 : LV_OPA_COVER) : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(r, TC(RAISED_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    ui_on(r, un_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "upnext.un_row", UI_CORE);

    char dur[12];
    un_fmt_dur(q->dur_ms, dur, sizeof dur);
    int dw = dur[0] ? lv_text_get_width(dur, (uint32_t)strlen(dur), TF(UI_14), 0) + 10 : 0, w = 304 - 40 - dw;
    lv_obj_t *t = lv_label_create(r);
    lv_label_set_text(t, q->title[0] ? q->title : "Untitled");
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(t, 20, 2);
    lv_obj_set_size(t, w, th);
    lv_obj_set_style_text_font(t, tf, 0);
    lv_obj_set_style_text_color(t, cur ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), 0);

    const char *tag = cur ? "Now Playing" : q->base_id < 0 ? "Queued" : NULL;
    lv_obj_t *s = lv_label_create(r);
    if (tag) lv_label_set_text_fmt(s, q->artist[0] ? "%s \xC2\xB7 %s" : "%s", tr(tag), q->artist);
    else lv_label_set_text(s, q->artist);
    lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(s, 20, th);
    lv_obj_set_size(s, w, sh);
    lv_obj_set_style_text_font(s, sf, 0);
    lv_obj_set_style_text_color(s, TC(TEXT_LYRICS), 0);
    if (dur[0]) {
        lv_obj_t *d = lv_label_create(r);
        lv_label_set_text(d, dur);
        lv_obj_set_style_text_font(d, TF(UI_14), 0);
        lv_obj_set_style_text_color(d, TC(TEXT_SECONDARY), 0);
        lv_obj_align(d, LV_ALIGN_RIGHT_MID, -20, 0);
    }
}

/* Zune: the queue's look - text on black, the playing song in the accent, no boxes, nothing scrolling sideways */
static void un_zune_row(int i) {
    LV_FONT_DECLARE(font_zune_light_24) LV_FONT_DECLARE(font_zune_regular_17)
    const mdb_qrow_t *q = &g_un_rows[i];
    int cur = i == 0;
    const lv_font_t *ft = zune_font(&font_zune_light_24), *fs = zune_font(&font_zune_regular_17);
    lv_obj_t *r = lv_button_create(g_un_list);
    lv_obj_remove_style_all(r);
    kit_keep(r);
    lv_obj_set_size(r, 288, 64);
    lv_obj_set_style_opa(r, LV_OPA_60, LV_STATE_PRESSED);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    ui_on(r, un_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "upnext.un_row", UI_CORE);
    char dur[12];
    un_fmt_dur(q->dur_ms, dur, sizeof dur);
    char sub[256];
    snprintf(sub, sizeof sub, "%s%s%s", !cur && q->base_id < 0 ? "queued" : "", !cur && q->base_id < 0 && q->artist[0] ? " \xC2\xB7 " : "", q->artist);
    for (int k = 0; k < 3; k++) {
        lv_obj_t *l = lv_label_create(r);
        kit_keep(l);
        lv_label_set_text(l, k == 0 ? (q->title[0] ? q->title : "Untitled") : k == 1 ? sub : dur);
        lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
        lv_obj_set_style_text_font(l, k ? fs : ft, 0);
        lv_obj_set_style_text_color(l, k ? TC(TEXT_MUTED) : cur ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), 0);
        if (k == 2) lv_obj_align(l, LV_ALIGN_RIGHT_MID, -8, 0);
        else {
            lv_obj_set_pos(l, 18 + k, k ? 34 : 1);
            lv_obj_set_size(l, 206, lv_font_get_line_height(k ? fs : ft));
        }
    }
}
static void un_add_row(int i) {
    if (th_zune()) {
        un_zune_row(i);
        return;
    }
    if (th_dunkel()) {
        un_dunkel_row(i);
        return;
    }
    const mdb_qrow_t *q = &g_un_rows[i];
    int cur = (i == 0);
    lv_obj_t *r = lv_button_create(g_un_list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, 288, 62);
    lv_obj_set_style_radius(r, th_disco_family() ? LV_RADIUS_CIRCLE : TH_R_ROW, 0);
    lv_obj_set_style_bg_color(r, (cur ? TC(SURFACE_RAISED) : TC(SURFACE)), 0);
    lv_obj_set_style_bg_opa(r, cur ? LV_OPA_COVER : LV_OPA_50, 0);
    lv_obj_set_style_bg_color(r, TC(RAISED_PRESSED), LV_STATE_PRESSED);
    lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    ui_on(r, un_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "upnext.un_row", UI_CORE);

    lv_obj_t *t = lv_label_create(r);                           /* title (may be non-Latin) */
    lv_label_set_text(t, q->title[0] ? q->title : "Untitled");
    lv_label_set_long_mode(t, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_pos(t, 20, 8);
    lv_obj_set_size(t, 196, 26);
    lv_obj_set_style_text_font(t, ui_font_user(20), 0);
    lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);

    lv_obj_t *s = lv_label_create(r);                           /* artist; "Now Playing" on the current row */
    if (!cur && q->base_id < 0) lv_label_set_text_fmt(s, q->artist[0] ? "Queued \xC2\xB7 %s" : "Queued", q->artist);
    else lv_label_set_text(s, cur ? "Now Playing" : q->artist);
    lv_label_set_long_mode(s, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_pos(s, 20, 35);
    lv_obj_set_size(s, 196, 21);
    lv_obj_set_style_text_font(s, cur ? TF(UI_16) : ui_font_user(16), 0);
    lv_obj_set_style_text_color(s, (cur && !th_braun() ? TC(STATUS_INFO) : TC(TEXT_MUTED)), 0);

    char dur[12];
    un_fmt_dur(q->dur_ms, dur, sizeof dur);
    if (dur[0]) {
        lv_obj_t *d = lv_label_create(r);                       /* length, right-aligned */
        lv_label_set_text(d, dur);
        lv_obj_set_pos(d, 214, 20);
        lv_obj_set_size(d, 56, 20);
        lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_font(d, TF(UI_14), 0);
        lv_obj_set_style_text_color(d, TC(TEXT_MUTED), 0);
    }
}

static void un_footer(void) {
    if (g_un_mode == 2) return;                                  /* Repeat One: the caption already says it */
    if (g_un_n == 1 && !g_un_more) {
        un_note(g_un_mode == 3 ? "End of the queue - then it starts again" : "Nothing after this song");
        return;
    }
    if (g_un_more > 0) {
        char b[48];
        snprintf(b, sizeof b, "+ %d more song%s", g_un_more, g_un_more == 1 ? "" : "s");
        un_note(b);
    }
}

static void un_fill_stop(void) {
    if (g_un_fill) {
        lv_timer_delete(g_un_fill);
        g_un_fill = NULL;
    }
}
static void un_fill_cb(lv_timer_t *t) {
    (void)t;
    int end = g_un_fill_i + 20;
    if (end > g_un_n) end = g_un_n;
    for (; g_un_fill_i < end; g_un_fill_i++) un_add_row(g_un_fill_i);
    if (g_un_fill_i >= g_un_n) {
        un_fill_stop();
        un_footer();
    }
}

/* A caption for the play modes where "what plays next" is not simply the next row. */
static void un_mode_caption(int mode) {
    if (th_dunkel() && (mode == 1 || mode == 3)) return;         /* the bar below says it */
    const char *c = mode == 1 && th_zune() ? "in shuffled order"
                  : mode == 1 ? "Shuffle is on - this is the shuffled order"
                  : mode == 2 ? "Repeat One - this song repeats"
                  : mode == 3 ? "Repeat All - the queue starts again after the last song"
                  : mode == 4 ? "Single - playback stops after this song"
                  : NULL;
    if (!c) return;
    un_note(c);
    if (th_dunkel()) {                                            /* one line above the song */
        lv_obj_t *l = lv_obj_get_child(g_un_list, -1);
        lv_obj_set_width(l, 290);
        lv_obj_set_style_text_font(l, TF(UI_14), 0);
    }
}

static void un_rebuild(void) {
    if (!g_un_list) return;
    if (th_dunkel()) dunkel_next_up_bar_paint();
    un_fill_stop();
    lv_obj_clean(g_un_list);
    lv_obj_scroll_to_y(g_un_list, 0, LV_ANIM_OFF);
    g_un_n = 0;
    g_un_more = 0;
    g_un_path[0] = 0;
    g_un_pos = 0;
    g_un_retry = 0;
    g_un_mode = -1;
    track_state_t st;
    ipc_get_state(&st);
    g_un_seq = st.path_seq;
    g_un_rev = queue_rev();
    g_un_pos = st.pos_id;                                        /* what the list was read against, even when empty, */
    int mode = ui_play_mode_now();                               /* so the watcher only rebuilds on a real change   */
    g_un_mode = mode;
    if (!st.have_track || !st.path[0]) {
        un_note("Nothing playing");
        return;
    }
    if (mdb_is_book_path(st.path)) {
        un_note("Audiobooks play one book at a time - use Chapters");
        return;
    }
    snprintf(g_un_path, sizeof g_un_path, "%s", st.path);
    int n = mode < 0 ? MDB_UPNEXT_NOTFOUND : un_read(mode, &st);
    if (n == MDB_UPNEXT_NOTFOUND || n == MDB_UPNEXT_BUSY) {           /* transient: the watch timer retries */
        g_un_retry = 1;
        un_note(g_un_retries < UN_RETRY ? "Queue updating..." : "The queue isn't available right now");
        return;
    }
    if (n == MDB_UPNEXT_ERROR) {
        un_note("Couldn't read the queue");
        return;
    }
    if (n == MDB_UPNEXT_EMPTY) {
        un_note("The queue is empty");
        return;
    }
    g_un_retries = 0;
    g_un_n = n;
    un_mode_caption(mode);
    g_un_fill_i = 0;
    int first = n < UN_FIRST ? n : UN_FIRST;
    for (; g_un_fill_i < first; g_un_fill_i++) un_add_row(g_un_fill_i);
    if (g_un_fill_i < g_un_n) g_un_fill = lv_timer_create(un_fill_cb, 16, NULL);
    else un_footer();
}

/* While open: follow track changes, and retry a queue that was being rebuilt. */
static void un_watch_cb(lv_timer_t *t) {
    (void)t;
    if (screen_current() != SCR_UPNEXT) {
        lv_timer_delete(g_un_watch);
        g_un_watch = NULL;
        return;
    }
    if (g_un_retry && g_un_retries < UN_RETRY) {
        g_un_retries++;
        un_rebuild();
        return;
    }
    /* a new track, a new queue row for the same file (CUE), a pos_id that became known, or a new play mode */
    track_state_t st;
    ipc_get_state(&st);
    if (st.path_seq != g_un_seq || st.pos_id != g_un_pos || ui_play_mode_now() != g_un_mode || queue_rev() != g_un_rev) {
        g_un_retries = 0;
        un_rebuild();
    }
}

static void un_soon_cb(lv_timer_t *t) {
    lv_timer_delete(t);
    if (g_un_watch) un_watch_cb(g_un_watch);
}
void upnext_mode_changed(void) {                                   /* sooner than the watcher's next look */
    lv_timer_create(un_soon_cb, 250, NULL);
}
void upnext_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    ui_header(root, th_zune() ? "up next" : "Up Next");
    if (th_zune()) zune_status(root, SCR_UPNEXT);

    g_un_list = lv_obj_create(root);
    lv_obj_remove_style_all(g_un_list);
    lv_obj_set_pos(g_un_list, 30, th_zune() ? 108 : 72);
    lv_obj_set_size(g_un_list, 300, th_zune() ? 236 : 272);
    lv_obj_set_style_pad_bottom(g_un_list, 44, 0);                 /* last row scrolls clear of the round bezel */
    lv_obj_set_style_bg_opa(g_un_list, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(g_un_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_un_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(g_un_list, 6, 0);
    lv_obj_set_scroll_dir(g_un_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_un_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_un_list, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    if (th_braun()) {                                               /* Braun: the list on the white panel */
        br_face(root);
        lv_obj_move_to_index(br_segment(root, 72), 0);
        lv_obj_set_pos(g_un_list, 30, 76);
        lv_obj_set_size(g_un_list, 300, 284);
        lv_obj_set_style_pad_row(g_un_list, 0, 0);
        kit_keep(g_un_list);
        curvelist_braun_watch(g_un_list);
    }
    if (th_dunkel()) {                                              /* the whole width, and Shuffle, Browse, Repeat on the rim */
        lv_obj_set_pos(g_un_list, 0, 66);
        lv_obj_set_size(g_un_list, 360, UN_BAR_Y - 66);
        lv_obj_set_style_pad_bottom(g_un_list, 24, 0);
        lv_obj_set_style_pad_row(g_un_list, 2, 0);
        kit_bare(g_un_list);
        dunkel_next_up_bar(root);
    }
}

/* Called on every SCR_UPNEXT show (screenmgr), so a deep link or a back-navigation also reads the queue fresh. */
static void un_deferred_cb(lv_timer_t *t) {
    lv_timer_delete(t);
    if (screen_current() == SCR_UPNEXT) un_rebuild();
}
void upnext_refresh(void) {
    g_un_retries = 0;
    if (th_dunkel() && g_un_list) {                 /* Dunkel: slide in at once; read the queue once it has arrived */
        un_fill_stop();
        lv_obj_clean(g_un_list);
        lv_timer_create(un_deferred_cb, 260, NULL);   /* one shot: the callback deletes it */
        if (!g_un_watch) g_un_watch = lv_timer_create(un_watch_cb, 1000, NULL);
        return;
    }
    un_rebuild();
    if (!g_un_watch) g_un_watch = lv_timer_create(un_watch_cb, 1000, NULL);
}

void upnext_open(void) {
    screen_show(SCR_UPNEXT);
}
