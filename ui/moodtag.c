/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The mood tags in memory - see moodtag.h. A tag is 16 bytes in a hash table; the file is read once, on first use, and
 * closed again. No file (nobody ever tagged anything) costs one access() call. */
#include "moodtag.h"
#include "songsphere/mood.h"
#include "songsphere/ssdb.h"
#include "musicdb.h"
#include "sqlite3.h"
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    uint64_t k;               /* 0 = free, 1 = removed */
    float x, y;
} tag_t;
static tag_t *g_t;
static unsigned g_cap, g_n;   /* cap: a power of two; n counts removed ones too */
static int g_read;
typedef struct {
    char *path;
    int id;                   /* SONG.ID, for mood_scan */
} own_t;
static own_t *g_own;          /* the songs with a tag of their own */
static int g_nown, g_own_cap;

static uint64_t key_of(int kind, const char *s) {
    uint64_t h = 1469598103934665603ull ^ (unsigned)(kind + 1);
    h *= 1099511628211ull;
    for (; *s; s++) {
        h ^= (unsigned char)*s;
        h *= 1099511628211ull;
    }
    return h < 2 ? 2 : h;
}
static tag_t *find(uint64_t k) {
    if (!g_cap) return NULL;
    for (unsigned i = (unsigned)k & (g_cap - 1);; i = (i + 1) & (g_cap - 1)) {
        if (g_t[i].k == k) return &g_t[i];
        if (!g_t[i].k) return NULL;
    }
}
static void put(uint64_t k, float x, float y) {
    tag_t *t = find(k);
    if (!t) {
        if ((g_n + 1) * 4 > g_cap * 3) {                                       /* never fuller than three quarters */
            unsigned cap = g_cap ? g_cap * 2 : 64, old = g_cap;
            tag_t *o = g_t, *n = calloc(cap, sizeof *n);
            if (!n) return;
            g_t = n;
            g_cap = cap;
            g_n = 0;
            for (unsigned i = 0; i < old; i++) if (o[i].k > 1) put(o[i].k, o[i].x, o[i].y);
            free(o);
        }
        unsigned i = (unsigned)k & (g_cap - 1);
        while (g_t[i].k) i = (i + 1) & (g_cap - 1);
        t = &g_t[i];
        t->k = k;
        g_n++;
    }
    t->x = x;
    t->y = y;
}
static void own_add(const char *path) {
    for (int i = 0; i < g_nown; i++) if (!strcmp(g_own[i].path, path)) return;
    if (g_nown == g_own_cap) {
        int c = g_own_cap ? g_own_cap * 2 : 32;
        own_t *n = realloc(g_own, sizeof *n * (size_t)c);
        if (!n) return;
        g_own = n;
        g_own_cap = c;
    }
    char *p = strdup(path);
    if (p) g_own[g_nown++] = (own_t){ p, 0 };
}
const char *mood_db_path(void) {
    /* the add-on's file, until SongSphere has taken it over */
    static const char NEW[] = "/usr/data/songsphere.db", OLD[] = "/usr/data/apps/songsphere/sphere.db";
    const char *t = getenv("SS_DB");
    return t ? t : access(NEW, F_OK) && !access(OLD, R_OK) ? OLD : NEW;
}
static void load(void) {
    if (g_read) return;
    g_read = 1;
    sqlite3 *db = NULL;
    sqlite3_stmt *st;
    if (access(mood_db_path(), R_OK)) return;
    if (sqlite3_open_v2(mood_db_path(), &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(db, 300);
        if (sqlite3_prepare_v2(db, "SELECT KIND,KEY,X,Y FROM PLACE;", -1, &st, NULL) == SQLITE_OK) {
            while (sqlite3_step(st) == SQLITE_ROW) {
                const char *k = (const char *)sqlite3_column_text(st, 1);
                if (!k) continue;
                int kind = sqlite3_column_int(st, 0);
                put(key_of(kind, k), (float)sqlite3_column_double(st, 2), (float)sqlite3_column_double(st, 3));
                if (kind == SS_SONG) own_add(k);
            }
            sqlite3_finalize(st);
        }
    }
    if (db) sqlite3_close(db);
}
void mood_forget(void) {
    free(g_t);
    for (int i = 0; i < g_nown; i++) free(g_own[i].path);
    free(g_own);
    g_t = NULL;
    g_own = NULL;
    g_cap = g_n = 0;
    g_nown = g_own_cap = g_read = 0;
}
int mood_get(int kind, const char *key, float *x, float *y) {
    if (!key || !key[0]) return 0;
    load();
    const tag_t *t = g_n ? find(key_of(kind, key)) : NULL;
    if (!t) return 0;
    *x = t->x;
    *y = t->y;
    return 1;
}
void mood_set(int kind, const char *key, float x, float y) {
    load();
    put(key_of(kind, key), x, y);
    if (kind == SS_SONG) own_add(key);
}
void mood_clear(int kind, const char *key) {
    load();
    tag_t *t = g_n ? find(key_of(kind, key)) : NULL;
    if (t) t->k = 1;
    if (kind == SS_SONG) for (int i = 0; i < g_nown; i++) if (!strcmp(g_own[i].path, key)) {
        free(g_own[i].path);
        g_own[i] = g_own[--g_nown];
        break;
    }
}
int mood_spot(float x, float y) {
    if (x * x + y * y < 0.25f * 0.25f) return 8;                               /* as sphere_mood_name() */
    float a = atan2f(y, x) * 57.29578f;
    if (a < 0) a += 360;
    return (int)((a + 22.5f) / 45) % 8;
}
void mood_spot_xy(int spot, float *x, float *y) {
    float a = (float)spot * 0.785398f, r = spot < 8 ? 0.72f : 0;
    *x = cosf(a) * r;
    *y = sinf(a) * r;
}
static int own_cmp(const void *a, const void *b) {
    int x = ((const own_t *)a)->id, y = ((const own_t *)b)->id;
    return x < y ? -1 : x > y;
}
void mood_scan(int songs[MOOD_SPOTS], int reps[MOOD_SPOTS][MOOD_REPS]) {
    memset(songs, 0, sizeof(int) * MOOD_SPOTS);
    memset(reps, 0, sizeof(int) * MOOD_SPOTS * MOOD_REPS);
    load();
    if (!g_n) return;
    for (int i = 0; i < g_nown; i++) g_own[i].id = mdb_song_id_by_path(g_own[i].path);
    if (g_nown) qsort(g_own, (size_t)g_nown, sizeof *g_own, own_cmp);
    unsigned seen[MOOD_SPOTS][MOOD_REPS] = { { 0 } };
    const char *last_al = NULL, *last_ar = NULL;                               /* texts are shared: the same pointer is the same name */
    int last = -1;
    for (int i = 0, n = mdb_song_count(); i < n; i++) {
        const mdb_row_t *r = mdb_song(i);
        if (!r) continue;
        float x, y;
        int s = -1;
        own_t want = { NULL, r->id }, *o = g_nown ? bsearch(&want, g_own, (size_t)g_nown, sizeof *g_own, own_cmp) : NULL;
        if (o && mood_get(SS_SONG, o->path, &x, &y)) s = mood_spot(x, y);
        else {
            if (r->album != last_al || r->artist_group != last_ar) {
                last_al = r->album;
                last_ar = r->artist_group;
                last = mood_get(SS_ALBUM, r->album, &x, &y) || mood_get(SS_ARTIST, r->artist_group[0] ? r->artist_group : r->artist, &x, &y) ? mood_spot(x, y) : -1;
            }
            s = last;
        }
        if (s < 0) continue;
        songs[s]++;
        for (int k = 0; k < MOOD_REPS; k++) {
            if (reps[s][k] && seen[s][k] == r->album_h) break;
            if (reps[s][k]) continue;
            reps[s][k] = r->id;
            seen[s][k] = r->album_h;
            break;
        }
    }
}
