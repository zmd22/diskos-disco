/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screens.h"
#include "zune_dial.h"
#include "azjump.h"
#include <ctype.h>
#include "vlist.h"
#include "curvelist.h"
#include "theme.h"
#include "theme_kit.h"
#include "sdio.h"
#include "folderbrowser.h"
#include "musicdb.h"
#include "scanner.h"
#include "multipick.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>

/* File/folder browser (SCR_FOLDER).
 *
 * Parity item L24: a browsable directory tree of the SD card (mounted at
 * /tmp/sdcard), so a user can navigate folders and reach a track by its file
 * location rather than only by catalog axis (Songs/Albums/Artists/...).
 *
 * WHAT WORKS
 *   - Full folder navigation: folders (sorted first) then audio files (.mp3 /
 *     .flac / .wav, the set diskOS indexes - see scanner.c is_audio). Tap a
 *     folder to descend; the header back-chevron ascends one level and, at the
 *     SD root, leaves the screen.
 *   - Tap an audio file to PLAY that exact track. The file is matched to its
 *     library row by absolute path (the scanner stores PATH as the full
 *     /tmp/sdcard/... path), and playback runs in the all-songs scope via the
 *     same proven path a Songs-view / Search tap uses (ui_play_song_by_path).
 *   - SACD .iso images the library has IS_ISO rows for, and .cue sheets, are listed too. Tapping one plays that
 *     file's tracks (SONG rows by PATH, TRACK order) as the exact type-5 queue the album drill uses (ui_play_plan).
 *     A sheet names its audio file(s) in FILE lines; the tracks live under that audio PATH.
 *
 * FOLDER QUEUE (stock parity, deliberately not done here)
 *   Stock V2.57 plays a tapped file as a queue of its folder: 0100 list type 4
 *   with the directory path (docs/COMMAND_MAP.md, live-verified 2026-09-29). The
 *   player scans that directory itself (not recursive) and orders the rows with
 *   its own ICU collation, then starts at a 0-based row index into that list.
 *   That order cannot be reproduced here (no ICU, and non-audio entries take a
 *   slot), so a computed start index could play the wrong track. Until the
 *   player's order can be read back exactly we play the tapped file alone, in
 *   the all-songs scope, via ui_play_song_by_path. A file that is not in the
 *   library DB reports "Not in library" instead of playing.
 */

#define FB_ROOT        "/tmp/sdcard"
#define FB_MAXPATH     1024
#define FB_NAMELEN     256
/* Memory-safe ceiling on entries kept per folder. Folders are always retained (scan pass 0);
 * files fill the rest, so a flat music folder of a few thousand tracks shows in full. True
 * unlimited would need a row-recycling virtual list, which this device's RAM does not favour. */
#define FB_MAX_ENTRIES 4000

#define FB_K_AUDIO 0
#define FB_K_ISO   1     /* SACD image the library has IS_ISO rows for: opens its tracks */
#define FB_K_CUE   2     /* .cue sheet: opens the tracks of the file(s) it names */
typedef struct {
    char name[FB_NAMELEN];
    int  is_dir;
    int  kind;           /* FB_K_* for files */
} fb_entry_t;

static char        g_dir[FB_MAXPATH];
static fb_entry_t *g_ent;                  /* grown on demand up to FB_MAX_ENTRIES */
static int         g_nent, g_ent_cap;
static lv_obj_t   *g_list;
static lv_obj_t   *g_title;
static lv_timer_t *g_fb_fill;              /* incremental row builder (avoids a long open stall) */
static int         g_fb_i;                 /* next entry index to render */

/* audio files diskOS can play - mirror scanner.c is_audio() exactly. */
static int fb_has_ext(const char *name, const char *ext) {
    size_t nl = strlen(name), el = strlen(ext);
    return nl > el && !strcasecmp(name + nl - el, ext);
}
static int fb_is_audio(const char *name) {
    /* mirror scanner.c is_audio()'s music set (SONG-resident, folder-playable). .m4b is intentionally
     * NOT here: audiobooks are isolated in their own BOOKS table + Books menu, out of the folder queue. */
    return fb_has_ext(name, ".mp3") || fb_has_ext(name, ".flac")
        || fb_has_ext(name, ".wav") || fb_has_ext(name, ".m4a")
        /* the scanner's other formats (stock V2.57's list): a file Files shows must be one the scanner indexes */
        || fb_has_ext(name, ".aac") || fb_has_ext(name, ".ogg") || fb_has_ext(name, ".ape")
        || fb_has_ext(name, ".aif") || fb_has_ext(name, ".aiff") || fb_has_ext(name, ".wma")
        || fb_has_ext(name, ".dsf") || fb_has_ext(name, ".dff") || fb_has_ext(name, ".dts")
        || fb_has_ext(name, ".opus") || fb_has_ext(name, ".oga");
}

/* folders first, then files; case-insensitive within each group. */
static int fb_cmp(const void *a, const void *b) {
    const fb_entry_t *x = a, *y = b;
    if (x->is_dir != y->is_dir) return y->is_dir - x->is_dir;   /* dir(1) sorts before file(0) */
    return strcasecmp(x->name, y->name);
}

/* Scan g_dir into g_ent[]. Guards against unstat-able junk and over-long paths
 * the same way scanner.c walk() does: a failed lstat on one entry skips that
 * entry, it never aborts the listing. */
static void fb_fill_stop(void) {
    if (g_fb_fill) {
        lv_timer_del(g_fb_fill);
        g_fb_fill = NULL;
    }
}

static void fb_scan_leased(void) {
    fb_fill_stop();                        /* a rescan invalidates any in-flight incremental render */
    g_nent = 0;
    DIR *d = opendir(g_dir);
    if (!d) return;
    struct dirent *e;
    /* Two passes so a user's folders are NEVER dropped by the entry cap in a huge directory:
     * pass 0 admits every subdirectory, pass 1 fills the remaining budget with audio files.
     * A flat Music/ with thousands of files (the user's has 3277) otherwise pushed folders past
     * FB_MAX_ENTRIES in readdir order and hid them entirely, because the folders-first ordering
     * only happens in the post-scan sort. We classify from the dirent d_type when the FS provides
     * it (exfat does) and fall back to lstat only on DT_UNKNOWN, so the extra pass adds no stat()
     * cost on the normal path. */
    for (int pass = 0; pass < 2; pass++) {
        for (errno = 0; (e = readdir(d)); errno = 0) {
            const char *nm = e->d_name;
            if (nm[0] == '.' && (nm[1] == 0 || (nm[1] == '.' && nm[2] == 0))) continue;  /* skip . and .. */
            if (g_nent >= FB_MAX_ENTRIES) break;
            if (g_nent >= g_ent_cap) {                          /* grow the entry array as needed */
                int nc = g_ent_cap ? g_ent_cap * 2 : 128;
                if (nc > FB_MAX_ENTRIES) nc = FB_MAX_ENTRIES;
                fb_entry_t *ne = realloc(g_ent, (size_t)nc * sizeof *g_ent);
                if (!ne) break;                                /* OOM: keep what we have, never crash */
                g_ent = ne;
                g_ent_cap = nc;
            }

            int is_dir;
            if (e->d_type == DT_DIR)      is_dir = 1;
            else if (e->d_type == DT_REG) is_dir = 0;
            else {                                            /* DT_UNKNOWN/other: stat to classify */
                char path[FB_MAXPATH];
                int pn = snprintf(path, sizeof path, "%s/%s", g_dir, nm);
                if (pn <= 0 || pn >= (int)sizeof path) continue;   /* path too long - skip */
                struct stat st;
                if (lstat(path, &st) != 0) continue;           /* orphaned / unreadable - skip (never fatal) */
                if (S_ISDIR(st.st_mode)) is_dir = 1;
                else if (S_ISREG(st.st_mode)) is_dir = 0;
                else continue;                                /* not a folder or a regular file */
            }
            if (is_dir != (pass == 0)) continue;               /* pass 0 = dirs only, pass 1 = files only */
            int kind = FB_K_AUDIO;
            if (!is_dir && !fb_is_audio(nm)) {                  /* files: audio we can play, indexed .iso images, .cue sheets */
                if (fb_has_ext(nm, ".cue")) kind = FB_K_CUE;
                else if (fb_has_ext(nm, ".iso")) {
                    char ip[FB_MAXPATH];
                    int pn = snprintf(ip, sizeof ip, "%s/%s", g_dir, nm);
                    if (pn <= 0 || pn >= (int)sizeof ip || mdb_subtrack_count(ip, 1) <= 0) continue;
                    kind = FB_K_ISO;
                } else continue;
            }

            fb_entry_t *slot = &g_ent[g_nent];
            snprintf(slot->name, sizeof slot->name, "%s", nm);
            slot->is_dir = is_dir;
            slot->kind = kind;
            g_nent++;
        }
        if (pass == 0) rewinddir(d);
    }
    closedir(d);
    if (g_nent > 1) qsort(g_ent, g_nent, sizeof g_ent[0], fb_cmp);
}

static void fb_scan(void) {
    if (!sd_io_begin()) {
        fb_fill_stop();
        g_nent = 0;
        return;
    }
    fb_scan_leased();
    sd_io_end();
}
static const char *fb_basename(const char *p) {
    const char *s = strrchr(p, '/');
    return (s && s[1]) ? s + 1 : p;
}

static void fb_empty_label(const char *msg) {
    if (th_zune()) {
        zune_empty(g_list, msg, !strcmp(msg, "No SD card") ? "insert a microsd card with your music. the library rescans automatically." : NULL);
        return;
    }
    lv_obj_t *l = lv_label_create(g_list);
    lv_label_set_text(l, msg);
    lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
    lv_obj_set_style_text_font(l, TF(UI_16), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
}

#define FB_ROW_W 268
#define FB_ROW_H TH_ROW_H
static curvelist_t g_fcl;                   /* curved rows + position dots, like the Library */
static void fb_row_cb(lv_event_t *e);
static void fb_long_cb(lv_event_t *e);
static vlist_t g_fbv;                       /* long folders: only the rows near the view exist */
static azjump_t g_faz;                      /* the "A - Z" pill, as in the Library */
static void fb_add_row(int i);
static char fb_letter(const char *n) {
    char c = (char)toupper((unsigned char)n[0]);
    return (c >= 'A' && c <= 'Z') ? c : '#';
}
/* A..Z / #: the first folder with that letter, else the first file; else the nearest after it (folders, then files) */
static void fb_jump(char L) {
    if (g_nent <= 0 || !g_list) return;
    int idx = -1;
    for (int pass = 0; pass < 2 && idx < 0; pass++)             /* exact: folders first, then files */
        for (int i = 0; i < g_nent; i++) if (g_ent[i].is_dir == !pass && fb_letter(g_ent[i].name) == L) {
            idx = i;
            break;
        }
    for (int pass = 0; pass < 2 && idx < 0; pass++)             /* nearest after */
        for (int i = 0; i < g_nent; i++) if (g_ent[i].is_dir == !pass && fb_letter(g_ent[i].name) >= L) {
            idx = i;
            break;
        }
    if (idx < 0) idx = g_nent - 1;
    if (g_nent >= VLIST_MIN) vlist_show(&g_fbv, idx);
    else {
        fb_fill_stop();
        for (; g_fb_i < g_nent; g_fb_i++) fb_add_row(g_fb_i);   /* short folder: make sure the row exists */
        lv_obj_update_layout(g_list);
        lv_obj_scroll_to_y(g_list, idx * (FB_ROW_H + 4), LV_ANIM_OFF);
    }
    lv_obj_update_layout(g_list);
    curvelist_update(&g_fcl);
}

/* Rows in the Library's style: 54 px, curved with the circle, the name at 18 px and a detail line at 16 px -
 * folders with an accent folder icon and a chevron, songs with a note and their format. */
/* ---- Picking several folders / songs (multipick.c): a folder counts as every song under it ------------------- */
static mp_host_t g_fmp;
static int fb_pick_count(void) {
    return g_nent;
}
static int fb_pick_full(int i, char *out, int cap) {
    int n = snprintf(out, (size_t)cap, "%s/%s", g_dir, g_ent[i].name);
    return n > 0 && n < cap;
}
static int fb_pickable(int i) {
    return i >= 0 && i < g_nent && (g_ent[i].is_dir || fb_is_audio(g_ent[i].name));
}
/* The ticked entries as exact songs, in file order: a folder is every song under it, a file is that file's song(s)
 * (each CUE/ISO sub-track once). -1 when the list couldn't be built completely. */
static int fb_pick_collect(const uint8_t *sel, int cap, int **out) {
    int *ids = NULL, n = 0, room = 0, fail = 0;
    for (int i = 0; i < g_nent && i < cap && !fail; i++) {
        char full[FB_MAXPATH];
        if (!sel[i] || !fb_pickable(i) || !fb_pick_full(i, full, sizeof full)) continue;
        int one[64], *part = one, m;
        if (g_ent[i].is_dir) {
            m = mdb_folder_ids(full, &part);
            if (m < 0) {
                fail = 1;
                break;
            }
        }
        else {
            m = mdb_queue_path_ids(full, one, 64);
            if (m < 0) {
                fail = 1;
                break;
            }
        }
        if (n + m > room) {
            int r = room ? room : 256;
            while (r < n + m) r *= 2;
            int *g = realloc(ids, sizeof *g * (size_t)r);
            if (!g) fail = 1;
            else {
                ids = g;
                room = r;
            }
        }
        if (!fail) {
            memcpy(ids + n, part, sizeof *part * (size_t)m);
            n += m;
        }
        if (part != one) free(part);
    }
    if (fail) {
        free(ids);
        *out = NULL;
        return -1;
    }
    *out = ids;
    return n;
}
static void fb_pick_az(int show) {
    azjump_show(&g_faz, show && g_nent > 12);
}
int folderbrowser_pick_back(void) {
    if (!mp_active(&g_fmp)) return 0;
    mp_exit(&g_fmp);
    return 1;
}
void folderbrowser_pick_demo(const char *csv) {
    mp_demo(&g_fmp, csv);
}

/* A single text line must be tall enough for the face: a shorter box makes
 * LVGL's circular mode choose vertical scrolling. Width follows the bezel. */
static void fb_ztitle_size(lv_event_t *e) {
    lv_obj_t *row = lv_event_get_target(e), *title = lv_event_get_user_data(e);
    int width = lv_obj_get_width(row)-50;
    if (width < 40) width = 40;
    if (lv_obj_get_width(title) != width) lv_obj_set_width(title, width);
}
static void fb_add_row(int i) {
        fb_entry_t *en = &g_ent[i];
        lv_obj_t *r = lv_button_create(g_list);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, FB_ROW_W, FB_ROW_H);
        lv_obj_add_flag(r, LV_OBJ_FLAG_USER_1);                         /* curves with the circle */
        lv_obj_set_style_radius(r, TH_R_ROW, 0);
        lv_obj_set_style_bg_color(r, TC(SURFACE), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_clear_flag(r, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_ext_click_area(r, 2);
        if (fb_pickable(i)) mp_row(&g_fmp, r, i);   /* swipe to pick (before the row's own tap/hold) */
        lv_obj_add_event_cb(r, fb_row_cb, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);   /* short: a hold opens the menu */
        lv_obj_add_event_cb(r, fb_long_cb, LV_EVENT_LONG_PRESSED, (void *)(intptr_t)i);

        lv_obj_t *ic = lv_label_create(r);
        lv_label_set_text(ic, en->is_dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_AUDIO);
        lv_obj_set_pos(ic, 12, 17);
        lv_obj_set_style_text_font(ic, TF(UI_16), 0);
        lv_obj_set_style_text_color(ic, en->is_dir ? ui_current_accent() : TC(TEXT_DISABLED), 0);

        lv_obj_t *nm = lv_label_create(r);
        lv_label_set_text(nm, en->name);
        lv_label_set_long_mode(nm, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_pos(nm, 40, en->is_dir ? 15 : 6);
        lv_obj_set_size(nm, en->is_dir ? FB_ROW_W - 72 : FB_ROW_W - 50, 22);
        lv_obj_set_style_text_font(nm, ui_font_user(18), 0);           /* CJK filenames, like Library/Search */
        lv_obj_set_style_text_color(nm, TC(TEXT_PRIMARY), 0);

        if (en->is_dir) {
            lv_obj_t *ch = lv_label_create(r);
            lv_label_set_text(ch, LV_SYMBOL_RIGHT);
            lv_obj_set_pos(ch, FB_ROW_W - 26, 18);
            lv_obj_set_style_text_font(ch, TF(UI_14), 0);
            lv_obj_set_style_text_color(ch, TC(TEXT_DISABLED), 0);
        } else {                                                    /* detail: the format */
            const char *e = strrchr(en->name, '.');
            char fmt[8] = "";
            if (e) {
                int k = 0;
                for (e++; *e && k < 6; e++) fmt[k++] = (char)((*e >= 'a' && *e <= 'z') ? *e - 32 : *e);
                fmt[k] = 0;
            }
            lv_obj_t *dt = lv_label_create(r);
            lv_label_set_text(dt, fmt[0] ? fmt : "Audio");
            lv_obj_set_pos(dt, 40, 30);
            lv_obj_set_style_text_font(dt, TH_F_DETAIL, 0);
            lv_obj_set_style_text_color(dt, TC(TEXT_SECONDARY), 0);
        }
        theme_list_row(r);
        if (th_zune()) {                                              /* Figma 28: icon, name in Regular 19, a quiet line */
            LV_FONT_DECLARE(font_zune_regular_19) LV_FONT_DECLARE(font_zune_regular_16)
            lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, LV_STATE_PRESSED);
            lv_obj_set_style_opa(r, LV_OPA_60, LV_STATE_PRESSED);
            kit_keep(r);
            lv_obj_set_style_text_color(ic, TC(TEXT_MUTED), 0);
            lv_obj_set_pos(ic, 12, 10);
            kit_keep(ic);
            lv_obj_set_style_text_font(nm, zune_font(&font_zune_regular_19), 0);
            lv_obj_set_pos(nm, 40, 2);
            lv_obj_set_width(nm, FB_ROW_W - 50);
            kit_keep(nm);
            lv_obj_set_height(nm, lv_font_get_line_height(zune_font(&font_zune_regular_19)));
            lv_label_set_long_mode(nm, LV_LABEL_LONG_DOT);
            lv_obj_add_event_cb(r, fb_ztitle_size, LV_EVENT_SIZE_CHANGED, nm);
            for (uint32_t k = 0; k < lv_obj_get_child_count(r); k++) {
                lv_obj_t *o = lv_obj_get_child(r, (int32_t)k);
                if (o == ic || o == nm || !lv_obj_check_type(o, &lv_label_class)) continue;
                if (en->is_dir) {
                    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
                    continue;
                }
                char lo[16];
                snprintf(lo, sizeof lo, "%s", lv_label_get_text(o));
                for (char *c = lo; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
                lv_label_set_text(o, lo);
                lv_obj_set_style_text_font(o, zune_font(&font_zune_regular_16), 0);
                lv_obj_set_style_text_color(o, TC(TEXT_MUTED), 0);
                lv_obj_set_pos(o, 42, 28);
                kit_keep(o);
            }
            if (en->is_dir) {
                lv_obj_t *d = lv_label_create(r);
                kit_keep(d);
                lv_label_set_text(d, "folder");
                            lv_obj_set_style_text_font(d, zune_font(&font_zune_regular_16), 0);
                            lv_obj_set_style_text_color(d, TC(TEXT_MUTED), 0);
                            lv_obj_set_pos(d, 42, 28);
                        }
            ui_library_row(r);
        }
}
/* Zune: the path under the header ("sd card › music › aurora") and "play folder" beside it */
static lv_obj_t *g_zcrumb;
static void fb_play(const char *name);
static void fb_zcrumb(void) {
    if (!g_zcrumb) return;
    const char *rel = g_dir + strlen(FB_ROOT);
    char b[160];
    size_t n = (size_t)snprintf(b, sizeof b, "sd card");
    while (*rel == '/') rel++;
    const char *seg = rel;
    while (seg && *seg && n + 8 < sizeof b) {
        const char *e = strchr(seg, '/');
        int len = e ? (int)(e - seg) : (int)strlen(seg);
        n += (size_t)snprintf(b + n, sizeof b - n, " \xE2\x80\xBA %.*s", len, seg);
        seg = e ? e + 1 : NULL;
    }
    for (char *c = b; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
    lv_label_set_text(g_zcrumb, b);
}
static void fb_zplay_cb(lv_event_t *e) {
    (void)e;
    for (int i = 0; i < g_nent; i++) if (!g_ent[i].is_dir) {
        fb_play(g_ent[i].name);
        return;
    }
    ui_toast("No songs in this folder");
}

static void fb_fill_cb(lv_timer_t *t) {
    (void)t;
    int end = g_fb_i + 40;
    if (end > g_nent) end = g_nent;   /* render in batches so scrolling stays responsive */
    for (; g_fb_i < end; g_fb_i++) fb_add_row(g_fb_i);
    if (g_fb_i >= g_nent) {
        fb_fill_stop();
        lv_obj_update_layout(g_list);
        curvelist_update(&g_fcl);
    }
}

static void fb_rebuild(void) {
    fb_fill_stop();
    mp_exit(&g_fmp);                                     /* another folder: picking ends */
    if (g_title) {
        int at_root = (strcmp(g_dir, FB_ROOT) == 0);
        theme_title_text(g_title, at_root ? "Files" : fb_basename(g_dir));
        if (th_zune()) {
            char lo[128];
            snprintf(lo, sizeof lo, "%s", at_root ? "folders" : fb_basename(g_dir));
                       for (char *c = lo; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
                       lv_label_set_text(g_title, lo);
                       fb_zcrumb();
                   }
    }
    if (!g_list) return;
    vlist_end(&g_fbv);
    lv_obj_clean(g_list);
    azjump_show(&g_faz, g_nent > 12);                    /* worth it only once the folder is longer than a screen or two */

    /* opendir failed at scan time -> either no SD or an unreadable dir. */
    if (g_nent == 0) {
        int lease = sd_io_begin();
        DIR *probe = lease ? opendir(g_dir) : NULL;
        if (!probe) {
            if (lease) sd_io_end();
            fb_empty_label(strcmp(g_dir, FB_ROOT) == 0 ? "No SD card" : "Can't open folder");
            return;
        }
        closedir(probe);
        sd_io_end();
        fb_empty_label("Empty folder");
        return;
    }

    /* Render the first screenful synchronously, then the rest on a timer so a folder with
     * thousands of files doesn't stall the UI on open (mirrors the Library song list). */
    lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
    if (g_nent >= VLIST_MIN) {
        vlist_begin(&g_fbv, g_list, g_nent, FB_ROW_H, 4, 0, 272, fb_add_row);
        g_fb_i = g_nent;
        curvelist_update(&g_fcl);
        return;
    }
    g_fb_i = 0;
    int first = g_nent < 20 ? g_nent : 20;
    for (; g_fb_i < first; g_fb_i++) fb_add_row(g_fb_i);
    lv_obj_update_layout(g_list);
    curvelist_update(&g_fcl);   /* the first screenful curves right away */
    if (g_fb_i < g_nent) g_fb_fill = lv_timer_create(fb_fill_cb, 16, NULL);
    lv_obj_scroll_to_y(g_list, 0, LV_ANIM_OFF);
}

static void fb_descend(const char *name) {
    char next[FB_MAXPATH];
    int n = snprintf(next, sizeof next, "%s/%s", g_dir, name);
    if (n <= 0 || n >= (int)sizeof next) {
        ui_toast("Path too long");
        return;
    }
    snprintf(g_dir, sizeof g_dir, "%s", next);
    fb_scan();
    fb_rebuild();
}

/* Go up one level. At the SD root, leave the screen (the header chevron is the
 * screen's back affordance there). We only ever descend from FB_ROOT, so the
 * parent is always a valid ancestor >= FB_ROOT. */
static void fb_ascend(void) {
    if (strcmp(g_dir, FB_ROOT) == 0) {
        screen_back();
        return;
    }
    char *slash = strrchr(g_dir, '/');
    if (!slash || slash == g_dir || (size_t)(slash - g_dir) < strlen(FB_ROOT)) {
        snprintf(g_dir, sizeof g_dir, "%s", FB_ROOT);
    } else {
        *slash = 0;
    }
    fb_scan();
    fb_rebuild();
}

static void fb_play(const char *name) {
    char full[FB_MAXPATH];
    int n = snprintf(full, sizeof full, "%s/%s", g_dir, name);
    if (n <= 0 || n >= (int)sizeof full) {
        ui_toast("Path too long");
        return;
    }
    if (ui_play_song_by_path(full))   /* toasts "Not in library" itself on a miss */
        screen_show(SCR_NOWPLAYING);
}

/* Play the CUE/ISO tracks of `paths` (their SONG rows, TRACK order) through the exact queue the album drill uses. */
static void fb_play_tracks(const char *const *paths, int n) {
    mdb_plan_t plan;
    if (!mdb_subtrack_plan(paths, n, &plan)) {
        ui_toast("Not in library");
        return;
    }
    int ok = ui_play_plan(&plan, plan.ids[0]);
    mdb_plan_free(&plan);
    if (ok) screen_show(SCR_NOWPLAYING);
}
/* A .cue sheet: the scanner's own bounded FILE resolver (256 KiB, 64 files, path normalisation, no ".."/absolute) names the
 * library files whose CUE rows are the sheet's tracks. */
#define FB_CUE_FILES 64
static char g_cue_paths[FB_CUE_FILES][FB_MAXPATH];
static int fb_cue_seen(const char *path) {
    return mdb_subtrack_count(path, 0) > 0;
}
static void fb_play_sheet(const char *name) {
    char full[FB_MAXPATH];
    int n = snprintf(full, sizeof full, "%s/%s", g_dir, name);
    if (n <= 0 || n >= (int)sizeof full) {
        ui_toast("Path too long");
        return;
    }
    int np = 0;
    if (sd_io_begin()) {
        np = scan_cue_files(full, g_cue_paths, FB_CUE_FILES, fb_cue_seen);
        sd_io_end();
    }
    const char *paths[FB_CUE_FILES];
    for (int i = 0; i < np; i++) paths[i] = g_cue_paths[i];
    fb_play_tracks(paths, np);   /* np == 0: "Not in library" */
}
static void fb_play_iso(const char *name) {
    char full[FB_MAXPATH];
    int n = snprintf(full, sizeof full, "%s/%s", g_dir, name);
    if (n <= 0 || n >= (int)sizeof full) {
        ui_toast("Path too long");
        return;
    }
    const char *paths[1] = { full };
    fb_play_tracks(paths, 1);
}

static void fb_row_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= g_nent) return;
    fb_entry_t *en = &g_ent[i];
    if (en->is_dir) fb_descend(en->name);
    else if (en->kind == FB_K_ISO) fb_play_iso(en->name);
    else if (en->kind == FB_K_CUE) fb_play_sheet(en->name);
    else           fb_play(en->name);
}

static void fb_scroll_cb(lv_event_t *e) {
    (void)e;
    vlist_follow(&g_fbv);
}
/* after a file operation: re-read this folder and stay where we were */
static void fb_refresh(void) {
    int y = g_list ? lv_obj_get_scroll_y(g_list) : 0;
    fb_scan();
    fb_rebuild();
    if (g_list) {
        lv_obj_update_layout(g_list);
        lv_obj_scroll_to_y(g_list, y, LV_ANIM_OFF);
    }
}
static void fb_long_cb(lv_event_t *e) {          /* the long-press menu: queue actions + file operations */
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= g_nent) return;
    if (g_ent[i].is_dir) songmenu_open_folder(g_dir, g_ent[i].name, fb_refresh);
    else if (fb_is_audio(g_ent[i].name)) songmenu_open_file(g_dir, g_ent[i].name, fb_refresh);
    else fileops_open(g_dir, g_ent[i].name, 0, fb_refresh);    /* other files: file operations only */
}
static void fb_header_back_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && !folderbrowser_pick_back()) fb_ascend();
}

void folderbrowser_test_jump(char L) {
    fb_jump(L);
}   /* host renders */
void folderbrowser_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    if (th_zune()) {
        LV_FONT_DECLARE(font_zune_regular_16) LV_FONT_DECLARE(font_zune_regular_13)
        g_title = zune_pivot(root, "folders", fb_header_back_cb);
        zune_status(root, SCR_FOLDER);
        g_zcrumb = lv_label_create(root);
        kit_keep(g_zcrumb);
        lv_label_set_text(g_zcrumb, "sd card");
        lv_label_set_long_mode(g_zcrumb, LV_LABEL_LONG_DOT);
        lv_obj_set_width(g_zcrumb, 150);
        lv_obj_set_style_text_font(g_zcrumb, zune_font(&font_zune_regular_16), 0);
        lv_obj_set_style_text_color(g_zcrumb, TC(TEXT_MUTED), 0);
        lv_obj_set_pos(g_zcrumb, 52, 100);
        lv_obj_t *pf = lv_label_create(root);
        kit_keep(pf);
        lv_label_set_text(pf, "play folder");
        lv_obj_set_style_text_font(pf, zune_font(&font_zune_regular_13), 0);
        lv_obj_set_style_text_color(pf, TC(ACCENT_PRIMARY), 0);
        lv_obj_set_pos(pf, 214, 98);
        lv_obj_add_flag(pf, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(pf, 12);
        lv_obj_add_event_cb(pf, fb_zplay_cb, LV_EVENT_CLICKED, NULL);
    } else
    g_title = ui_header_cb(root, "Files", fb_header_back_cb);   /* back-chevron ascends a level */

    g_list = lv_obj_create(root);
    lv_obj_remove_style_all(g_list);
    lv_obj_set_pos(g_list, (360 - FB_ROW_W) / 2, th_zune() ? 124 : 72);
    lv_obj_set_size(g_list, FB_ROW_W, th_zune() ? 236 : 272);
    lv_obj_set_style_pad_bottom(g_list, 44, 0);   /* last row scrolls clear of the round bottom bezel */
    lv_obj_set_style_bg_opa(g_list, LV_OPA_TRANSP, 0);
    lv_obj_set_flex_flow(g_list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(g_list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(g_list, 4, 0);
    lv_obj_set_scroll_dir(g_list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(g_list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(g_list, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    lv_obj_add_event_cb(g_list, fb_scroll_cb, LV_EVENT_SCROLL, NULL);   /* the window first, then the curve */
    curvelist_attach(&g_fcl, g_list, root, FB_ROW_W);
    if (th_zune()) ui_library_list_watch(g_list);
    azjump_create(&g_faz, root, fb_jump, "folders");
    g_fmp = (mp_host_t){ .root = root, .list = g_list, .title = g_title, .count = fb_pick_count, .pickable = fb_pickable,
                         .collect = fb_pick_collect, .az = fb_pick_az };
    mp_attach(&g_fmp);                                    /* Play / Queue / More while picking */

    snprintf(g_dir, sizeof g_dir, "%s", FB_ROOT);   /* first content built on open() */
}

void folderbrowser_open(void) {
    snprintf(g_dir, sizeof g_dir, "%s", FB_ROOT);   /* always (re)enter at the SD root */
    fb_scan();
    fb_rebuild();
    screen_show(SCR_FOLDER);
}
