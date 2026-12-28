/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "screenmgr.h"
#include "app_theme.h"
#include "theme_kit.h"
#include "../theme_module.h"
#include "azjump.h"
#include "discshelf.h"
#include "multipick.h"
#include "curvelist.h"
#include "sdio.h"
#include "onboarding.h"
#include "theme_module.h"
#include "own_theme.h"
#include "simple_theme.h"
#include "fonts_intl.h"
#include "screens.h"
#include "shelf.h"
#include "stage.h"
#include "setup.h"
#include "ipc.h"
#include <math.h>
#include <assert.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <unistd.h>
static lv_obj_t *header_more[8];   /* what else the theme's header drew (a rule, a plate, the battery): not on the home page */
static lv_obj_t *row_pool[PAGE], *list_extent;
static int total_rows, window_pending, window_delivery;
static unsigned next_generation;
static lv_obj_t *root, *content, *heading, *note, *download,
    *az, *backbtn, *clearbtn, *letters, *progress_label;
static azjump_t alphabet;
static unsigned modal_hidden;
static int modal_saved;
static item_t *rows;
#define ROW_STEP (blocks()?64:56)
static lv_obj_t *host_root, *choice;
static curvelist_t list_curve;
static uint32_t away;                /* since when another screen shows; 0 = this one does */
static int closing, preview_mode, preview_bt, hint_requested;
static uint32_t last_tick;
/* Four one-second samples, computed only while the download screen is visible. */
static struct {
    unsigned serial;
    uint32_t tick, elapsed[4];
    int64_t bytes, delta[4];
    int active, count, next;
    double rate;
} download_speed;
static double progress_speed(unsigned serial, int64_t bytes, uint32_t now) {
    if (!download_speed.active || serial != download_speed.serial || bytes < download_speed.bytes) {
        memset(&download_speed, 0, sizeof download_speed);
        download_speed.active = 1;
        download_speed.serial = serial;
        download_speed.tick = now;
        download_speed.bytes = bytes;
        return -1;
    }
    uint32_t elapsed = now-download_speed.tick;
    if (elapsed >= 1000) {
        int i = download_speed.next;
        download_speed.delta[i] = bytes-download_speed.bytes;
        download_speed.elapsed[i] = elapsed;
        download_speed.next = (i+1)%4;
        if (download_speed.count < 4) download_speed.count++;
        int64_t sum = 0;
        uint64_t ms = 0;
        for (i = 0; i < download_speed.count; i++) {
            sum += download_speed.delta[i];
            ms += download_speed.elapsed[i];
        }
        download_speed.rate = ms ? (double)sum*1000/ms : 0;
        download_speed.tick = now;
        download_speed.bytes = bytes;
    }
    return download_speed.count ? download_speed.rate : -1;
}

static ds_about_t about;            /* the chosen source's server and share, for the start page */
static int title_width, restart_after_close;
static int title_cy = 44;   /* the title's centre line: the top navigation line, or Zune's back ring */
static void settings_open(void);
static void settings_saved(void);
static void stage_update(void);
static mp_gesture_t swipe;
static void update_title(void);
static void positions(void);
static void close_choice(void);
/* UI owns picks while idle; worker owns them until completion. No second copy.
 */
#define selected (ds_shared.picks)
static int nrows, nselected, view = HOME, offset, revision = -1, busy = 1,
                                                          selecting, quit, fatal, reporting;
static char report_message[256], browse_message[256];
static request_t stack[32], current;
static char captions[32][STR];
static int level, rendering;
static int copying, last_replace;
static int switching;                /* the other source starts as soon as this one has closed */
static int report_result, report_saved, unscanned;   /* unscanned: files saved since the last rescan offer */
static int set_text(lv_obj_t *obj, const char *text);
static void render(void);
static void request(request_t req);
static void start_download(int replace, int resume);
static int stage_on(void);
static void report_close(void);
static void stage_button(void);
static void stage_foot(void);
static void stage_source(int side);
static void refresh_selection(void);
static int az_open(void) {
    return alphabet.wheel || (letters && !lv_obj_has_flag(letters, LV_OBJ_FLAG_HIDDEN));
}
static void modal_chrome(int hide) {
    lv_obj_t *items[] = {content, heading, backbtn, clearbtn, note, download, az};
    if (hide && modal_saved) return;
    if (!hide && !modal_saved) return;
    if (hide) modal_hidden = 0;
    for (unsigned i = 0; i < sizeof items / sizeof *items; i++) {
        if (!items[i]) continue;
        if (hide) {
            if (lv_obj_has_flag(items[i], LV_OBJ_FLAG_HIDDEN)) modal_hidden |= 1u << i;
            lv_obj_add_flag(items[i], LV_OBJ_FLAG_HIDDEN);
        } else if (!(modal_hidden & (1u << i)))
            lv_obj_remove_flag(items[i], LV_OBJ_FLAG_HIDDEN);
    }
    modal_saved = hide;
}
static void az_close(void) {
    azjump_show(&alphabet, 0);
    modal_chrome(0);

}
static int set_text(lv_obj_t *obj, const char *text) {
    if (!strcmp(lv_label_get_text(obj), text))
        return 0;
    lv_label_set_text(obj, text);
    return 1;
}
static lv_obj_t *label(lv_obj_t *parent, const char *text, int x, int y, int w,
                                              const lv_font_t *font) {
    lv_obj_t *l = lv_label_create(parent);
    set_text(l, text);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    return l;
}
static lv_obj_t *button(lv_obj_t *parent, const char *text, int x, int y, int w,
                                                int h, lv_event_cb_t cb, void *data) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_t *l = lv_label_create(b);
    set_text(l, text);
    lv_obj_set_style_text_font(l, ui_font_cjk(16), 0);
    lv_obj_center(l);
    app_theme_button(b, 0);
    if (cb)
        lv_obj_add_event_cb(b, cb, LV_EVENT_SHORT_CLICKED, data);
    return b;
}
static int pick_index(const item_t *r) {
    for (int i = 0; i < nselected; i++)
        if (selected[i].kind == r->kind && !strcmp(selected[i].id, r->id))
            return i;
    return -1;
}
static void toggle(const item_t *r) {

    int i = pick_index(r);
    if (i >= 0) {
        memmove(selected + i, selected + i + 1,
                        (nselected - i - 1) * sizeof *selected);
        nselected--;
    } else if (nselected < PICKS)
        selected[nselected++] = *r;
    else
        ui_toast("Selection limit: 256 items");
}
static void request(request_t req) {
    if (busy || fatal)
        return;
    atomic_store(&ds_abort_job, 0);
    copying = 0;
    req.generation = ++next_generation;
    current = req;
    window_pending = 0;
    window_delivery = 0;
    view = req.view;
    busy = 1;
    pthread_mutex_lock(&ds_shared.mu);
    ds_shared.req = req;
    ds_shared.command = 1;
    pthread_cond_signal(&ds_shared.wake);
    ds_shared.busy = 1;
    ds_shared.count = 0;
    ds_shared.done = 0;
    snprintf(ds_shared.message, sizeof ds_shared.message, "Loading...");
    pthread_mutex_unlock(&ds_shared.mu);
    nselected = selecting = 0;
    render();
}
static void back_cb(lv_event_t *e) {
    (void)e;
    if (az_open()) {
        az_close();
        return;
    }
    if (busy) {
        atomic_store(&ds_abort_job, 1);
        return;
    }
    if (nselected) {
        nselected = selecting = 0;
        refresh_selection();
        return;
    }
    if (reporting) {
        report_close();
        return;
    }
    if (level > 0) {
        level--;
        request(stack[level]);
    } else {
        view = HOME;
        current = (request_t){0};
        render();
    }
}
static void browse_start(void) {
    int v = atomic_load(&ds_source) == DS_SMB ? SMB_BROWSER : ARTISTS;
    if (busy)
        return;
    level = 0;
    snprintf(captions[0], sizeof captions[0], "%s", v == ARTISTS ? "Artists" : about.share[0] ? about.share : "Files");
    request((request_t){.view = v, .letter = 'A'});
}
static void row_event(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nrows || busy)
        return;
    item_t r = rows[i];
    if (mp_swipe_event(&swipe, e)) {
        selecting = 1;
        toggle(&r);
        onboarding_discovered(HINT_SHELF_PICK);
        refresh_selection();
        return;
    }
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
    if (selecting) {
        toggle(&r);
        refresh_selection();
        return;
    }
    if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) {
        selecting = 1;
        toggle(&r);
        refresh_selection();
        return;
    }

    if (r.kind == TRACKS || r.kind == SMB_FILE) {
        toggle(&r);
        selecting = 1;
        refresh_selection();
        return;
    }
    if (level >= (atomic_load(&ds_source) == DS_SMB ? 31 : 3))
        return;
    current.scroll_y = lv_obj_get_scroll_y(content);
    stack[level] = current;
    level++;
    snprintf(captions[level], sizeof captions[level], "%s", r.name);
    request_t req = {.view = r.kind == SMB_DIR ? SMB_BROWSER : r.kind == ARTISTS ? ARTIST_ALBUMS : TRACKS};
    snprintf(req.id, sizeof req.id, "%s", r.id);
    request(req);
}
static void scroll_page(lv_event_t *e) {
    (void)e;
    if (rendering || busy || fatal || reporting || az_open() || view == HOME) return;
    int y = lv_obj_get_scroll_y(content);
    if (y < 0) y = 0;
    current.scroll_y = y;
    int first = y/ROW_STEP;
    if (window_pending || total_rows <= PAGE || (first >= offset && first+6 < offset+nrows)) return;
    int off = first > 6 ? first-6 : 0;
    if (off > total_rows-PAGE) off = total_rows-PAGE;
    if (off < 0) off = 0;
    if (off == offset) return;
    request_t req = current;
    req.offset = off;
    pthread_mutex_lock(&ds_shared.mu);
    if (!ds_shared.command) {
        ds_shared.req = req;
        ds_shared.command = 3;
        pthread_cond_signal(&ds_shared.wake);
        window_pending = 1;
    }
    pthread_mutex_unlock(&ds_shared.mu);
}

static void start_download(int replace, int resume) {
    if (busy || fatal) return;
    reporting = 0;
    last_replace = replace;
    if (!resume && !nselected && view != TRACKS && view != ARTIST_ALBUMS) {
        ds_status_text("Select items using the circles");
        return;
    }
    atomic_store(&ds_abort_job, 0);
    pthread_mutex_lock(&ds_shared.mu);
    if (nselected) {
        ds_shared.npicks = nselected;
    } else {
        memset(&ds_shared.picks[0], 0, sizeof ds_shared.picks[0]);
        ds_shared.picks[0].kind = view == TRACKS ? ALBUMS : ARTISTS;
        snprintf(ds_shared.picks[0].id, sizeof ds_shared.picks[0].id, "%s", current.id);
        snprintf(ds_shared.picks[0].name, sizeof ds_shared.picks[0].name, "%s",
                          captions[level]);
        ds_shared.npicks = 1;
    }
    current.generation = ++next_generation;
    window_pending = 0;
    copying = 1;
    ds_shared.req = current;
    ds_shared.replace = replace;
    ds_shared.resume = resume;
    ds_shared.saved = 0;
    ds_shared.byte_done = ds_shared.byte_total = 0;
    ds_shared.command = 2;
    pthread_cond_signal(&ds_shared.wake);
    ds_shared.busy = 1;
    ds_shared.done = 0;
    snprintf(ds_shared.message, sizeof ds_shared.message, "%s", atomic_load(&ds_source) == DS_SMB ? "Checking selected files..." : "Checking missing tracks...");
    pthread_mutex_unlock(&ds_shared.mu);
    busy = 1;
    render();
}
static void close_choice(void) {
    if (choice) {
        lv_obj_delete(choice);
        choice = NULL;
    }
}
static void choose_download(lv_event_t *e) {
    int replace = (int)(intptr_t)lv_event_get_user_data(e);
    close_choice();
    start_download(replace, 0);
}
static void dismiss_choice(lv_event_t *e) {
    (void)e;
    close_choice();
}
static void download_cb(lv_event_t *e) {
    (void)e;
    if (busy) {
        atomic_store(&ds_abort_job, 1);
        return;
    }
    if (fatal || !nselected) return;
    if (choice) return;
    choice = lv_obj_create(root);
    lv_obj_remove_style_all(choice);
    lv_obj_set_size(choice, 360, 360);
    lv_obj_set_style_bg_color(choice, TC(SCRIM), 0);
    lv_obj_set_style_bg_opa(choice, LV_OPA_80, 0);
    lv_obj_add_flag(choice, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(choice, LV_OBJ_FLAG_SCROLLABLE);
    kit_keep(choice);
    lv_obj_t *p = lv_obj_create(choice);
    lv_obj_remove_style_all(p);
    lv_obj_set_size(p, 284, 218);
    lv_obj_center(p);
    lv_obj_set_style_bg_color(p, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(p, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(p, blocks() ? 0 : 24, 0);
    kit_keep(p);
    lv_obj_t *l = label(p, "Download selection", 12, 12, 260, TF(UI_22));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    button(p, "Missing only", 26, 49, 232, 43, choose_download, (void *)0);
    button(p, "Download again", 26, 102, 232, 43, choose_download, (void *)1);
    button(p, "Cancel", 70, 159, 144, 40, dismiss_choice, NULL);
}
static void clear_cb(lv_event_t *e) {
    (void)e;
    if (busy)
        return;
    nselected = 0;
    selecting = 0;
    refresh_selection();
}
static void select_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (busy || i < 0 || i >= nrows) return;

    selecting = 1;
    toggle(&rows[i]);
    refresh_selection();
}
static void jump_to_letter(char c) {
    az_close();
    if (busy) return;
    request_t req = current;
    req.offset = 0;
    req.scroll_y = 0;
    req.letter = c;
    req.jump = 1;
    request(req);
}
static void curve_rows(void) {
    curvelist_update(&list_curve);
    for (int i = 0; i < PAGE; i++) {
        lv_obj_t *r = row_pool[i];
        if (!r || lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN)) continue;
        /* Fit both ends to the actual round glass; no unused right-hand column. */
        lv_area_t a;
        lv_obj_get_coords(r, &a);
        int far = abs(a.y1-180) > abs(a.y2-180) ? abs(a.y1-180) : abs(a.y2-180);
        int half = far < 176 ? (int)sqrtf((float)(176*176-far*far)) : 40;
        int left = 180-half+8, right = 180+half-8;
        /* Preserve the scroll-marker lane on either handedness. */
        if (disco_mirror()) {
            if (right > 330) right = 330;
        } else if (left < 30) left = 30;
        int w = right-left;
        if (w < 80) w = 80;
        lv_obj_set_style_translate_x(r, 0, 0);
        lv_obj_set_x(r, left-8);
        lv_obj_set_width(r, w);
        lv_obj_set_x(lv_obj_get_child(r, 0), 12);
        lv_obj_set_width(lv_obj_get_child(r, 0), w-60);
    }
    positions();
}
static void curved(lv_event_t *e) {
    (void)e;
    if (!rendering && view != HOME) curve_rows();
}
static void positions(void) {
    if (!az || view == HOME) return;
    int total = lv_obj_get_scroll_y(content)+lv_obj_get_scroll_bottom(content), y = lv_obj_get_scroll_y(content);
    float f = total > 0 ? (float)y/total : 0;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    char c = 'A';
    int i = y/ROW_STEP-offset;
    if (i >= 0 && i < nrows) {
        unsigned char k = rows[i].name[0];
        c = k >= 'a' && k <= 'z' ? k-32 : k >= 'A' && k <= 'Z' ? k : '#';
    }
    float a = (212-64*f)*3.14159265f/180;
    int x = blocks() ? 30 : disco_mx((int)(180+153*cosf(a))-14, 28)+14;
    azjump_position(&alphabet, c, x, blocks() ? 108+(int)(140*f) : (int)(180+153*sinf(a)));
}
static void update_title(void) {
    if (!heading) return;
    char b[STR];
    if (nselected) snprintf(b, sizeof b, "%d picked", nselected);
    else snprintf(b, sizeof b, "%s", view == ARTISTS ? "Artists" : view == ARTIST_ALBUMS ? "Albums" : captions[level]);
    theme_title_text(heading, b);
    /* Dynamic titles may step down a face: centre the new face rather than
    * retaining the shared title helper's old baseline padding. */
    const lv_font_t *f = lv_obj_get_style_text_font(heading, 0);
    int h = lv_font_get_line_height(f);
    lv_obj_set_style_pad_top(heading, 0, 0);
    lv_obj_set_y(heading, title_cy-h/2);
    lv_obj_set_height(heading, h);
}
static void download_text(void) {
    char text[80];
    if (busy)
        strcpy(text, "Cancel");
    else if (nselected)
        snprintf(text, sizeof text, "Download (%d)", nselected);
    else
        strcpy(text, "Download");
    if (set_text(lv_obj_get_child(download, 0), text))
        app_theme_button(download, 0); /* Fit the changed selection count too. */
    const lv_font_t *font = TF(UI_24);
    for (int i = 0; i < 4; i++) {
        lv_point_t size;
        lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (size.x <= lv_obj_get_width(download)-16) break;
        const lv_font_t *next = theme_font_smaller(font);
        if (!next || next == font) break;
        font = next;
    }
    lv_obj_set_style_text_font(lv_obj_get_child(download, 0), font, 0);
    lv_obj_set_width(heading, nselected && !pivot() ? themed()->column ? 94 : 118 : title_width);
    if ((selecting || nselected) && view != HOME && !busy)
        lv_obj_remove_flag(clearbtn, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(clearbtn, LV_OBJ_FLAG_HIDDEN);
    if (view == HOME || fatal)
        lv_obj_add_flag(download, LV_OBJ_FLAG_HIDDEN);
    else if (nselected || busy)
        lv_obj_remove_flag(download, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(download, LV_OBJ_FLAG_HIDDEN);
}
static void refresh_selection(void) {
    /* Touch feedback changes styles only: no list rebuild, no scroll jump,
   * and no deletion of the object currently dispatching the touch event. */
    if (!busy && !fatal && !reporting && view != HOME) {
        for (int i = 0; i < nrows; i++) {
            lv_obj_t *row = lv_obj_get_child(content, i);
            if (!row)
                break;
            int picked = pick_index(&rows[i]) >= 0;
            lv_obj_set_style_bg_opa(row, picked ? LV_OPA_30 : LV_OPA_TRANSP, 0);
            lv_obj_set_style_outline_width(row, picked ? 1 : 0, 0);
            lv_obj_set_style_outline_color(row, TC(ACCENT_PRIMARY), 0);
            lv_obj_t *mark = lv_obj_get_child(row, 2);
            lv_obj_t *circle = lv_obj_get_child(mark, 0);
            lv_obj_t *dot = lv_obj_get_child(circle, 0);
            int local = rows[i].local > 0;
            lv_obj_t *name = lv_obj_get_child(row, 0);
            lv_label_set_long_mode(name, picked ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
            lv_obj_set_style_border_color(circle, local ? TC(STATUS_SUCCESS) : picked ? TC(ACCENT_PRIMARY) : TC(TEXT_SECONDARY), 0);
            lv_obj_set_style_bg_color(circle, local ? TC(TEXT_MUTED) : TC(ACCENT_PRIMARY), 0);
            lv_obj_set_style_bg_opa(circle, LV_OPA_TRANSP, 0);
            lv_obj_set_style_border_width(circle, picked ? 3 : 2, 0);
            lv_label_set_text(dot, rows[i].local == 1 ? LV_SYMBOL_SD_CARD : LV_SYMBOL_OK);
            lv_obj_set_style_text_color(dot, local ? TC(STATUS_SUCCESS) : TC(ACCENT_PRIMARY), 0);
            if (rows[i].local == 1 && picked) lv_label_set_text(dot, LV_SYMBOL_SD_CARD);
            lv_obj_center(dot);
            lv_obj_t *stamp = lv_obj_get_child(circle, 1);
            if (stamp) {
                lv_obj_set_style_text_color(stamp, TC(STATUS_SUCCESS), 0);
                if (picked && rows[i].local == 1) lv_obj_remove_flag(stamp, LV_OBJ_FLAG_HIDDEN);
                else lv_obj_add_flag(stamp, LV_OBJ_FLAG_HIDDEN);
            }
            if (picked || local) lv_obj_remove_flag(dot, LV_OBJ_FLAG_HIDDEN);
            else lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
        }
    }
    selecting = nselected > 0;
    update_title();
    download_text();
    lv_obj_set_style_pad_bottom(content, nselected ? 100 : 44, 0);
    if (az) azjump_show(&alphabet, view != HOME && view != TRACKS && !busy && !reporting && !fatal && !selecting);
}
static void row_create(int i) {
    lv_obj_t *row = row_pool[i] = lv_obj_create(content);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 276, ROW_STEP-4);
    lv_obj_add_flag(row, LV_OBJ_FLAG_USER_1|LV_OBJ_FLAG_IGNORE_LAYOUT);
    kit_keep(row);
    lv_obj_set_style_bg_color(row, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, TC(BORDER), 0);
    lv_obj_set_style_bg_color(row, TC(LIST_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(row, 255, LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    const lv_font_t *row_font = blocks() ? TF(USER_18) : ui_font_cjk(16+2*theme_font_size());
    int text_h = lv_font_get_line_height(row_font);
    lv_obj_t *name = label(row, "", 12, (ROW_STEP-4-text_h)/2, 222, row_font);
    lv_obj_set_height(name, text_h);
    kit_keep(name); /* keep the selected row's horizontal marquee */
    lv_obj_t *unused = label(row, "", 0, 0, 1, TF(UI_14));
    lv_obj_add_flag(unused, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *mark = lv_obj_create(row);
    lv_obj_remove_style_all(mark);
    lv_obj_set_size(mark, 44, ROW_STEP-4);
    lv_obj_align(mark, LV_ALIGN_RIGHT_MID, 0, 0);
    lv_obj_remove_flag(mark, LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_add_flag(mark, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(mark, select_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
    lv_obj_add_event_cb(mark, select_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);
    lv_obj_t *circle = lv_obj_create(mark);
    lv_obj_remove_style_all(circle);
    lv_obj_set_size(circle, 30, 30);
    lv_obj_center(circle);
    lv_obj_set_style_radius(circle, blocks() ? 0 : LV_RADIUS_CIRCLE, 0);
    kit_keep(circle);
    lv_obj_set_style_border_width(circle, 2, 0);
    lv_obj_remove_flag(circle, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *dot = lv_label_create(circle);
    lv_label_set_text(dot, LV_SYMBOL_OK);
    lv_obj_set_style_text_font(dot, TF(UI_14), 0);
    lv_obj_center(dot);
    kit_keep(dot);
    lv_obj_t *stamp = lv_label_create(circle);
    lv_label_set_text(stamp, LV_SYMBOL_OK);
    lv_obj_set_style_text_font(stamp, TF(UI_14), 0);
    lv_obj_align(stamp, LV_ALIGN_BOTTOM_RIGHT, 5, 3);
    lv_obj_add_flag(stamp, LV_OBJ_FLAG_HIDDEN);
    kit_keep(stamp);
    lv_obj_add_event_cb(row, row_event, LV_EVENT_ALL, (void *)(intptr_t)i);

}
static void render_window(void) {
    rendering = 1;
    for (int i = 0; i < PAGE; i++) {
        lv_obj_t *row = row_pool[i];
        if (!row) continue;
        if (i >= nrows) {
            lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_y(row, (offset+i)*ROW_STEP);
        if (rows[i].kind == SMB_DIR) {
            char text[STR+2];
            snprintf(text, sizeof text, "%s/", rows[i].name);
            set_text(lv_obj_get_child(row, 0), text);
        }
        else set_text(lv_obj_get_child(row, 0), rows[i].name);
    }
    if (list_extent) lv_obj_set_y(list_extent, total_rows ? total_rows*ROW_STEP-1 : 0);
    refresh_selection();
    lv_obj_update_layout(content);
    curve_rows();
    rendering = 0;
}
/* ---- the one-disc page: start, a running download, its result */
static int stage_on(void) {
    return view == HOME || fatal || reporting || (busy && copying);
}
static void lines(const char *text, char out[3][160]) {
    for (int i = 0; i < 3; i++) {
        size_t n = strcspn(text, "\n");
        snprintf(out[i], 160, "%.*s", (int)n, text);
        text += n;
        if (*text) text++;
    }
}
static int offline(const char *text) {
    return !strncmp(text, "Cannot", 6);
}
/* Wi-Fi and Bluetooth share one 2.4 GHz radio, and a download keeps it busy. Only said when it matters. */
static int bluetooth_sound(void) {
    return preview_mode ? preview_bt : ui_route_mac()[0] != 0;
}
/* Braun's panel and Tide's water begin below the switch, or their edge would cross it */
static int switch_shows;
static void stage_ground(int sources) {
    if (sources == switch_shows) return;
    switch_shows = sources;
    if (plate()) {                                            /* its panel is the lowest child: curvelist_attach() */
        int y = sources ? 76 : lv_obj_get_style_y(content, 0)-6;
        lv_obj_set_y(lv_obj_get_child(root, 0), y);
    }
    if (own_theme() && own_theme()->list) own_theme()->list(root, 0, 0);
}
int discshelf_switch_shows(void) {
    return switch_shows;
}
static void stage_update(void) {
    char text[256], part[3][160], amount[96], percent[16];
    int64_t bytes, total;
    unsigned transfer;
    int smb = atomic_load(&ds_source) == DS_SMB;
    pthread_mutex_lock(&ds_shared.mu);
    snprintf(text, sizeof text, "%s", ds_shared.message);
    bytes = ds_shared.byte_done;
    total = ds_shared.byte_total;
    transfer = ds_shared.transfer_serial;
    pthread_mutex_unlock(&ds_shared.mu);
    shelf_face_t f = {.top = "Disc Shelf", .side = smb, .done = -1};
    if (busy && copying) {
        lines(text, part);
        f.top = smb ? "Downloading from SMB" : "Downloading from Navidrome";
        f.line[0] = !strncmp(part[0], "Downloading ", 12) ? part[0]+12 : part[0];
        f.line[1] = "";
        f.line[2] = part[1];
        if (bluetooth_sound()) f.top = "Bluetooth may skip";
        f.lit = f.moving = 1;
        f.done = 0;
        f.button = atomic_load(&ds_abort_job) ? "Stopping..." : "Stop";
        f.quiet = 1;
        f.foot = "Hide";
        if (total > 0) {
            int done = bytes >= total ? 1000 : (int)(bytes*1000/total);
            double speed = progress_speed(transfer, bytes, lv_tick_get());
            int n = snprintf(amount, sizeof amount, "%.1f of %.1f MB", bytes/1048576.0, total/1048576.0);
            if (speed >= 0) snprintf(amount+n, sizeof amount-n, ", %.1f MB/s", speed/1048576);
            snprintf(percent, sizeof percent, "%d%%", done/10);
            f.done = done;
            f.mid = percent;
            f.line[1] = amount;
        } else download_speed.active = 0;
    } else if (reporting) {
        int whole = report_result == 1;
        lines(report_message, part);
        for (int i = 0; i < 3; i++) f.line[i] = part[i];
        f.mid = whole ? LV_SYMBOL_OK : LV_SYMBOL_PAUSE;
        f.lit = whole;
        f.button = !whole ? "Continue" : report_saved ? "Rescan library" : "OK";
        f.foot = whole && !report_saved ? NULL : smb ? "Back to files" : "Back to music";
    } else {
        f.sources = 1;
        f.foot = LV_SYMBOL_SETTINGS;
        f.line[1] = about.server;
        if (switching || (busy && !fatal)) {
            f.line[0] = "Connecting...";
            f.lit = f.moving = 1;
        } else if (!about.ready) {
            f.line[0] = "Not set up yet";
            f.line[1] = smb ? "Music from a shared folder" : "Music from your server";
            f.button = "Set up";
        } else if (fatal || offline(text)) {
            f.line[0] = fatal ? "Can't start" : "Can't connect";
            f.line[1] = fatal ? report_message : text;
            f.button = "Try again";
        } else {
            f.line[0] = smb ? "Your files" : "Your collection";
            if (smb && about.share[0]) {
                snprintf(amount, sizeof amount, "%.40s on %.40s", about.share, about.server);
                f.line[1] = amount;
            }
            if (bluetooth_sound()) f.line[1] = "May disturb Bluetooth";
            f.lit = 1;
            f.button = "Browse";
        }
    }
    shelf_stage_show(&f);
    stage_ground(f.sources);
}
static void report_close(void) {
    reporting = 0;
    if (view == HOME) render();
    else request(current);
}
static void stage_button(void) {
    if (switching) return;
    if (busy && copying) {
        atomic_store(&ds_abort_job, 1);
        stage_update();
    } else if (reporting) {
        if (report_result != 1) start_download(last_replace, 1);
        else {
            if (report_saved) {
                unscanned = 0;
                fileops_rescan();
            }
            report_close();
        }
    } else if (!about.ready) settings_open();
    else if (fatal) settings_saved();                         /* start over */
    else browse_start();
}
static void stage_foot(void) {
    if (busy && copying) screen_back();                       /* it goes on in the background */
    else if (reporting) report_close();
    else settings_open();
}
static void stage_source(int side) {
    if (copying && busy) return;
    char msg[200];
    if (preview_mode) atomic_store(&ds_source, side);
    else if (!ds_setup_switch(side, msg, sizeof msg)) {
        ui_toast(msg);
        return;
    } else {
        switching = 1;
        atomic_store(&ds_source, side);
        settings_saved();
    }
    ds_setup_about(&about);
    stage_update();
}
static void render(void) {
    az_close();
    rendering = 1;
    if (stage_on()) {
        lv_obj_t *list[] = {content, heading, backbtn, az, clearbtn, note, download};
        for (unsigned i = 0; i < sizeof list/sizeof *list; i++) lv_obj_add_flag(list[i], LV_OBJ_FLAG_HIDDEN);
        for (int i = 0; i < 8 && header_more[i]; i++) lv_obj_add_flag(header_more[i], LV_OBJ_FLAG_HIDDEN);
        for (int k = 0; k < 11; k++) if (list_curve.dot[k]) lv_obj_add_flag(list_curve.dot[k], LV_OBJ_FLAG_HIDDEN);
        shelf_stage_visible(1);
        stage_update();
        rendering = 0;
        return;
    }
    shelf_stage_visible(0);
    stage_ground(0);
    for (int i = 0; i < 8 && header_more[i]; i++) lv_obj_remove_flag(header_more[i], LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(content, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(heading, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(backbtn, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(note, LV_OBJ_FLAG_HIDDEN);
    char caption[STR];
    const char *base = view == ARTISTS ? "Artists" : view == ARTIST_ALBUMS || view == ALBUMS ? "Albums" : captions[level];
    if (current.letter && view != TRACKS) snprintf(caption, sizeof caption, "%.480s - %c", base, current.letter);
    else snprintf(caption, sizeof caption, "%s", base);
    update_title();
    lv_obj_remove_flag(az, LV_OBJ_FLAG_HIDDEN);
    if (view == TRACKS || busy) lv_obj_add_flag(az, LV_OBJ_FLAG_HIDDEN);
    memset(row_pool, 0, sizeof row_pool);
    lv_obj_clean(content);
    list_extent = NULL;
    progress_label = NULL;
    if (busy) {
        progress_label = label(content, "Loading...", 44, 76, 256, TF(UI_20));
        kit_keep(progress_label);
        lv_obj_set_style_text_align(progress_label, LV_TEXT_ALIGN_CENTER, 0);
    } else {
        for (int i = 0; i < PAGE; i++) row_create(i);
        list_extent = lv_obj_create(content);
        lv_obj_remove_style_all(list_extent);
        lv_obj_set_size(list_extent, 1, 1);
        lv_obj_remove_flag(list_extent, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        render_window();
        lv_obj_scroll_to_y(content, current.scroll_y, LV_ANIM_OFF);
        lv_obj_update_layout(content);
        curve_rows();
        if (!total_rows) {
            lv_obj_remove_flag(note, LV_OBJ_FLAG_HIDDEN);
            set_text(note, browse_message[0] ? browse_message : "No matching results");
        }
    }
    download_text();
    rendering = 0;
}

static void tick(lv_timer_t *timer) {
    (void)timer;
    if (az_open()) return;
    /* Keep a row under the finger stable while a viewport result is delivered. */
    for (lv_indev_t *in = lv_indev_get_next(NULL); in; in = lv_indev_get_next(in)) if (lv_indev_get_state(in) == LV_INDEV_STATE_PRESSED) return;
    int redraw = 0;
    char text[256];
    int b;
    pthread_mutex_lock(&ds_shared.mu);
    b = ds_shared.busy;
    snprintf(text, sizeof text, "%s", ds_shared.message);
    if (ds_shared.revision != revision) {
        revision = ds_shared.revision;
        if (ds_shared.result_generation == current.generation || ds_shared.fatal) {
            window_delivery = window_pending && !b && !ds_shared.done && ds_shared.view == view && ds_shared.total_count > 0;
            snprintf(browse_message, sizeof browse_message, "%s", text);
            window_pending = 0;
            fatal = ds_shared.fatal;
            nrows = ds_shared.count;
            total_rows = ds_shared.total_count;
            memcpy(rows, ds_shared.rows, nrows*sizeof *rows);
            offset = ds_shared.offset;
            current.offset = offset;
            if (current.jump) {
                current.scroll_y = offset*ROW_STEP;
                current.jump = 0;
            }
            if (view != HOME) current.letter = ds_shared.letter;
            if (fatal) snprintf(report_message, sizeof report_message, "%s", text);
            if (ds_shared.done) {
                reporting = 1;
                report_result = ds_shared.done;
                report_saved = ds_shared.saved;
                unscanned += report_saved;
                snprintf(report_message, sizeof report_message, "%s", text);
                if (ds_shared.done == 1) {
                    nselected = 0;
                    selecting = 0;
                }
            }
            busy = b;
            redraw = 1;
        }
    }
    pthread_mutex_unlock(&ds_shared.mu);
    if (redraw) {
        if (window_delivery && row_pool[0]) render_window();
        else render();
    }
    if (stage_on()) stage_update();
    else if (progress_label && busy) set_text(progress_label, text);
    if (!busy) {
        download_speed.active = 0;
        if (view != HOME) scroll_page(NULL);
    }
}

static void build(void) {
    root = host_root;
    switch_shows = 0;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    static const shelf_stage_cb_t CB = {stage_button, stage_foot, stage_source};
    shelf_stage_create(root, &CB);
    uint32_t before = lv_obj_get_child_count(root);
    heading = ui_header_cb(root, "Disc Shelf", back_cb);
    title_width = lv_obj_get_style_width(heading, 0);
    int hx = 140, hw = 136, more = 0;
    memset(header_more, 0, sizeof header_more);
    if (lv_obj_get_index(heading) > (int32_t)before) {
        /* The header made its back button just before the title: one top navigation line in every
     * theme, with matched visual centres. */
        backbtn = lv_obj_get_child(root, lv_obj_get_index(heading)-1);
        lv_obj_set_pos(backbtn, 92, 24);
        lv_obj_set_size(backbtn, 40, 40);
        lv_obj_t *back_icon = lv_obj_get_child(backbtn, 0);
        lv_obj_center(back_icon);
        for (uint32_t i = before; i < lv_obj_get_child_count(root) && more < 8; i++) {
            lv_obj_t *c = lv_obj_get_child(root, i);
            if (c != heading && c != backbtn) header_more[more++] = c;
        }
    } else {
        /* The header made its back control after the title (Zune pivot: ring + hit target). Group those in a
     * transparent box so they hide and show as one back button. The child before the title is the landing
     * group here, which must never be treated as the back button (it blanked the whole home page). */
        lv_obj_t *made[8];
        int n = 0;
        for (uint32_t i = before; i < lv_obj_get_child_count(root) && n < 8; i++) {
            lv_obj_t *c = lv_obj_get_child(root, i);
            if (c != heading) made[n++] = c;
        }
        backbtn = lv_obj_create(root);
        lv_obj_remove_style_all(backbtn);
        kit_keep(backbtn);
        lv_obj_set_pos(backbtn, 0, 0);
        lv_obj_set_size(backbtn, 360, 100);
        lv_obj_remove_flag(backbtn, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        for (int i = 0; i < n; i++) lv_obj_set_parent(made[i], backbtn);
        hx = lv_obj_get_style_x(heading, 0);
        hw = 300-hx;
        /* centre the title on the ring (the first thing made after it), as on Zune's other pivot pages */
        if (n) title_cy = lv_obj_get_style_y(made[0], 0)+lv_obj_get_style_height(made[0], 0)/2;
    }
    lv_obj_set_pos(heading, hx, title_cy-lv_font_get_line_height(lv_obj_get_style_text_font(heading, 0))/2);
    lv_obj_set_size(heading, hw, lv_font_get_line_height(lv_obj_get_style_text_font(heading, 0)));
    lv_obj_set_style_text_align(heading, LV_TEXT_ALIGN_LEFT, 0);
    lv_label_set_long_mode(heading, LV_LABEL_LONG_DOT);
    title_width = hw;
    content = lv_obj_create(root);
    lv_obj_remove_style_all(content);
    lv_obj_set_pos(content, 8, pivot() ? 92 : 70);            /* below Zune's taller title */
    lv_obj_set_size(content, 344, pivot() ? 230 : 252);
    lv_obj_set_style_pad_bottom(content, 44, 0);
    curvelist_attach(&list_curve, content, root, 276);
    lv_obj_set_layout(content, LV_LAYOUT_NONE);
    kit_keep(content);
    lv_obj_set_scroll_dir(content, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(content, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(content, curved, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(content, scroll_page, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(content, scroll_page, LV_EVENT_SCROLL_END, NULL);
    note =
            label(root, "Checking local library...", 54, 176, 252, TF(UI_20));
    lv_obj_set_height(note, 70);
    lv_label_set_long_mode(note, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(note, LV_TEXT_ALIGN_CENTER, 0);
    download = button(root, "Download", 66, 282, 228, 48, download_cb, NULL);
    azjump_create(&alphabet, root, jump_to_letter, "shelf");
    az = alphabet.btn;
    letters = alphabet.grid;
    clearbtn = button(root, LV_SYMBOL_CLOSE, themed()->column ? 234 : 258, 22, 32, 32, clear_cb, NULL);
    render();

}

void discshelf_create(lv_obj_t *r) {
    host_root = r;
}
void discshelf_open(void) {
    screen_need(SCR_SHELF);
    preview_mode = 0;
    if (rows && !closing) {                                   /* a download went on without the screen */
        away = 0;
        render();
        screen_show(SCR_SHELF);
        return;
    }
    if (rows || ds_context) {
        ui_toast("Disc Shelf is still closing");
        return;
    }
    rows = calloc(PAGE, sizeof *rows);
    if (!rows) {
        ui_toast("Not enough memory");
        return;
    }
    hint_requested = 0;
    view = HOME;
    level = 0;
    nrows = nselected = total_rows = offset = selecting = quit = fatal = reporting = copying = closing = modal_saved = 0;
    away = switching = 0;
    ds_setup_about(&about);
    atomic_store(&ds_source, about.source);
    revision = -1;
    busy = 1;
    current = (request_t){0};
    row_pool[0] = NULL;
    choice = NULL;
    last_tick = 0;
    if (!ds_backend_start("/usr/data/apps/disc-shelf/shelf.conf")) {
        free(rows);
        rows = NULL;
        ui_toast("Cannot start Disc Shelf");
        return;
    }
    build();
    screen_show(SCR_SHELF);
}
int discshelf_back_consumed(void) {
    if (!rows) return 0;
    if (ds_setup_close()) return 1;
    if (choice) {
        close_choice();
        return 1;
    }
    if (az_open()) {
        az_close();
        return 1;
    }
    if (view == HOME || (busy && copying)) return 0;         /* leaving; a download goes on */
    back_cb(NULL);
    return 1;
}
int discshelf_downloading(void) {
    return rows && copying && !closing && (busy || discshelf_busy());
}
void discshelf_stop(void) {
    if (!ds_context) return;
    closing = 1;
    ds_backend_stop();
}
int discshelf_busy(void) {
    if (!ds_context || closing) return 0;
    pthread_mutex_lock(&ds_shared.mu);
    int b = ds_shared.busy;
    pthread_mutex_unlock(&ds_shared.mu);
    return b;
}
/* Left while it was downloading: go on, and say so at the end. Nothing else keeps the app open. */
static void away_tick(void) {
    if (busy && copying) {
        if (discshelf_busy()) return;
        tick(NULL);                                           /* takes the result in */
        if (busy) return;
        char part[3][160];
        lines(report_message, part);
        if (report_result == 1) {
            if (unscanned) fileops_ask_later("Download finished", part[1], "Rescan", fileops_rescan);
            else ui_toast("Download finished, nothing new");
            unscanned = 0;
        } else if (!atomic_load(&ds_abort_job)) {             /* stays open, so that it can be continued */
            fileops_ask_later("Download stopped", part[1], "Show", discshelf_open);
            away = lv_tick_get() | 1;
            return;
        }
        discshelf_stop();
        return;
    }
    if (reporting && report_result != 1 && !atomic_load(&ds_abort_job) && lv_tick_elaps(away) < 10*60*1000) return;
    if (unscanned) {                                          /* left without the rescan */
        char part[64];
        snprintf(part, sizeof part, unscanned == 1 ? "1 new file from Disc Shelf" : "%d new files from Disc Shelf", unscanned);
        fileops_ask_later("Rescan library?", part, "Rescan", fileops_rescan);
        unscanned = 0;
    }
    discshelf_stop();
}
void discshelf_tick(void) {
    if (!ds_context) return;
    if (!preview_mode && !closing) {
        int now = screen_current();
        if (now == SCR_SHELF) away = 0;
        else if (now != SCR_SAVER && now != SCR_QUICK && !away) {
            away = lv_tick_get() | 1;
            if (busy && copying) ui_toast("Downloading in background");
        }
        if (!sd_io_allowed()) {
            if (away && busy && copying) ui_toast("Download stopped");
            discshelf_stop();
        } else if (away) away_tick();
    }
    if (closing) {
        if (!ds_backend_collect()) return;
        ds_setup_close();
        close_choice();
        azjump_destroy(&alphabet);
        shelf_stage_closed();
        lv_obj_clean(host_root);
        memset(&list_curve, 0, sizeof list_curve);
        free(rows);
        rows = NULL;
        root = NULL;
        closing = 0;
        if (restart_after_close && screen_current() == SCR_SHELF) {
            restart_after_close = 0;
            discshelf_open();
        } else {
            restart_after_close = 0;
            ds_session_clear();
        }
        return;
    }
    if (lv_tick_elaps(last_tick) < 200) return;
    last_tick = lv_tick_get();
    if (!ui_display_is_off() && screen_current() == SCR_SHELF) tick(NULL);
    if (!hint_requested && view != HOME && !busy && !fatal && !reporting) {
        hint_requested = 1;
        onboarding_context(HINT_SHELF_PICK);
    }
}

/* Native LVGL fixture: never starts a worker or touches a server/card. */
void discshelf_preview(const char *scene) {
    if (ds_context || rows) return;
    screen_need(SCR_SHELF);
    preview_mode = 1;
    preview_bt = strstr(scene, "-bt") != NULL;
    ds_context = calloc(1, sizeof *ds_context);
    rows = calloc(PAGE, sizeof *rows);
    if (!ds_context || !rows) return;
    pthread_mutex_init(&ds_shared.mu, NULL);
    pthread_cond_init(&ds_shared.wake, NULL);
    busy = fatal = reporting = selecting = nselected = level = offset = closing = 0;
    view = ARTISTS;
    total_rows = 140;
    nrows = PAGE;
    strcpy(captions[0], "Artists");
    atomic_store(&ds_source, !strncmp(scene, "smb-", 4) ? DS_SMB : DS_NAVIDROME);
    if (!strncmp(scene, "smb-", 4)) {
        view = SMB_BROWSER;
        strcpy(captions[0], "Music");
    }
    if (!strcmp(scene, "albums")) {
        view = ARTIST_ALBUMS;
        strcpy(captions[0], "Albums");
    }
    if (!strcmp(scene, "tracks") || !strcmp(scene, "selected") || !strcmp(scene, "dialog")) {
        view = TRACKS;
        strcpy(captions[0], "An album with a very long title");
    }
    const char *tracks[] = {"Everything in Its Right Place", "The Great Gig in the Sky", "A Song with a Longer Name", "How to Disappear Completely", "Treefingers", "Optimistic", "In Limbo", "Morning Bell"};
    const char *albums[] = {"Kid A", "The Dark Side of the Moon", "Mezzanine", "In Rainbows", "Dummy", "Moon Safari", "Bloom", "Music Has the Right to Children"};
    const char *names[] = {"A Perfect Circle", "Air", "Alcest", "Alice in Chains", "Archive", "Aurora", "Beach House", "Boards of Canada"};
    for (int i = 0; i < PAGE; i++) {
        rows[i].kind = view == TRACKS ? TRACKS : view == ARTISTS ? ARTISTS : ALBUMS;
        snprintf(rows[i].id, IDLEN, "fixture-%d", i);
        snprintf(rows[i].name, STR, "%s", view == TRACKS ? tracks[i%8] : view == ARTIST_ALBUMS ? albums[i%8] : names[i%8]);
        rows[i].local = i == 1 ? 1 : i == 2 ? 2 : 0;
    }
    if (atomic_load(&ds_source) == DS_SMB) {
        const char *files[] = {"Albums", "Björk - Live.flac", "Book.m4b", "Favourites", "Midnight City.flac", "Northern Lights.flac", "Playlists", "Readme.txt"};
        for (int i = 0; i < PAGE; i++) {
            snprintf(rows[i].name, STR, "%s", files[i%8]);
            rows[i].kind = i%8 == 0 || i%8 == 3 || i%8 == 6 ? SMB_DIR : SMB_FILE;
        }
    }
    build();
    screen_show(SCR_SHELF);
    about = (ds_about_t){.ready = strcmp(scene, "smb-new") != 0};
    strcpy(about.server, atomic_load(&ds_source) == DS_SMB ? "nas.local" : "music.home");
    if (atomic_load(&ds_source) == DS_SMB) strcpy(about.share, "Music");
    if (strstr(scene, "home") || !strcmp(scene, "smb-new") || !strcmp(scene, "smb-offline")) {
        view = HOME;
        busy = !strcmp(scene, "smb-home-wait");
        if (!strcmp(scene, "smb-offline")) strcpy(ds_shared.message, "Cannot reach nas.local");
        render();
    }
    if (!strncmp(scene, "smb-report-", 11)) {
        copying = reporting = 1;
        report_saved = strcmp(scene+11, "none") ? 12 : 0;
        report_result = strcmp(scene+11, "stopped") ? 1 : 2;
        strcpy(report_message, report_result == 2 ? "Stopped\n7 saved, 1 unfinished" : report_saved ? "Finished\n12 saved, 3 already there" : "Finished\n15 already there");
        render();
    }
    if (strstr(scene, "selected") || strstr(scene, "dialog")) {
        toggle(&rows[0]);
        toggle(&rows[1]);
        toggle(&rows[2]);
        refresh_selection();
        if (strstr(scene, "dialog")) download_cb(NULL);
    }
    if (!strcmp(scene, "setup") || !strcmp(scene, "smb-setup")) {
        view = HOME;
        render();
        ds_setup_open(NULL);
        if (!strcmp(scene, "smb-setup")) {
            ds_setup_preview_source(DS_SMB);
        }
    }
    if (!strcmp(scene, "smb-note")) {                         /* finished while the user is somewhere else */
        screen_show(SCR_NOWPLAYING);
        fileops_ask_later("Download finished", "12 saved, 3 already there", "Rescan", fileops_rescan);
        for (int i = 0; i < 150; i++) {
            lv_tick_inc(10);
            lv_timer_handler();
        }
    }
    if (!strcmp(scene, "download") || !strncmp(scene, "smb-download", 12)) {
        view = TRACKS;
        busy = copying = 1;
        download_speed.active = 0;
        render();
        pthread_mutex_lock(&ds_shared.mu);
        ds_shared.busy = 1;
        ds_shared.byte_done = 37LL*1048576;
        ds_shared.byte_total = 86LL*1048576;
        strcpy(ds_shared.message, "Downloading 04 Northern Lights.flac\n3 saved, 2 already there");
        pthread_mutex_unlock(&ds_shared.mu);
        tick(NULL);
        lv_tick_inc(1000);
        ds_shared.byte_done += 1900*1024;
        tick(NULL);
    }
    if (!strcmp(scene, "grid")) {
        azjump_show(&alphabet, 1);
        lv_obj_send_event(alphabet.btn, LV_EVENT_SHORT_CLICKED, NULL);
    }
    if (!strcmp(scene, "wheel")) {   /* Library seek = wheel: a hold must not open the wheel here, a tap opens the keypad */
        azjump_show(&alphabet, 1);
        lv_obj_send_event(alphabet.btn, LV_EVENT_LONG_PRESSED, NULL);
        assert(!azjump_active());
        lv_obj_send_event(alphabet.btn, LV_EVENT_SHORT_CLICKED, NULL);
        assert(!azjump_active() && !lv_obj_has_flag(letters, LV_OBJ_FLAG_HIDDEN));
        puts("PASS: Disc Shelf keeps the A-Z keypad when Library seek is the wheel");
    }
}

static void settings_saved(void) {
    restart_after_close = 1;
    discshelf_stop();
}
static void settings_open(void) {
    ds_setup_open(settings_saved);
}

int discshelf_test_selected(void) {
    return nselected;
}
lv_obj_t *discshelf_test_list(void) {
    return content;
}
void discshelf_test_reset(void) {
    /* Preview-only cleanup; real lifetimes are owned by the backend completion handshake. */
    if (!preview_mode) return;
    ds_setup_close();
    close_choice();
    azjump_destroy(&alphabet);
    shelf_stage_closed();
    lv_obj_clean(host_root);
    memset(&list_curve, 0, sizeof list_curve);
    free(rows);
    rows = NULL;
    pthread_cond_destroy(&ds_shared.wake);
    pthread_mutex_destroy(&ds_shared.mu);
    free(ds_context);
    ds_context = NULL;
    root = NULL;
    preview_mode = 0;
}
