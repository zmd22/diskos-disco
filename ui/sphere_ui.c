/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SongSphere, built in: music by mood. One screen, two pages:
 *   the card  - a cover in the middle, the eight moods round the rim. Push or flick the card towards a mood, or tap the
 *               mood, and it is saved. From a menu it is one song, album or artist (or several picked ones) and closes
 *               again by itself; from "Tag more" it is a pile of albums that have no mood yet, most played first.
 *   play      - tap a mood on the rim: its covers, how many songs, Play.
 * A tag is a spot (x Dark..Bright, y Calm..Energetic) in /usr/data/songsphere.db; the add-on's file is taken over the
 * first time. What the menus and lists show comes from memory (moodtag.c). Settings > Playback > SongSphere turns the
 * whole thing off.
 * The pictures (mood_draw.c) are drawn once: a moving card is a plain copy, about 25,000 pixels a frame. All of it,
 * and the database, is let go once the screen is out of sight; coming back makes the page again. */
#include "screenmgr.h"
#include "screens.h"
#include "theme.h"
#include "theme_kit.h"
#include "config.h"
#include "musicdb.h"
#include "ipc.h"
#include "mood_draw.h"
#include "moodtag.h"
#include "zune_thumbs.h"
#include "songsphere/mood.h"
#include "songsphere/ssdb.h"
#include "sqlite3.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SS_DB_NEW "/usr/data/songsphere.db"
#define SS_DB_OLD "/usr/data/apps/songsphere/sphere.db"

enum { P_NONE, P_CARD, P_PLAY };
typedef struct {
    int kind, id;             /* id: a song whose cover stands for it */
    char *key, *name, *sub;
    int done, had;            /* done: tagged on this visit; had: it had a tag of its own before that, at ox, oy */
    float ox, oy;
} item_t;
#define PILE_MAX 60
static item_t *g_it;
static int g_n, g_at;         /* the cards, and which is on top */
static int g_many;            /* the cards are one set: tagged together */
static int g_pile;            /* a pile of untagged albums (Undo, Skip), else opened from a menu */
static char *g_song, *g_song_name;   /* the song behind an album card ("Whole album"): back to it */
static int g_pg, g_ok;
static int g_songs[MOOD_SPOTS], g_reps[MOOD_SPOTS][MOOD_REPS], g_mood;   /* the play page */

static lv_obj_t *g_root, *g_page, *g_band_o[8], *g_name_o[8], *g_card_o[2], *g_pile_o, *g_info, *g_word, *g_stash;
static mood_pic_t g_band[8], g_name[8], g_card[2], g_pilepic;
static int g_lit = -1;
#define SLOTS 5
static struct {
    lv_obj_t *img;            /* hidden: only the covers' way in */
    int id, seen;
} g_slot[SLOTS];
static lv_timer_t *g_timer;

#define CARD 140
#define CX 180
#define CY 128
#define PILE_X 70             /* the pile's picture */
#define PILE_Y 34
#define PILE_W 220
#define PILE_H 176
#define FAN_X 50
#define FAN_Y 45
#define FAN_W 260
#define FAN_H 134
#define FAN_PX 92
#define RIM 138               /* from here outwards: the moods */

int sphere_ui_enabled(void) {
    return cfg_get_int("songsphere", 1);
}

/* ---- data ---- */
/* The add-on's placements, moved once with SQLite's own backup (never a raw byte copy): written to a temporary file,
 * checked, then renamed into place. Any failure leaves no new file behind, so the next start simply tries again; until
 * then SongSphere works on the add-on's file itself, so nothing ever looks lost. 1 = the new file holds them. */
static int db_migrate(void) {
    sqlite3 *src = NULL, *dst = NULL;
    int ok = 0;
    unlink(SS_DB_NEW ".tmp");
    if (sqlite3_open_v2(SS_DB_OLD, &src, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
       sqlite3_open_v2(SS_DB_NEW ".tmp", &dst, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(src, 1500);
        sqlite3_backup *bk = sqlite3_backup_init(dst, "main", src, "main");
        if (bk) {
            int rc = sqlite3_backup_step(bk, -1);
            ok = sqlite3_backup_finish(bk) == SQLITE_OK && rc == SQLITE_DONE;
        }
        if (ok) {                                                                 /* the copy reads back whole */
            sqlite3_stmt *st;
            ok = 0;
            if (sqlite3_prepare_v2(dst, "PRAGMA quick_check;", -1, &st, NULL) == SQLITE_OK) {
                ok = sqlite3_step(st) == SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(st, 0), "ok");
                sqlite3_finalize(st);
            }
        }
    }
    if (src) sqlite3_close(src);
    if (dst && sqlite3_close(dst) != SQLITE_OK) ok = 0;
    if (ok && rename(SS_DB_NEW ".tmp", SS_DB_NEW) != 0) ok = 0;
    if (!ok) unlink(SS_DB_NEW ".tmp");
    return ok;
}
static int db_ready(void) {
    if (g_ok) return 1;
    const char *path = SS_DB_NEW;
    if (access(SS_DB_NEW, F_OK) && !access(SS_DB_OLD, R_OK) && !db_migrate())
        path = SS_DB_OLD;                                                       /* not moved yet: use it where it is */
    ssdb_paths(NULL, path);
    g_ok = ssdb_open();
    return g_ok;
}


/* ---- colours ---- */
static lv_color_t mood_col(float x, float y) {
    uint8_t c[3];
    sphere_mood_rgb(x, y, c);
    return theme_color_from_rgb(((uint32_t)c[0] << 16) | ((uint32_t)c[1] << 8) | c[2]);
}
static float lum(lv_color_t c) {
    float v[3] = { c.red / 255.0f, c.green / 255.0f, c.blue / 255.0f };
    for (int i = 0; i < 3; i++) v[i] = v[i] <= 0.04045f ? v[i] / 12.92f : powf((v[i] + 0.055f) / 1.055f, 2.4f);
    return 0.2126f * v[0] + 0.7152f * v[1] + 0.0722f * v[2];
}
/* a mood's colour as text on bg: moved towards the theme's text colour until it can be read */
lv_color_t sphere_ui_mood_ink(float x, float y, lv_color_t bg) {
    lv_color_t c = mood_col(x, y), t = TC(TEXT_PRIMARY);
    float b = lum(bg);
    for (int i = 0; i < 5; i++) {
        float a = lum(c);
        if ((fmaxf(a, b) + 0.05f) / (fminf(a, b) + 0.05f) >= 3.2f) break;
        c = theme_color_from_rgb((uint32_t)((c.red * 2 + t.red) / 3) << 16 | (uint32_t)((c.green * 2 + t.green) / 3) << 8 | (uint32_t)((c.blue * 2 + t.blue) / 3));
    }
    return c;
}
static lv_color_t spot_col(int k) {
    float x, y;
    mood_spot_xy(k, &x, &y);
    return mood_col(x, y);
}
static lv_color_t spot_ink(int k) {
    float x, y;
    mood_spot_xy(k, &x, &y);
    return sphere_ui_mood_ink(x, y, TC(CANVAS));
}
static const char *cased(const char *s) {                                     /* in the theme's case; good until the next call but one */
    static char b[2][64];
    static int k;
    theme_case_t c = theme_def() ? theme_def()->title_case : THEME_CASE_KEEP;
    k ^= 1;
    if (c == THEME_CASE_UPPER) return theme_upper(b[k], sizeof b[k], s);
    if (c == THEME_CASE_LOWER) return theme_lower(b[k], sizeof b[k], s);
    return s;
}
static const char *spot_name(int k) {
    float x, y;
    mood_spot_xy(k, &x, &y);
    return sphere_mood_name(x, y);
}

/* ---- the cards ---- */
static void items_free(void) {
    for (int i = 0; i < g_n; i++) {
        free(g_it[i].key);
        free(g_it[i].name);
        free(g_it[i].sub);
    }
    free(g_it);
    g_it = NULL;
    g_n = g_at = g_many = 0;
    free(g_song);
    free(g_song_name);
    g_song = g_song_name = NULL;
}
static int item_add(int kind, const char *key, const char *name, const char *sub, int id) {
    if (!key || !key[0]) return 0;
    if (g_n % 16 == 0) {
        item_t *n = realloc(g_it, sizeof *n * (size_t)(g_n + 16));
        if (!n) return 0;
        g_it = n;
    }
    item_t it = { .kind = kind, .id = id, .key = strdup(key), .name = strdup(name && name[0] ? name : key), .sub = strdup(sub ? sub : "") };
    if (!it.key || !it.name || !it.sub) {
        free(it.key);
        free(it.name);
        free(it.sub);
        return 0;
    }
    g_it[g_n++] = it;
    return 1;
}
static const char *row_owner(const mdb_row_t *r) {
    return r->artist_group[0] ? r->artist_group : r->artist;
}
/* a song of this album / artist, for its cover */
static const mdb_row_t *row_of(int kind, const char *key) {
    const char *miss = NULL;                                                  /* rows share their names: the same pointer needs no second look */
    for (int i = 0, n = mdb_song_count(); i < n; i++) {
        const mdb_row_t *r = mdb_song(i);
        const char *v = kind == SS_ALBUM ? r->album : row_owner(r);
        if (v == miss) continue;
        if (!strcmp(v, key)) return r;
        miss = v;
    }
    return NULL;
}
static int pile_has(const char *album) {
    for (int i = 0; i < g_n; i++) if (!strcmp(g_it[i].key, album)) return 1;
    return 0;
}
static void top_cb(const char *album, const char *owner, int id, void *ud) {
    (void)ud;
    float x, y;
    if (!mood_get(SS_ALBUM, album, &x, &y) && !pile_has(album)) item_add(SS_ALBUM, album, album, owner, id);
}
/* what plays now first, then the most played, then the library's own order */
static void pile_make(void) {
    items_free();
    char album[MDB_STR], artist[MDB_STR];
    track_state_t st;
    ipc_get_state(&st);
    if (st.have_track && mdb_song_meta_by_path(st.path, album, sizeof album, artist, sizeof artist) && album[0]) top_cb(album, artist, mdb_song_id_by_path(st.path), NULL);
    ssdb_top(PILE_MAX * 2 / 3, top_cb, NULL);
    const char *last = NULL;
    for (int i = 0, n = mdb_song_count(); i < n && g_n < PILE_MAX; i++) {
        const mdb_row_t *r = mdb_song(i);
        if (r->album == last || !r->album[0]) continue;
        last = r->album;
        top_cb(r->album, row_owner(r), r->id, NULL);
    }
}

/* ---- pictures and covers ---- */
static void pics_free(void) {
    for (int i = 0; i < 8; i++) {
        mood_pic_free(&g_band[i]);
        mood_pic_free(&g_name[i]);
    }
    mood_pic_free(&g_card[0]);
    mood_pic_free(&g_card[1]);
    mood_pic_free(&g_pilepic);
}
static void page_drop(void) {
    if (g_page) lv_obj_delete(g_page);
    g_page = g_info = g_word = g_stash = g_pile_o = NULL;
    memset(g_slot, 0, sizeof g_slot);
    memset(g_card_o, 0, sizeof g_card_o);
    memset(g_band_o, 0, sizeof g_band_o);
    memset(g_name_o, 0, sizeof g_name_o);
    g_lit = -1;
}
/* ask for a song's cover, SLOTS at a time; it lands in a hidden image, from where the pictures are made */
static const uint16_t *cover_px(int id, int *sw) {
    for (int i = 0; i < SLOTS; i++) if (g_slot[i].img && g_slot[i].id == id) {
        const lv_image_dsc_t *d = lv_image_get_src(g_slot[i].img);
        if (!d) return NULL;
        *sw = (int)d->header.w;
        return (const uint16_t *)d->data;
    }
    return NULL;
}
static void covers_want(const int *ids, int n, int px) {
    for (int i = 0; i < SLOTS; i++) {                                         /* let go of the ones not needed any more */
        int keep = 0;
        for (int k = 0; k < n; k++) keep |= g_slot[i].img && g_slot[i].id == ids[k];
        if (g_slot[i].img && !keep) {
            lv_obj_delete(g_slot[i].img);
            g_slot[i].img = NULL;
        }
    }
    for (int k = n - 1; k >= 0; k--) {                                        /* the last asked for is loaded first */
        int have = ids[k] <= 0, at = -1;
        for (int i = 0; i < SLOTS; i++) {
            if (g_slot[i].img && g_slot[i].id == ids[k]) have = 1;
            if (!g_slot[i].img) at = i;
        }
        if (have || at < 0) continue;
        g_slot[at].img = lv_image_create(g_stash);
        g_slot[at].id = ids[k];
        g_slot[at].seen = 0;
        zthumb_bind(g_slot[at].img, ids[k], px);
    }
    zthumb_trim(100);
}
static int covers_new(void) {                                                 /* 1 = one arrived since the last look */
    int any = 0;
    for (int i = 0; i < SLOTS; i++) if (g_slot[i].img && !g_slot[i].seen && lv_image_get_src(g_slot[i].img)) any = g_slot[i].seen = 1;
    if (any) zthumb_trim(100);
    return any;
}

/* ---- the rim ---- */
static lv_obj_t *image(lv_obj_t *p, mood_pic_t *m, int x, int y) {
    lv_obj_t *o = lv_image_create(p);
    if (m->px) lv_image_set_src(o, &m->dsc);
    lv_obj_set_pos(o, x, y);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static void tint(lv_obj_t *o, lv_color_t c, lv_opa_t opa) {
    lv_obj_set_style_image_recolor(o, c, 0);
    lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_image_opa(o, opa, 0);
}
static int mood_dim(int k) {                                                  /* the play page: a mood without songs */
    return g_pg == P_PLAY && !g_songs[k];
}
static void rim_set(int k, int lit) {
    mood_band_pic(&g_band[k], k, lit);
    lv_image_set_src(g_band_o[k], &g_band[k].dsc);
    lv_obj_invalidate(g_band_o[k]);
    lv_opa_t o = mood_dim(k) && !lit ? LV_OPA_30 : LV_OPA_COVER;
    tint(g_band_o[k], spot_col(k), o);
    tint(g_name_o[k], lit ? theme_on_color(spot_col(k)) : spot_ink(k), mood_dim(k) && !lit ? LV_OPA_50 : LV_OPA_COVER);
}
static void rim_light(int k) {
    if (k == g_lit) return;
    if (g_lit >= 0 && g_lit < 8) rim_set(g_lit, 0);
    g_lit = k;
    if (k >= 0 && k < 8) rim_set(k, 1);
}
static void rim_build(lv_obj_t *p) {
    const lv_font_t *f = theme_font_size() > 1 ? TF(UI_18) : TF(UI_16);
    for (int step = 0; step < 3; step++) {                                    /* one size for all eight: the longest decides */
        int w = 0;
        for (int k = 0; k < 8; k++) {
            const char *t = cased(spot_name(k));
            int tw = lv_text_get_width(t, (uint32_t)strlen(t), f, 0);
            if (tw > w) w = tw;
        }
        const lv_font_t *s = w > 104 || lv_font_get_line_height(f) > 27 ? theme_font_smaller(f) : NULL;
        if (!s) break;
        f = s;
    }
    for (int k = 0; k < 8; k++) {
        if (!g_name[k].px) mood_name_pic(&g_name[k], k, cased(spot_name(k)), f);
        mood_band_pic(&g_band[k], k, 0);
        g_band_o[k] = image(p, &g_band[k], g_band[k].x, g_band[k].y);
        g_name_o[k] = image(p, &g_name[k], g_name[k].x, g_name[k].y);
    }
    for (int k = 0; k < 8; k++) rim_set(k, 0);
}
static int rim_at(int x, int y) {                                             /* the mood under a touch, -1 = none */
    float dx = (float)(x - 180), dy = (float)(180 - y);
    return dx * dx + dy * dy < RIM * RIM ? -1 : mood_spot(dx, dy);
}

/* ---- words ---- */
static lv_obj_t *line(lv_obj_t *p, const char *t, int y, int w, const lv_font_t *f, lv_color_t c) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_obj_set_pos(l, 180 - w / 2, y);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    lv_label_set_text(l, t);
    return l;
}
/* words to tap, side by side in the middle */
typedef struct {
    const char *t;
    lv_event_cb_t cb;
} link_t;
static void links(lv_obj_t *p, int y, const link_t *l, int n) {
    lv_obj_t *r = lv_obj_create(p);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 20, 0);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    const lv_font_t *f = TF(UI_16);
    int w = 0;
    for (int i = 0; i < n; i++) w += lv_text_get_width(cased(l[i].t), (uint32_t)strlen(l[i].t), f, 0);
    if (w > 134) f = TF(UI_14);                                               /* the circle is narrow down there */
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = lv_label_create(r);
        lv_label_set_text(b, cased(l[i].t));
        lv_obj_set_style_text_font(b, f, 0);
        lv_obj_set_style_text_color(b, TC(TEXT_SECONDARY), 0);
        lv_obj_set_style_text_color(b, TC(TEXT_PRIMARY), LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(b, 12);
        lv_obj_add_event_cb(b, l[i].cb, LV_EVENT_CLICKED, NULL);
    }
    lv_obj_align(r, LV_ALIGN_TOP_MID, 0, y);
}

/* ---- the card page ---- */
static void show(int page);
static void card_put(int slot, int i) {                                       /* card i's picture into one of the two that move */
    lv_obj_t *o = g_card_o[slot];
    lv_obj_t *img = lv_obj_get_child(o, 0), *l = lv_obj_get_child(o, 1);
    int sw = 0;
    const uint16_t *px = i < g_n ? cover_px(g_it[i].id, &sw) : NULL;
    if (px && mood_card_pic(&g_card[slot], px, sw, CARD, 9)) {
        lv_image_set_src(img, &g_card[slot].dsc);
        lv_obj_invalidate(img);
    }
    lv_obj_update_flag(img, LV_OBJ_FLAG_HIDDEN, !px);
    lv_obj_update_flag(l, LV_OBJ_FLAG_HIDDEN, px != NULL);
    lv_obj_set_style_bg_opa(o, px ? LV_OPA_TRANSP : LV_OPA_COVER, 0);         /* no cover (yet): a plain card with a note */
}
static void pile_draw(void) {                                                 /* the two cards under the top one */
    if (!g_pile_o) return;
    mood_card_t c[2];
    int n = 0;
    for (int k = 1; k <= 2 && g_at + k < g_n; k++) {
        c[n] = (mood_card_t){ .size = CARD - 2, .cx = CX - PILE_X + (k == 1 ? 6 : -7), .cy = CY - PILE_Y + 3 * k, .turn = k == 1 ? 0.085f : -0.1f, .keep = k == 1 ? 150 : 95 };
        c[n].src = cover_px(g_it[g_at + k].id, &c[n].sw);
        n++;
    }
    lv_obj_update_flag(g_pile_o, LV_OBJ_FLAG_HIDDEN, !n);
    if (!n || !mood_pile_pic(&g_pilepic, PILE_W, PILE_H, TC(CANVAS), TC(SURFACE_RAISED), c, n)) return;
    lv_image_set_src(g_pile_o, &g_pilepic.dsc);
    lv_obj_invalidate(g_pile_o);
}
static void card_covers(void) {
    int ids[4], n = 0;
    for (int k = 0; k < 4 && g_at + k < g_n; k++) ids[n++] = g_it[g_at + k].id;
    covers_want(ids, n, CARD);
}
static void card_home(lv_obj_t *o) {
    lv_obj_set_pos(o, CX - CARD / 2, CY - CARD / 2);
}
static void undo_cb(lv_event_t *e);
static void skip_cb(lv_event_t *e);
static void scope_cb(lv_event_t *e);
static void remove_cb(lv_event_t *e);
static void info_draw(void) {                                                 /* title, second line, links */
    lv_obj_clean(g_info);
    const item_t *it = &g_it[g_at];
    char t[64], sub[128];
    float x = 0, y = 0;
    int own = mood_get(it->kind, it->key, &x, &y), from = own ? 1 : 0;
    if (!own && it->kind == SS_SONG) from = sphere_ui_song_spot(it->key, NULL, NULL, &x, &y);
    lv_color_t c = TC(TEXT_SECONDARY);
    if (g_many) {
        static const char *const K[3] = { "songs", "albums", "artists" };
        snprintf(t, sizeof t, "%d %s", g_n, K[it->kind]);
        snprintf(sub, sizeof sub, "One mood for all");
    } else if (from && !g_pile) {
        snprintf(sub, sizeof sub, "%s%s", cased(sphere_mood_name(x, y)), from == 2 ? cased(", from the album") : from == 3 ? cased(", from the artist") : "");
        if (from > 1 && lv_text_get_width(sub, (uint32_t)strlen(sub), TF(USER_16), 0) > 236)     /* a wide face: the short form */
            snprintf(sub, sizeof sub, "%s \xC2\xB7 %s", cased(sphere_mood_name(x, y)), cased(from == 2 ? "album" : "artist"));
        c = sphere_ui_mood_ink(x, y, TC(CANVAS));
    } else snprintf(sub, sizeof sub, "%s", it->sub);
    const lv_font_t *ft = TF(USER_20), *fs = TF(USER_16);
    int ty = 206, sy = ty + lv_font_get_line_height(ft) + 1, ly = sy + lv_font_get_line_height(fs) + 7;
    line(g_info, g_many ? cased(t) : it->name, ty, 236, ft, TC(TEXT_PRIMARY));
    int hints = g_many || from || g_pile ? 9 : cfg_get_int("ss_hint", 0);     /* the first few times: how it works */
    if (hints < 3) snprintf(sub, sizeof sub, "%s", "Push it to a mood, or tap one");
    line(g_info, sub, sy, 236, fs, c);
    link_t l[2];
    int n = 0;
    if (g_pile) {
        if (g_at) l[n++] = (link_t){ "Undo", undo_cb };
        l[n++] = (link_t){ "Skip", skip_cb };
    } else if (!g_many) {
        if (g_song) l[n++] = (link_t){ it->kind == SS_SONG ? "Whole album" : "Only the song", scope_cb };
        if (own) l[n++] = (link_t){ "Remove", remove_cb };
    }
    if (n) links(g_info, ly, l, n);
}
static int own_spot(void) {                                                   /* the mood it has now: lit while nothing moves */
    float x, y;
    const item_t *it = &g_it[g_at];
    return !g_many && mood_get(it->kind, it->key, &x, &y) ? mood_spot(x, y) : -1;
}
static void card_rest(void) {
    lv_obj_remove_flag(g_info, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_word, LV_OBJ_FLAG_HIDDEN);
    rim_light(own_spot());
}
static void card_next(void) {                                                 /* the card underneath is on top now */
    lv_obj_t *o = g_card_o[0];
    mood_pic_t p = g_card[0];
    g_card_o[0] = g_card_o[1];
    g_card_o[1] = o;
    g_card[0] = g_card[1];                                                    /* the images point at the structs: hand both over anew */
    g_card[1] = p;
    for (int i = 0; i < 2; i++) if (g_card[i].px) lv_image_set_src(lv_obj_get_child(g_card_o[i], 0), &g_card[i].dsc);
    lv_obj_add_flag(g_card_o[1], LV_OBJ_FLAG_HIDDEN);
    lv_obj_move_to_index(g_card_o[1], lv_obj_get_index(g_card_o[0]));
    card_home(g_card_o[1]);
    card_home(g_card_o[0]);
    lv_obj_remove_flag(g_card_o[0], LV_OBJ_FLAG_HIDDEN);
    card_covers();
    card_put(0, g_at);
    card_put(1, g_at + 1);
    pile_draw();
    info_draw();
    card_rest();
}

/* ---- saving ---- */
static int save_one(item_t *it, float x, float y) {
    float ox = 0, oy = 0;
    int had = mood_get(it->kind, it->key, &ox, &oy);
    if (!ssdb_put(it->kind, it->key, x, y)) return 0;
    it->had = had;
    it->ox = ox;
    it->oy = oy;
    it->done = 1;
    mood_set(it->kind, it->key, x, y);
    return 1;
}
static int save(float x, float y) {
    int ok = db_ready();
    if (ok && g_many) {
        ssdb_batch(1);
        for (int i = 0; i < g_n && ok; i++) ok = save_one(&g_it[i], x, y);
        ssdb_batch(0);
        if (!ok) mood_forget();
    } else if (ok) ok = save_one(&g_it[g_at], x, y);
    if (!ok) ui_toast("Couldn't save. Is the card full?");
    return ok;
}
static struct {
    int on;                   /* a finger is down: 1 on the card, 2 on the rim */
    int x0, y0, spot;
    int hx[4], hy[4];         /* where it was, the newest last */
    uint32_t ht[4];
    int fly;                  /* the card is on its way out */
    int from_x, from_y, to_x, to_y;
    float sx, sy;
} D;
static void fly_step(void *o, int32_t v) {
    lv_obj_set_pos(o, D.from_x + (D.to_x - D.from_x) * v / 256, D.from_y + (D.to_y - D.from_y) * v / 256);
}
static void fly_end(lv_anim_t *a) {
    (void)a;
    D.fly = 0;
    if (!save(D.sx, D.sy)) {
        lv_obj_add_flag(g_card_o[1], LV_OBJ_FLAG_HIDDEN);
        card_home(g_card_o[0]);
        card_rest();
        return;
    }
    if (!g_pile) {
        int seen = cfg_get_int("ss_hint", 0);
        if (seen < 3) cfg_set_int("ss_hint", seen + 1);
        ui_toast_icon(LV_SYMBOL_OK, mood_col(D.sx, D.sy), sphere_mood_name(D.sx, D.sy));
        screen_back();
        return;
    }
    if (++g_at < g_n) card_next();
    else {
        ui_toast("That was the pile");
        show(P_PLAY);
    }
}
static void fly(int to_x, int to_y, int ms, lv_anim_completed_cb_t done) {
    lv_obj_t *o = g_card_o[0];
    D.from_x = lv_obj_get_style_x(o, 0);
    D.from_y = lv_obj_get_style_y(o, 0);
    D.to_x = to_x;
    D.to_y = to_y;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, o);
    lv_anim_set_exec_cb(&a, fly_step);
    lv_anim_set_values(&a, 0, 256);
    lv_anim_set_duration(&a, (uint32_t)ms);
    lv_anim_set_path_cb(&a, done == fly_end ? lv_anim_path_ease_in : lv_anim_path_ease_out);
    if (done) lv_anim_set_completed_cb(&a, done);
    lv_anim_start(&a);
}
static void under_show(void) {                                                /* the next card lies ready below the one that leaves */
    if (g_pile && g_at + 1 < g_n) lv_obj_remove_flag(g_card_o[1], LV_OBJ_FLAG_HIDDEN);
}
static void word_set(int spot, int below) {
    lv_obj_add_flag(g_info, LV_OBJ_FLAG_HIDDEN);
    if (spot < 0) {
        lv_obj_add_flag(g_word, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    const char *t = cased(spot_name(spot));
    if (strcmp(lv_label_get_text(g_word), t)) lv_label_set_text(g_word, t);
    lv_obj_set_style_text_color(g_word, spot_ink(spot), 0);
    lv_obj_set_y(g_word, below ? 218 : 84);                                    /* pushed down: up where the card was, on a pill (the next one may lie there) */
    lv_obj_set_style_bg_opa(g_word, below ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
    lv_obj_remove_flag(g_word, LV_OBJ_FLAG_HIDDEN);
}
/* send the card off that way, (dx, dy) = its direction on the screen; saved once it is gone, so the write never holds it up */
static void commit(float x, float y, float dx, float dy) {
    int k = mood_spot(x, y);
    rim_light(k);
    word_set(k, dy <= 0);
    under_show();
    D.fly = 1;
    D.sx = x;
    D.sy = y;
    float r = sqrtf(dx * dx + dy * dy);
    fly(CX - CARD / 2 + (int)(dx / r * 270), CY - CARD / 2 + (int)(dy / r * 270), 190, fly_end);
}
static void undo_cb(lv_event_t *e) {
    (void)e;
    if (D.fly || !g_at || !db_ready()) return;
    item_t *it = &g_it[--g_at];
    if (it->done) {
        if (it->had && ssdb_put(it->kind, it->key, it->ox, it->oy)) mood_set(it->kind, it->key, it->ox, it->oy);
        else if (!it->had && ssdb_del(it->kind, it->key)) mood_clear(it->kind, it->key);
        it->done = 0;
    }
    card_next();
}
static void skip_cb(lv_event_t *e) {
    (void)e;
    if (D.fly) return;
    if (++g_at < g_n) card_next();
    else show(P_PLAY);
}
static void remove_cb(lv_event_t *e) {
    (void)e;
    if (D.fly) return;
    const item_t *it = &g_it[g_at];
    if (!db_ready() || !ssdb_del(it->kind, it->key)) {
        ui_toast("Couldn't remove it");
        return;
    }
    mood_clear(it->kind, it->key);
    info_draw();
    card_rest();
}
/* one song: tag it alone, or the album it is on */
static void scope_cb(lv_event_t *e) {
    (void)e;
    if (D.fly || !g_song) return;
    char *path = strdup(g_song), *name = strdup(g_song_name), album[MDB_STR], artist[MDB_STR];
    int whole = g_it[0].kind == SS_SONG, id = g_it[0].id;
    if (path && name && mdb_song_meta_by_path(path, album, sizeof album, artist, sizeof artist) && album[0]) {
        items_free();
        if (whole) item_add(SS_ALBUM, album, album, artist, id);
        else item_add(SS_SONG, path, name, artist, id);
        g_song = path;
        g_song_name = name;
        path = name = NULL;
        info_draw();
        card_rest();
    }
    free(path);
    free(name);
}

/* ---- the finger ---- */
static void drag_dir(float *dx, float *dy) {
    *dx = (float)(D.hx[3] - D.x0);
    *dy = (float)(D.hy[3] - D.y0);
}
static void card_touch(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;
    if (!lv_indev_active() || D.fly) return;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED) {
        lv_anim_delete(g_card_o[0], fly_step);
        D.x0 = p.x;
        D.y0 = p.y;
        for (int i = 0; i < 4; i++) {
            D.hx[i] = p.x;
            D.hy[i] = p.y;
            D.ht[i] = lv_tick_get();
        }
        D.spot = rim_at(p.x, p.y);
        D.on = D.spot >= 0 ? 2 : 1;
        if (D.on == 2) rim_light(D.spot);
        return;
    }
    if (!D.on) return;
    if (c == LV_EVENT_PRESSING) {
        if (p.x == D.hx[3] && p.y == D.hy[3]) return;
        if (lv_tick_elaps(D.ht[2]) >= 25) {                                   /* a sample about every 25 ms: the last 75 give the speed */
            memmove(D.hx, D.hx + 1, sizeof D.hx - sizeof D.hx[0]);
            memmove(D.hy, D.hy + 1, sizeof D.hy - sizeof D.hy[0]);
            memmove(D.ht, D.ht + 1, sizeof D.ht - sizeof D.ht[0]);
        }
        D.hx[3] = p.x;
        D.hy[3] = p.y;
        D.ht[3] = lv_tick_get();
        if (D.on != 1) return;
        float dx, dy;
        drag_dir(&dx, &dy);
        if (dx * dx + dy * dy < 64) return;                                   /* a finger is never quite still */
        lv_obj_set_pos(g_card_o[0], CX - CARD / 2 + (int)dx, CY - CARD / 2 + (int)dy);
        under_show();
        int k = dx * dx + dy * dy < 36 * 36 ? -1 : mood_spot(dx, -dy);
        if (k != D.spot || k < 0) word_set(k, dy < 20);
        D.spot = k;
        rim_light(k);
        return;
    }
    int on = D.on;                                                            /* released, or the touch was taken for a gesture */
    D.on = 0;
    float dx, dy, x, y;
    drag_dir(&dx, &dy);
    if (on == 2) {
        if (c == LV_EVENT_RELEASED && dx * dx + dy * dy < 26 * 26) {
            mood_spot_xy(D.spot, &x, &y);
            commit(x, y, x, -y);
        } else card_rest();
        return;
    }
    uint32_t dt = D.ht[3] - D.ht[0];
    if (c == LV_EVENT_RELEASED && lv_tick_elaps(D.ht[3]) < 60 && dt > 0) {    /* still moving: it goes on for a while */
        dx += (float)(D.hx[3] - D.hx[0]) * 110 / (float)dt;
        dy += (float)(D.hy[3] - D.hy[0]) * 110 / (float)dt;
    }
    float r = sqrtf(dx * dx + dy * dy);
    if (c == LV_EVENT_RELEASED && r >= 36 && (fabsf((float)(D.hx[3] - D.x0)) > 12 || fabsf((float)(D.hy[3] - D.y0)) > 12)) {
        float far = 0.45f + fminf(1, (r - 36) / 110) * 0.45f;                 /* pushed further: more of it */
        commit(dx / r * far, -dy / r * far, dx, dy);
        return;
    }
    fly(CX - CARD / 2, CY - CARD / 2, 160, NULL);
    card_rest();
}
static lv_obj_t *touch_area(void (*cb)(lv_event_t *)) {
    static const lv_event_code_t C[4] = { LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST };
    lv_obj_add_flag(g_page, LV_OBJ_FLAG_CLICKABLE);
    for (int i = 0; i < 4; i++) lv_obj_add_event_cb(g_page, cb, C[i], NULL);
    return g_page;
}
static lv_obj_t *card_make(void) {
    lv_obj_t *o = lv_obj_create(g_page);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, CARD, CARD);
    lv_obj_set_style_radius(o, 9, 0);
    lv_obj_set_style_bg_color(o, TC(SURFACE_RAISED), 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *img = lv_image_create(o);
    lv_obj_remove_flag(img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(l, TF(UI_32), 0);
    lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
    lv_obj_center(l);
    card_home(o);
    return o;
}
static lv_obj_t *layer(void) {                                                /* a bare full-page box that lets touches through */
    lv_obj_t *o = lv_obj_create(g_page);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, 360, 360);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static void build_card(void) {
    g_pile_o = image(g_page, &g_pilepic, PILE_X, PILE_Y);
    rim_build(g_page);
    g_info = layer();
    g_card_o[1] = card_make();
    g_card_o[0] = card_make();
    lv_obj_add_flag(g_card_o[1], LV_OBJ_FLAG_HIDDEN);
    g_word = line(g_page, "", 224, 200, TF(UI_24), TC(TEXT_PRIMARY));
    lv_obj_set_size(g_word, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_align(g_word, LV_ALIGN_TOP_MID);
    lv_obj_set_x(g_word, 0);
    lv_obj_set_style_pad_hor(g_word, 16, 0);
    lv_obj_set_style_pad_ver(g_word, 6, 0);
    lv_obj_set_style_radius(g_word, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_word, TC(CANVAS), 0);
    lv_obj_add_flag(g_word, LV_OBJ_FLAG_HIDDEN);
    memset(&D, 0, sizeof D);
    touch_area(card_touch);
    card_covers();
    covers_new();
    card_put(0, g_at);
    card_put(1, g_at + 1);
    pile_draw();
    info_draw();
    card_rest();
}

/* ---- the play page ---- */
static void fan_draw(void) {
    static const float X[5] = { 0, -40, 40, -70, 70 }, Y[5] = { 0, 7, 7, 20, 20 }, T[5] = { 0, -0.14f, 0.14f, -0.28f, 0.28f };
    mood_card_t c[5];
    int n = 0;
    for (; n < MOOD_REPS && g_reps[g_mood][n]; n++) {
        c[n] = (mood_card_t){ .size = n ? FAN_PX - 6 : FAN_PX + 4, .cx = FAN_W / 2 + X[n], .cy = 54 + Y[n], .turn = T[n], .keep = n > 2 ? 150 : n ? 200 : 256 };
        c[n].src = cover_px(g_reps[g_mood][n], &c[n].sw);
    }
    lv_obj_update_flag(g_pile_o, LV_OBJ_FLAG_HIDDEN, !n);
    if (!n || !mood_pile_pic(&g_pilepic, FAN_W, FAN_H, TC(CANVAS), TC(SURFACE_RAISED), c, n)) return;
    lv_image_set_src(g_pile_o, &g_pilepic.dsc);
    lv_obj_invalidate(g_pile_o);
}
static int keep_spot(float x, float y) {
    return mood_spot(x, y) == g_mood;
}
static void play(int save_it) {
    float x, y, r;
    int *ids = NULL;
    mood_spot_xy(g_mood, &x, &y);
    int n = db_ready() ? ssdb_pick(x, y, 60, keep_spot, &ids, &r) : 0;
    if (n <= 0) {
        ui_toast("Nothing to play here yet");
        return;
    }
    char name[96] = "";
    if (save_it) {                                                            /* the time: two saves never share a name */
        char day[24];
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(day, sizeof day, "%d %b %H:%M", &tm);
        snprintf(name, sizeof name, "SongSphere: %s, %s", spot_name(g_mood), day);
    }
    ui_app_play_ids(ids, n, 1, name, !save_it, save_it);                      /* playing opens Now Playing */
}
static void play_cb(lv_event_t *e) {
    (void)e;
    play(0);
}
static void keep_cb(lv_event_t *e) {
    (void)e;
    play(1);
}
static void more_cb(lv_event_t *e) {
    (void)e;
    if (!db_ready()) return;
    pile_make();
    if (!g_n) {
        ui_toast("Every album has a mood");
        return;
    }
    g_pile = 1;
    show(P_CARD);
}
static void play_draw(void) {
    lv_obj_clean(g_info);
    rim_light(g_mood);
    covers_want(g_reps[g_mood], MOOD_REPS, FAN_PX);
    covers_new();
    fan_draw();
    float x, y;
    mood_spot_xy(g_mood, &x, &y);
    const lv_font_t *fw = TF(UI_24), *fc = TF(UI_16);
    int n = g_songs[g_mood], wy = 173, cy = wy + lv_font_get_line_height(fw) + 1;
    char t[48];
    snprintf(t, sizeof t, n ? "%d song%s" : "No songs yet", n, n == 1 ? "" : "s");
    line(g_info, cased(spot_name(g_mood)), wy, 220, fw, sphere_ui_mood_ink(x, y, TC(CANVAS)));
    line(g_info, cased(t), cy, 200, fc, TC(TEXT_SECONDARY));
    int by = cy + lv_font_get_line_height(fc) + 7;
    if (n) {
        lv_obj_t *b = lv_obj_create(g_info);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 44, 44);
        lv_obj_set_pos(b, 158, by);
        lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(b, mood_col(x, y), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
        lv_obj_set_ext_click_area(b, 10);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, LV_SYMBOL_PLAY);
        lv_obj_set_style_text_font(l, TF(UI_20), 0);
        lv_obj_set_style_text_color(l, theme_on_color(mood_col(x, y)), 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 2, 0);
        lv_obj_add_event_cb(b, play_cb, LV_EVENT_CLICKED, NULL);
    }
    static const link_t L[2] = { { "Tag more", more_cb }, { "Save", keep_cb } };
    links(g_info, n ? by + 50 : by + 10, L, n ? 2 : 1);
}
static void play_go(int k) {
    if (k == g_mood || k < 0) return;
    g_mood = k;
    play_draw();
}
static void play_touch(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;
    if (!lv_indev_active()) return;
    lv_indev_get_point(lv_indev_active(), &p);
    if (c == LV_EVENT_PRESSED) {
        D.x0 = p.x;
        D.y0 = p.y;
        D.on = 1;
    }
    if (c != LV_EVENT_RELEASED || !D.on) return;
    D.on = 0;
    int dx = p.x - D.x0, dy = p.y - D.y0;
    if (dx * dx + dy * dy < 26 * 26) play_go(rim_at(p.x, p.y));
    else if (abs(dx) > 40 && abs(dx) > abs(dy)) {                             /* a swipe over the covers: the next mood that has songs */
        for (int i = 1, k = g_mood; i <= MOOD_SPOTS; i++) {
            k = (k + (dx > 0 ? 1 : MOOD_SPOTS - 1)) % MOOD_SPOTS;
            if (g_songs[k]) {
                play_go(k);
                break;
            }
        }
    }
}
static void build_play(void) {
    g_pile_o = image(g_page, &g_pilepic, FAN_X, FAN_Y);
    rim_build(g_page);
    g_info = layer();
    memset(&D, 0, sizeof D);
    touch_area(play_touch);
    play_draw();
}
static int play_scan(void) {                                                  /* 0 = nothing has a mood yet */
    int best = 0, any = 0;
    mood_scan(g_songs, g_reps);
    for (int k = 0; k < MOOD_SPOTS; k++) {
        any |= g_songs[k];
        if (g_songs[k] > g_songs[best]) best = k;
    }
    if (!g_songs[g_mood]) g_mood = best;
    return any != 0;
}

/* ---- pages ---- */
static void release(void) {
    page_drop();
    pics_free();
    zthumb_force(0);
    zthumb_trim(100);
    ssdb_close();
    g_ok = 0;
    if (g_timer) lv_timer_pause(g_timer);
}
static void tick(lv_timer_t *t) {
    (void)t;
    if (screen_current() != SCR_SPHERE && lv_obj_has_flag(g_root, LV_OBJ_FLAG_HIDDEN)) {
        release();
        return;
    }
    if (!g_page || D.on || D.fly || lv_anim_get(g_card_o[0], fly_step)) return;    /* never in the way of a moving card */
    if (!covers_new()) return;
    if (g_pg == P_PLAY) fan_draw();
    else {
        card_put(0, g_at);
        card_put(1, g_at + 1);
        pile_draw();
    }
}
static void show(int page) {
    if (!g_root) return;
    page_drop();
    if (page == P_PLAY) play_scan();
    g_pg = page;
    g_page = lv_obj_create(g_root);
    lv_obj_remove_style_all(g_page);
    lv_obj_set_size(g_page, 360, 360);
    lv_obj_remove_flag(g_page, LV_OBJ_FLAG_SCROLLABLE);
    kit_bare(g_page);
    g_stash = layer();
    lv_obj_add_flag(g_stash, LV_OBJ_FLAG_HIDDEN);
    zthumb_force(1);
    if (page == P_PLAY) build_play();
    else build_card();
    if (!g_timer) g_timer = lv_timer_create(tick, 100, NULL);
    lv_timer_resume(g_timer);
}
/* the screen comes back (from the screensaver, or Back from Now Playing): its page was let go, make it again */
void sphere_ui_entering(void) {
    if (g_page || g_pg == P_NONE) return;
    if (g_pg == P_CARD && g_at >= g_n) return;
    show(g_pg);
}
/* screen_back: the pile goes back to the play page, once there is something to play */
int sphere_ui_back_consumed(void) {
    if (g_pg == P_CARD && g_pile && play_scan()) {
        show(P_PLAY);
        return 1;
    }
    return 0;
}
/* the middle belongs to the card, never to the back swipe; the rim keeps the edge gestures */
int sphere_ui_owns_point(int x, int y) {
    return g_page && rim_at(x, y) < 0;
}
void sphere_ui_create(lv_obj_t *root) {
    g_root = root;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
}
static int ready(void) {
    if (!db_ready()) {
        ui_toast("SongSphere can't read the library");
        return 0;
    }
    return 1;
}
void sphere_ui_open(void) {
    screen_need(SCR_SPHERE);
    if (!sphere_ui_enabled()) {
        ui_toast("SongSphere is off: Settings > Playback");
        return;
    }
    if (!ready()) return;
    if (play_scan()) show(P_PLAY);
    else {                                                                    /* nothing has a mood yet: start with that */
        pile_make();
        if (!g_n) {
            ui_toast("No albums in the library");
            return;
        }
        g_pile = 1;
        show(P_CARD);
    }
    screen_show(SCR_SPHERE);
}
static void card_open(void) {
    if (!g_n) return;
    g_pile = 0;
    show(P_CARD);
    screen_show(SCR_SPHERE);
}
/* one song (key = path), album or artist, from any menu */
void sphere_ui_tag(int kind, const char *key, const char *name) {
    if (!key || !key[0]) return;
    screen_need(SCR_SPHERE);
    char k[1024];
    snprintf(k, sizeof k, "%s", key);                                         /* the caller's text may be a card of ours */
    items_free();
    if (kind == SS_SONG) {
        char album[MDB_STR] = "", artist[MDB_STR] = "";
        int known = mdb_song_meta_by_path(k, album, sizeof album, artist, sizeof artist);
        mdb_song_t s;
        if ((!name || !name[0]) && mdb_song_by_path(k, &s) && s.title[0]) name = s.title;
        item_add(kind, k, name, artist, mdb_song_id_by_path(k));
        if (known && album[0] && g_n) {
            g_song = strdup(k);
            g_song_name = strdup(g_it[0].name);
            if (!g_song || !g_song_name) g_song = NULL;
        }
    } else {
        const mdb_row_t *r = row_of(kind, k);
        item_add(kind, k, name, kind == SS_ALBUM && r ? row_owner(r) : "Artist", r ? r->id : 0);
    }
    card_open();
}
/* several picked ones: the same mood for all */
void sphere_ui_tag_many(int kind, char *const *keys, int n) {
    if (n == 1) {
        sphere_ui_tag(kind, keys[0], NULL);
        return;
    }
    screen_need(SCR_SPHERE);
    items_free();
    for (int i = 0; i < n; i++) {
        int id = 0;
        if (i < 3) {                                                          /* only the top three are seen */
            const mdb_row_t *r = kind == SS_SONG ? NULL : row_of(kind, keys[i]);
            id = kind == SS_SONG ? mdb_song_id_by_path(keys[i]) : r ? r->id : 0;
        }
        item_add(kind, keys[i], NULL, NULL, id);
    }
    g_many = g_n > 1;
    card_open();
}
/* a song's spot: its own (1), its album's (2) or its artist's (3); 0 = none */
int sphere_ui_song_spot(const char *path, const char *album, const char *artist, float *x, float *y) {
    if (!path || !path[0]) return 0;
    if (mood_get(SS_SONG, path, x, y)) return 1;
    mdb_song_t s;
    if ((!album || !artist) && mdb_song_by_path(path, &s)) {
        if (!album) album = s.album;
        if (!artist) artist = s.artist_group[0] ? s.artist_group : s.artist;
    }
    if (mood_get(SS_ALBUM, album, x, y)) return 2;
    return mood_get(SS_ARTIST, artist, x, y) ? 3 : 0;
}
const char *sphere_ui_mood_name(float x, float y) {
    return sphere_mood_name(x, y);
}
lv_color_t sphere_ui_mood_colour(float x, float y) {
    return mood_col(x, y);
}
/* host renders: 0 = as opened, 1 = the pile, 3 = the play page at a spot */
void sphere_ui_test(int page, float x, float y) {
    screen_need(SCR_SPHERE);
    if (!ready()) return;
    if (page == 0) {
        sphere_ui_open();
        return;
    }
    g_mood = mood_spot(x, y);
    if (page == 1) {
        pile_make();
        g_pile = 1;
    }
    if (page == 1 && !g_n) return;
    show(page == 1 ? P_CARD : P_PLAY);
    screen_show(SCR_SPHERE);
}
