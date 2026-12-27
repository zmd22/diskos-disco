/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "sdio.h"
#include "musicdb.h"
#include "fwcaps.h"
#include "sqlite3.h"
#define JSMN_HEADER      /* declarations only; the implementation lives in ipc.c */
#include "jsmn.h"
#include "textutil.h"
#include "artcache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <strings.h>
#include <pthread.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/prctl.h>
#include <time.h>
#include <stdatomic.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>

#ifndef DB_PATH
#define DB_PATH "/usr/data/fiio/db/song.db"
#endif

/* The whole library is held in a dynamically-sized array (no fixed cap): sized to
 * the actual SONG count at load. Loaded once at startup, so the realloc never moves
 * under live pointers. */
static mdb_row_t *g_songs = NULL;
static struct strblk *g_strs;    /* the texts of g_songs */
static int g_n = 0;
static unsigned g_songs_rev;     /* counts the reads: rows from an older one are gone */
unsigned mdb_songs_rev(void) {
    return g_songs_rev;
}
static int g_cap = 0;
/* Copies of a song that album lists leave out (Hide Duplicates): row `idx` is the same song as row `keep`,
 * which lies in another folder. Sorted by idx; found when the list is read (dups_find). */
typedef struct {
    int idx, keep;
} dup_t;
static dup_t *g_dup;
static int g_ndup;
static int g_hide_dups = 1;
static int g_load_err = 0;   /* mdb_load hit a DB error (BUSY/IOERR/OOM) vs a genuinely empty library */

/* ---- cached group lists (Artists/Albums/Genres) --------------------------
 * These are derived from g_songs by parse+sort+dedup - expensive to recompute
 * on every list open.  Build once, cache, and return a fast memcpy thereafter
 * (so opening Artists/Albums is as instant as Songs).  mdb_load() invalidates. */
static char (*g_cart)[MDB_STR];
static int  g_cart_n = -1;   /* artists */
static char (*g_calb)[MDB_STR], (*g_calb_ar)[MDB_STR];
static int *g_calb_ct;
static int g_calb_n = -1; /* albums */
static int *g_calb_rep;   /* per album: SONG.ID of its first song in library order (cover prewarm representative) */
static char (*g_cgen)[MDB_STR];
static int *g_cgen_ct;
static int g_cgen_n = -1;   /* genres */
static int g_artist_mode;      /* 0 = Artists by ARTIST (collaborations split), 1 = by album artist (else artist) */
static void groups_free(void) {
    free(g_cart);
    g_cart = NULL;
    g_cart_n = -1;
    free(g_calb);
    free(g_calb_ar);
    free(g_calb_ct);
    free(g_calb_rep);
    g_calb = NULL;
    g_calb_ar = NULL;
    g_calb_ct = NULL;
    g_calb_rep = NULL;
    g_calb_n = -1;
    free(g_cgen);
    free(g_cgen_ct);
    g_cgen = NULL;
    g_cgen_ct = NULL;
    g_cgen_n = -1;
}

static void trim(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p)+1);
    int n = (int)strlen(s);
    while (n > 0 && (s[n-1] == ' ' || s[n-1] == '\t' || s[n-1] == '\r' || s[n-1] == '\n')) s[--n] = 0;
}

/* One cached read/write connection, opened lazily. Holds no lock while idle, so
 * it coexists with mq_player (rollback-journal DB) via the busy timeout. All
 * mdb_* calls run on the UI thread. Prepared statements + bound params replace
 * the old popen("sqlite3 ...") + hand-built SQL (no escaping/injection/parse
 * bugs, no fork/exec per query). */
static sqlite3 *g_db;
/* g_db is shared across the UI thread, the art worker, and the prewarm thread.
 * The lazy open must be serialized (a plain `if(!g_db) open` is a data race: two
 * threads can both open, publish competing handles, and corrupt state -> SIGSEGV).
 * The mutex also gives a memory barrier so a published g_db is fully initialised
 * before another thread sees it. FULLMUTEX makes concurrent USE of the open handle
 * safe (sqlite serializes every API call on it). */
/* The path index queue and history lookups rely on (a rescan makes it too). Without it every lookup by path scans the
 * whole song table, so an existing library gets it once, on its own connection in a background thread: building it on
 * a large library takes a while and must never hold up start-up or a frame. A locked database (the player writing) is
 * retried a few times; failing that, the next start tries again. Nothing else waits for it: lookups just stay slower
 * until it exists. Building it holds a short write lock, so it starts 45 s after launch, once the player has finished
 * its own start-up writes. The same non-unique index the scanner creates, so the player's own query order is unchanged. */
static void *mdb_index_worker(void *a) {
    (void)a;
    sleep(45);              /* after start-up settles: the player writes this database while it starts */
    for (int attempt = 0; attempt < 4; attempt++) {
        if (attempt) sleep(20);
        sqlite3 *d = NULL;
        if (sqlite3_open_v2(DB_PATH, &d, SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX, NULL) != SQLITE_OK) {
            if (d) sqlite3_close(d);
            continue;
        }
        sqlite3_busy_timeout(d, 3000);
        char *err = NULL;
        int rc = sqlite3_exec(d, "CREATE INDEX IF NOT EXISTS diskos_song_path ON SONG(PATH);", 0, 0, &err);
        sqlite3_close(d);
        if (rc == SQLITE_OK) {
            sqlite3_free(err);
            return NULL;
        }
        fprintf(stderr, "musicdb: path index not created yet (%s), will retry\n", err ? err : "error");
        fflush(stderr);
        sqlite3_free(err);
        if (rc != SQLITE_BUSY && rc != SQLITE_LOCKED) return NULL;   /* not a lock: no point retrying now */
    }
    return NULL;
}
static void mdb_index_start(void) {
    static int started;
    if (started) return;
    started = 1;
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&th, &at, mdb_index_worker, NULL) != 0) started = 0;   /* couldn't start: try on the next open */
    pthread_attr_destroy(&at);
}
static pthread_mutex_t g_db_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_t writer_owner;
static int writer_owner_set;
static sqlite3 *db(void) {
    pthread_mutex_lock(&g_db_mu);
    if (!g_db) {
        if (!writer_owner_set) {
            writer_owner = pthread_self();
            writer_owner_set = 1;
        }
        sqlite3 *tmp = NULL;
        if (sqlite3_open_v2(DB_PATH, &tmp, SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX, NULL) == SQLITE_OK) {
            sqlite3_busy_timeout(tmp, 4000);
            /* persistent per-song accent cache (computed once from album art, survives reboot).
             * ALTER is idempotent here: harmless error if the column already exists. */
            sqlite3_exec(tmp, "ALTER TABLE SONG ADD COLUMN ACCENT INTEGER DEFAULT 0;", 0, 0, 0);
            /* the cover fingerprint (artcache_key) the accent was computed from: a replaced cover -> new
             * fingerprint -> the accent is recomputed instead of staying on the old art's colour */
            sqlite3_exec(tmp, "ALTER TABLE SONG ADD COLUMN ACCENT_KEY TEXT;", 0, 0, 0);
            /* diskOS-owned play history (separate table -> no SONG schema change, survives rescans,
             * ignored by the stock player). Drives Most-Played / Recently-Played. */
            sqlite3_exec(tmp, "CREATE TABLE IF NOT EXISTS PLAY_STATS(PATH TEXT PRIMARY KEY, "
                              "PLAYS INTEGER DEFAULT 0, LAST_PLAYED INTEGER DEFAULT 0);", 0, 0, 0);
            /* diskOS-owned listening log for Listening Stats: one row per song that really played (when, for how long,
             * and what it was as the library had it then, so a rescan or a renamed file keeps its history). */
            sqlite3_exec(tmp, "CREATE TABLE IF NOT EXISTS PLAY_LOG(ID INTEGER PRIMARY KEY, AT INTEGER NOT NULL, "
                              "MS INTEGER NOT NULL, PATH TEXT, TITLE TEXT, ARTIST TEXT, ALBUM TEXT, AARTIST TEXT);", 0, 0, 0);
            sqlite3_exec(tmp, "CREATE INDEX IF NOT EXISTS PLAY_LOG_AT ON PLAY_LOG(AT);", 0, 0, 0);
            mdb_index_start();      /* the SONG(PATH) index, in the background (never on this thread) */
            /* diskOS-owned audiobook progress (separate table, path-keyed like PLAY_STATS, survives
             * rescans + the stock DB rebuild). One bookmark per book; MEMBER_PATH is the file that was
             * playing (a multipart book has several), POSITION_MS the spot within it. */
            sqlite3_exec(tmp, "CREATE TABLE IF NOT EXISTS BOOK_PROGRESS(BOOK_KEY TEXT PRIMARY KEY, "
                              "MEMBER_PATH TEXT NOT NULL, POSITION_MS INTEGER NOT NULL DEFAULT 0, "
                              "UPDATED_AT INTEGER NOT NULL DEFAULT 0, COMPLETED INTEGER NOT NULL DEFAULT 0);", 0, 0, 0);
            /* diskOS-owned monotone counter + per-playlist export identity. A playlist's export filename
             * is keyed by a UID from this counter, not its pid or creation time: the create-allocator can
             * reuse a pid after a delete (it UPDATEs a new row's id upward without advancing
             * sqlite_sequence), and two creations can share a whole-second ADD_TIME, so neither is a
             * reuse-proof identity. The counter only ever increases and is persisted, so a UID is never
             * reused across playlist lifetimes -> two different playlists never target the same .m3u. */
            sqlite3_exec(tmp, "CREATE TABLE IF NOT EXISTS DISKOS_META(K TEXT PRIMARY KEY, V INTEGER NOT NULL);", 0, 0, 0);
            sqlite3_exec(tmp, "CREATE TABLE IF NOT EXISTS DISKOS_PL_EXPORT(PID INTEGER PRIMARY KEY, UID INTEGER NOT NULL);", 0, 0, 0);
            g_db = tmp;   /* publish only after full init */
        } else if (tmp) {
            sqlite3_close(tmp);
        }
    }
    sqlite3 *ret = g_db;
    pthread_mutex_unlock(&g_db_mu);
    return ret;
}
/* Dedicated connection for the worker-thread accent cache (mdb_set_song_accent / mdb_song_accent_fresh) only.
 * Keeping that UPDATE off g_db means a worker's row-change can never be misread by a
 * UI-thread sqlite3_changes() (which follows the UI thread's own step()), and a worker
 * write can never join/rollback a g_db transaction. INVARIANT: nothing else may use
 * g_db_w, and no code here may call sqlite3_changes() on it (would reintroduce a race
 * between the two worker threads). Shorter busy_timeout than g_db: a stuck UI txn must
 * not wedge art decode for seconds - the accent write is best-effort, retried next decode. */
static sqlite3 *g_db_w;
static pthread_mutex_t g_db_w_mu = PTHREAD_MUTEX_INITIALIZER;
static sqlite3 *db_w(void) {
    db();   /* ensure the main connection (and its ACCENT-column ALTER) is initialised first,
             * so g_db_w never races an ALTER and the SONG.ACCENT column always exists. */
    pthread_mutex_lock(&g_db_w_mu);
    if (!g_db_w) {
        sqlite3 *tmp = NULL;
        if (sqlite3_open_v2(DB_PATH, &tmp, SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX, NULL) == SQLITE_OK) {
            sqlite3_busy_timeout(tmp, 500);
            sqlite3_exec(tmp, "PRAGMA cache_size=-256;", 0, 0, 0);
            g_db_w = tmp;
        } else if (tmp) {
            sqlite3_close(tmp);
        }
    }
    sqlite3 *ret = g_db_w;
    pthread_mutex_unlock(&g_db_w_mu);
    return ret;
}
/* Read-only lookups never wait behind the player's writer on the UI thread.
 * Each worker owns its connection; SQLite handles cannot leak between transactions
 * or threads. Main-thread reads inside a UI write transaction keep that transaction. */
typedef struct {
    sqlite3 *d;
    dev_t dev;
    ino_t ino;
} mdb_reader_t;
static pthread_key_t reader_key;
static pthread_once_t reader_once = PTHREAD_ONCE_INIT;
static int reader_key_ok;
static void reader_destroy(void *p) {
    mdb_reader_t *r = p;
    if (r) {
        if (r->d) sqlite3_close(r->d);
        free(r);
    }
}
static void reader_init(void) {
    reader_key_ok = pthread_key_create(&reader_key, reader_destroy) == 0;
}
static sqlite3 *db_read_wait(int wait_ms) {
    pthread_mutex_lock(&g_db_mu);
    sqlite3 *writer = g_db;
    int owner = writer_owner_set && pthread_equal(writer_owner, pthread_self());
    pthread_mutex_unlock(&g_db_mu);
    if (owner && writer && !sqlite3_get_autocommit(writer)) return writer;
    pthread_once(&reader_once, reader_init);
    if (!reader_key_ok) return NULL;
    mdb_reader_t *r = pthread_getspecific(reader_key);
    if (!r) {
        r = calloc(1, sizeof*r);
        if (!r) return NULL;
        if (pthread_setspecific(reader_key, r)) {
            free(r);
            return NULL;
        }
    }
    struct stat st;
    if (stat(DB_PATH, &st)) return NULL;
    if (r->d && (r->dev != st.st_dev || r->ino != st.st_ino)) {
        sqlite3_close(r->d);
        r->d = NULL;
    }
    if (!r->d) {
        if (sqlite3_open_v2(DB_PATH, &r->d, SQLITE_OPEN_READONLY|SQLITE_OPEN_NOMUTEX, NULL) != SQLITE_OK) {
            if (r->d) sqlite3_close(r->d);
            r->d = NULL;
            return NULL;
        }
        sqlite3_exec(r->d, "PRAGMA cache_size=-512;", 0, 0, 0);   /* every thread has one of these; SQLite's own 2 MB each is too much here */
        r->dev = st.st_dev;
        r->ino = st.st_ino;
    }
    sqlite3_busy_timeout(r->d, wait_ms);   /* set on every call: the connection is shared by all reads on this thread */
    return r->d;
}
/* Most reads never wait: a busy database just means "try again next frame". */
static sqlite3 *db_read(void) {
    return db_read_wait(0);
}
/* Queue lookups happen exactly when a song changes, which is when the player writes the database. Giving up at once
 * (2.5.1-2.5.5) made the queue skip its turn, so these wait briefly, as they did up to 2.5.0 (then up to 4 s). */
#define QUEUE_READ_WAIT_MS 1500
/* per-song accent (0xRRGGBB packed, 0 = not computed yet). Persisted in SONG.ACCENT. */
int mdb_song_accent(const char *path) {
    sqlite3 *d = db_read();
    if (!d || !path) return 0;
    sqlite3_stmt *st;
    int rgb = 0;
    if (sqlite3_prepare_v2(d, "SELECT ACCENT FROM SONG WHERE PATH=? LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) rgb = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return rgb;
}
void mdb_set_song_accent(const char *path, int rgb, const char *cover_key) {
    sqlite3 *d = db_w();
    if (!d || !path) return;   /* worker-only write on its private connection */
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "UPDATE SONG SET ACCENT=?, ACCENT_KEY=? WHERE PATH=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, rgb);
        if (cover_key && cover_key[0]) sqlite3_bind_text(st, 2, cover_key, -1, SQLITE_STATIC);
        else sqlite3_bind_null(st, 2);
        sqlite3_bind_text(st, 3, path, -1, SQLITE_STATIC);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
}
/* 1 = the stored accent belongs to the cover whose fingerprint is `cover_key` (keep it); 0 = none yet, or it was
 * computed from a different cover (recompute). An accent stored before fingerprints existed (ACCENT_KEY NULL) is
 * adopted for the current cover once - no library-wide recompute - so only LATER cover changes are detected. */
int mdb_song_accent_fresh(const char *path, const char *cover_key) {
    sqlite3 *d = db_w();
    if (!d || !path || !cover_key || !cover_key[0]) return 0;
    sqlite3_stmt *st;
    int rgb = 0, fresh = 0, legacy = 0;
    if (sqlite3_prepare_v2(d, "SELECT ACCENT, ACCENT_KEY FROM SONG WHERE PATH=? LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) {
            rgb = sqlite3_column_int(st, 0);
            const unsigned char *k = sqlite3_column_text(st, 1);
            if (rgb && !k) legacy = 1;
            else if (rgb && !strcmp((const char *)k, cover_key)) fresh = 1;
        }
        sqlite3_finalize(st);
    }
    if (legacy && sqlite3_prepare_v2(d, "UPDATE SONG SET ACCENT_KEY=? WHERE PATH=? AND ACCENT_KEY IS NULL;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, cover_key, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 2, path, -1, SQLITE_STATIC);
        sqlite3_step(st);
        sqlite3_finalize(st);
        fresh = 1;
    }
    return fresh;
}
/* prewarm iterator: next SONG with ID > after_id, ordered by ID (covers all rows,
 * not just the in-memory cap). Fills *id and path. Returns 1 if a row was found.
 * Own prepared statement each call -> safe to call from the prewarm thread under
 * SQLITE_THREADSAFE=1 (serialized) alongside the UI thread's DB use. */
int mdb_prewarm_next(int after_id, int *id, char *path, int cap) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    int found = 0;
    if (sqlite3_prepare_v2(d, "SELECT ID, PATH FROM SONG WHERE ID > ? ORDER BY ID LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, after_id);
        if (sqlite3_step(st) == SQLITE_ROW) {
            if (id) *id = sqlite3_column_int(st, 0);
            const char *p = (const char *)sqlite3_column_text(st, 1);
            if (path && cap > 0) snprintf(path, cap, "%s", p ? p : "");
            found = 1;
        }
        sqlite3_finalize(st);
    }
    return found;
}
/* text column, never NULL (so snprintf "%s" is safe) */
static unsigned album_hash(const char *v) {
    unsigned h = 2166136261u;
    for (const unsigned char *q = (const unsigned char *)v; *q; q++) h = (h ^ *q) * 16777619u;
    return h;
}   /* FNV-1a of the FULL album value */
static const char *colt(sqlite3_stmt *st, int i) {
    const char *t = (const char *)sqlite3_column_text(st, i);
    return t ? t : "";
}
/* 1 if `table` has column `col`. Stock schemas differ by firmware: CUSTOM_PLAYLIST gained IS_M3U/M3U_PATH only in
 * V2.40 (V2.09/V2.28 players create it without them - fixture strings), so a copy that names them must check first. */
static int table_has_col(sqlite3 *d, const char *table, const char *col) {
    char q[96];
    snprintf(q, sizeof q, "PRAGMA table_info(%s);", table);
    sqlite3_stmt *st;
    int has = 0;
    if (sqlite3_prepare_v2(d, q, -1, &st, NULL) != SQLITE_OK) return 0;
    while (!has && sqlite3_step(st) == SQLITE_ROW) {
        const unsigned char *n = sqlite3_column_text(st, 1);
        has = n && !strcasecmp((const char *)n, col);
    }
    sqlite3_finalize(st);
    return has;
}
static int playlist_has_m3u_cols(sqlite3 *d) {
    return table_has_col(d, "CUSTOM_PLAYLIST", "IS_M3U") && table_has_col(d, "CUSTOM_PLAYLIST", "M3U_PATH");
}

/* The player's Songs order (mq_ui/mq_player V2.57 song-list SQL): plain files by title code (name code when untitled), sheet
 * and image tracks after them, then ID for ties. GROUP_CODE_EXPR = the Artists-view key's code under "Album Artist". */
#define MDB_SONG_ORDER \
    "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END," \
    "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END,CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END,ID"
#define MDB_GROUP_CODE_EXPR "CASE WHEN NULLIF(ALBUM_ARTIST,'') IS NOT NULL AND ALBUM_ARTIST_CODE IS NOT NULL THEN ALBUM_ARTIST_CODE ELSE ARTIST_CODE END"

/* One read of the whole song list, into the caller's own set: mdb_load() and the thread below share it. */
typedef struct strblk {
    struct strblk *next;
    size_t used;
    char b[];
} strblk_t;
#define STRBLK (32 * 1024)
typedef struct {
    mdb_row_t *v;
    int n, cap, err;
    strblk_t *str;               /* the rows' texts */
    dup_t *dup;
    int ndup;
} songset_t;
static void strs_free(strblk_t *b) {
    while (b) {
        strblk_t *n = b->next;
        free(b);
        b = n;
    }
}
/* t as a row keeps it: cut to MDB_STR - 1 bytes, trimmed if asked, "" without storage; NULL when there is no memory */
static const char *str_keep(songset_t *set, const char *t, int trimmed) {
    char buf[MDB_STR];
    snprintf(buf, sizeof buf, "%s", t);
    if (trimmed) trim(buf);
    size_t n = strlen(buf) + 1;
    if (n == 1) return "";
    if (!set->str || set->str->used + n > STRBLK) {
        strblk_t *b = malloc(sizeof *b + STRBLK);
        if (!b) return NULL;
        b->next = set->str;
        b->used = 0;
        set->str = b;
    }
    char *p = set->str->b + set->str->used;
    memcpy(p, buf, n);
    set->str->used += n;
    return p;
}
/* The same for a text many songs share, found again through a table that lives only while the list is read. A full or
 * missing table just stores the text once more. */
#define SHARED_N 8192            /* a power of two */
typedef struct {
    const char *slot[SHARED_N];
} shared_t;
static const char *str_share(songset_t *set, shared_t *sh, const char *t, int trimmed) {
    char buf[MDB_STR];
    snprintf(buf, sizeof buf, "%s", t);
    if (trimmed) trim(buf);
    if (!buf[0]) return "";
    if (!sh) return str_keep(set, buf, 0);
    unsigned h = album_hash(buf);
    for (int i = 0; i < 16; i++) {
        const char **slot = &sh->slot[(h + (unsigned)i) & (SHARED_N - 1)];
        if (!*slot) return *slot = str_keep(set, buf, 0);
        if (!strcmp(*slot, buf)) return *slot;
    }
    return str_keep(set, buf, 0);
}
static int songs_grow(songset_t *set, int need) {
    if (need <= set->cap) return 1;
    /* The library loads once with the known SONG count, so size to that exact count plus a small pad
     * (was: round up to the next power of two, which wasted ~515KB at 3282 songs). A later rescan with a
     * larger count just reallocs again. */
    if ((size_t)need + 16 > ((size_t)-1) / sizeof *set->v) return 0;   /* overflow guard */
    int nc = need + 16;
    mdb_row_t *p = realloc(set->v, (size_t)nc * sizeof *p);
    if (!p) return 0;
    set->v = p;
    set->cap = nc;
    return 1;
}
/* ---- duplicates in albums ---- */
static unsigned dir_hash(const char *path) {
    const char *end = strrchr(path, '/');
    unsigned h = 2166136261u;
    for (const char *p = path; end && p < end; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    return h;
}
static int dup_order(const void *a, const void *b) {            /* album, title, then list order */
    const mdb_row_t *x = *(const mdb_row_t *const *)a, *y = *(const mdb_row_t *const *)b;
    int c = x->album == y->album ? 0 : strcmp(x->album, y->album);
    if (!c) c = strcasecmp(x->title, y->title);
    return c ? c : (x > y) - (x < y);
}
static int dup_idx_cmp(const void *a, const void *b) {
    return ((const dup_t *)a)->idx - ((const dup_t *)b)->idx;
}
/* Two rows with the same album and title: the same song? Unknown numbers or lengths (0) don't tell them apart, as long
 * as the track number or the length does match. */
#define DUP_MS 2000
static int dup_same(const mdb_row_t *x, const mdb_row_t *y) {
    if (strcasecmp(x->artist, y->artist)) return 0;
    if (x->disc > 0 && y->disc > 0 && x->disc != y->disc) return 0;
    if (x->track > 0 && y->track > 0 && x->track != y->track) return 0;
    if (x->dur_ms > 0 && y->dur_ms > 0) return abs(x->dur_ms - y->dur_ms) <= DUP_MS;
    return x->track > 0 && x->track == y->track;
}
/* Fill set->dup. dir[i] = the folder of row i. Of each song in several folders, the copy stays that lies in the folder with
 * the most songs of the album (then the oldest row). Copies within one folder are all kept. Without memory: no duplicates. */
#define DUP_COPIES 64            /* one title more often than this in an album: untitled files, not copies */
static void dups_find(songset_t *set, const unsigned *dir) {
    const mdb_row_t **v = malloc((size_t)(set->n > 0 ? set->n : 1) * sizeof *v);
    int m = 0, cap = 0;
    if (!v) return;
    for (int i = 0; i < set->n; i++) if (set->v[i].album[0] && set->v[i].title[0]) v[m++] = &set->v[i];
    qsort(v, (size_t)m, sizeof *v, dup_order);
    for (int a = 0, b; a < m; a = b) {                           /* one album */
        for (b = a + 1; b < m && !strcmp(v[b]->album, v[a]->album); b++) ;
        for (int s = a, e; s < b; s = e) {                       /* one title */
            for (e = s + 1; e < b && !strcasecmp(v[e]->title, v[s]->title); e++) ;
            int k = e - s, n = 0, row[DUP_COPIES], in[DUP_COPIES], kept[DUP_COPIES], nk = 0;
            if (k < 2 || k > DUP_COPIES) continue;
            for (int i = s; i < e; i++) {                        /* fullest folder first */
                int r = (int)(v[i] - set->v), c = 0, at = n++;
                for (int j = a; j < b; j++) c += dir[v[j] - set->v] == dir[r];
                for (; at > 0 && (in[at-1] < c || (in[at-1] == c && set->v[row[at-1]].id > set->v[r].id)); at--) {
                    in[at] = in[at-1];
                    row[at] = row[at-1];
                }
                in[at] = c;
                row[at] = r;
            }
            for (int i = 0; i < n; i++) {
                int keep = -1;
                for (int j = 0; j < nk && keep < 0; j++)
                    if (dir[kept[j]] != dir[row[i]] && dup_same(&set->v[kept[j]], &set->v[row[i]])) keep = kept[j];
                if (keep < 0) {
                    kept[nk++] = row[i];
                    continue;
                }
                if (set->ndup == cap) {
                    int nc = cap ? cap * 2 : 256;
                    dup_t *g = realloc(set->dup, (size_t)nc * sizeof *g);
                    if (!g) goto done;
                    set->dup = g;
                    cap = nc;
                }
                set->dup[set->ndup++] = (dup_t){ row[i], keep };
            }
        }
    }
done:
    free(v);
    if (set->ndup) qsort(set->dup, (size_t)set->ndup, sizeof *set->dup, dup_idx_cmp);
}
/* The row that stands for row i in album lists, -1 when i is no hidden copy */
static int dup_keep(int i) {
    if (!g_hide_dups || !g_ndup) return -1;
    dup_t k = { i, 0 };
    const dup_t *d = bsearch(&k, g_dup, (size_t)g_ndup, sizeof *g_dup, dup_idx_cmp);
    return d ? d->keep : -1;
}
static void songs_read(sqlite3 *d, songset_t *set) {
    set->n = 0;
    set->dup = NULL;
    set->ndup = 0;
    set->err = 0;
    if (!d) {
        set->err = 1;
        return;
    }
    /* size the array to the real count first (no 1500 cap) */
    sqlite3_stmt *cst;
    int count = 0, count_ok = 0;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM SONG;", -1, &cst, NULL) == SQLITE_OK) {
        if (sqlite3_step(cst) == SQLITE_ROW) {
            count = sqlite3_column_int(cst, 0);
            count_ok = 1;
        }
        sqlite3_finalize(cst);
    }
    /* A FAILED count query (BUSY/IOERR/corruption) must not look like an empty library - the
     * startup auto-scan keys off mdb_song_count()==0, and a spurious rescan on a transient error
     * is wrong. Only count_ok + count==0 is a genuine empty. */
    if (!count_ok) {
        set->err = 1;
        return;
    }
    if (count > 0 && !songs_grow(set, count)) set->err = 1;   /* OOM can't grow to `count`: the load below
                                                               * fills the old set->cap and stops at rc==ROW,
                                                               * which otherwise reads as a benign race -
                                                               * flag it so a partial library isn't silent */
    if (set->cap == 0) {
        if (count > 0) set->err = 1;
        return;
    }   /* count>0 but no cap => OOM (error); count==0 => empty */
    sqlite3_stmt *st;
    /* col 6 = the Artists-view key under "Album Artist": the album artist, else the artist. The player keys its type-2
     * queue with COALESCE(ALBUM_ARTIST,ARTIST) (V2.40 0x44b818 / V2.57 0x450f88), which files an EMPTY-STRING album
     * artist (common in stock-built libraries: every row on the owner's Disc) under '' - that would hide those songs,
     * so an empty album artist counts as none here and mdb_artist_plan plays an exact queue whenever the player's
     * own queue for the key holds different songs. An older schema without ALBUM_ARTIST keys by ARTIST. */
    int has_aa = table_has_col(d, "SONG", "ALBUM_ARTIST");
    /* The Songs list is in the player's own order (its ORDER BY on the stored title/name code, then ID for ties - the
     * firmware's sqlite3 keeps ties in ID order), so a name in another script lands where the stock UI puts it instead
     * of after Z. A database without the code columns falls back to a plain case-insensitive title order. */
    int has_codes = table_has_col(d, "SONG", "TITLE_CODE") && table_has_col(d, "SONG", "NAME_CODE")
                 && table_has_col(d, "SONG", "ARTIST_CODE") && table_has_col(d, "SONG", "ALBUM_CODE")
                 && table_has_col(d, "SONG", "GENRE_CODE") && table_has_col(d, "SONG", "IS_CUE") && table_has_col(d, "SONG", "IS_ISO");
    char codes[400], sql[1400];
    if (has_codes)
        snprintf(codes, sizeof codes, "IFNULL(ARTIST_CODE,0),IFNULL(ALBUM_CODE,0),IFNULL(GENRE_CODE,0),IFNULL(%s,0)",
                 has_aa && table_has_col(d, "SONG", "ALBUM_ARTIST_CODE") ? MDB_GROUP_CODE_EXPR : "ARTIST_CODE");
    else snprintf(codes, sizeof codes, "0,0,0,0");
    snprintf(sql, sizeof sql,
        "SELECT IFNULL(TITLE,IFNULL(NAME,'Untitled')),IFNULL(ARTIST,''),IFNULL(ALBUM,''),"
        "IFNULL(DURATION,0),ID,IFNULL(GENRE,''),%s,IFNULL(TRACK,0),%s,IFNULL(DISC,0),IFNULL(PATH,'') FROM SONG "
        "WHERE lower(PATH) NOT LIKE '%%.m4b' "   /* audiobooks live in the Books view, not the music lists */
        "ORDER BY %s;",
        has_aa ? "IFNULL(COALESCE(NULLIF(ALBUM_ARTIST,''),ARTIST),'')" : "IFNULL(ARTIST,'')",
        codes,
        has_codes ? MDB_SONG_ORDER : "1 COLLATE NOCASE");
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) {
        set->err = 1;
        return;
    }
    int rc = SQLITE_DONE;
    shared_t *sh = calloc(1, sizeof *sh);
    unsigned *dir = malloc((size_t)set->cap * sizeof *dir);      /* each row's folder, only while the list is read */
    while (set->n < set->cap && (rc = sqlite3_step(st)) == SQLITE_ROW) {
        mdb_row_t *s = &set->v[set->n];
        s->title  = str_keep(set, colt(st, 0), 1);
        s->artist = str_share(set, sh, colt(st, 1), 1);
        s->album  = str_share(set, sh, colt(st, 2), 1);
        s->album_h = album_hash(colt(st, 2));                    /* the exact (untrimmed, uncut) identity */
        s->dur_ms = sqlite3_column_int(st, 3);
        s->id     = sqlite3_column_int(st, 4);
        s->genre  = str_share(set, sh, colt(st, 5), 1);
        s->artist_group = str_share(set, sh, colt(st, 6), 0);    /* not trimmed: compared with the player's key as stored */
        s->track  = sqlite3_column_int(st, 7);
        s->code_artist = sqlite3_column_int(st, 8);
        s->code_album = sqlite3_column_int(st, 9);
        s->code_genre  = sqlite3_column_int(st, 10);
        s->code_group = sqlite3_column_int(st, 11);
        s->disc = sqlite3_column_int(st, 12);
        if (!s->title || !s->artist || !s->album || !s->genre || !s->artist_group) {
            set->err = 1;                                        /* no memory: keep the complete rows */
            rc = SQLITE_DONE;
            break;
        }
        if (dir) dir[set->n] = dir_hash(colt(st, 13));
        set->n++;
    }
    free(sh);
    if (dir) dups_find(set, dir);
    free(dir);
    /* rc==ROW means we stopped only because the buffer filled (more rows than COUNT -> a benign
     * add-between-queries race, not an error). Anything other than ROW/DONE is a mid-query
     * BUSY/IOERR -> a partial load that must not read as "empty" to the startup auto-scan. */
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) set->err = 1;
    sqlite3_finalize(st);
}

/* Startup: the song list is read by a thread of its own, on its own connection, while the screens are built. The UI
 * thread takes the finished list over; anything there that needs the songs earlier waits for the rest of the read
 * (mdb_load_wait), so an unfinished list is never taken for an empty library. */
static int total_count(sqlite3 *d);
static int total_of(sqlite3 *d, const char *sql) {      /* a query with one number as its answer; -1 = failed */
    sqlite3_stmt *st;
    int n = -1;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}
static int g_total = -1;         /* counted with the list at startup; -1 once that is history */
static struct {
    pthread_t th;
    int pending;                 /* UI thread only: started and not taken over yet */
    atomic_int done;
    songset_t set;               /* the thread's until it is joined */
    int total;                   /* so is this: every song and audiobook */
} g_ld;
static atomic_int g_no_books;    /* the startup read found no .m4b among the music: mdb_migrate_books has nothing to do */
/* Compared by number, so that the whole table isn't searched a second time: the list leaves out exactly the .m4b rows. */
static int books_none(sqlite3 *d, const songset_t *set) {
    if (!d || set->err || total_of(d, "SELECT COUNT(*) FROM SONG;") != set->n) return 0;
    if (total_of(d, "SELECT COUNT(*) FROM BOOKS;") < 0) return 0;      /* mdb_migrate_books also makes that table */
    return total_of(d, "SELECT (SELECT COUNT(*) FROM MY_LOVE WHERE lower(PATH) LIKE '%.m4b') + (SELECT COUNT(*) FROM CUSTOM_PLAYLIST "
                       "WHERE lower(PATH) LIKE '%.m4b' AND PLAYLIST_ID<>" XSTR(DISKOS_RSV_LISTID) ");") == 0;
}
int mdb_books_none(void) {
    return atomic_load(&g_no_books);
}
static void *load_worker(void *a) {
    (void)a;
    sqlite3 *d = db_read_wait(4000);
    songs_read(d, &g_ld.set);
    g_ld.total = total_count(d);
    atomic_store(&g_no_books, books_none(d, &g_ld.set));
    atomic_store(&g_ld.done, 1);
    return NULL;
}
static pthread_t g_ld_ui;        /* the thread that started it: the only one that may take the list over */
void mdb_load_wait(void) {
    if (!g_ld.pending || !pthread_equal(pthread_self(), g_ld_ui)) return;
    pthread_join(g_ld.th, NULL);
    g_ld.pending = 0;
    free(g_songs);
    strs_free(g_strs);
    free(g_dup);
    g_dup = g_ld.set.dup;
    g_ndup = g_ld.set.ndup;
    g_songs = g_ld.set.v;
    g_songs_rev++;
    g_strs = g_ld.set.str;
    g_n = g_ld.set.n;
    g_cap = g_ld.set.cap;
    g_load_err = g_ld.set.err;
    g_total = g_ld.total;
    memset(&g_ld.set, 0, sizeof g_ld.set);
    groups_free();
}
int mdb_load_busy(void) {
    if (!g_ld.pending) return 0;
    if (!atomic_load(&g_ld.done)) return 1;
    mdb_load_wait();
    return 0;
}
void mdb_load_start(void) {
    if (g_ld.pending) return;
    db();                        /* opened (and its tables made) here: the write connection belongs to the UI thread */
    g_ld_ui = pthread_self();
    memset(&g_ld.set, 0, sizeof g_ld.set);
    atomic_store(&g_ld.done, 0);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);      /* SQLite on musl's 128 KB default would be tight */
    g_ld.pending = pthread_create(&g_ld.th, &at, load_worker, NULL) == 0;
    pthread_attr_destroy(&at);
    if (!g_ld.pending) mdb_load();
}

/* Holds off writers until songs_end, so that the song list can't turn out locked halfway. 0 = it is locked now. */
static int songs_begin(sqlite3 *d, int *ours) {
    if (!d) return 0;
    *ours = sqlite3_get_autocommit(d) && sqlite3_exec(d, "BEGIN;", 0, 0, 0) == SQLITE_OK;
    if (total_of(d, "SELECT COUNT(*) FROM (SELECT 1 FROM SONG LIMIT 1);") >= 0) return 1;
    if (*ours) sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}
int mdb_load(void) {
    mdb_load_wait();
    sqlite3 *d = db() ? db_read_wait(1000) : NULL;
    int ours = 0;
    if (!songs_begin(d, &ours)) {  /* the list there is stays: it was fine a moment ago */
        g_load_err = 1;
        return g_n;
    }
    g_total = -1;
    groups_free();                 /* library reloaded -> drop cached Artists/Albums/Genres */
    int old = g_n;
    songset_t set = { .v = g_songs, .cap = g_cap };
    songs_read(d, &set);
    if (ours) sqlite3_exec(d, "COMMIT;", 0, 0, 0);
    /* a list still on screen may point at rows that are gone now: they read as empty, never as freed text */
    for (int i = set.n; i < old && i < set.cap; i++) set.v[i] = (mdb_row_t){ 0, "", "", "", "", "", 0, 0, 0, 0, 0, 0, 0, 0 };
    strs_free(g_strs);
    free(g_dup);
    g_dup = set.dup;
    g_ndup = set.ndup;
    g_strs = set.str;
    g_songs = set.v;
    g_songs_rev++;
    g_n = set.n;
    g_cap = set.cap;
    g_load_err = set.err;
    return g_n;
}

int mdb_song_count(void) {
    mdb_load_wait();
    return g_n;
}
/* Total SONG rows INCLUDING audiobooks (which mdb_load excludes from g_songs). Used for "is the DB
 * empty?" and to size buffers that Favourites/Most-Played/Recent (unfiltered queries) also fill.
 * Returns -1 (not 0) if the query fails, so callers never mistake a query error for an empty DB. */
int mdb_total_song_count(void) {
    return total_count(db_read());
}
int mdb_startup_song_count(void) {
    return g_total;
}
static int total_count(sqlite3 *d) {
    if (!d) return -1;
    sqlite3_stmt *st;
    int total = -1;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM SONG;", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) total = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    /* Add BOOKS if that table exists: books live in their own table now, but an audiobook-only library
     * still isn't "empty" and must not trigger a rescan every boot. A missing BOOKS table (older DB /
     * feature off) simply fails the prepare and leaves the SONG-only count. */
    if (total >= 0 && sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM BOOKS;", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) total += sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return total;   /* >=0 on success, -1 on query failure */
}
/* 1 when there is certainly no song and no audiobook: a look at one row instead of counting them all */
int mdb_library_empty(void) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    static const char *const Q[] = { "SELECT 1 FROM SONG LIMIT 1;", "SELECT 1 FROM BOOKS LIMIT 1;" };   /* no BOOKS table: no books */
    for (int i = 0; i < 2; i++) {
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(d, Q[i], -1, &st, NULL) != SQLITE_OK) {
            if (i == 0) return 0;
            break;
        }
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) return 0;
    }
    return 1;
}
int mdb_load_failed(void) {
    mdb_load_wait();
    return g_load_err;
}   /* 1 if the last mdb_load hit a DB error (not just empty) */
const mdb_row_t *mdb_song(int i) {
    mdb_load_wait();
    return (i >= 0 && i < g_n) ? &g_songs[i] : NULL;
}
/* Hide Duplicates: on or off, at once */
void mdb_set_hide_dups(int on) {
    mdb_load_wait();
    if (!on == !g_hide_dups) return;
    g_hide_dups = !!on;
    groups_free();               /* the albums' song counts change */
}
int mdb_album_hides(int i) {
    mdb_load_wait();
    return dup_keep(i) >= 0;
}
int mdb_album_shown_id(int id) {
    mdb_load_wait();
    for (int k = 0; g_hide_dups && k < g_ndup; k++) if (g_songs[g_dup[k].idx].id == id) return g_songs[g_dup[k].keep].id;
    return id;
}

/* On-demand PATH lookup by song ID (not cached in mdb_song_t to save RAM;
 * taps are rare so a per-tap query is fine). Returns 1 on success. */
int mdb_song_path(int id, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT PATH FROM SONG WHERE ID=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, id);
    if (sqlite3_step(st) == SQLITE_ROW) snprintf(out, cap, "%s", colt(st, 0));
    sqlite3_finalize(st);
    return out[0] ? 1 : 0;
}

/* On-demand SONG.ID for an absolute file path (folder browser -> library play). 0 if not indexed. */
int mdb_song_id_by_path(const char *path) {
    if (!path || !*path) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
    int id = (sqlite3_step(st) == SQLITE_ROW) ? sqlite3_column_int(st, 0) : 0;
    sqlite3_finalize(st);
    return id;
}
int mdb_song_id_playing(const char *path, int pos_id) {
    int track = 0, id = 0;
    sqlite3 *d = pos_id > 0 && mdb_song_subtrack(path, pos_id, &track, NULL, NULL) == 1 ? db_read() : NULL;
    sqlite3_stmt *st = NULL;
    if (d && sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=? AND TRACK=? LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 2, track);
        if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int(st, 0);
    }
    sqlite3_finalize(st);
    return id > 0 ? id : mdb_song_id_by_path(path);
}

/* On-demand ALBUM for a song ID. Returns 1 if a non-empty album was found. */
int mdb_song_album(int id, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(ALBUM,'') FROM SONG WHERE ID=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, id);
    if (sqlite3_step(st) == SQLITE_ROW) snprintf(out, cap, "%s", colt(st, 0));
    sqlite3_finalize(st);
    return out[0] ? 1 : 0;
}

/* Canonical ALBUM + ARTIST for a song by its PATH. The player's a2 metadata
 * strings can differ from the DB's stored values (whitespace/encoding/suffix),
 * so a Go-to-Album/Artist drill must match by the DB record, not the metadata
 * string, or it finds nothing. Returns 1 if the row was found. */
int mdb_song_meta_by_path(const char *path, char *album, int acap, char *artist, int arcap) {
    if (album && acap > 0) album[0] = 0;
    if (artist && arcap > 0) artist[0] = 0;
    if (!path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(ALBUM,''),IFNULL(ARTIST,'') FROM SONG WHERE PATH=? LIMIT 1;",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        if (album  && acap > 0)  snprintf(album,  acap,  "%s", colt(st, 0));
        if (artist && arcap > 0) snprintf(artist, arcap, "%s", colt(st, 1));
        found = 1;
    }
    sqlite3_finalize(st);
    return found;
}

/* The tag TITLE of the plain-file row for `path`: non-empty and not the scanner's filename fallback (NAME minus
 * its extension). Stock V2.57 reports the bare filename as song_name when its decoder wrapper reads no title
 * (it does for Ogg Opus, even with an OpusTags TITLE the scanner stored). CUE/ISO rows are skipped: their
 * per-track titles come from the player. Own read-only connection with a 50 ms busy bound, so it is safe on
 * the IPC thread. 1 = found. */
int mdb_tag_title_by_path(const char *path, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    if (!path || !path[0]) return 0;
    sqlite3 *c = NULL;
    int found = 0;
    if (sqlite3_open_v2(DB_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 50);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "SELECT IFNULL(TITLE,''),IFNULL(NAME,'') FROM SONG WHERE PATH=? "
                                 "AND IFNULL(IS_CUE,0)=0 AND IFNULL(IS_ISO,0)=0 LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
            if (sqlite3_step(st) == SQLITE_ROW) {
                const char *t = colt(st, 0), *n = colt(st, 1);
                const char *dot = strrchr(n, '.');
                size_t stem = dot ? (size_t)(dot - n) : strlen(n);
                if (t[0] && !(strlen(t) == stem && !strncmp(t, n, stem))) {
                    snprintf(out, cap, "%s", t);
                    found = 1;
                }
            }
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return found;
}

/* SONG.TRACK of a plain-file row (0 = none). Read-only, 50 ms busy wait: called once per track change. */
int mdb_track_no_by_path(const char *path) {
    if (!path || !path[0]) return 0;
    sqlite3 *c = NULL;
    int no = 0;
    if (sqlite3_open_v2(DB_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 50);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "SELECT IFNULL(TRACK,0) FROM SONG WHERE PATH=? AND IFNULL(IS_CUE,0)=0 AND IFNULL(IS_ISO,0)=0 LIMIT 1;",
                              -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
            if (sqlite3_step(st) == SQLITE_ROW) no = sqlite3_column_int(st, 0);
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return no > 0 ? no : 0;
}

/* The current/last "memory play" track (MEMORY_PLAY in song.db) + resume info,
 * so the UI can show what's playing on startup before any a2 frame arrives.
 * MEMORY_PLAY.MUSIC_ID maps to SONG.ID.  Returns 1 if a track was found. */
int mdb_current_play(mdb_song_t *out, int *pos_ms, int *is_playing) {
    if (out) memset(out, 0, sizeof *out);
    if (pos_ms) *pos_ms = 0;
    if (is_playing) *is_playing = 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    int mid = 0, pos = 0, play = 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT MUSIC_ID,IFNULL(POSITION,0),IFNULL(IS_PLAYING,0) "
                             "FROM MEMORY_PLAY ORDER BY ID DESC LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) {
            mid  = sqlite3_column_int(st, 0);
            pos  = sqlite3_column_int(st, 1);
            play = sqlite3_column_int(st, 2);
        }
        sqlite3_finalize(st);
    }
    if (mid <= 0) return 0;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(TITLE,IFNULL(NAME,'Untitled')),IFNULL(ARTIST,''),"
                             "IFNULL(ALBUM,''),IFNULL(DURATION,0),ID FROM SONG WHERE ID=? LIMIT 1;",
                             -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, mid);
    int got = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        if (out) {
            snprintf(out->title,  MDB_STR, "%s", colt(st, 0));
            snprintf(out->artist, MDB_STR, "%s", colt(st, 1));
            snprintf(out->album,  MDB_STR, "%s", colt(st, 2));
            out->dur_ms = sqlite3_column_int(st, 3);
            out->id     = sqlite3_column_int(st, 4);
        }
        if (pos_ms) *pos_ms = pos;
        if (is_playing) *is_playing = play;
        got = 1;
    }
    sqlite3_finalize(st);
    return got;
}

/* The player rebuilds LIST_SONG_0 with these exact ORDER BY clauses before it
 * starts (reverse-engineered from mq_player's INSERT...SELECT SQL).  To make a
 * song tap land on the EXACT track, we compute the song's 1-based rank within
 * the same filtered+ordered set.  list_type: 1=all,2=artist,3=album,4=folder,10=genre
 * (anything else = unfiltered all-songs order).
 * Returns the 1-based position (>=1), or 1 if it can't be resolved. */
/* The player's "Artist" grouping setting (SYSCONFIG.ARTIST_CLASS_TYPE, set by 0648): 0 = ARTIST, 1 = album artist.
 * Its artist queue (list type 2) is built with ARTIST=? under 0 and COALESCE(ALBUM_ARTIST,ARTIST)=? under 1
 * (V2.40 0x44b818 / V2.57 0x450f88), so a position must be computed the same way. Returns 0/1, or -1 when it can't
 * be read cleanly (missing/locked DB, NULL or unexpected value). Read-only, 200 ms busy bound. */
#ifndef MDB_SYSCONFIG_PATH
#define MDB_SYSCONFIG_PATH "/usr/data/fiio/db/sysconfig.db"
#endif
int mdb_artist_class_type(void) {
    sqlite3 *c = NULL;
    int v = -1;
    if (sqlite3_open_v2(MDB_SYSCONFIG_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 200);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "SELECT ARTIST_CLASS_TYPE FROM SYSCONFIG WHERE ID=1;", -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER) {
                int x = sqlite3_column_int(st, 0);
                if (x == 0 || x == 1) v = x;
            }
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return v;
}

int mdb_play_pos(int id, int list_type, const char *name) {
    /* The title-code ordering the player uses for non-album lists (kept in step with MDB_FAV_ORDER). */
    static const char *ORDER_TAIL =
        "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END,"
        "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END";
    static const char *ORDER_ALBUM =
        "CASE WHEN DISC=0 THEN 1 ELSE 0 END,DISC,"
        "CASE WHEN TRACK=0 THEN 1 ELSE 0 END,TRACK,"
        "CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END";

    sqlite3 *d = db_read();
    if (!d) return 0;
    /* order + filter column are CONSTANTS chosen by list_type (never user text);
     * the playlist NAME is bound, not interpolated. */
    const char *order = (list_type == 3) ? ORDER_ALBUM : (list_type == 4) ? MDB_FOLDER_ORDER : ORDER_TAIL;
    const char *col   = (list_type == 3) ? "ALBUM" : (list_type == 2) ? "ARTIST" : (list_type == 10) ? "GENRE" : NULL;
    if (list_type == 2) {   /* the artist queue follows the player's Artist/Album-Artist setting */
        int cls = mdb_artist_class_type();
        if (cls < 0) return 0;                       /* unknown: "not found" -> the caller plays it via all songs */
        if (cls == 1) col = "COALESCE(ALBUM_ARTIST,ARTIST)";
    }
    char sql[1400];
    /* Exclude .m4b from the row-numbering so the position is BOOK-FREE, matching the music queue once books
     * are migrated out of SONG (the play path gates on that). Without this, a book still sitting in SONG
     * (migration pending) would shift the position and play the wrong track after the play-time migration. */
    if (list_type == 4)
        snprintf(sql, sizeof sql,
            "SELECT pos FROM (SELECT ID,ROW_NUMBER() OVER (ORDER BY %s) pos FROM SONG WHERE " MDB_FOLDER_WHERE " AND lower(PATH) NOT LIKE '%%.m4b') WHERE ID=?2;", order);
    else if (col)
        snprintf(sql, sizeof sql,
            "SELECT pos FROM (SELECT ID,ROW_NUMBER() OVER (ORDER BY %s) pos FROM SONG WHERE %s=? AND lower(PATH) NOT LIKE '%%.m4b') WHERE ID=?;",
            order, col);
    else
        snprintf(sql, sizeof sql,
            "SELECT pos FROM (SELECT ID,ROW_NUMBER() OVER (ORDER BY %s) pos FROM SONG WHERE lower(PATH) NOT LIKE '%%.m4b') WHERE ID=?;", order);
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    if (col || list_type == 4) {
        sqlite3_bind_text(st, 1, name ? name : "", -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 2, id);
    }
    else   {
        sqlite3_bind_int(st, 1, id);
    }
    int pos = 0;   /* 0 = song not found in this list (caller must check) */
    if (sqlite3_step(st) == SQLITE_ROW) {
        int v = sqlite3_column_int(st, 0);
        if (v >= 1) pos = v;
    }
    sqlite3_finalize(st);
    return pos;
}

/* ---- Album identity + play plans ------------------------------------------------------------------------------ */
#define MDB_ALBUM_ORDER "CASE WHEN DISC=0 THEN 1 ELSE 0 END,DISC,CASE WHEN TRACK=0 THEN 1 ELSE 0 END,TRACK," \
                        "CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END"   /* player album order (3/7/8) */
#define MDB_TYPE7_MAX 1000 /* bytes per type-7 key: the player sscanf()s each into a 1024-byte stack buffer (V2.40
                           * 0x42399c/0x423bbc, V2.57 0x429008/0x429228 - static RE); keys are < MDB_STR anyway */
#define MDB_KEY_WHERE "((COALESCE(ALBUM_ARTIST,ARTIST)=?1) OR (?1 IS NULL AND COALESCE(ALBUM_ARTIST,ARTIST) IS NULL)) AND ALBUM=?2"
/* Every keyed album (non-empty ALBUM), ordered by name then owner; counts + representative (its first song in the
 * player's album order) optional. Returns how many were written (cap-limited), -1 on a DB error. */
int mdb_album_keys(mdb_album_key_t *keys, int *counts, int *rep_ids, int cap) {
    sqlite3 *d = db_read();
    if (!d) return -1;
    sqlite3_stmt *st;
    /* ordered by the stored ALBUM_CODE first (the player's Albums order), then name/owner; a database without the
     * code column falls back to name order */
    static const char *SQL_CODE =
        "SELECT O, ALBUM, N, ID FROM (SELECT COALESCE(ALBUM_ARTIST,ARTIST) O, ALBUM, ID, COUNT(*) OVER w N, ALBUM_CODE C,"
        " ROW_NUMBER() OVER (w ORDER BY " MDB_ALBUM_ORDER ") RN FROM SONG"
        " WHERE ALBUM IS NOT NULL AND ALBUM<>'' AND lower(PATH) NOT LIKE '%.m4b'"
        " WINDOW w AS (PARTITION BY COALESCE(ALBUM_ARTIST,ARTIST), ALBUM)) WHERE RN=1"
        " ORDER BY IFNULL(C,0), ALBUM COLLATE NOCASE, ALBUM, O COLLATE NOCASE, O;";
    static const char *SQL_NAME =
        "SELECT O, ALBUM, N, ID FROM (SELECT COALESCE(ALBUM_ARTIST,ARTIST) O, ALBUM, ID, COUNT(*) OVER w N,"
        /* no code columns here: disc, track, then ID */
        " ROW_NUMBER() OVER (w ORDER BY CASE WHEN DISC=0 THEN 1 ELSE 0 END,DISC,CASE WHEN TRACK=0 THEN 1 ELSE 0 END,TRACK,ID) RN FROM SONG"
        " WHERE ALBUM IS NOT NULL AND ALBUM<>'' AND lower(PATH) NOT LIKE '%.m4b'"
        " WINDOW w AS (PARTITION BY COALESCE(ALBUM_ARTIST,ARTIST), ALBUM)) WHERE RN=1"
        " ORDER BY ALBUM COLLATE NOCASE, ALBUM, O COLLATE NOCASE, O;";
    if (sqlite3_prepare_v2(d, SQL_CODE, -1, &st, NULL) != SQLITE_OK && sqlite3_prepare_v2(d, SQL_NAME, -1, &st, NULL) != SQLITE_OK) return -1;
    int n = 0, rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        if (n < cap) {
            const unsigned char *o = sqlite3_column_text(st, 0), *al = sqlite3_column_text(st, 1);
            if ((o && strlen((const char *)o) >= MDB_STR) || strlen((const char *)al) >= MDB_STR) {
                continue;
            }  /* can't key it exactly */
            keys[n].owner_null = (sqlite3_column_type(st, 0) == SQLITE_NULL);
            snprintf(keys[n].owner, MDB_STR, "%s", o ? (const char *)o : "");
            snprintf(keys[n].album, MDB_STR, "%s", (const char *)al);
            if (counts)  counts[n]  = sqlite3_column_int(st, 2);
            if (rep_ids) rep_ids[n] = sqlite3_column_int(st, 3);
        }
        n++;
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return n < cap ? n : cap;
}
/* ids of the rows matched by `where`, in the player's album order. ?1 = p1 (SQL NULL when p1null), ?2 = p2 (unbound
 * when NULL). no_books drops .m4b rows - only for the album's own (visible) list: a stock queue is compared exactly as
 * the player builds it, books included, so a book still in SONG makes it differ and forces the exact custom queue.
 * Returns the full match count (ids written up to cap), -1 on a DB error. */
static int ids_ordered(const char *where, const char *p1, int p1null, const char *p2, int no_books, int *ids, int cap) {
    sqlite3 *d = db_read();
    if (!d) return -1;
    char sql[700];
    snprintf(sql, sizeof sql, "SELECT ID FROM SONG WHERE %s%s ORDER BY " MDB_ALBUM_ORDER ";", where,
             no_books ? " AND lower(PATH) NOT LIKE '%.m4b'" : "");
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    if (p1null) sqlite3_bind_null(st, 1);
    else sqlite3_bind_text(st, 1, p1 ? p1 : "", -1, SQLITE_STATIC);
    if (p2) sqlite3_bind_text(st, 2, p2, -1, SQLITE_STATIC);
    int n = 0, rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        if (n < cap) ids[n] = sqlite3_column_int(st, 0);
        n++;
    }
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? n : -1;
}
int mdb_album_key_song_ids(const mdb_album_key_t *k, int *ids, int cap) {
    if (!k || !k->album[0]) return -1;
    mdb_load_wait();
    int n = ids_ordered(MDB_KEY_WHERE, k->owner, k->owner_null, k->album, 1, ids, cap);
    if (n <= 1 || !g_hide_dups || !g_ndup) return n;
    int *all = malloc((size_t)n * sizeof *all), w = 0;
    if (!all) return -1;
    int m = ids_ordered(MDB_KEY_WHERE, k->owner, k->owner_null, k->album, 1, all, n);
    if (m != n) {                                                /* the library changed in between */
        free(all);
        return -1;
    }
    for (int i = 0; i < n; i++) {
        int keep = mdb_album_shown_id(all[i]), here = keep == all[i];
        for (int j = 0; !here && j < n; j++) here = all[j] == keep ? 2 : 0;   /* hidden only when its other copy is in this album too */
        if (here == 2) continue;
        if (w < cap && ids) ids[w] = all[i];
        w++;
    }
    free(all);
    return w;
}
static int same_seq(const int *a, int na, const int *b, int nb) {
    return na == nb && (na == 0 || !memcmp(a, b, (size_t)na * sizeof *a));
}
/* The play plan for one album: the stock album queue (type 3, ALBUM=?) when it holds exactly this album's rows in the
 * same order (the usual case: a unique album name); else the stock artist+album queue (type 7) when, under the
 * player's current Artist setting, it holds exactly them; else an exact reserved-slot queue (type 5, built at play
 * time). A stock queue is chosen only when its ordered song list equals the album's, so a position computed here is
 * always a position in the queue the player really builds. */
int mdb_album_plan(const mdb_album_key_t *k, mdb_plan_t *plan) {
    if (!k || !plan || !k->album[0]) return 0;
    memset(plan, 0, sizeof *plan);
    int n = mdb_album_key_song_ids(k, NULL, 0);
    if (n <= 0) return 0;
    int *a = malloc((size_t)n * sizeof *a), *b = malloc((size_t)(n + 1) * sizeof *b);
    if (!a || !b) {
        free(a);
        free(b);
        return 0;
    }
    if (mdb_album_key_song_ids(k, a, n) != n) {
        free(a);
        free(b);
        return 0;
    }
    int m = ids_ordered("ALBUM=?1", k->album, 0, NULL, 0, b, n + 1);             /* the player's type-3 queue, as built */
    if (same_seq(a, n, b, m)) {
        plan->list_type = 3;
        snprintf(plan->name, sizeof plan->name, "%s", k->album);
    } else {
        int cls = mdb_artist_class_type();
        /* type 7's payload is parsed by the player with sscanf %[^"] into 1024-byte buffers: no quote can be carried
         * and a key must stay inside the buffer (longer -> exact custom queue) */
        int quotable = !k->owner_null && !strchr(k->owner, '"') && !strchr(k->album, '"')
                    && strlen(k->owner) < MDB_TYPE7_MAX && strlen(k->album) < MDB_TYPE7_MAX;
        m = -1;
        if (cls >= 0 && quotable)
            m = ids_ordered(cls == 1 ? "COALESCE(ALBUM_ARTIST,ARTIST)=?1 AND ALBUM=?2" : "ARTIST=?1 AND ALBUM=?2",
                            k->owner, 0, k->album, 0, b, n + 1);
        if (m >= 0 && same_seq(a, n, b, m)) {
            plan->list_type = 7;
            int w = snprintf(plan->name, sizeof plan->name, "{\"artist\":\"%s\", \"album\":\"%s\"}", k->owner, k->album);
            if (w < 0 || w >= (int)sizeof plan->name) plan->list_type = 5;       /* never send a truncated key */
        } else plan->list_type = 5;
        if (plan->list_type == 5) plan->name[0] = 0;
    }
    free(b);
    plan->ids = a;
    plan->count = n;
    return 1;
}
/* Build a type-5 plan's queue in the reserved slot and adopt the order the player will really play it in: the player
 * reads CUSTOM_PLAYLIST WHERE PLAYLIST_ID=? with no ORDER BY, so the order is whatever that query returns (with the
 * stock UNIQUE(PLAYLIST_ID,PATH,TRACK) index: path/track order). The slot is read back with the same query shape and
 * each row mapped back to its song, so plan->ids becomes the real queue order. Fails (returns 0, slot untouched on a
 * write failure) if any song can't be written or read back exactly once - never a position against a different
 * queue. */
int mdb_plan_materialize(mdb_plan_t *plan) {
    if (!plan || plan->list_type != 5 || !plan->ids || plan->count <= 0) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) return 0;
    int ok = sqlite3_exec(d, "INSERT OR IGNORE INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME,M3U_PATH) VALUES ("
                             XSTR(DISKOS_RSV_LISTID) ",'diskos-book','');", 0, 0, 0) == SQLITE_OK
          && sqlite3_exec(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=" XSTR(DISKOS_RSV_LISTID) ";", 0, 0, 0) == SQLITE_OK;
    sqlite3_stmt *ins = NULL;
    /* DURATION must be non-zero (a 0-length slot row is treated as already finished and skipped at once), and
     * IS_M3U/M3U_PATH are carried over because the player reads them and joins SONG on IS_M3U - where the slot table has
     * them (V2.40+; a V2.09/V2.28 CUSTOM_PLAYLIST has neither, and naming them would fail every album play there). */
    int m3u = ok && playlist_has_m3u_cols(d);
    if (ok && sqlite3_prepare_v2(d, m3u ?
        "INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,"
        "ALBUM_ARTIST,IS_M3U,M3U_PATH) "
        "SELECT " XSTR(DISKOS_RSV_LISTID) ",PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,"
        "(CASE WHEN DURATION>0 THEN DURATION ELSE 86400000 END),ALBUM_ARTIST,IFNULL(IS_M3U,0),IFNULL(M3U_PATH,'') "
        "FROM SONG WHERE ID=?1;" :
        "INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,"
        "ALBUM_ARTIST) "
        "SELECT " XSTR(DISKOS_RSV_LISTID) ",PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,"
        "(CASE WHEN DURATION>0 THEN DURATION ELSE 86400000 END),ALBUM_ARTIST "
        "FROM SONG WHERE ID=?1;", -1, &ins, NULL) != SQLITE_OK) ok = 0;
    for (int i = 0; ok && i < plan->count; i++) {
        sqlite3_reset(ins);
        sqlite3_bind_int(ins, 1, plan->ids[i]);
        if (sqlite3_step(ins) != SQLITE_DONE || sqlite3_changes(d) != 1) ok = 0;   /* a UNIQUE collision loses a row: fail */
    }
    if (ins) sqlite3_finalize(ins);
    if (!ok || sqlite3_exec(d, "COMMIT;", 0, 0, 0) != SQLITE_OK) {
        sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
        return 0;
    }
    /* read back in the player's order and map each row to its song (PATH+TRACK+cue/iso identify it) */
    int *order = malloc((size_t)plan->count * sizeof *order);
    if (!order) return 0;
    sqlite3_stmt *rd, *map;
    int n = 0;
    ok = 1;
    if (sqlite3_prepare_v2(d, "SELECT PATH,TRACK,IS_CUE,IS_ISO FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=" XSTR(DISKOS_RSV_LISTID) ";",
                          -1, &rd, NULL) != SQLITE_OK) {
        free(order);
        return 0;
    }
    if (sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=?1 AND TRACK IS ?2 AND IS_CUE IS ?3 AND IS_ISO IS ?4;", -1, &map, NULL) != SQLITE_OK) {
        sqlite3_finalize(rd);
        free(order);
        return 0;
    }
    int rrc;
    while (ok && (rrc = sqlite3_step(rd)) == SQLITE_ROW) {
        sqlite3_reset(map);
        for (int c = 0; c < 4; c++) sqlite3_bind_value(map, c + 1, sqlite3_column_value(rd, c));
        int id = 0, hits = 0, mrc;
        while ((mrc = sqlite3_step(map)) == SQLITE_ROW) {
            int cand = sqlite3_column_int(map, 0);
            for (int j = 0; j < plan->count; j++) if (plan->ids[j] == cand) {
                id = cand;
                hits++;
                break;
            }
        }
        if (mrc != SQLITE_DONE || hits != 1 || n >= plan->count) ok = 0;
        else order[n++] = id;   /* a read error = failure */
    }
    if (ok && rrc != SQLITE_DONE) ok = 0;            /* the read-back must END cleanly, not stop on an error */
    sqlite3_finalize(rd);
    sqlite3_finalize(map);
    if (!ok || n != plan->count) {
        free(order);
        return 0;
    }
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (order[i] == order[j]) {
        free(order);
        return 0;
    }
    free(plan->ids);
    plan->ids = order;
    return 1;
}
int mdb_plan_pos(const mdb_plan_t *plan, int song_id) {
    if (!plan || !plan->ids) return 0;
    for (int i = 0; i < plan->count; i++) if (plan->ids[i] == song_id) return i + 1;
    return 0;
}
void mdb_plan_free(mdb_plan_t *plan) {
    if (plan) {
        free(plan->ids);
        plan->ids = NULL;
        plan->count = 0;
    }
}

/* CUE / ISO sub-tracks kept under one file PATH (Browse Files): how many rows PATH has with IS_CUE or IS_ISO set
 * (iso_only = count IS_ISO rows only). 0 when none or on a DB error. */
int mdb_subtrack_count(const char *path, int iso_only) {
    sqlite3 *d = db_read();
    if (!d || !path) return 0;
    sqlite3_stmt *st;
    int n = 0;
    if (sqlite3_prepare_v2(d, iso_only ? "SELECT COUNT(*) FROM SONG WHERE PATH=?1 AND COALESCE(IS_ISO,0)=1;"
                                      : "SELECT COUNT(*) FROM SONG WHERE PATH=?1 AND (COALESCE(IS_CUE,0)=1 OR COALESCE(IS_ISO,0)=1);", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}
/* The exact queue for the CUE/ISO tracks of `paths` (each in TRACK order, files in the order given): a type-5 plan, since
 * no stock list type holds them. 1 = built (caller frees), 0 = none of the paths has sub-track rows. */
int mdb_subtrack_plan(const char *const *paths, int npaths, mdb_plan_t *plan) {
    if (!plan || !paths || npaths <= 0) return 0;
    memset(plan, 0, sizeof *plan);
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=?1 AND (COALESCE(IS_CUE,0)=1 OR COALESCE(IS_ISO,0)=1) ORDER BY TRACK,ID;", -1, &st, NULL) != SQLITE_OK) return 0;
    int cap = 0, n = 0;
    int *ids = NULL;
    for (int i = 0; i < npaths; i++) {
        if (!paths[i]) continue;
        sqlite3_reset(st);
        sqlite3_bind_text(st, 1, paths[i], -1, SQLITE_STATIC);
        while (sqlite3_step(st) == SQLITE_ROW) {
            if (n == cap) {
                int nc = cap ? cap * 2 : 32;
                int *ni = realloc(ids, (size_t)nc * sizeof *ids);
                if (!ni) {
                    free(ids);
                    sqlite3_finalize(st);
                    return 0;
                }
                ids = ni;
                cap = nc;
            }
            ids[n++] = sqlite3_column_int(st, 0);
        }
    }
    sqlite3_finalize(st);
    if (n <= 0) {
        free(ids);
        return 0;
    }
    plan->list_type = 5;
    plan->ids = ids;
    plan->count = n;
    return 1;
}


int mdb_split_artists(const char *raw, char toks[][MDB_STR], int cap) {
    int n = 0;
    char buf[MDB_STR];
    snprintf(buf, MDB_STR, "%s", raw);
    /* split on ',' and ';' */
    char *p = buf, *start = buf;
    while (n < cap) {
        if (*p == ',' || *p == ';' || *p == 0) {
            char c = *p;
            *p = 0;
            char tok[MDB_STR];
            snprintf(tok, MDB_STR, "%s", start);
            trim(tok);
            if (tok[0]) snprintf(toks[n++], MDB_STR, "%s", tok);
            if (c == 0) break;
            start = p+1;
        }
        p++;
    }
    return n;
}


/* Stock sort code of a name with no stored code (a split artist credit): first four UTF-8 bytes, ASCII lower-cased, top
 * bit cleared - the shape of every code the player stores (checked against a stock-built song.db). */
static int mdb_code4(const char *s) {
    unsigned v = 0;
    int j = 0;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p && j < 4; p++, j++) v = (v << 8) | (unsigned)(*p >= 'A' && *p <= 'Z' ? *p + 32 : *p);
    for (; j < 4; j++) v <<= 8;
    return (int)(v & 0x7fffffffu);
}
/* Orders two names the way the player's lists do: stored sort code first, then case-insensitive name, then exact. */
static int mdb_code_name_cmp(int ca, const char *a, int cb, const char *b) {
    if (ca != cb) return ca < cb ? -1 : 1;
    int c = strcasecmp(a, b);
    return c ? c : strcmp(a, b);
}
typedef struct {
    const char *name;
    int code;
} mdb_nc_t;    /* a name and its stock sort code */
static int mdb_nc_cmp(const void *a, const void *b) {
    return strcmp(((const mdb_nc_t *)a)->name, ((const mdb_nc_t *)b)->name);
}
/* Every distinct artist (group=0: ARTIST) or Artists-view key (group=1) in the library with its stored code, by exact name;
 * the lowest code when one name carries several. NULL with *n = 0 on OOM or an empty library. */
static mdb_nc_t *mdb_nc_build(int group, int *n) {
    mdb_load_wait();
    *n = 0;
    mdb_nc_t *t = malloc((size_t)(g_n > 0 ? g_n : 1) * sizeof *t);
    if (!t) return NULL;
    int m = 0;
    for (int i = 0; i < g_n; i++) {
        const char *nm = group ? g_songs[i].artist_group : g_songs[i].artist;
        if (!nm[0]) continue;
        t[m].name = nm;
        t[m].code = group ? g_songs[i].code_group : g_songs[i].code_artist;
        m++;
    }
    qsort(t, (size_t)m, sizeof *t, mdb_nc_cmp);
    int w = 0;
    for (int i = 0; i < m; i++) {
        if (w && !strcmp(t[w-1].name, t[i].name)) {
            if (t[i].code < t[w-1].code) t[w-1].code = t[i].code;
        }
        else t[w++] = t[i];
    }
    *n = w;
    return t;
}
static int mdb_nc_code(const mdb_nc_t *t, int n, const char *name) {
    mdb_nc_t key = { name, 0 };
    const mdb_nc_t *hit = t ? bsearch(&key, t, (size_t)n, sizeof *t, mdb_nc_cmp) : NULL;
    return hit ? hit->code : mdb_code4(name);
}

typedef struct {
    const char *al;
    const char *ar;
    int idx;
    int cnt;
    int first;
    int code;
    unsigned h;
    int various;
} mdb_ai_t;   /* an album row: name, its artist (album artist first), first song index, song count, lowest song index, sort code, mixed artists */
static int mdb_ai_cmp(const void *a, const void *b) {
    const mdb_ai_t *x = a, *y = b;                            /* case-insensitive then exact then song index: a total order */
    int c = strcasecmp(x->al, y->al);
    if (!c) c = strcmp(x->al, y->al);
    if (!c) c = (x->h > y->h) - (x->h < y->h);           /* same first 159 bytes, different full value */
    return c ? c : (x->idx > y->idx) - (x->idx < y->idx);
}
static int mdb_ai_code_cmp(const void *a, const void *b) {
    const mdb_ai_t *x = a, *y = b;
    return mdb_code_name_cmp(x->code, x->al, y->code, y->al);
}
int mdb_albums(char names[][MDB_STR], char artists[][MDB_STR], int *counts, int cap) {
    mdb_load_wait();
    if (g_calb_n < 0) {                                        /* build once - the FULL set - then cache */
        mdb_ai_t *tmp = malloc((size_t)(g_n > 0 ? g_n : 1) * sizeof *tmp);
        if (!tmp) return 0;                                   /* transient OOM: don't cache, retry later */
        int m = 0;
        for (int i = 0; i < g_n; i++) if (g_songs[i].album[0] && dup_keep(i) < 0) {
            tmp[m].al = g_songs[i].album;
            tmp[m].ar = g_songs[i].artist_group[0] ? g_songs[i].artist_group : g_songs[i].artist;
            tmp[m].various = 0;
            tmp[m].idx = i;
            tmp[m].cnt = 1;
            tmp[m].first = i;
            tmp[m].code = g_songs[i].code_album;
            tmp[m].h = g_songs[i].album_h;
            m++;
        }
        qsort(tmp, (size_t)m, sizeof *tmp, mdb_ai_cmp);      /* sort by album, then group exact-equal names (adjacent) */
        /* dedup IN PLACE with NO cap, so a capped caller (e.g. the cover flow) can't truncate the shared
         * album cache and starve the full List view. */
        int n = 0;
        for (int i = 0; i < m; i++) {
            if (n > 0 && !strcmp(tmp[i].al, tmp[n-1].al) && tmp[i].h == tmp[n-1].h) {          /* exact ALBUM value, like stock's GROUP BY ALBUM: "Blue" and "blue" stay two albums */
                tmp[n-1].cnt++;
                if (strcmp(tmp[i].ar, tmp[n-1].ar)) tmp[n-1].various = 1;   /* no shared album artist: a compilation */
                if (tmp[i].idx < tmp[n-1].first) tmp[n-1].first = tmp[i].idx;
                if (tmp[i].code < tmp[n-1].code) tmp[n-1].code = tmp[i].code;   /* one row per merged name: its lowest code */
            } else tmp[n++] = tmp[i];
        }
        qsort(tmp, (size_t)n, sizeof *tmp, mdb_ai_code_cmp); /* the player's Albums order: stored ALBUM_CODE, then name */
        g_calb = malloc((size_t)(n > 0 ? n : 1)*MDB_STR);
        g_calb_ar = malloc((size_t)(n > 0 ? n : 1)*MDB_STR);
        g_calb_ct = malloc((size_t)(n > 0 ? n : 1)*sizeof(int));
        g_calb_rep = malloc((size_t)(n > 0 ? n : 1)*sizeof(int));
        if (g_calb && g_calb_ar && g_calb_ct && g_calb_rep) {
            for (int i = 0; i < n; i++) {
                snprintf(g_calb[i], MDB_STR, "%s", tmp[i].al);
                snprintf(g_calb_ar[i], MDB_STR, "%s", tmp[i].various ? "Various Artists" : tmp[i].ar);
                g_calb_ct[i] = tmp[i].cnt;
                g_calb_rep[i] = g_songs[tmp[i].first].id;
            }
            g_calb_n = n;
        } else {
            free(g_calb);
            free(g_calb_ar);
            free(g_calb_ct);
            free(g_calb_rep);
            g_calb = NULL;
            g_calb_ar = NULL;
            g_calb_ct = NULL;
            g_calb_rep = NULL;
            free(tmp);
            return 0;
        }
        free(tmp);
        /* fall through to the capped copy-out */
    }
    int n = g_calb_n < cap ? g_calb_n : cap;                 /* return a cap-limited copy of the FULL cache */
    if (n > 0) {
        memcpy(names, g_calb, (size_t)n*MDB_STR);
        memcpy(artists, g_calb_ar, (size_t)n*MDB_STR);
        memcpy(counts, g_calb_ct, (size_t)n*sizeof(int));
    }
    return n;
}

/* Number of distinct albums in the library. Builds+caches the FULL set on first use (same cache as
 * mdb_albums), so a caller can size its buffers to the real count and never truncate a large library. */
/* Representative SONG.ID per album, in the same order as mdb_albums: the album's first song in library order -
 * the same song mdb_album_track_ids() lists first, found once while building the album cache instead of scanning
 * every song per album. Returns the number copied (cap-limited), or 0 if the cache can't be built. */
int mdb_album_rep_ids(int *out, int cap) {
    if (g_calb_n < 0) mdb_albums(NULL, NULL, NULL, 0);
    if (g_calb_n <= 0 || !g_calb_rep || !out) return 0;
    int n = g_calb_n < cap ? g_calb_n : cap;
    memcpy(out, g_calb_rep, (size_t)n * sizeof *out);
    return n;
}

int mdb_album_count(void) {
    if (g_calb_n < 0) mdb_albums(NULL, NULL, NULL, 0);        /* cap 0 -> builds the full cache, copies nothing */
    return g_calb_n;                                          /* -1 if the build failed (OOM); >=0 = real count */
}

/* qsort comparator over the flat names[][MDB_STR] array (case-insensitive) */
static int mdb_name_ci_cmp(const void *a, const void *b) {
    return strcasecmp((const char *)a, (const char *)b);
}

/* case-insensitive, then exact: a total order, so exact duplicates are adjacent for the dedup below */
static int mdb_name_ci_exact_cmp(const void *a, const void *b) {
    int c = strcasecmp((const char *)a, (const char *)b);
    return c ? c : strcmp((const char *)a, (const char *)b);
}
/* Reorders n names (already de-duplicated) into the player's list order: stored sort code, then name. `group` picks the
 * artist or Artists-view code table; a name with no stored code (a split credit) gets the derived one. On OOM the list
 * stays in case-insensitive order. */
static int mdb_named_code_cmp(const void *a, const void *b) {
    const mdb_nc_t *x = a, *y = b;
    return mdb_code_name_cmp(x->code, x->name, y->code, y->name);
}
static void mdb_order_names_by_code(char (*buf)[MDB_STR], int n, int group) {
    if (n < 2) return;
    int tn = 0;
    mdb_nc_t *tbl = mdb_nc_build(group, &tn);
    mdb_nc_t *arr = malloc((size_t)n * sizeof *arr);
    char (*out)[MDB_STR] = malloc((size_t)n * MDB_STR);
    if (arr && out) {
        for (int i = 0; i < n; i++) {
            arr[i].name = buf[i];
            arr[i].code = mdb_nc_code(tbl, tn, buf[i]);
        }
        qsort(arr, (size_t)n, sizeof *arr, mdb_named_code_cmp);
        for (int i = 0; i < n; i++) memcpy(out[i], arr[i].name, MDB_STR);
        memcpy(buf, out, (size_t)n * MDB_STR);
    }
    free(arr);
    free(out);
    free(tbl);
}
void mdb_set_artist_mode(int album_artist) {
    album_artist = album_artist ? 1 : 0;
    if (album_artist == g_artist_mode) return;
    g_artist_mode = album_artist;
    free(g_cart);
    g_cart = NULL;
    g_cart_n = -1;              /* the Artists list is rebuilt in the new grouping */
}
int mdb_artist_mode(void) {
    return g_artist_mode;
}

static int ptr_cmp(const void *a, const void *b) {
    const char *x = *(const char *const *)a, *y = *(const char *const *)b;
    return x < y ? -1 : x > y;
}
/* The songs' artists (group: their Artists-view keys) without the repeats: the list keeps each text once, so comparing
 * where it lies is enough, and the few it holds twice are merged by the callers. NULL = no memory. */
static const char **distinct_artists(int group, int *n) {
    const char **v = malloc((size_t)(g_n > 0 ? g_n : 1) * sizeof *v);
    int m = 0, w = 0;
    if (!v) return NULL;
    for (int i = 0; i < g_n; i++) {
        const char *t = group ? g_songs[i].artist_group : g_songs[i].artist;
        if (t[0] && (!m || v[m - 1] != t)) v[m++] = t;
    }
    qsort(v, (size_t)m, sizeof *v, ptr_cmp);
    for (int i = 0; i < m; i++) if (!w || v[w - 1] != v[i]) v[w++] = v[i];
    *n = w;
    return v;
}
int mdb_artists(char names[][MDB_STR], int cap) {
    mdb_load_wait();
    if (g_cart_n < 0 && g_artist_mode) {                       /* by album artist: the player's exact keys, unsplit */
        int u = 0, n = 0;
        const char **one = distinct_artists(1, &u);
        char (*buf)[MDB_STR] = one ? malloc((size_t)(u > 0 ? u : 1) * MDB_STR) : NULL;
        if (!buf) {
            free(one);
            return 0;
        }
        for (int i = 0; i < u; i++) snprintf(buf[n++], MDB_STR, "%s", one[i]);
        free(one);
        qsort(buf, (size_t)n, MDB_STR, mdb_name_ci_exact_cmp);   /* total order: equal keys end up adjacent */
        int w = 0;
        for (int i = 0; i < n; i++)                           /* exact duplicates only: "ABBA" and "Abba" are two queues */
            if (w == 0 || strcmp(buf[w-1], buf[i]) != 0) {
                if (w != i) memcpy(buf[w], buf[i], MDB_STR);
                w++;
            }
        mdb_order_names_by_code(buf, w, 1);                  /* then the player's own order: ARTIST_CODE / ALBUM_ARTIST_CODE */
        g_cart = malloc((size_t)(w > 0 ? w : 1) * MDB_STR);
        if (g_cart) {
            if (w) memcpy(g_cart, buf, (size_t)w * MDB_STR);
            g_cart_n = w;
        }
        free(buf);
        if (g_cart_n < 0) return 0;
    }
    if (g_cart_n < 0) {                                        /* build once, then cache */
        /* Build into a temp sized to the EXACT token count (not the caller's cap), so a
         * collab-heavy library can't truncate before dedup. Count every credit (separators
         * on ',' / ';', +1) with NO per-song cap, and split each song's artists straight into
         * the buffer - a song crediting more than a handful of artists keeps all of them. */
        long maxtok = 0;
        int u = 0;
        const char **one = distinct_artists(0, &u);
        if (!one) return 0;
        for (int i = 0; i < u; i++) {
            int c = 1;
            for (const char *p = one[i]; *p; p++) if (*p == ',' || *p == ';') c++;
            maxtok += c;
        }
        char (*buf)[MDB_STR] = malloc((size_t)(maxtok > 0 ? maxtok : 1) * MDB_STR);
        if (!buf) {                                           /* transient OOM: leave -1, retry later */
            free(one);
            return 0;
        }
        int n = 0;
        for (int i = 0; i < u && n < maxtok; i++)
            n += mdb_split_artists(one[i], buf + n, (int)(maxtok - n));
        free(one);
        qsort(buf, (size_t)n, MDB_STR, mdb_name_ci_cmp);
        int w = 0;
        for (int i = 0; i < n; i++)
            if (w == 0 || strcasecmp(buf[w-1], buf[i]) != 0) {
                if (w != i) memcpy(buf[w], buf[i], MDB_STR);
                w++;
            }
        mdb_order_names_by_code(buf, w, 0);                  /* then the player's own order: ARTIST_CODE */
        g_cart = malloc((size_t)(w > 0 ? w : 1) * MDB_STR);
        if (g_cart) {
            if (w) memcpy(g_cart, buf, (size_t)w * MDB_STR);
            g_cart_n = w;
        }
        free(buf);
        if (g_cart_n < 0) return 0;                           /* cache alloc failed: retry later */
    }
    int n = g_cart_n < cap ? g_cart_n : cap;                 /* cache hit -> instant copy */
    if (n > 0) memcpy(names, g_cart, (size_t)n * MDB_STR);
    return n;
}

/* Number of distinct (tokenized) artists. Builds the cache on first use. Lets the caller size its
 * buffer so mdb_artists never has to clip. */
int mdb_artist_count(void) {
    if (g_cart_n < 0) {
        char dummy[MDB_STR];
        mdb_artists((char (*)[MDB_STR])dummy, 0);
    }   /* build cache, copy nothing */
    return g_cart_n < 0 ? 0 : g_cart_n;
}

typedef struct {
    const char *name;
    int code;
    int count;
} mdb_gn_t;   /* a genre, its stock code, its song count */
static int mdb_gn_ci_cmp(const void *a, const void *b) {
    return strcasecmp(((const mdb_gn_t *)a)->name, ((const mdb_gn_t *)b)->name);
}
static int mdb_gn_code_cmp(const void *a, const void *b) {
    const mdb_gn_t *x = a, *y = b;
    return mdb_code_name_cmp(x->code, x->name, y->code, y->name);
}
int mdb_genres(char names[][MDB_STR], int *counts, int cap) {
    mdb_load_wait();
    if (g_cgen_n < 0) {                                        /* build once, then cache */
        mdb_gn_t *tmp = malloc((size_t)(g_n > 0 ? g_n : 1) * sizeof *tmp);
        if (!tmp) return 0;
        int m = 0;
        for (int i = 0; i < g_n; i++) if (g_songs[i].genre[0]) {
            tmp[m].name = g_songs[i].genre;
            tmp[m].code = g_songs[i].code_genre;
            tmp[m].count = 1;
            m++;
        }
        qsort(tmp, (size_t)m, sizeof *tmp, mdb_gn_ci_cmp);
        int n = 0;                                             /* case variants merge into one row (its lowest code) */
        for (int i = 0; i < m; i++) {
            if (n > 0 && !strcasecmp(tmp[i].name, tmp[n-1].name)) {
                tmp[n-1].count++;
                if (tmp[i].code < tmp[n-1].code) tmp[n-1].code = tmp[i].code;
            }
            else tmp[n++] = tmp[i];
        }
        qsort(tmp, (size_t)n, sizeof *tmp, mdb_gn_code_cmp); /* the player's Genres order: stored GENRE_CODE, then name */
        g_cgen = malloc((size_t)(n > 0 ? n : 1)*MDB_STR);
        g_cgen_ct = malloc((size_t)(n > 0 ? n : 1)*sizeof(int));
        if (g_cgen && g_cgen_ct) {
            for (int i = 0; i < n; i++) {
                snprintf(g_cgen[i], MDB_STR, "%s", tmp[i].name);
                g_cgen_ct[i] = tmp[i].count;
            }
            g_cgen_n = n;
        }
        else {
            free(g_cgen);
            free(g_cgen_ct);
            g_cgen = NULL;
            g_cgen_ct = NULL;
            free(tmp);
            return 0;
        }
        free(tmp);
    }
    int n = g_cgen_n < cap ? g_cgen_n : cap;                 /* cache hit -> instant copy */
    if (n > 0) {
        memcpy(names, g_cgen, (size_t)n*MDB_STR);
        memcpy(counts, g_cgen_ct, (size_t)n*sizeof(int));
    }
    return n;
}

int mdb_genre_songs(const char *genre, const mdb_row_t **out, int cap) {
    mdb_load_wait();
    int n = 0;
    for (int i = 0; i < g_n && n < cap; i++)
        if (!strcasecmp(g_songs[i].genre, genre)) out[n++] = &g_songs[i];
    return n;
}

/* Sort key for album ordering: the player lists album tracks by disc, then track, then title.
 * DISC=0 / TRACK=0 mean "unknown" and sort last (matches mq_player's ORDER_ALBUM CASE). `ord`
 * is the song's original (title-order) index, used as a stable tiebreak within a disc+track. */
typedef struct {
    int disc, track, ord;
    const mdb_row_t *s;
} alb_key_t;
static int alb_cmp(const void *a, const void *b) {
    const alb_key_t *x = a, *y = b;
    if (x->disc  != y->disc ) return (x->disc  < y->disc ) ? -1 : 1;
    if (x->track != y->track) return (x->track < y->track) ? -1 : 1;
    return x->ord - y->ord;
}

/* Up to `cap` SONG.IDs in an album, UNSORTED (linear scan only, no per-song DISC/TRACK query). For cover
 * lookup, where playback order is irrelevant - avoids mdb_album_songs' disc/track sort DB queries. */
int mdb_album_track_ids(const char *album, int *ids, int cap) {
    mdb_load_wait();
    int n = 0;
    for (int i = 0; i < g_n && n < cap; i++) if (!strcmp(g_songs[i].album, album) && dup_keep(i) < 0) ids[n++] = g_songs[i].id;
    return n;
}

static int album_songs(const char *album, const mdb_row_t **out, int cap, int all) {
    mdb_load_wait();
    if (cap <= 0) return 0;
    /* Select the album set by exact ALBUM value (the player's type-3 queue is ALBUM=?). Then reorder that set by the player's disc/track order so
     * the displayed rows match playback; g_songs' title order is the stable tiebreak. If the DB is
     * unavailable or the query won't prepare, the whole list keeps its title order (the old
     * behavior); a single per-song disc/track read miss just sorts that one song last. Taps play
     * by song ID via mdb_play_pos regardless, so a tap always lands on the right track. */
    int n = 0;
    for (int i = 0; i < g_n && n < cap; i++)
        if (!strcmp(g_songs[i].album, album) && (all || dup_keep(i) < 0)) out[n++] = &g_songs[i];
    if (n <= 1) return n;

    sqlite3 *d = db_read();
    if (!d) return n;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT DISC,TRACK FROM SONG WHERE ID=?;", -1, &st, NULL) != SQLITE_OK)
        return n;
    alb_key_t *k = malloc((size_t)n * sizeof *k);
    if (!k) {
        sqlite3_finalize(st);
        return n;
    }
    for (int i = 0; i < n; i++) {
        int disc = 0, track = 0;
        sqlite3_reset(st);
        sqlite3_bind_int(st, 1, out[i]->id);
        if (sqlite3_step(st) == SQLITE_ROW) {
            disc = sqlite3_column_int(st, 0);
            track = sqlite3_column_int(st, 1);
        }
        k[i].disc  = (disc  > 0) ? disc  : INT_MAX;   /* unknown -> last */
        k[i].track = (track > 0) ? track : INT_MAX;
        k[i].ord   = i;                               /* stable: keep title order within ties */
        k[i].s     = out[i];
    }
    sqlite3_finalize(st);
    qsort(k, (size_t)n, sizeof *k, alb_cmp);
    for (int i = 0; i < n; i++) out[i] = k[i].s;
    free(k);
    return n;
}

int mdb_album_songs(const char *album, const mdb_row_t **out, int cap) {
    return album_songs(album, out, cap, 0);
}
int mdb_album_files(const char *album, const mdb_row_t **out, int cap) {
    return album_songs(album, out, cap, 1);
}
/* The IDs of an album that hides copies, as the list shows it (*out: caller frees); 0 = it hides none, or no memory */
static int album_shown_ids(const char *album, int **out) {
    mdb_load_wait();
    int hides = 0, n = 0;
    *out = NULL;
    for (int k = 0; g_hide_dups && k < g_ndup && !hides; k++) hides = !strcmp(g_songs[g_dup[k].idx].album, album);
    if (!hides) return 0;
    for (int i = 0; i < g_n; i++) n += !strcmp(g_songs[i].album, album);
    const mdb_row_t **v = malloc((size_t)n * sizeof *v);
    int *ids = malloc((size_t)n * sizeof *ids);
    n = v && ids ? mdb_album_songs(album, v, n) : 0;
    for (int i = 0; i < n; i++) ids[i] = v[i]->id;
    free(v);
    if (n > 0) *out = ids;
    else free(ids);
    return n;
}
/* The Albums list's play plan for an album that hides copies: exactly the songs shown, in that order. 0 = nothing is
 * hidden, the player's own album queue is right. */
int mdb_album_shown_plan(const char *album, mdb_plan_t *plan) {
    memset(plan, 0, sizeof *plan);
    plan->list_type = 5;
    plan->count = album && album[0] ? album_shown_ids(album, &plan->ids) : 0;
    return plan->count > 0;
}

/* True if `artist` is one of the ',' / ';'-separated credits in `raw` (case-insensitive, trimmed).
 * No token-count cap, so a song crediting many artists matches under each of them - the artist
 * list and the artist's song list agree. */
static int artist_credited(const char *raw, const char *artist) {
    size_t alen = strlen(artist);
    for (const char *s = raw; *s; ) {
        while (*s == ' ' || *s == '\t') s++;                       /* skip leading space */
        const char *start = s;
        while (*s && *s != ',' && *s != ';') s++;                /* token = [start, end) */
        const char *end = s;
        while (end > start && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) end--;   /* trim trailing, matching trim() */
        if ((size_t)(end-start) == alen && alen && strncasecmp(start, artist, alen) == 0) return 1;
        if (*s) s++;                                         /* step past the separator */
    }
    return 0;
}

int mdb_artist_songs(const char *artist, const mdb_row_t **out, int cap) {
    mdb_load_wait();
    int n = 0;
    for (int i = 0; i < g_n && n < cap; i++)
        if (g_artist_mode ? !strcmp(g_songs[i].artist_group, artist) : artist_credited(g_songs[i].artist, artist))
            out[n++] = &g_songs[i];
    return n;
}
/* The play plan for one Artists-view key, in either grouping: the player's own artist queue (type 2: ARTIST=key, or
 * COALESCE(ALBUM_ARTIST,ARTIST)=key by Album Artist, in its title order - the same ORDER BY as mdb_play_pos) when it
 * holds exactly the songs the view shows; else an exact reserved-slot queue (type 5) of the view's songs. By Artist
 * the view splits credits ("A, B" under both) and ignores case, which the player's queue can't, so a collaboration
 * plays from the artist's own songs instead of the whole library. plan->ids is the queue in the order it will play,
 * so mdb_plan_pos is a position in the queue the player really builds. */
int mdb_artist_plan(const char *key, mdb_plan_t *plan) {
    mdb_load_wait();
    if (!key || !key[0] || !plan) return 0;
    memset(plan, 0, sizeof *plan);
    int mode = g_artist_mode, n = 0;
#define IN_VIEW(s) (mode ? !strcmp((s)->artist_group, key) : artist_credited((s)->artist, key))   /* = mdb_artist_songs */
    for (int i = 0; i < g_n; i++) if (IN_VIEW(&g_songs[i])) n++;
    if (n <= 0) return 0;
    int *a = malloc((size_t)n * sizeof *a), *b = malloc((size_t)(n + 1) * sizeof *b);
    if (!a || !b) {
        free(a);
        free(b);
        return 0;
    }
    int k = 0;
    for (int i = 0; i < g_n && k < n; i++) if (IN_VIEW(&g_songs[i])) a[k++] = g_songs[i].id;
#undef IN_VIEW
    int m = -1;
    sqlite3 *d = db_read();
    sqlite3_stmt *st;
    /* the player's artist-queue order: the same title-code ORDER BY as mdb_play_pos's ORDER_TAIL / MDB_FAV_ORDER */
    if (d && sqlite3_prepare_v2(d, mode ? "SELECT ID FROM SONG WHERE COALESCE(ALBUM_ARTIST,ARTIST)=?1 ORDER BY "
        "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END,"
        "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END;"
        : "SELECT ID FROM SONG WHERE ARTIST=?1 ORDER BY "
        "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END,"
        "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END,"
        "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END;",
                               -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
        int rc;
        m = 0;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            if (m < n + 1) b[m] = sqlite3_column_int(st, 0);
            m++;
        }
        sqlite3_finalize(st);
        if (rc != SQLITE_DONE) m = -1;
    }
    int same = m == n;                                   /* same membership (the queue order is the player's) */
    for (int i = 0; same && i < n; i++) {
        int hit = 0;
        for (int j = 0; j < m && !hit; j++) hit = (b[j] == a[i]);
        same = hit;
    }
    /* a key that filled MDB_STR may be a truncated name: never the player's queue (always exact) */
    if (same && mdb_artist_class_type() == mode && strlen(key) < MDB_STR - 1 && strlen(key) < sizeof plan->name) {   /* the player groups the same way */
        plan->list_type = 2;
        snprintf(plan->name, sizeof plan->name, "%s", key);
        memcpy(a, b, (size_t)n * sizeof *a);             /* the player's order */
    } else {
        plan->list_type = 5;
        plan->name[0] = 0;
    }
    free(b);
    plan->ids = a;
    plan->count = n;
    return 1;
}

/* ---- Scoped albums: Artist -> Albums -> Songs and Genre -> Albums -> Songs (parity L20/L23) ------------------------
 * V2.57 mq_ui lists an artist's / a genre's albums and plays them with the stock artist+album (type 7, payload
 * {"artist":"X", "album":"Y"}) and genre+album (type 8, payload {"style":"X", "album":"Y"}) queues (mq_ui
 * snprintf sites 0x44c46c / 0x44c504). The scope membership below is the same predicate the flat drills use
 * (mdb_artist_songs / mdb_genre_songs), so an album row's count matches the songs it opens. */
static int scope_has(int kind, const mdb_row_t *s, const char *key) {
    if (kind == MDB_SCOPE_GENRE) return !strcasecmp(s->genre, key);
    if (kind == MDB_SCOPE_OWNER) return !strcmp(s->artist_group, key);
    return g_artist_mode ? !strcmp(s->artist_group, key) : artist_credited(s->artist, key);
}
/* row i is a copy whose other copy is in the scope too (a copy filed under another genre or album artist stays) */
static int scope_hides(int kind, int i, const char *key) {
    int keep = dup_keep(i);
    return keep >= 0 && scope_has(kind, &g_songs[keep], key);
}
int mdb_artist_album_hides(const mdb_row_t *s, const char *artist) {
    return s >= g_songs && s < g_songs + g_n && scope_hides(MDB_SCOPE_ARTIST, (int)(s - g_songs), artist);
}
static int scope_song_cmp(const void *a, const void *b) {        /* the player's album order (code, name; exact name = one group), then library order */
    const mdb_row_t *x = *(const mdb_row_t *const *)a, *y = *(const mdb_row_t *const *)b;
    /* No stored code (a database without the code columns): the exact name alone, as stock's GROUP BY ALBUM groups it. */
    int c = (x->code_album == 0 && y->code_album == 0) ? strcmp(x->album, y->album)
          : mdb_code_name_cmp(x->code_album, x->album, y->code_album, y->album);   /* exact value last, so equal names stay one group */
    return c ? c : (x < y ? -1 : x > y);
}
static int scope_id_cmp(const void *a, const void *b) {
    int x = (*(const mdb_row_t *const *)a)->id, y = (*(const mdb_row_t *const *)b)->id;
    return (x > y) - (x < y);
}
int mdb_scope_albums(int kind, const char *key, char names[][MDB_STR], char artists[][MDB_STR], int *counts, int cap) {
    mdb_load_wait();
    if (!key || !key[0]) return 0;
    const mdb_row_t **tmp = malloc((size_t)(g_n > 0 ? g_n : 1) * sizeof *tmp);
    if (!tmp) return 0;
    int m = 0;
    for (int i = 0; i < g_n; i++) if (g_songs[i].album[0] && scope_has(kind, &g_songs[i], key) && !scope_hides(kind, i, key)) tmp[m++] = &g_songs[i];
    qsort(tmp, (size_t)m, sizeof *tmp, scope_song_cmp);
    int n = 0;
    for (int i = 0; i < m; ) {
        int j = i + 1;
        while (j < m && !strcmp(tmp[j]->album, tmp[i]->album)) j++;
        if (names && n < cap) {
            snprintf(names[n], MDB_STR, "%s", tmp[i]->album);
            if (artists) snprintf(artists[n], MDB_STR, "%s", tmp[i]->artist);
            if (counts)  counts[n] = j - i;
        }
        n++;
        i = j;
    }
    free(tmp);
    return n;
}
/* The songs of one album inside a scope, in the player's album order (disc, track, title code; unknown last). Fills up to
 * cap rows of out and returns the number written (out NULL: the full count). *exact = 1 when the order came from the DB; 0 = the DB order could not be
 * read for every row, so the rows are in library order (the plan then always uses the exact custom queue). */
static int scope_album_rows(int kind, const char *key, const char *album, const mdb_row_t **out, int cap, int *exact) {
    mdb_load_wait();
    if (exact) *exact = 0;
    if (!key || (!key[0] && kind != MDB_SCOPE_OWNER) || !album || !album[0]) return 0;
    const mdb_row_t **cand = malloc((size_t)(g_n > 0 ? g_n : 1) * sizeof *cand);
    if (!cand) return 0;
    int n = 0;
    for (int i = 0; i < g_n; i++) if (!strcmp(g_songs[i].album, album) && scope_has(kind, &g_songs[i], key) && !scope_hides(kind, i, key)) cand[n++] = &g_songs[i];
    if (n == 0) {
        free(cand);
        return 0;
    }
    const mdb_row_t **srt = malloc((size_t)n * sizeof *srt), **ord = malloc((size_t)n * sizeof *ord);
    const mdb_row_t **use = cand;
    if (srt && ord) {
        memcpy(srt, cand, (size_t)n * sizeof *srt);
        qsort(srt, (size_t)n, sizeof *srt, scope_id_cmp);
        sqlite3 *d = db_read();
        sqlite3_stmt *st;
        if (d && sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE trim(ALBUM, ' ' || char(9,10,13)) = ?1 ORDER BY "
                                      MDB_ALBUM_ORDER ";", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, album, -1, SQLITE_STATIC);
            int k = 0, rc;
            while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
                mdb_row_t probe;
                probe.id = sqlite3_column_int(st, 0);
                const mdb_row_t *pp = &probe;
                const mdb_row_t **hit = bsearch(&pp, srt, (size_t)n, sizeof *srt, scope_id_cmp);
                if (hit && k < n) ord[k++] = *hit;
            }
            sqlite3_finalize(st);
            if (rc == SQLITE_DONE && k == n) {
                use = ord;
                if (exact) *exact = 1;
            }
        }
    }
    int w = n < cap ? n : cap;
    if (out) for (int i = 0; i < w; i++) out[i] = use[i];
    free(cand);
    free(srt);
    free(ord);
    return out ? w : n;      /* rows written when out is given (never more than cap); the full count for a count-only call */
}
int mdb_scope_album_songs(int kind, const char *key, const char *album, const mdb_row_t **out, int cap) {
    return scope_album_rows(kind, key, album, out, cap, NULL);
}
/* The play plan for one album inside a scope: the stock artist+album queue (type 7) or genre+album queue (type 8) when the
 * player builds exactly these songs in exactly this order from a payload that can carry the key (no '"': the player
 * reads each value with sscanf %[^"]); else the exact reserved-slot queue (type 5, built at play time). Same rule as
 * mdb_album_plan, so a position computed from plan->ids is always a position in the queue the player really builds. */
int mdb_scope_album_plan(int kind, const char *key, const char *album, mdb_plan_t *plan) {
    if (!plan) return 0;
    memset(plan, 0, sizeof *plan);
    if (!key || (!key[0] && kind != MDB_SCOPE_OWNER) || !album || !album[0]) return 0;
    int n = scope_album_rows(kind, key, album, NULL, 0, NULL);
    if (n <= 0) return 0;
    const mdb_row_t **rows = malloc((size_t)n * sizeof *rows);
    int *a = malloc((size_t)n * sizeof *a), *b = malloc((size_t)(n + 1) * sizeof *b);
    int exact = 0;
    if (!rows || !a || !b || scope_album_rows(kind, key, album, rows, n, &exact) != n) {
        free(rows);
        free(a);
        free(b);
        return 0;
    }
    for (int i = 0; i < n; i++) a[i] = rows[i]->id;
    free(rows);
    plan->list_type = 5;
    int quotable = key[0] && !strchr(key, '"') && !strchr(album, '"') && strlen(key) < MDB_TYPE7_MAX && strlen(album) < MDB_TYPE7_MAX;
    const char *where = NULL, *fmt = NULL;
    int lt = 0;
    if (kind == MDB_SCOPE_GENRE) {
        where = "GENRE=?1 AND ALBUM=?2";
        lt = 8;
        fmt = "{\"style\":\"%s\", \"album\":\"%s\"}";
    } else {
        int cls = mdb_artist_class_type();          /* the player's own Artist setting decides which field its queue matches */
        if (cls >= 0) {
            where = cls == 1 ? "COALESCE(ALBUM_ARTIST,ARTIST)=?1 AND ALBUM=?2" : "ARTIST=?1 AND ALBUM=?2";
            lt = 7;
            fmt = "{\"artist\":\"%s\", \"album\":\"%s\"}";
        }
    }
    if (exact && quotable && where) {
        int m = ids_ordered(where, key, 0, album, 0, b, n + 1);
        if (m >= 0 && same_seq(a, n, b, m)) {
            int w = snprintf(plan->name, sizeof plan->name, fmt, key, album);
            if (w > 0 && w < (int)sizeof plan->name) plan->list_type = lt;   /* never send a truncated key */
        }
    }
    if (plan->list_type == 5) plan->name[0] = 0;
    free(b);
    plan->ids = a;
    plan->count = n;
    return 1;
}

/* A random handful of albums, straight from the song list in memory: no query, and one pass over the songs. An album is
 * one artist (the album artist, else the artist) and one name; copies that Hide Duplicates hides don't count. Fills out
 * with one song ID per album that has at least min_songs, in random order; below(n) returns 0..n-1. *total = how many
 * albums there were to choose from. Returns how many were written. */
int mdb_album_sample(int min_songs, uint32_t (*below)(uint32_t), int *out, int cap, int *total) {
    mdb_load_wait();
    if (total) *total = 0;
    unsigned size = 64;
    while (size <= (unsigned)g_n) size *= 2;
    int *first = malloc(size * sizeof *first), seen = 0;         /* the album's first song + 1; 0 = free */
    uint8_t *songs = calloc(size, 1);
    if (!first || !songs) {
        free(first);
        free(songs);
        return 0;
    }
    memset(first, 0, size * sizeof *first);
    for (int i = 0; i < g_n; i++) {
        const mdb_row_t *s = &g_songs[i];
        if (!s->album[0] || scope_hides(MDB_SCOPE_OWNER, i, s->artist_group)) continue;
        unsigned h = s->album_h & (size - 1);
        for (; first[h]; h = (h + 1) & (size - 1)) {
            const mdb_row_t *f = &g_songs[first[h] - 1];
            if (f->album_h == s->album_h && (f->artist_group == s->artist_group || !strcmp(f->artist_group, s->artist_group))) break;
        }
        if (!first[h]) first[h] = i + 1;
        if (songs[h] < 255) songs[h]++;
    }
    for (unsigned h = 0; h < size; h++) {                        /* a reservoir: every album has the same chance */
        if (!first[h] || songs[h] < min_songs) continue;
        int slot = seen < cap ? seen : (int)below((uint32_t)seen + 1);
        seen++;
        if (slot < cap) out[slot] = g_songs[first[h] - 1].id;
    }
    free(first);
    free(songs);
    if (total) *total = seen;
    int n = seen < cap ? seen : cap;
    for (int i = n - 1; i > 0; i--) {
        int j = (int)below((uint32_t)i + 1), t = out[i];
        out[i] = out[j];
        out[j] = t;
    }
    return n;
}
const mdb_row_t *mdb_song_by_id(int id) {
    mdb_load_wait();
    for (int i = 0; i < g_n; i++) if (g_songs[i].id == id) return &g_songs[i];
    return NULL;
}

/* The V2.57 favourites queue order: the same title-code ORDER BY as mdb_play_pos's ORDER_TAIL, on MY_LOVE
 * (device-checked 2026-09-27: LIST_SONG_0 rows came out in exactly this order). Keep the two in step. */
#define MDB_FAV_ORDER \
    "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END," \
    "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END"
int mdb_favorites(mdb_song_t *out, int cap, int stock_order) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    /* MY_LOVE.ID is its own autoincrement, not a SONG.ID. Rows carry both: the SONG.ID (resolved by PATH,
     * 0 if the song left the library) for the all-songs play, and the MY_LOVE.ID for removal and the V2.57
     * favourites queue. With stock_order the rows follow that queue, so row N is queue position N. */
    char sql[1400];
    snprintf(sql, sizeof sql,
        "SELECT IFNULL(TITLE,IFNULL(NAME,'Untitled')),IFNULL(ARTIST,''),IFNULL(ALBUM,''),"
        /* the song row: the same track of the same file (a CUE track is PATH + TRACK), else the file's whole-file row,
         * else its first CUE track - never an arbitrary track of a sheet. (SQLite does not let a subquery's ORDER BY
         * see the outer row, so each choice is its own correlated WHERE.) */
        "IFNULL(DURATION,0),COALESCE("
        "(SELECT S.ID FROM SONG S WHERE S.PATH=MY_LOVE.PATH AND COALESCE(S.IS_CUE,0)=COALESCE(MY_LOVE.IS_CUE,0) "
        "AND COALESCE(S.IS_ISO,0)=COALESCE(MY_LOVE.IS_ISO,0) AND COALESCE(S.TRACK,0)=COALESCE(MY_LOVE.TRACK,0) LIMIT 1),"
        "(SELECT S.ID FROM SONG S WHERE S.PATH=MY_LOVE.PATH AND COALESCE(S.IS_CUE,0)=0 AND COALESCE(S.IS_ISO,0)=0 LIMIT 1),"
        "(SELECT S.ID FROM SONG S WHERE S.PATH=MY_LOVE.PATH ORDER BY S.TRACK, S.ID LIMIT 1)),ID "
        "FROM MY_LOVE WHERE lower(PATH) NOT LIKE '%%.m4b' ORDER BY %s;",   /* books have their own view */
        stock_order ? MDB_FAV_ORDER : "1 COLLATE NOCASE");
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    int n = 0;
    while (n < cap && sqlite3_step(st) == SQLITE_ROW) {
        mdb_song_t *s = &out[n++];
        snprintf(s->title,  MDB_STR, "%s", colt(st, 0));
        snprintf(s->artist, MDB_STR, "%s", colt(st, 1));
        snprintf(s->album,  MDB_STR, "%s", colt(st, 2));
        s->album_h = album_hash(colt(st, 2));
        s->dur_ms = sqlite3_column_int(st, 3);
        s->id     = sqlite3_column_int(st, 4);
        s->love_id = sqlite3_column_int(st, 5);
        s->genre[0] = 0;
        trim(s->title);
        trim(s->artist);
        trim(s->album);
    }
    sqlite3_finalize(st);
    return n;
}

int mdb_favorite_count(void) {
    sqlite3 *d = db_read();
    if (!d) return -1;
    sqlite3_stmt *st;
    int n = -1;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM MY_LOVE WHERE lower(PATH) NOT LIKE '%.m4b';", -1, &st, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}
int mdb_love_path(int love_id, char *out, int cap) {
    if (cap > 0) out[0] = 0;
    sqlite3 *d = db_read();
    if (!d || love_id <= 0 || cap <= 0) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT PATH FROM MY_LOVE WHERE ID=?1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, love_id);
    int ok = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        snprintf(out, cap, "%s", colt(st, 0));
        ok = out[0] != 0;
    }
    sqlite3_finalize(st);
    return ok;
}

/* ---- Play history (diskOS PLAY_STATS): Most-Played / Recently-Played ------- */
/* History must never wait behind the player's DB lock on the input thread.
 * One bounded FIFO, one dedicated connection, and a condition-variable sleep
 * when idle. No background polling or shared-connection transactions. */
#define HISTORY_CAP 32
typedef struct {
    char path[512];
    sqlite3_int64 stamp;
    int log_ms;
    char title[160], artist[160], album[160];
} history_job_t;   /* log_ms > 0: a PLAY_LOG row */
static history_job_t history_jobs[HISTORY_CAP];
static unsigned history_head, history_count;
static int history_started, history_active, history_held;
static pthread_mutex_t history_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t history_cv = PTHREAD_COND_INITIALIZER;
/* One PLAY_LOG row. Title / artist / album / album artist come from the library row for the file when it has them (the
 * player's live metadata otherwise; the tracks of a CUE sheet share a file, so the row with that title); an older SONG without ALBUM_ARTIST is written without it. */
static void history_log_row(sqlite3 *d, const history_job_t *job) {
    static const char *SQL[2] = {
        "INSERT INTO PLAY_LOG(AT,MS,PATH,TITLE,ARTIST,ALBUM,AARTIST) VALUES(?1,?2,?3,"
        "COALESCE((SELECT NULLIF(TITLE,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1),NULLIF(?4,'')),"
        "COALESCE((SELECT NULLIF(ARTIST,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1),?5),"
        "COALESCE((SELECT NULLIF(ALBUM,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1),?6),"
        "(SELECT NULLIF(ALBUM_ARTIST,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1));",
        "INSERT INTO PLAY_LOG(AT,MS,PATH,TITLE,ARTIST,ALBUM) VALUES(?1,?2,?3,"
        "COALESCE((SELECT NULLIF(TITLE,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1),NULLIF(?4,'')),"
        "COALESCE((SELECT NULLIF(ARTIST,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1),?5),"
        "COALESCE((SELECT NULLIF(ALBUM,'') FROM SONG WHERE PATH=?3 ORDER BY TITLE IS ?4 DESC LIMIT 1),?6));" };
    for (int attempt = 0; attempt < 40; attempt++) {
        sqlite3_stmt *st = NULL;
        int rc = sqlite3_prepare_v2(d, SQL[0], -1, &st, NULL);
        if (rc == SQLITE_ERROR) {
            if (st) sqlite3_finalize(st);
            st = NULL;
            rc = sqlite3_prepare_v2(d, SQL[1], -1, &st, NULL);
        }
        if (rc == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, job->stamp);
            sqlite3_bind_int(st, 2, job->log_ms);
            sqlite3_bind_text(st, 3, job->path, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 4, job->title, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 5, job->artist, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(st, 6, job->album, -1, SQLITE_TRANSIENT);
            rc = sqlite3_step(st);
        }
        if (st) sqlite3_finalize(st);
        if (rc != SQLITE_BUSY && rc != SQLITE_LOCKED) break;
    }
}
static void *history_worker(void *unused) {
    (void)unused;
    sqlite3 *d = NULL;
    for (;;) {
        pthread_mutex_lock(&history_mu);
        while (!history_count) pthread_cond_wait(&history_cv, &history_mu);
        history_job_t job = history_jobs[history_head];
        history_head = (history_head + 1) % HISTORY_CAP;
        history_count--;
        history_active = 1;
        pthread_mutex_unlock(&history_mu);
        if (!d) {
            if (sqlite3_open_v2(DB_PATH, &d, SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX, NULL) != SQLITE_OK) {
                if (d) sqlite3_close(d);
                d = NULL;
                goto history_done;
            }
            sqlite3_busy_timeout(d, 100);
        }
        if (job.log_ms > 0) {
            history_log_row(d, &job);
            goto history_done;
        }
        for (int attempt = 0; attempt < 40; attempt++) {
            sqlite3_stmt *st = NULL;
            int rc = sqlite3_prepare_v2(d,
                "INSERT INTO PLAY_STATS(PATH,PLAYS,LAST_PLAYED) VALUES(?1,1,?2) "
                "ON CONFLICT(PATH) DO UPDATE SET PLAYS=PLAYS+1, LAST_PLAYED=?2;", -1, &st, NULL);
            if (rc == SQLITE_OK) {
                sqlite3_bind_text(st, 1, job.path, -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(st, 2, job.stamp);
                rc = sqlite3_step(st);
            }
            if (st) sqlite3_finalize(st);
            if (rc != SQLITE_BUSY && rc != SQLITE_LOCKED) break;
        }
        history_done:
        pthread_mutex_lock(&history_mu);
        history_active = 0;
        pthread_mutex_unlock(&history_mu);
    }
    return NULL;
}
/* Best-effort, as before. On overload/OOM drop history rather than stall a tap. */
void mdb_record_play(const char *path) {
    if (!path || !path[0] || strlen(path) >= sizeof history_jobs[0].path) return;
    pthread_mutex_lock(&history_mu);
    if (history_held) {
        pthread_mutex_unlock(&history_mu);
        return;
    }
    if (!history_started) {
        pthread_attr_t attr;
        pthread_t worker;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256 * 1024);
        int rc = pthread_create(&worker, &attr, history_worker, NULL);
        pthread_attr_destroy(&attr);
        if (rc) {
            pthread_mutex_unlock(&history_mu);
            return;
        }
        pthread_detach(worker);
        history_started = 1;
    }
    if (history_count < HISTORY_CAP) {
        history_job_t *job = &history_jobs[(history_head + history_count) % HISTORY_CAP];
        snprintf(job->path, sizeof job->path, "%s", path);
        job->stamp = (sqlite3_int64)time(NULL);
        job->log_ms = 0;
        history_count++;
        pthread_cond_signal(&history_cv);
    }
    pthread_mutex_unlock(&history_mu);
}
/* Keep only the IDs that are songs in the library now, each once (an add-on app's list; the play slot can't take a
 * song twice): in place, order kept; returns the count. */
int mdb_keep_song_ids(int *ids, int n) {
    sqlite3 *d = db_read();
    sqlite3_stmt *st;
    int k = 0;
    if (!d || !ids || n <= 0 || sqlite3_prepare_v2(d, "SELECT 1 FROM SONG WHERE ID=?1 AND PATH NOT LIKE '%.m4b';", -1, &st, NULL) != SQLITE_OK) return 0;
    for (int i = 0; i < n; i++) {
        int dup = 0;
        for (int j = 0; j < k && !dup; j++) dup = ids[j] == ids[i];
        if (dup) continue;
        sqlite3_reset(st);
        sqlite3_bind_int(st, 1, ids[i]);
        if (sqlite3_step(st) == SQLITE_ROW) ids[k++] = ids[i];
    }
    sqlite3_finalize(st);
    return k;
}
/* Listening Stats: queue one PLAY_LOG row (a song that really played: started at `at`, played for `ms`). Same worker. */
void mdb_log_play(const char *path, const char *title, const char *artist, const char *album, long long at, int ms) {
    if (!path || !path[0] || ms <= 0 || strlen(path) >= sizeof history_jobs[0].path) return;
    pthread_mutex_lock(&history_mu);
    if (history_held) {
        pthread_mutex_unlock(&history_mu);
        return;
    }
    if (!history_started) {
        pthread_attr_t attr;
        pthread_t worker;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256 * 1024);
        int rc = pthread_create(&worker, &attr, history_worker, NULL);
        pthread_attr_destroy(&attr);
        if (rc) {
            pthread_mutex_unlock(&history_mu);
            return;
        }
        pthread_detach(worker);
        history_started = 1;
    }
    if (history_count < HISTORY_CAP) {
        history_job_t *job = &history_jobs[(history_head + history_count) % HISTORY_CAP];
        snprintf(job->path, sizeof job->path, "%s", path);
        snprintf(job->title, sizeof job->title, "%s", title ? title : "");
        snprintf(job->artist, sizeof job->artist, "%s", artist ? artist : "");
        snprintf(job->album, sizeof job->album, "%s", album ? album : "");
        job->stamp = (sqlite3_int64)at;
        job->log_ms = ms;
        history_count++;
        pthread_cond_signal(&history_cv);
    }
    pthread_mutex_unlock(&history_mu);
}
/* Fill `out` with songs from PLAY_STATS joined to SONG, ordered by plays (by_recent=0) or by
 * last-played time (by_recent=1). Playback is by SONG.ID, same as favourites. Returns count. */
static int mdb_stats_list(mdb_song_t *out, int cap, int by_recent) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    const char *sql = by_recent
      ? "SELECT IFNULL(S.TITLE,IFNULL(S.NAME,'Untitled')),IFNULL(S.ARTIST,''),IFNULL(S.ALBUM,''),"
        "IFNULL(S.DURATION,0),S.ID,IFNULL(P.LAST_PLAYED,0) FROM PLAY_STATS P JOIN SONG S ON S.PATH=P.PATH "
        "WHERE lower(S.PATH) NOT LIKE '%.m4b' ORDER BY P.LAST_PLAYED DESC LIMIT ?1;"   /* books have their own view */
      : "SELECT IFNULL(S.TITLE,IFNULL(S.NAME,'Untitled')),IFNULL(S.ARTIST,''),IFNULL(S.ALBUM,''),"
        "IFNULL(S.DURATION,0),S.ID,IFNULL(P.LAST_PLAYED,0) FROM PLAY_STATS P JOIN SONG S ON S.PATH=P.PATH "
        "WHERE P.PLAYS>0 AND lower(S.PATH) NOT LIKE '%.m4b' ORDER BY P.PLAYS DESC, P.LAST_PLAYED DESC LIMIT ?1;";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, cap);
    int n = 0;
    while (n < cap && sqlite3_step(st) == SQLITE_ROW) {
        mdb_song_t *s = &out[n++];
        snprintf(s->title,  MDB_STR, "%s", colt(st, 0));
        snprintf(s->artist, MDB_STR, "%s", colt(st, 1));
        snprintf(s->album,  MDB_STR, "%s", colt(st, 2));
        s->album_h = album_hash(colt(st, 2));
        s->dur_ms = sqlite3_column_int(st, 3);
        s->id     = sqlite3_column_int(st, 4);
        s->played_at = sqlite3_column_int64(st, 5);
        s->genre[0] = 0;
        trim(s->title);
        trim(s->artist);
        trim(s->album);
    }
    sqlite3_finalize(st);
    return n;
}
/* How many songs the play history can list at most (an upper bound: rows for songs since removed don't join). */
int mdb_history_count(void) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    int n = 0;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM PLAY_STATS;", -1, &st, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}
int mdb_mostplayed(mdb_song_t *out, int cap) {
    return mdb_stats_list(out, cap, 0);
}
int mdb_recent(mdb_song_t *out, int cap) {
    return mdb_stats_list(out, cap, 1);
}

/* GENRE of the SONG row for `path` (or its sub-track `track`; the first row when 0), for the Song Info page. 1 = found (out set, "" when
 * untagged), 0 = no row / DB error. Safe off the UI thread (own prepared statement on the shared serialized handle). */
int mdb_song_genre(const char *path, int track, char *out, int cap) {
    if (cap > 0) out[0] = 0;
    sqlite3 *d = db_read();
    if (!d || !path || !path[0] || cap <= 0) return 0;
    sqlite3_stmt *st;
    int found = 0;
    /* track > 0 = a CUE/ISO sub-track: that exact (PATH, TRACK) row, since the rows of one sheet can carry different genres */
    if (sqlite3_prepare_v2(d, track > 0 ? "SELECT IFNULL(GENRE,'') FROM SONG WHERE PATH=?1 AND TRACK=?2 AND (IS_CUE=1 OR IS_ISO=1) ORDER BY ID LIMIT 1;"
                                       : "SELECT IFNULL(GENRE,'') FROM SONG WHERE PATH=?1 ORDER BY ID LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
    if (track > 0) sqlite3_bind_int(st, 2, track);
    if (sqlite3_step(st) == SQLITE_ROW) {
        snprintf(out, (size_t)cap, "%s", colt(st, 0));
        found = 1;
    }
    sqlite3_finalize(st);
    return found;
}

/* ---- Audiobooks (v1: single-file .m4b books) ------------------------------ */
int mdb_is_book_path(const char *path) {
    if (!DISKOS_AUDIOBOOKS) return 0;   /* compile-time gate (currently 1): when built out, a .m4b is treated as ordinary audio, not a book */
    if (!path) return 0;
    size_t n = strlen(path);
    return n > 4 && !strcasecmp(path + n - 4, ".m4b");
}

/* List audiobooks (one book per .m4b), each joined to its saved progress. Ordered so a book with the
 * most recent bookmark leads ("continue listening"), then by add time. */
/* Returns the number of books (>=0), or -1 on a DB/read error (db unavailable, prepare failed, or a step
 * error). A caller must distinguish -1 (show a retry state) from 0 (genuinely no audiobooks), or a
 * transient DB failure looks like an empty library. */
int mdb_books(book_t *out, int max) {
    if (max <= 0) return 0;
    sqlite3 *d = db_read();
    if (!d) return -1;
    sqlite3_stmt *st;
    const char *sql =
        "SELECT S.ID, IFNULL(S.TITLE,IFNULL(S.NAME,'Untitled')), IFNULL(S.ARTIST,''), S.PATH, "
        "IFNULL(B.POSITION_MS,0), IFNULL(B.COMPLETED,0), IFNULL(S.DURATION,0) "
        "FROM BOOKS S LEFT JOIN BOOK_PROGRESS B ON B.BOOK_KEY = S.PATH "
        "ORDER BY IFNULL(B.UPDATED_AT,0) DESC, IFNULL(S.ADD_TIME,0) DESC, S.ID DESC;";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    int n = 0, rc;
    while (n < max && (rc = sqlite3_step(st)) == SQLITE_ROW) {
        book_t *b = &out[n++];
        b->id = sqlite3_column_int(st, 0);
        snprintf(b->title,  MDB_STR, "%s", colt(st, 1));
        snprintf(b->author, MDB_STR, "%s", colt(st, 2));
        snprintf(b->path, sizeof b->path, "%s", colt(st, 3));
        b->position_ms = (long)sqlite3_column_int64(st, 4);
        b->completed   = sqlite3_column_int(st, 5);
        b->duration_ms = (long)sqlite3_column_int64(st, 6);
        trim(b->title);
        trim(b->author);
    }
    int err = (n == 0 && rc != SQLITE_DONE && rc != SQLITE_ROW);   /* first step errored (not "no rows") -> report as error */
    sqlite3_finalize(st);
    return err ? -1 : n;
}

/* Saved resume position for a book. Returns 1 (fills member_out/position_ms) if a bookmark exists. */
/* Returns 1 = bookmark found, 0 = no bookmark, -1 = read error (DB unavailable / prepare failed). A -1
 * must not be treated as "start from zero": a caller that then checkpoints would erase a real bookmark
 * that was only temporarily unreadable. */
int mdb_book_progress(const char *key, char *member_out, int member_cap, long *position_ms, int *completed_out, long *updated_out) {
    if (completed_out) *completed_out = 0;
    if (updated_out) *updated_out = 0;
    if (!key) return -1;
    sqlite3 *d = db_read();
    if (!d) return -1;
    sqlite3_stmt *st;
    int found = 0;
    /* read POSITION, COMPLETED and UPDATED_AT together so a caller can decide resume-vs-restart from the
     * LATEST saved state (the book may have finished since the list was built) and how long it's been idle. */
    if (sqlite3_prepare_v2(d, "SELECT MEMBER_PATH,POSITION_MS,COMPLETED,UPDATED_AT FROM BOOK_PROGRESS WHERE BOOK_KEY=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    if (rc == SQLITE_ROW) {
        if (member_out && member_cap > 0) snprintf(member_out, (size_t)member_cap, "%s", colt(st, 0));
        if (position_ms) *position_ms = (long)sqlite3_column_int64(st, 1);
        if (completed_out) *completed_out = sqlite3_column_int(st, 2);
        if (updated_out) *updated_out = (long)sqlite3_column_int64(st, 3);
        found = 1;
    } else if (rc != SQLITE_DONE) {
        found = -1;   /* BUSY / IOERR etc. -> a read error, not "no bookmark" */
    }
    sqlite3_finalize(st);
    return found;
}

/* Checkpoint a book's position (upsert). Called periodically during playback and on pause/exit.
 * Returns 1 if the row was actually written, 0 on any failure (so the caller can retry rather than
 * advance its save-throttle timestamp and silently drop the bookmark). */
int mdb_book_save(const char *key, const char *member_path, long position_ms, int completed) {
    if (!key || !member_path) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    sqlite3_stmt *st;
    const char *sql =
        "INSERT INTO BOOK_PROGRESS(BOOK_KEY,MEMBER_PATH,POSITION_MS,UPDATED_AT,COMPLETED) VALUES(?1,?2,?3,?4,?5) "
        "ON CONFLICT(BOOK_KEY) DO UPDATE SET MEMBER_PATH=?2,POSITION_MS=?3,UPDATED_AT=?4,COMPLETED=?5;";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, member_path, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, position_ms < 0 ? 0 : position_ms);
    sqlite3_bind_int64(st, 4, (sqlite3_int64)time(NULL));
    sqlite3_bind_int(st, 5, completed ? 1 : 0);
    int ok = (sqlite3_step(st) == SQLITE_DONE);
    sqlite3_finalize(st);
    return ok;
}

/* Audiobook isolation: the stock player builds the music queue as an unfiltered SELECT FROM SONG, so a
 * book must not be in SONG (or it leaks into Play-All/shuffle). Instead a book plays from a RESERVED
 * custom-playlist slot: the player resolves a list_type-5 play by seq via
 *   SELECT LIST_ID FROM CUSTOM_PLAYLIST_INDEX ORDER BY LIST_ID LIMIT 1 OFFSET <seq>
 * and diskOS's play frame always sends seq 0, so the reserved slot must sit at the LOWEST LIST_ID.
 * Device-verified: the player re-reads both the registry and the membership FRESH on each play (no
 * mq_player restart needed), and a member with no SONG row still builds + decodes. This idempotently
 * ensures the reserved registry row exists and sets its single member to `path`, copying the book's
 * metadata from SONG when present, else a bare-path row. Returns 1 on success. */
int mdb_reserved_slot_set(const char *path) {
    sqlite3 *d = db();
    if (!d || !path || !*path) return 0;
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) return 0;
    int ok = 1;
    if (sqlite3_exec(d, "INSERT OR IGNORE INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME,M3U_PATH) VALUES ("
                       XSTR(DISKOS_RSV_LISTID) ",'diskos-book','');", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok && sqlite3_exec(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=" XSTR(DISKOS_RSV_LISTID) ";", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok) {
        sqlite3_stmt *st;
        /* DURATION must be NON-ZERO: a 0-length slot makes the player treat the book as already finished
         * (instant EOF in Single mode). Use the real duration when known, else a large placeholder - the
         * player overwrites it with the true length once it decodes the moov (diskOS shows the player's
         * live duration, not this value). */
        const char *sql =
            "INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DURATION,IS_CUE,IS_ISO,IS_DSD,OFFSET) "
            "SELECT " XSTR(DISKOS_RSV_LISTID) ",PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,"
            "(CASE WHEN DURATION>0 THEN DURATION ELSE 86400000 END),0,0,0,0 FROM BOOKS WHERE PATH=?1;";
        if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
            if (sqlite3_step(st) != SQLITE_DONE) ok = 0;
            sqlite3_finalize(st);
        } else ok = 0;
        if (ok && sqlite3_changes(d) == 0) {   /* book not in SONG (books live outside SONG) -> bare-path row (self-contained; the player only needs PATH to decode) */
            sqlite3_stmt *s2;
            if (sqlite3_prepare_v2(d, "INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,DURATION) VALUES ("
                                     XSTR(DISKOS_RSV_LISTID) ",?1,?1,?1,86400000);", -1, &s2, NULL) == SQLITE_OK) {
                sqlite3_bind_text(s2, 1, path, -1, SQLITE_STATIC);
                if (sqlite3_step(s2) != SQLITE_DONE) ok = 0;
                sqlite3_finalize(s2);
            } else ok = 0;
        }
    }
    if (ok && sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) return 1;
    sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);   /* a failed COMMIT (e.g. reader BUSY) must not leave the txn open with the membership half-applied */
    return 0;
}

/* Reserved-slot playback for a user PLAYLIST. diskOS's type-5 play always resolves to seq 0, so before
 * the reservation a playlist play hit the wrong list, and after it hit the reserved BOOK slot. This
 * copies the playlist's members INTO the reserved slot so seq 0 plays the playlist isolated (and also
 * finally makes diskOS playlist playback work). Non-zero DURATION per row (0 -> placeholder) so the
 * player doesn't instant-skip a 0-length CUSTOM_PLAYLIST member. Returns the member count, 0 on fail/empty. */
int mdb_reserved_slot_set_playlist(long pid) {
    sqlite3 *d = db();
    if (!d) return 0;
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) return 0;
    int ok = 1, n = 0;
    if (sqlite3_exec(d, "INSERT OR IGNORE INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME,M3U_PATH) VALUES ("
                       XSTR(DISKOS_RSV_LISTID) ",'diskos-book','');", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok && sqlite3_exec(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=" XSTR(DISKOS_RSV_LISTID) ";", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok) {
        sqlite3_stmt *st;
        /* IS_M3U/M3U_PATH carried over as in mdb_plan_materialize, where the table has them (V2.40+) */
        const char *sql = playlist_has_m3u_cols(d) ?
            "INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,ALBUM_ARTIST,"
            "IS_M3U,M3U_PATH) "
            "SELECT " XSTR(DISKOS_RSV_LISTID) ",PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,"
            "(CASE WHEN DURATION>0 THEN DURATION ELSE 86400000 END),ALBUM_ARTIST,IFNULL(IS_M3U,0),IFNULL(M3U_PATH,'') "
            "FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?1 ORDER BY ID;" :
            "INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,ALBUM_ARTIST) "
            "SELECT " XSTR(DISKOS_RSV_LISTID) ",PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,"
            "(CASE WHEN DURATION>0 THEN DURATION ELSE 86400000 END),ALBUM_ARTIST "
            "FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?1 "
            /* copied in the playlist's own order (mdb_playlist_songs: the order its songs were added - an M3U's file
             * order). The player reads the slot with no ORDER BY: without a UNIQUE(PLAYLIST_ID,PATH,TRACK) index (the
             * owner's V2.57 DB) that is rowid = this insertion order; with one it is PATH order, and
             * mdb_reserved_slot_player_pos maps the tapped row onto it. */
            "ORDER BY ID;";
        if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, (sqlite3_int64)pid);
            if (sqlite3_step(st) != SQLITE_DONE) ok = 0;
            else n = sqlite3_changes(d);
            sqlite3_finalize(st);
        } else ok = 0;
    }
    if (ok && n > 0 && sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) return n;
    sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}
/* The 1-based position, in the player's own read of the reserved slot, of display row `row` (1-based, the playlist's
 * own order) of playlist `pid`; 0 if it can't be established (the caller then refuses rather than guess). The read has
 * the player's shape (no ORDER BY), so a DB with the stock UNIQUE(PLAYLIST_ID,PATH,TRACK) index - read in PATH order -
 * still starts the song that was tapped. A song listed twice (possible only without that index) is matched by
 * occurrence: the 2nd "A" on screen is the 2nd "A" in the slot. */
int mdb_reserved_slot_player_pos(long pid, int row) {
    sqlite3 *d = db_read();
    if (!d || pid <= 0 || row < 1) return 0;
    sqlite3_stmt *st;
    char *path = NULL;
    sqlite3_int64 track = 0;
    int occ = 0;
    /* the tapped row's identity, and which occurrence of it (among rows 1..row) it is */
    if (sqlite3_prepare_v2(d, "SELECT PATH, IFNULL(TRACK,0), (SELECT COUNT(*) FROM CUSTOM_PLAYLIST c2 WHERE c2.PLAYLIST_ID=?1 "
                             "AND c2.PATH=c.PATH AND IFNULL(c2.TRACK,0)=IFNULL(c.TRACK,0) AND c2.ID<=c.ID) "
                             "FROM CUSTOM_PLAYLIST c WHERE PLAYLIST_ID=?1 ORDER BY ID LIMIT 1 OFFSET ?2;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_int(st, 2, row - 1);
    if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0)) {
        path = strdup((const char *)sqlite3_column_text(st, 0));   /* full length: no truncated compare */
        track = sqlite3_column_int64(st, 1);
        occ = sqlite3_column_int(st, 2);
    }
    sqlite3_finalize(st);
    if (!path || occ < 1) {
        free(path);
        return 0;
    }
    int pos = 0, n = 0, rc = SQLITE_ERROR;
    if (sqlite3_prepare_v2(d, "SELECT PATH,TRACK,IS_CUE,IS_ISO FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=" XSTR(DISKOS_RSV_LISTID) ";",
                          -1, &st, NULL) == SQLITE_OK) {
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            n++;
            const unsigned char *p = sqlite3_column_text(st, 0);
            if (p && !strcmp((const char *)p, path) && sqlite3_column_int64(st, 1) == track && --occ == 0) {
                pos = n;
                break;
            }
        }
        sqlite3_finalize(st);
    }
    free(path);
    return (rc == SQLITE_ROW || rc == SQLITE_DONE) ? pos : 0;
}

/* One-time migration: move any .m4b rows left in SONG (a pre-BOOKS build, or a device whose non-empty
 * DB skipped the startup rescan) into BOOKS, so books leave the music queue even without a rescan.
 * Idempotent + guarded so it's a no-op once BOOKS holds them. Safe to call at every startup. */
/* Returns 1 when books are (now) out of every music-facing store - either nothing needed moving, or the
 * relocation committed. Returns 0 only when the state could not be established or the move failed (DB null,
 * detection query errored, BEGIN/COMMIT lost a lock race) - so the caller can RETRY rather than leave a
 * .m4b sitting in the stock player's unfiltered music queue. A failed detection is not treated as
 * "already clean" (that was the old bug: it silently returned success and left books in SONG). */
int mdb_migrate_books(void) {
    /* Runs regardless of DISKOS_AUDIOBOOKS: a .m4b left in any music-facing store (SONG, favourites
     * MY_LOVE, or a non-reserved playlist) leaks into the stock player's music/favourites/playlist
     * queues. Sanitising is safe with the feature off too (books just sit hidden in BOOKS). */
    sqlite3 *d = db();
    if (!d) return 0;
    sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS BOOKS (ID INTEGER PRIMARY KEY autoincrement,"
        "PATH TEXT UNIQUE, NAME TEXT, TITLE TEXT, ARTIST TEXT, ALBUM TEXT, GENRE TEXT,"
        "DURATION BIGINT, ADD_TIME INT8);", 0, 0, 0);
    sqlite3_stmt *c;
    int have = 0, detect_ok = 0;
    if (sqlite3_prepare_v2(d,
        "SELECT 1 FROM SONG WHERE lower(PATH) LIKE '%.m4b' "
        "UNION ALL SELECT 1 FROM MY_LOVE WHERE lower(PATH) LIKE '%.m4b' "
        "UNION ALL SELECT 1 FROM CUSTOM_PLAYLIST WHERE lower(PATH) LIKE '%.m4b' AND PLAYLIST_ID<>" XSTR(DISKOS_RSV_LISTID)
        " LIMIT 1;", -1, &c, NULL) == SQLITE_OK) {
        int rc = sqlite3_step(c);
        if (rc == SQLITE_ROW) {
            have = 1;
            detect_ok = 1;
        }
        else if (rc == SQLITE_DONE) {
            have = 0;
            detect_ok = 1;
        }   /* proven empty */
        sqlite3_finalize(c);                                     /* else a step error -> detect_ok stays 0 */
    }
    if (!detect_ok) return 0;   /* couldn't establish the state -> report failure so the caller retries */
    if (!have) return 1;        /* no book left in a music-facing store -> already sanitised */
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) return 0;
    /* OR IGNORE, not OR REPLACE: a book already in BOOKS keeps its metadata (ADD_TIME, any real
     * DURATION) - a re-index of the same path in SONG carries only DURATION=0 + a fresh ADD_TIME. */
    int ok = sqlite3_exec(d,
        "INSERT OR IGNORE INTO BOOKS(PATH,NAME,TITLE,ARTIST,ALBUM,GENRE,DURATION,ADD_TIME) "
        "SELECT PATH,NAME,TITLE,ARTIST,ALBUM,GENRE,DURATION,ADD_TIME FROM SONG WHERE lower(PATH) LIKE '%.m4b';", 0, 0, 0) == SQLITE_OK
      && sqlite3_exec(d, "DELETE FROM SONG WHERE lower(PATH) LIKE '%.m4b';", 0, 0, 0) == SQLITE_OK
      /* keep a record of the favourites / playlist entries that leave with the books (the music queues must not
       * hold a book, but the user's choice is not simply thrown away: DISKOS_BOOK_MOVED keeps what and where) */
      && sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS DISKOS_BOOK_MOVED(KIND TEXT NOT NULL, LIST_ID INTEGER, PATH TEXT NOT NULL, "
                         "TRACK INTEGER, MOVED_AT INTEGER, UNIQUE(KIND, LIST_ID, PATH, TRACK));", 0, 0, 0) == SQLITE_OK
      /* an earlier build keyed favourites with LIST_ID NULL (UNIQUE ignores NULLs): fold those into the 0 key */
      && sqlite3_exec(d, "UPDATE OR IGNORE DISKOS_BOOK_MOVED SET LIST_ID=0 WHERE LIST_ID IS NULL;", 0, 0, 0) == SQLITE_OK
      && sqlite3_exec(d, "DELETE FROM DISKOS_BOOK_MOVED WHERE LIST_ID IS NULL;", 0, 0, 0) == SQLITE_OK
      && sqlite3_exec(d, "INSERT OR IGNORE INTO DISKOS_BOOK_MOVED(KIND,LIST_ID,PATH,TRACK,MOVED_AT) "
                         "SELECT 'favourite',0,PATH,IFNULL(TRACK,0),strftime('%s','now') FROM MY_LOVE WHERE lower(PATH) LIKE '%.m4b';", 0, 0, 0) == SQLITE_OK
      && sqlite3_exec(d, "INSERT OR IGNORE INTO DISKOS_BOOK_MOVED(KIND,LIST_ID,PATH,TRACK,MOVED_AT) "
                         "SELECT 'playlist',PLAYLIST_ID,PATH,IFNULL(TRACK,0),strftime('%s','now') FROM CUSTOM_PLAYLIST "
                         "WHERE lower(PATH) LIKE '%.m4b' AND PLAYLIST_ID<>" XSTR(DISKOS_RSV_LISTID) ";", 0, 0, 0) == SQLITE_OK
      && sqlite3_exec(d, "DELETE FROM MY_LOVE WHERE lower(PATH) LIKE '%.m4b';", 0, 0, 0) == SQLITE_OK
      && sqlite3_exec(d, "DELETE FROM CUSTOM_PLAYLIST WHERE lower(PATH) LIKE '%.m4b' AND PLAYLIST_ID<>" XSTR(DISKOS_RSV_LISTID) ";", 0, 0, 0) == SQLITE_OK;
    if (ok && sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) return 1;
    sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);   /* a failed COMMIT (reader BUSY) must not leave the txn open on the persistent connection */
    return 0;
}

/* Remove one favourite by its MY_LOVE.ID (mdb_favorites love_id): exact, and works for a favourite whose song
 * has left SONG. Direct DB delete - the player re-reads MY_LOVE on demand, so refreshing the list reflects it. */
int mdb_unfavorite(int love_id) {
    sqlite3 *d = db();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "DELETE FROM MY_LOVE WHERE ID=?1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, love_id);
    int rc = sqlite3_step(st);
    int changed = sqlite3_changes(d);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE && changed > 0;   /* true only if a MY_LOVE row was removed */
}

/* ---- custom playlists (PLAYLIST_INFO + CUSTOM_PLAYLIST) ------------------ */
/* The player builds a playlist by copying SONG rows into CUSTOM_PLAYLIST keyed
 * by a PLAYLIST_ID; PLAYLIST_INFO holds the names. We manage both directly. */
#define PL_COLS "PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ADD_TIME,SAMPLE_RATE,BIT_PER_SAMPLE,CHANNELS,BIT_RATE,SONG_MIMETYPE,SONG_PRODUCTION_YEAR,IS_SELECT,ALBUM_ARTIST,ALBUM_ARTIST_CODE"
#define PL_SRC  "PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ADD_TIME,SAMPLE_RATE,BIT_PER_SAMPLE,CHANNELS,BIT_RATE,SONG_MIMETYPE,SONG_PRODUCTION_YEAR,IS_SELECT,ALBUM_ARTIST,ALBUM_ARTIST_CODE"

/* Only rows the playlist does not hold yet. The owner's V2.57 DB has NO UNIQUE(PLAYLIST_ID,PATH,TRACK) index, so OR IGNORE
 * alone would insert duplicates; the callers also GROUP BY (PATH,TRACK) so one insert cannot repeat a source row. ?1 = pid. */
#define PL_NODUP "AND NOT EXISTS (SELECT 1 FROM CUSTOM_PLAYLIST c WHERE c.PLAYLIST_ID=?1 AND c.PATH=S.PATH AND IFNULL(c.TRACK,0)=IFNULL(S.TRACK,0))"
/* M3U comment line naming the CUE/ISO track of the entry that follows it (see mdb_playlist_export / import_m3u_file). */
#define M3U_TRACK_TAG "#DISKOS-TRACK:"

/* Create a new playlist; returns its id (>0) or 0 on failure. */
/* run a one-row, one-column integer query. Sets *ok=1 and returns the value on success; *ok=0 and
 * returns 0 on any failure (prepare error, no row) - callers treat that as a hard error. */
static sqlite3_int64 mdb_scalar_i64(sqlite3 *d, const char *sql, int *ok) {
    sqlite3_stmt *st;
    sqlite3_int64 v = 0;
    *ok = 0;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        v = sqlite3_column_int64(st, 0);
        *ok = 1;
    }
    sqlite3_finalize(st);
    return v;
}

/* Allocate the next monotone export UID (>=1) and advance the persisted counter. The caller must already
 * be inside a transaction (SAVEPOINT or BEGIN), so the read+bump is atomic. Returns 0 on any failure or
 * overflow. A UID handed out here is never reused for the life of the DB.
 *
 * THREADING: the read and the bump are two calls on the shared g_db connection. That is safe only because
 * playlist creation/import is UI-thread-only (mdb_playlist_create from npmenus, mdb_import_step from
 * settings - both LVGL handlers on the one UI thread; the scanner thread never creates playlists). This is
 * not a new constraint: mdb_playlist_create already opens a SAVEPOINT on g_db, and SQLite cannot run two
 * transactions on one connection, so concurrent creation was never supported. Any future off-thread
 * creator must serialise the whole create/allocate transaction, not rely on FULLMUTEX (which serialises
 * single calls, not transactions). */
static long long diskos_next_export_uid(sqlite3 *d) {
    /* Ensure the export tables exist even if db()'s startup DDL lost a busy-timeout race (it ignores its
     * CREATE results). Every UID assignment funnels through here first, so this guarantees a create never
     * fails permanently just because the one-time init DDL was starved. IF NOT EXISTS is a cheap no-op once
     * they exist; it runs inside the caller's write transaction. */
    if (sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS DISKOS_META(K TEXT PRIMARY KEY, V INTEGER NOT NULL);", 0, 0, 0) != SQLITE_OK) return 0;
    if (sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS DISKOS_PL_EXPORT(PID INTEGER PRIMARY KEY, UID INTEGER NOT NULL);", 0, 0, 0) != SQLITE_OK) return 0;
    int ok = 0;
    sqlite3_int64 next = mdb_scalar_i64(d,
        "SELECT COALESCE((SELECT V FROM DISKOS_META WHERE K='pl_export_seq'),1);", &ok);
    if (!ok || next < 1 || next >= 0x7fffffffffffffffLL) return 0;
    char sql[96];
    snprintf(sql, sizeof sql, "INSERT OR REPLACE INTO DISKOS_META(K,V) VALUES('pl_export_seq',%lld);", (long long)next + 1);
    if (sqlite3_exec(d, sql, 0, 0, 0) != SQLITE_OK) return 0;
    return (long long)next;
}
/* Bind pid -> an already-allocated UID (overwriting any stale row a reused pid inherited). Caller in a
 * txn. Returns 1 on success. */
static int diskos_assign_export_uid_val(sqlite3 *d, sqlite3_int64 pid, long long uid) {
    if (uid <= 0) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "INSERT OR REPLACE INTO DISKOS_PL_EXPORT(PID,UID) VALUES(?,?);", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_int64(st, 2, (sqlite3_int64)uid);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE;
}
/* Allocate a fresh UID and bind it to pid. Caller in a txn. Returns 1 on success. */
static int diskos_assign_export_uid(sqlite3 *d, sqlite3_int64 pid) {
    return diskos_assign_export_uid_val(d, pid, diskos_next_export_uid(d));
}

/* ---- stock playlist registry (CUSTOM_PLAYLIST_INDEX) ------------------------------------------------------
 * Stock V2.57 names its playlists in CUSTOM_PLAYLIST_INDEX(LIST_ID, LIST_NAME), keyed by the same PLAYLIST_ID as
 * the shared CUSTOM_PLAYLIST membership; diskOS names them in PLAYLIST_INFO(ID, NAME). Device-checked 2026-09-27:
 * the player's migration filled the index with placeholders "custom list <id>" for the playlists that existed then,
 * and diskOS playlists made later were missing from it - so stock showed placeholder names and lost two lists.
 * diskOS now keeps the two in step (same id in both): its create/rename/delete write both, and
 * mdb_playlist_sync_registry adopts stock-only playlists and fills the index's gaps and placeholders. Hidden diskOS
 * playlists (a leading 0x01 in the name, e.g. the book scope) and the reserved slot (LIST_ID < 0) never cross over.
 * Firmware without the index (no table) is left alone. */
static int stock_index_present(sqlite3 *d) {
    int ok;
    sqlite3_int64 n = mdb_scalar_i64(d,
        "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='CUSTOM_PLAYLIST_INDEX' COLLATE NOCASE;", &ok);
    return ok && n > 0;
}
static int hidden_playlist_name(const char *name) {
    return name && name[0] == 0x01;
}
/* set the stock index name for `pid` (insert its row when missing). 1 = done or nothing to do. */
static int stock_index_put(sqlite3 *d, sqlite3_int64 pid, const char *name) {
    if (pid <= 0 || hidden_playlist_name(name) || !stock_index_present(d)) return 1;
    /* update-then-insert, not ON CONFLICT: only V2.57's schema (LIST_ID UNIQUE) is confirmed */
    sqlite3_stmt *st;
    int ok = 0, changed = 0;
    if (sqlite3_prepare_v2(d, "UPDATE CUSTOM_PLAYLIST_INDEX SET LIST_NAME=?2 WHERE LIST_ID=?1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, pid);
        sqlite3_bind_text(st, 2, name ? name : "", -1, SQLITE_STATIC);
        ok = sqlite3_step(st) == SQLITE_DONE;
        changed = sqlite3_changes(d);
        sqlite3_finalize(st);
    }
    if (ok && changed == 0) {
        ok = 0;
        if (sqlite3_prepare_v2(d, "INSERT INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME) VALUES (?1,?2);", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, pid);
            sqlite3_bind_text(st, 2, name ? name : "", -1, SQLITE_STATIC);
            ok = sqlite3_step(st) == SQLITE_DONE;
            sqlite3_finalize(st);
        }
    }
    /* now in both registries: remember it, so a later stock-side deletion is followed, not undone (sync step -1) */
    if (ok) {
        char q[200];
        snprintf(q, sizeof q, "INSERT OR REPLACE INTO DISKOS_PL_SYNCED(PID, MEMBERS) VALUES(%lld, "
                              "(SELECT COUNT(*) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=%lld));", (long long)pid, (long long)pid);
        ok = sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS DISKOS_PL_SYNCED(PID INTEGER PRIMARY KEY, MEMBERS INTEGER NOT NULL DEFAULT 0);",
                          0, 0, 0) == SQLITE_OK;
        if (ok) sqlite3_exec(d, "ALTER TABLE DISKOS_PL_SYNCED ADD COLUMN MEMBERS INTEGER NOT NULL DEFAULT 0;", 0, 0, 0);
        ok = ok && sqlite3_exec(d, q, 0, 0, 0) == SQLITE_OK;
    }
    return ok;
}
static int stock_index_drop(sqlite3 *d, sqlite3_int64 pid) {
    if (pid <= 0 || !stock_index_present(d)) return 1;
    sqlite3_stmt *st;
    int ok = 0;
    if (sqlite3_prepare_v2(d, "DELETE FROM CUSTOM_PLAYLIST_INDEX WHERE LIST_ID=?1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, pid);
        ok = sqlite3_step(st) == SQLITE_DONE;
        sqlite3_finalize(st);
    }
    return ok;
}
/* Reconcile the two registries (idempotent; a no-op once they agree). Atomic: all of it or none. Returns 2 when the
 * stock index exists and now agrees, 1 when there is no stock index (nothing to do yet), 0 on failure. */
int mdb_playlist_sync_registry(void) {
    sqlite3 *d = db();
    if (!d) return 0;
    if (!stock_index_present(d)) return 1;
    sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS PLAYLIST_INFO (ID INTEGER PRIMARY KEY AUTOINCREMENT, NAME TEXT, ADD_TIME INT8);", 0, 0, 0);
    int owns_txn = sqlite3_get_autocommit(d);
    if (sqlite3_exec(d, "SAVEPOINT plsync;", 0, 0, 0) != SQLITE_OK) return 0;
    int ok = 1;
    /* -1. follow a deletion made on the stock side. DISKOS_PL_SYNCED remembers which playlists have been in both
     *     registries and how many songs each had then. Stock's own delete removes a playlist's index row AND its
     *     songs; a rebuilt or partly filled index loses rows but never songs. So a remembered playlist that HAD songs
     *     and has now lost both its stock row and every song was deleted in stock's UI: drop diskOS's (now empty)
     *     row so the sync below doesn't resurrect it. An empty playlist missing from the index carries no such
     *     evidence and is simply re-added (nothing is lost either way); songs are never touched here. */
    if (sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS DISKOS_PL_SYNCED(PID INTEGER PRIMARY KEY, MEMBERS INTEGER NOT NULL DEFAULT 0);",
                    0, 0, 0) != SQLITE_OK) ok = 0;
    sqlite3_exec(d, "ALTER TABLE DISKOS_PL_SYNCED ADD COLUMN MEMBERS INTEGER NOT NULL DEFAULT 0;", 0, 0, 0);   /* an earlier build's table */
    const char *gone = "FROM DISKOS_PL_SYNCED y WHERE y.MEMBERS>0 "
        "AND NOT EXISTS (SELECT 1 FROM CUSTOM_PLAYLIST_INDEX i WHERE i.LIST_ID=y.PID) "
        "AND NOT EXISTS (SELECT 1 FROM CUSTOM_PLAYLIST m WHERE m.PLAYLIST_ID=y.PID)";
    char q[600];
    snprintf(q, sizeof q, "DELETE FROM PLAYLIST_INFO WHERE ID IN (SELECT PID %s);", gone);
    if (ok && sqlite3_exec(d, q, 0, 0, 0) != SQLITE_OK) ok = 0;
    snprintf(q, sizeof q, "DELETE FROM DISKOS_PL_SYNCED WHERE PID IN (SELECT PID %s);", gone);
    if (ok && sqlite3_exec(d, q, 0, 0, 0) != SQLITE_OK) ok = 0;
    /* 0. every playlist that has members gets a stock row (the diskOS name, else stock's own placeholder form). This is
     *    the player's own first-start migration done in full: if diskOS writes into a fresh, still-empty index before
     *    the player migrates, the player may treat it as migrated and skip - so nothing may depend on it doing so. */
    if (sqlite3_exec(d,
        "INSERT INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME) "
        "SELECT m.PLAYLIST_ID, IFNULL((SELECT NAME FROM PLAYLIST_INFO p WHERE p.ID=m.PLAYLIST_ID AND substr(p.NAME,1,1)<>char(1)), "
        "'custom list '||m.PLAYLIST_ID) FROM (SELECT DISTINCT PLAYLIST_ID FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID>0) m "
        "WHERE NOT EXISTS (SELECT 1 FROM CUSTOM_PLAYLIST_INDEX i WHERE i.LIST_ID=m.PLAYLIST_ID) "
        "AND NOT EXISTS (SELECT 1 FROM PLAYLIST_INFO p WHERE p.ID=m.PLAYLIST_ID AND substr(p.NAME,1,1)=char(1));", 0, 0, 0) != SQLITE_OK) ok = 0;
    /* 1. adopt stock-only playlists under their stock id + name, each with its own export identity */
    sqlite3_stmt *sel = NULL;
    if (sqlite3_prepare_v2(d, "SELECT LIST_ID, IFNULL(LIST_NAME,'') FROM CUSTOM_PLAYLIST_INDEX i WHERE LIST_ID>0 "
                             "AND NOT EXISTS (SELECT 1 FROM PLAYLIST_INFO p WHERE p.ID=i.LIST_ID) ORDER BY LIST_ID;",
                          -1, &sel, NULL) != SQLITE_OK) ok = 0;
    int rc = ok ? SQLITE_DONE : SQLITE_ERROR;
    while (ok && (rc = sqlite3_step(sel)) == SQLITE_ROW) {
        sqlite3_int64 id = sqlite3_column_int64(sel, 0);
        char nm[MDB_STR];
        snprintf(nm, sizeof nm, "%s", colt(sel, 1));
        text_utf8_trim(nm);
        trim(nm);
        if (!nm[0] || hidden_playlist_name(nm)) snprintf(nm, sizeof nm, "custom list %lld", (long long)id);
        sqlite3_stmt *ins;
        if (sqlite3_prepare_v2(d, "INSERT INTO PLAYLIST_INFO (ID,NAME,ADD_TIME) VALUES (?1,?2,strftime('%s','now'));",
                              -1, &ins, NULL) != SQLITE_OK) {
            ok = 0;
            break;
        }
        sqlite3_bind_int64(ins, 1, id);
        sqlite3_bind_text(ins, 2, nm, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(ins) != SQLITE_DONE) ok = 0;
        sqlite3_finalize(ins);
        if (ok && !diskos_assign_export_uid(d, id)) ok = 0;
    }
    if (ok && rc != SQLITE_DONE) ok = 0;   /* a read that failed part-way must not commit a partial adoption */
    if (sel) sqlite3_finalize(sel);
    /* 2. give stock every visible diskOS playlist it is missing, and 3. replace stock's migration placeholders
     *    ("custom list <id>") with the diskOS name. A name someone set on the stock side is left as it is. */
    if (ok && sqlite3_exec(d,
        "INSERT INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME) "   /* M3U_PATH not named: only V2.57's index is confirmed */
        "SELECT ID, NAME FROM PLAYLIST_INFO p WHERE ID>0 AND substr(NAME,1,1)<>char(1) "
        "AND NOT EXISTS (SELECT 1 FROM CUSTOM_PLAYLIST_INDEX i WHERE i.LIST_ID=p.ID);", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok && sqlite3_exec(d,
        "UPDATE CUSTOM_PLAYLIST_INDEX SET LIST_NAME=(SELECT NAME FROM PLAYLIST_INFO p WHERE p.ID=LIST_ID) "
        "WHERE LIST_ID>0 AND LIST_NAME='custom list '||LIST_ID AND EXISTS (SELECT 1 FROM PLAYLIST_INFO p "
        "WHERE p.ID=LIST_ID AND p.NAME<>LIST_NAME AND substr(p.NAME,1,1)<>char(1));", 0, 0, 0) != SQLITE_OK) ok = 0;
    /* 4. remember every playlist now in both registries (step -1's evidence for a later stock-side deletion) */
    if (ok && sqlite3_exec(d, "INSERT OR REPLACE INTO DISKOS_PL_SYNCED(PID, MEMBERS) SELECT p.ID, "
                             "(SELECT COUNT(*) FROM CUSTOM_PLAYLIST m WHERE m.PLAYLIST_ID=p.ID) FROM PLAYLIST_INFO p "
                             "WHERE p.ID>0 AND EXISTS (SELECT 1 FROM CUSTOM_PLAYLIST_INDEX i WHERE i.LIST_ID=p.ID) "
                             /* only what changed: writing the same rows again made every playlist listing wait for the flash */
                             "AND NOT EXISTS (SELECT 1 FROM DISKOS_PL_SYNCED y WHERE y.PID=p.ID AND y.MEMBERS="
                             "(SELECT COUNT(*) FROM CUSTOM_PLAYLIST m WHERE m.PLAYLIST_ID=p.ID));", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok && sqlite3_exec(d, "RELEASE plsync;", 0, 0, 0) == SQLITE_OK) return 2;
    sqlite3_exec(d, "ROLLBACK TO plsync;", 0, 0, 0);
    sqlite3_exec(d, "RELEASE plsync;", 0, 0, 0);
    if (owns_txn && !sqlite3_get_autocommit(d)) sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}

long mdb_playlist_create(const char *name) {
    sqlite3 *d = db();
    if (!d) return 0;
    /* Store the CANONICAL (trimmed) name - the same form mdb_playlists shows and export writes. Leading/
     * trailing whitespace in the raw name would otherwise let a display "Rock" (from stored " Rock") miss
     * playlist_id_by_name("Rock") and create a duplicate on re-import. Trim at the source so stored,
     * displayed, exported and idempotency-checked names all agree. */
    char nm[MDB_STR];
    snprintf(nm, sizeof nm, "%s", name ? name : "");
    trim(nm);
    name = nm;
    sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS PLAYLIST_INFO "
                    "(ID INTEGER PRIMARY KEY AUTOINCREMENT, NAME TEXT, ADD_TIME INT8);", 0, 0, 0);
    /* CUSTOM_PLAYLIST (the membership table) is SHARED with the stock player, keyed by PLAYLIST_ID.
     * PLAYLIST_INFO's AUTOINCREMENT hands back low ids (1,2,3...) that can collide with a STOCK
     * playlist's id. The old code DELETED those "orphan" rows - which ERASED the stock playlist's
     * membership (data loss; reproduced by the 2026-09-05 firmware audit: new diskOS id=1 wiped stock
     * id 1's members). Instead we place the new playlist ABOVE every id known to any playlist table
     * (shared membership, the stock index if present, and our own rows), so it can never touch another
     * playlist's rows and always starts empty. Done atomically in a SAVEPOINT; fail closed (roll back
     * and return 0) on any sql error so we never report a colliding/misplaced playlist as created. */
    /* Did this call open the outermost transaction? (autocommit on = yes; off = we are nested inside a
     * caller's BEGIN, e.g. import_m3u_file). Determines cleanup: if we own it, a failed RELEASE must be
     * force-closed with a plain ROLLBACK, or the shared connection is left stuck IN a transaction and every
     * later BEGIN/SAVEPOINT (book playback, import) fails. If we are nested, we only unwind our savepoint
     * and leave the outer transaction for its owner. */
    int owns_txn = sqlite3_get_autocommit(d);
    if (sqlite3_exec(d, "SAVEPOINT plcreate;", 0, 0, 0) != SQLITE_OK) return 0;
    sqlite3_stmt *st;
    sqlite3_int64 id = 0;
    int ok = 1;

    if (sqlite3_prepare_v2(d, "INSERT INTO PLAYLIST_INFO (NAME,ADD_TIME) VALUES (?, strftime('%s','now'));",
                          -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_bind_text(st, 1, name ? name : "", -1, SQLITE_STATIC) != SQLITE_OK) ok = 0;
        else if (sqlite3_step(st) != SQLITE_DONE) ok = 0;
        sqlite3_finalize(st);
    } else ok = 0;

    if (ok) {
        id = sqlite3_last_insert_rowid(d);
        int q;
        sqlite3_int64 hi = mdb_scalar_i64(d, "SELECT COALESCE(MAX(PLAYLIST_ID),0) FROM CUSTOM_PLAYLIST;", &q);
        if (!q) ok = 0;
        if (ok) {
            /* other diskOS playlists (EXCLUDE the row we just inserted, else id<=hi is always true and we
             * renumber every time). AUTOINCREMENT already keeps our own ids distinct, but we UPDATE ids
             * upward without advancing the sequence, so a later low id must still clear existing rows. */
            char qs[96];
            snprintf(qs, sizeof qs, "SELECT COALESCE(MAX(ID),0) FROM PLAYLIST_INFO WHERE ID<>%lld;", (long long)id);
            sqlite3_int64 v = mdb_scalar_i64(d, qs, &q);
            if (!q) ok = 0;
            else if (v > hi) hi = v;
        }
        if (ok) {
            /* The stock playlist index. Empty stock playlists have NO membership rows, so only this
             * table reveals their ids. If we cannot READ an index that exists, we cannot establish
             * collision safety -> fail closed. A genuinely-absent table is safe to skip. */
            int has;
            sqlite3_int64 t = mdb_scalar_i64(d,
                "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='CUSTOM_PLAYLIST_INDEX' COLLATE NOCASE;", &has);
            if (!has) ok = 0;
            else if (t > 0) {
                int q2;
                sqlite3_int64 v = mdb_scalar_i64(d, "SELECT COALESCE(MAX(LIST_ID),0) FROM CUSTOM_PLAYLIST_INDEX;", &q2);
                if (!q2) ok = 0;
                else if (v > hi) hi = v;
            }
        }
        if (ok && id <= hi) {
            if (hi >= 0x7fffffffffffffffLL) ok = 0;   /* overflow guard */
            else {
                sqlite3_int64 safe = hi + 1;
                if (sqlite3_prepare_v2(d, "UPDATE PLAYLIST_INFO SET ID=? WHERE ID=?;", -1, &st, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(st, 1, safe);
                    sqlite3_bind_int64(st, 2, id);
                    if (sqlite3_step(st) != SQLITE_DONE || sqlite3_changes(d) != 1) ok = 0;
                    sqlite3_finalize(st);
                } else ok = 0;
                if (ok) id = safe;
            }
        }
        if (ok && id > 0x7fffffffLL) ok = 0;   /* the API returns long (32-bit here); refuse to narrow wrongly */
        /* bind this (possibly pid-reused) playlist to a FRESH monotone export UID, overwriting any stale
         * DISKOS_PL_EXPORT row a recycled pid inherited. Inside the savepoint, so it is atomic with the
         * create; fail closed so every diskOS playlist has a reuse-proof export identity. */
        if (ok && !diskos_assign_export_uid(d, id)) ok = 0;
        if (ok && !stock_index_put(d, id, name)) ok = 0;   /* stock sees it under the same id + name */
    }

    /* commit only if RELEASE actually succeeds (a busy DB can fail it, leaving the txn open) */
    if (ok && sqlite3_exec(d, "RELEASE plcreate;", 0, 0, 0) == SQLITE_OK) return (long)id;
    sqlite3_exec(d, "ROLLBACK TO plcreate;", 0, 0, 0);
    sqlite3_exec(d, "RELEASE plcreate;", 0, 0, 0);
    /* ROLLBACK TO does not end the transaction, and the RELEASE above can also fail under a reader lock. If
     * we opened the outer transaction, force it closed so the shared connection isn't left mid-transaction
     * (which would break every later BEGIN/SAVEPOINT). If we're nested, leave the outer txn to its owner. */
    if (owns_txn && !sqlite3_get_autocommit(d)) sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}
/* Copy a song (by path, from the SONG table) into a playlist. 1 on success. */
/* Add one SONG-resident path to a custom playlist. Returns 1 if a row was actually inserted,
 * 0 otherwise. `hard_err` (optional) distinguishes a real DB failure (prepare/step error) from a
 * benign 0-row result (path not in SONG, or already a member): *hard_err is set to 1 only on a real
 * failure, so an importer can tell "nothing to add" from "the DB write failed mid-import". */
/* The rows of one file are looked for between these two IDs only (inclusive): SONG has no index on PATH, so without it every
 * lookup reads the whole table. */
typedef struct {
    int lo, hi;
} id_span_t;
static const id_span_t ANY_ID = { 0, INT_MAX };
static int playlist_add_song_in(long pid, const char *path, id_span_t in, int *hard_err) {
    if (hard_err) *hard_err = 0;
    if (pid <= 0 || !path || !path[0]) return 0;
    sqlite3 *d = db();
    if (!d) {
        if (hard_err) *hard_err = 1;
        return 0;
    }
    sqlite3_stmt *st;
    const char *sql = "INSERT OR IGNORE INTO CUSTOM_PLAYLIST (" PL_COLS ") "
                      "SELECT ?1," PL_SRC " FROM SONG S WHERE S.PATH=?2 AND S.ID BETWEEN ?3 AND ?4 " PL_NODUP " GROUP BY S.PATH,IFNULL(S.TRACK,0) ORDER BY MIN(S.ID);";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) {
        if (hard_err) *hard_err = 1;
        return 0;
    }
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_text(st, 2, path, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, in.lo);
    sqlite3_bind_int(st, 4, in.hi);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        if (hard_err) *hard_err = 1;
        return 0;
    }
    /* OR IGNORE + SELECT-from-SONG can succeed (DONE) yet insert 0 rows (path not in
     * SONG, or already present) - report a real add only when a row changed. */
    return (sqlite3_changes(d) > 0) ? 1 : 0;
}
int mdb_playlist_add_song_ex(long pid, const char *path, int *hard_err) {
    return playlist_add_song_in(pid, path, ANY_ID, hard_err);
}
int mdb_playlist_add_song(long pid, const char *path) {
    return mdb_playlist_add_song_ex(pid, path, NULL);
}
/* CUE / SACD-ISO sub-tracks share one PATH, so a path alone names the whole file. A playlist row's identity is
 * (PATH, TRACK) - the stock UNIQUE(PLAYLIST_ID,PATH,TRACK) - and the copied IS_CUE/IS_ISO/OFFSET make the player start
 * that track. The functions below name one sub-track exactly. */
/* Identity of the SONG row playing now: `pos_id` is the a2 pos_id (a LIST_SONG_0.ID) and `title` the player's current title.
 * The queue row must match both the path and the title. Returns 1 and fills track/cue/iso
 * only when that queue row is a CUE or ISO sub-track of `path`; 0 for a plain file or anything not established. */
static int song_subtrack_core(const char *path, int pos_id, const char *title, int need_title, int *track, int *is_cue, int *is_iso) {
    if (!path || !path[0] || pos_id <= 0) return 0;
    if (need_title && (!title || !title[0])) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    int r = 0;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(TRACK,0),IFNULL(IS_CUE,0),IFNULL(IS_ISO,0) FROM LIST_SONG_0 WHERE ID=?1 AND PATH=?2 "
                          "AND (?4=0 OR TITLE=?3 OR NAME=?3);",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, pos_id);
    sqlite3_bind_text(st, 2, path, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, title ? title : "", -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 4, need_title ? 1 : 0);
    if (sqlite3_step(st) == SQLITE_ROW && (sqlite3_column_int(st, 1) || sqlite3_column_int(st, 2))) {
        if (track) *track = sqlite3_column_int(st, 0);
        if (is_cue) *is_cue = sqlite3_column_int(st, 1) != 0;
        if (is_iso) *is_iso = sqlite3_column_int(st, 2) != 0;
        r = 1;
    }
    sqlite3_finalize(st);
    return r;
}
/* Path + queue row only (for display, e.g. Song Info). */
int mdb_song_subtrack(const char *path, int pos_id, int *track, int *is_cue, int *is_iso) {
    return song_subtrack_core(path, pos_id, NULL, 0, track, is_cue, is_iso);
}
/* For an ADD: the queue row must match the path AND the player's current title (else the track changed under us). */
int mdb_song_subtrack_verified(const char *path, int pos_id, const char *title, int *track, int *is_cue, int *is_iso) {
    return song_subtrack_core(path, pos_id, title, 1, track, is_cue, is_iso);
}
/* 1 if `path` holds more than one DISTINCT (track, cue, iso) identity (a CUE / ISO file; repeated rows of one identity do not count): a path alone then does not name one track. */
int mdb_song_multi(const char *path) {
    if (!path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    int r = 0;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(DISTINCT IFNULL(TRACK,0)||'/'||IFNULL(IS_CUE,0)||'/'||IFNULL(IS_ISO,0)) FROM SONG WHERE PATH=?1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
    if (sqlite3_step(st) == SQLITE_ROW) r = sqlite3_column_int(st, 0) > 1;
    sqlite3_finalize(st);
    return r;
}
/* Add exactly the (path, track) sub-track (a CUE or ISO row) to a playlist. Returns 1 if a row was inserted; *hard_err as
 * in mdb_playlist_add_song_ex. */
static int playlist_add_subtrack_in(long pid, const char *path, int track, id_span_t in, int *hard_err) {
    if (hard_err) *hard_err = 0;
    if (pid <= 0 || !path || !path[0]) return 0;
    sqlite3 *d = db();
    if (!d) {
        if (hard_err) *hard_err = 1;
        return 0;
    }
    sqlite3_stmt *st;
    const char *sql = "INSERT OR IGNORE INTO CUSTOM_PLAYLIST (" PL_COLS ") "
                      "SELECT ?1," PL_SRC " FROM SONG S WHERE S.PATH=?2 AND S.ID BETWEEN ?4 AND ?5 AND IFNULL(S.TRACK,0)=?3 "
                      "AND (IFNULL(S.IS_CUE,0)<>0 OR IFNULL(S.IS_ISO,0)<>0) " PL_NODUP " ORDER BY S.ID LIMIT 1;";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) {
        if (hard_err) *hard_err = 1;
        return 0;
    }
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_text(st, 2, path, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, track);
    sqlite3_bind_int(st, 4, in.lo);
    sqlite3_bind_int(st, 5, in.hi);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        if (hard_err) *hard_err = 1;
        return 0;
    }
    return (sqlite3_changes(d) > 0) ? 1 : 0;
}
int mdb_playlist_add_subtrack(long pid, const char *path, int track, int *hard_err) {
    return playlist_add_subtrack_in(pid, path, track, ANY_ID, hard_err);
}
/* 1 if the playlist already holds that exact sub-track. */
int mdb_playlist_has_subtrack(long pid, const char *path, int track) {
    if (pid <= 0 || !path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT 1 FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=? AND PATH=? AND IFNULL(TRACK,0)=? LIMIT 1;",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_text(st, 2, path, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, track);
    int yes = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return yes;
}
/* ---- single-book playback scope --------------------------------------------------------------------
 * A reserved, hidden custom playlist that holds only the currently-playing audiobook. Playing it
 * (list_type 5) isolates the book: the player's queue is the one file, so next/prev/end can't wander
 * into music. The name carries a leading 0x01 so it can't collide with a user playlist and is filtered
 * out of the Playlists view. */
#define BOOK_SCOPE_NAME "\x01""diskos-book"
static long book_scope_pid(void) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    long pid = 0;
    if (sqlite3_prepare_v2(d, "SELECT ID FROM PLAYLIST_INFO WHERE NAME=? LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, BOOK_SCOPE_NAME, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) pid = (long)sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    if (pid <= 0) pid = mdb_playlist_create(BOOK_SCOPE_NAME);
    return pid;
}
/* Point the reserved book-scope playlist at exactly `path`, returning its id (0 on failure). */
long mdb_book_scope_set(const char *path) {
    if (!path || !path[0]) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    long pid = book_scope_pid();
    if (pid <= 0) return 0;
    sqlite3_stmt *st;   /* clear the previous member, then add this book (copied from its SONG row) */
    if (sqlite3_prepare_v2(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, pid);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    if (!mdb_playlist_add_song(pid, path)) return 0;
    return pid;
}

/* Bulk-add every SONG in a group (all songs of an ALBUM/ARTIST/GENRE) to a custom playlist.
 * `col` must be one of the whitelisted column names (it is interpolated into SQL, so it can never be
 * user text). Skips duplicates (INSERT OR IGNORE against UNIQUE(PLAYLIST_ID,PATH,TRACK)). Returns the
 * number of rows actually added. */
/* every distinct file of an ALBUM/ARTIST/GENRE (col, whitelisted) equal to val, in album + track order. */
/* An Artists-view key's songs, as the view shows them: under "Album Artist" the album artist, otherwise every credited
 * artist ("A feat. B" belongs to both) - not a plain ARTIST= match, which missed both. Album + track order. */
static int artist_ids_cmp(const void *a, const void *b) {
    const mdb_row_t *x = *(const mdb_row_t *const *)a, *y = *(const mdb_row_t *const *)b;
    int c = strcasecmp(x->album, y->album);
    if (c) return c;
    return x->track != y->track ? x->track - y->track : x->id - y->id;
}
static int artist_ids(const char *artist, int **ids_out) {
    mdb_load_wait();
    *ids_out = NULL;
    if (g_n <= 0) return 0;
    const mdb_row_t **v = malloc((size_t)g_n * sizeof *v);
    if (!v) return 0;
    int n = mdb_artist_songs(artist, v, g_n);
    if (n > 1) qsort(v, (size_t)n, sizeof *v, artist_ids_cmp);
    int *ids = n > 0 ? malloc((size_t)n * sizeof *ids) : NULL;
    if (!ids) {
        free(v);
        return 0;
    }
    for (int i = 0; i < n; i++) ids[i] = v[i]->id;
    free(v);
    *ids_out = ids;
    return n;
}
int mdb_group_paths(const char *col, const char *val, void (*cb)(void *ud, const char *path), void *ud) {
    if (!col || !val || !val[0] || !cb) return 0;
    if (strcmp(col, "ALBUM") && strcmp(col, "ARTIST") && strcmp(col, "GENRE")) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    int *shown = NULL, nshown = !strcmp(col, "ALBUM") ? album_shown_ids(val, &shown) : 0;
    if (!strcmp(col, "ARTIST") || nshown > 0) {                   /* the artist, or an album without its hidden copies, as listed */
        int *ids = shown;
        int k = nshown > 0 ? nshown : artist_ids(val, &ids), n = 0;
        sqlite3_stmt *st;
        if (k > 0 && sqlite3_prepare_v2(d, "SELECT PATH FROM SONG WHERE ID=?1;", -1, &st, NULL) == SQLITE_OK) {
            char last[600] = "";
            for (int i = 0; i < k; i++) {
                sqlite3_bind_int(st, 1, ids[i]);
                if (sqlite3_step(st) == SQLITE_ROW) {
                    const char *p = (const char *)sqlite3_column_text(st, 0);
                    if (p && p[0] && strcmp(p, last)) {
                        cb(ud, p);
                        n++;
                        snprintf(last, sizeof last, "%s", p);
                    }   /* a CUE file once */
                }
                sqlite3_reset(st);
            }
            sqlite3_finalize(st);
        }
        free(ids);
        return n;
    }
    char sql[300];
    snprintf(sql, sizeof sql, "SELECT PATH FROM SONG WHERE %s=?1 GROUP BY PATH ORDER BY MIN(ALBUM), MIN(IFNULL(TRACK,0)), PATH;", col);
    sqlite3_stmt *st;
    int n = 0;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, val, -1, SQLITE_TRANSIENT);
    while (sqlite3_step(st) == SQLITE_ROW) {
        const char *p = (const char *)sqlite3_column_text(st, 0);
        if (p && p[0]) {
            cb(ud, p);
            n++;
        }
    }
    sqlite3_finalize(st);
    return n;
}
int mdb_playlist_add_group(long pid, const char *col, const char *val) {
    if (pid <= 0 || !col || !val || !val[0]) return 0;
    if (strcmp(col, "ALBUM") && strcmp(col, "ARTIST") && strcmp(col, "GENRE")) return 0;   /* whitelist */
    int *shown = NULL, nshown = !strcmp(col, "ALBUM") ? album_shown_ids(val, &shown) : 0;
    if (!strcmp(col, "ARTIST") || nshown > 0) {                   /* the artist, or an album without its hidden copies, as listed */
        int *ids = shown;
        int k = nshown > 0 ? nshown : artist_ids(val, &ids);
        int r = k > 0 ? mdb_playlist_add_ids(pid, ids, k) : 0;
        free(ids);
        return r < 0 ? 0 : r;
    }
    sqlite3 *d = db();
    if (!d) return 0;
    char sql[1600];
    snprintf(sql, sizeof sql,
             "INSERT OR IGNORE INTO CUSTOM_PLAYLIST (" PL_COLS ") SELECT ?1," PL_SRC " FROM SONG S WHERE S.%s=?2 " PL_NODUP
             " GROUP BY S.PATH,IFNULL(S.TRACK,0) ORDER BY MIN(S.ID);", col);
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_text(st, 2, val, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE) ? sqlite3_changes(d) : 0;
}
/* Add exactly these SONG rows (by SONG.ID: the songs a list shows, so any grouping - artist credits, album artist, a CUE
 * track - is preserved as displayed). Rows already held, and repeats, are skipped. Returns the number added, or -1 if the
 * write failed (nothing is then added: one savepoint). */
int mdb_playlist_add_ids(long pid, const int *ids, int n) {
    if (pid <= 0 || !ids || n <= 0) return 0;
    sqlite3 *d = db();
    if (!d) return -1;
    sqlite3_stmt *st;
    int owns = sqlite3_get_autocommit(d);
    if (sqlite3_exec(d, "SAVEPOINT pladdids;", 0, 0, 0) != SQLITE_OK) return -1;
    if (sqlite3_prepare_v2(d, "INSERT OR IGNORE INTO CUSTOM_PLAYLIST (" PL_COLS ") SELECT ?1," PL_SRC " FROM SONG S WHERE S.ID=?2 " PL_NODUP ";",
                          -1, &st, NULL) != SQLITE_OK) {
        sqlite3_exec(d, "ROLLBACK TO pladdids;", 0, 0, 0);
        sqlite3_exec(d, "RELEASE pladdids;", 0, 0, 0);
        return -1;
    }
    int added = 0, ok = 1;
    for (int i = 0; i < n && ok; i++) {
        sqlite3_reset(st);
        sqlite3_bind_int64(st, 1, pid);
        sqlite3_bind_int(st, 2, ids[i]);
        if (sqlite3_step(st) != SQLITE_DONE) ok = 0;
        else if (sqlite3_changes(d) > 0) added++;
    }
    sqlite3_finalize(st);
    if (ok && sqlite3_exec(d, "RELEASE pladdids;", 0, 0, 0) == SQLITE_OK) return added;
    sqlite3_exec(d, "ROLLBACK TO pladdids;", 0, 0, 0);
    sqlite3_exec(d, "RELEASE pladdids;", 0, 0, 0);
    if (owns && !sqlite3_get_autocommit(d)) sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return -1;
}
/* 1 if the playlist already contains this song path. */
int mdb_playlist_has_song(long pid, const char *path) {
    if (pid <= 0 || !path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT 1 FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=? AND PATH=? LIMIT 1;",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_text(st, 2, path, -1, SQLITE_STATIC);
    int yes = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return yes;
}
/* Remove the song at 1-based ORDINAL position from a custom playlist. The ordinal matches
 * mdb_playlist_songs()'s display order (ORDER BY ID - the playlist's own order), so the UI can remove by row
 * index; the row is deleted by its ID. Returns 1 if a row was deleted. */
int mdb_playlist_remove_at(long pid, int position) {
    if (pid <= 0 || position <= 0) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    sqlite3_stmt *st;
    const char *sql =
        "DELETE FROM CUSTOM_PLAYLIST WHERE ID = ("
        "SELECT ID FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?1 ORDER BY ID LIMIT 1 OFFSET ?2);";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_int(st, 2, position-1);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE && sqlite3_changes(d) > 0) ? 1 : 0;
}
/* Sanitise a playlist name into a safe filename base (keep alnum/space/-/_; others -> _). */
static void pl_sanitize(const char *name, char *out, int cap) {
    int j = 0;
    for (const char *s = (name && name[0]) ? name : "playlist"; *s && j < cap - 1; s++) {
        char c = *s;
        out[j++] = ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == ' ' || c == '-' || c == '_') ? c : '_';
    }
    out[j] = 0;
    if (!out[0]) {
        out[0] = 'p';
        out[1] = 0;
    }
}
/* Export a custom playlist to /tmp/sdcard/<name>-<uid>.m3u (an M3U the stock player + others can read).
 * Uses the SD-write ownership guard so it never races a USB-Storage export. Returns 1 on success.
 * `outname` (<=cap) receives the file name actually written (for the toast).
 *
 * The filename identity is "<name>-<uid>", where uid is a monotone counter value bound to the playlist at
 * creation (DISKOS_PL_EXPORT). Names alone collide two ways a name-based file would not survive - distinct
 * names sanitise to the same base ("Rock/Pop" and "Rock:Pop" -> "Rock_Pop"), and distinct bases alias on a
 * case-insensitive FAT/exFAT card ("Rock" vs "rock"). The pid is not reuse-proof (the allocator recycles
 * it after a delete) and ADD_TIME is not either (two creations can share a whole second). The uid counter
 * only ever increases and is persisted, and a recycled pid is rebound to a fresh uid at create, so two
 * different playlists (any lifetime) never share a uid -> never target the same file. */
/* Is `path` an existing diskOS export of the playlist called `name`? (starts with #EXTM3U and carries our
 * #PLAYLIST:<name> directive). Only such a file is safe to overwrite on re-export; anything else - a user's
 * own .m3u, or a stale export of a different playlist - must be preserved. */
static int pl_export_is_ours(const char *path, const char *name) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;   /* unreadable -> treat as not-ours, don't clobber */
    char line[256];
    int ok = 0, i = 0;
    while (i < 8 && fgets(line, sizeof line, f)) {
        if (i == 0 && strncmp(line, "#EXTM3U", 7) != 0) break;   /* not an extended-M3U -> not ours */
        if (strncmp(line, "#PLAYLIST:", 10) == 0) {
            char *v = line + 10;
            size_t L = strlen(v);
            while (L && (v[L-1] == '\n' || v[L-1] == '\r')) v[--L] = 0;
            if (name && strcmp(v, name) == 0) ok = 1;            /* same playlist name -> our prior export */
            break;
        }
        i++;
    }
    fclose(f);
    return ok;
}

static int mdb_playlist_export_leased(long pid, const char *name, char *outname, int cap) {
    if (pid <= 0) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    char safe[96];
    pl_sanitize(name, safe, sizeof safe);
    /* fetch this playlist's export uid; lazily assign one (in its own txn) for a playlist created before
     * this feature existed. If neither read nor assign yields a uid, REFUSE the export rather than fall
     * back to a non-unique name that could clobber another playlist's file. */
    long long uid = 0;
    int have_uid = 0;
    {
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(d, "SELECT UID FROM DISKOS_PL_EXPORT WHERE PID=?;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, pid);
            if (sqlite3_step(st) == SQLITE_ROW) {
                uid = sqlite3_column_int64(st, 0);
                have_uid = 1;
            }
            sqlite3_finalize(st);
        }
    }
    if (!have_uid && sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) == SQLITE_OK) {
        long long u = diskos_next_export_uid(d);
        int okk = (u > 0) && diskos_assign_export_uid_val(d, pid, u);
        if (okk && sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) {
            uid = u;
            have_uid = 1;
        }
        else sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    }
    if (!have_uid) return 0;
    char base[160];   /* safe(<=95) + "-" + uid (<=19 digits) [+ "_N" disambiguator], no truncation of the unique suffix */
    snprintf(base, sizeof base, "%s-%lld", safe, uid);
    char path[200];
    snprintf(path, sizeof path, "/tmp/sdcard/%s.m3u", base);
    /* Never overwrite a file diskOS didn't write: if the destination exists and isn't our own export of
     * this playlist (a user's .m3u, or a stale export left after a DB rebuild reset the uid counter), pick a
     * free "<base>_N.m3u" instead of clobbering it. */
    if (access(path, F_OK) == 0 && !pl_export_is_ours(path, name)) {
        int found = 0;
        for (int nsfx = 2; nsfx <= 999; nsfx++) {
            char cand[200];
            snprintf(cand, sizeof cand, "/tmp/sdcard/%s_%d.m3u", base, nsfx);
            if (access(cand, F_OK) != 0 || pl_export_is_ours(cand, name)) {   /* free, OR our own prior suffixed export -> (re)use it */
                char nb[176];
                snprintf(nb, sizeof nb, "%s_%d", base, nsfx);
                text_copy(base, sizeof base, nb);
                snprintf(path, sizeof path, "%s", cand);
                found = 1;
                break;
            }
        }
        if (!found) return 0;   /* every candidate belongs to someone else -> refuse rather than overwrite a user file */
    }
    /* The temp is created EXCLUSIVELY under a random name (mkstemp: O_CREAT|O_EXCL), so it can never be an
     * existing user file: a fixed "<name>.m3u.part" would have been truncated by fopen("w") and then removed
     * on failure if the card already held a file with that name. Cleanup below only ever removes this file. */
    char tmp[64];
    snprintf(tmp, sizeof tmp, "/tmp/sdcard/.diskos-export-XXXXXX");
    if (!sd_write_begin()) return 0;                 /* card host-owned or an export is pending -> skip */
    int tfd = mkstemp(tmp);                          /* write a temp; swap over the real file only when complete */
    if (tfd < 0) {
        sd_write_end();
        return 0;
    }
    FILE *f = fdopen(tfd, "w");
    if (!f) {
        close(tfd);
        unlink(tmp);
        sd_write_end();
        return 0;
    }
    int ok = 1;
    if (fprintf(f, "#EXTM3U\n") < 0) ok = 0;
    /* Record the real playlist name in a standard extended-M3U directive (a comment, so any other player
     * ignores it). Import reads it back to restore the true name and stay idempotent, so re-importing an
     * exported "<name>-<uid>.m3u" updates/skips the same playlist instead of creating a "<name>-<uid>"
     * duplicate. Strip any newline from the name so the directive stays one line. */
    if (name && name[0]) {
        char nm1[160];
        int k = 0;
        for (const char *s = name; *s && k < (int)sizeof nm1-1; s++) {
            char c = *s;
            if (c != '\r' && c != '\n') nm1[k++] = c;
        }
        nm1[k] = 0;
        if (nm1[0] && fprintf(f, "#PLAYLIST:%s\n", nm1) < 0) ok = 0;
    }
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d, "SELECT PATH,IFNULL(TRACK,0),(IFNULL(IS_CUE,0)<>0 OR IFNULL(IS_ISO,0)<>0) FROM CUSTOM_PLAYLIST "
                             "WHERE PLAYLIST_ID=? ORDER BY ID;", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_bind_int64(st, 1, pid) == SQLITE_OK) {
            int rc;
            while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
                const char *p = colt(st, 0);
                /* A CUE / SACD-ISO sub-track is the file plus a track number. Other players only know the file, so the
                 * number goes in a comment line (ignored by them) that our import reads back to add just that track. */
                if (p && p[0] && sqlite3_column_int(st, 2) && fprintf(f, "%s%d\n", M3U_TRACK_TAG, sqlite3_column_int(st, 1)) < 0) ok = 0;
                if (p && p[0] && fprintf(f, "%s\n", p) < 0) ok = 0;
            }
            if (rc != SQLITE_DONE) ok = 0;   /* a step error -> the export is incomplete, not a success */
        } else {
            ok = 0;
        }
        sqlite3_finalize(st);               /* always finalize a prepared stmt (bind-fail path too) */
    } else {
        ok = 0;
    }                      /* prepare failure -> not a valid export */
    if (ferror(f)) ok = 0;                 /* any earlier stream write error */
    if (fflush(f) != 0) ok = 0;
    /* fsync the data to the card before the rename makes it visible, so a yanked/remounted SD can't
     * surface a rename pointing at unflushed content - and so a deferred writeback error (EIO) is caught
     * here rather than being swallowed by fclose. A driver that simply doesn't implement fsync
     * (EINVAL/ENOSYS/EOPNOTSUPP) is tolerated; any other error fails the export. */
    if (ok) {
        int fd = fileno(f);
        if (fd >= 0 && fsync(fd) != 0 && errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) ok = 0;
    }
    if (fclose(f) != 0) ok = 0;
    /* swap into place only on full success; a failed/partial export leaves any previous good
     * <name>.m3u untouched (writing straight to the real path with "w" would truncate it up front). */
    if (ok && rename(tmp, path) != 0) ok = 0;
    if (ok) {
        /* fsync the containing directory so the rename entry itself is durable on a non-journaled
         * card (file data was fsync'd above). Best-effort: an unsupported dir fsync just no-ops. */
        int dfd = open("/tmp/sdcard", O_RDONLY | O_DIRECTORY);
        if (dfd >= 0) {
            fsync(dfd);
            close(dfd);
        }
    }
    if (!ok) unlink(tmp);                             /* only ever our own exclusively-created temp */
    sd_write_end();
    if (ok && outname && cap > 0) snprintf(outname, cap, "%s.m3u", base);
    return ok;
}
/* Rename a playlist. */
/* Write a custom EQ curve into the player's PEQ table (STYLE_PRESET slot). The player
 * reloads bands -> biquad coeffs when 0689 selects this preset. Format captured from the
 * stock UI (RE_CATALOGUE §3): PARAMS_JSON = 10 band objects, gain/qValue as STRINGS. */
static int mdb_set_peq_transaction(sqlite3 *d, int style_preset, double master_gain, const char *params_json, const int *band_hz) {
    if (style_preset < 11 || style_preset > 20 || !params_json || !*params_json ||
       !(master_gain >= -30 && master_gain <= 30) || !fw_custom_peq_curve_writecheck(band_hz, 10)) return 0;
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", NULL, NULL, NULL) != SQLITE_OK) return 0;
    sqlite3_stmt *st = NULL;
    /* Keep the original USER row, once per slot, in a diskOS-owned recovery table.
     * Backup and edit commit together; failure to preserve the original cancels the edit. */
    if (sqlite3_exec(d, "CREATE TABLE IF NOT EXISTS DISKOS_PEQ_BACKUP (STYLE_PRESET INTEGER PRIMARY KEY, "
        "STYLE_NAME TEXT, MASTER_GAIN REAL, PARAMS_JSON TEXT, SAVED_AT INTEGER);", NULL, NULL, NULL) != SQLITE_OK) goto fail;
    if (sqlite3_prepare_v2(d, "INSERT OR IGNORE INTO DISKOS_PEQ_BACKUP "
        "SELECT STYLE_PRESET,STYLE_NAME,MASTER_GAIN,PARAMS_JSON,strftime('%s','now') FROM PEQ WHERE STYLE_PRESET=?;", -1, &st, NULL) != SQLITE_OK) goto fail;
    sqlite3_bind_int(st, 1, style_preset);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    st = NULL;
    if (rc != SQLITE_DONE) goto fail;
    /* SQLite may have waited for its lock: check the live player again before changing PEQ. */
    if (!fw_custom_peq_curve_writecheck(band_hz, 10)) goto fail;
    if (sqlite3_prepare_v2(d, "UPDATE PEQ SET MASTER_GAIN=?,PARAMS_JSON=? WHERE STYLE_PRESET=?;", -1, &st, NULL) != SQLITE_OK) goto fail;
    sqlite3_bind_double(st, 1, master_gain);
    sqlite3_bind_text(st, 2, params_json, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, style_preset);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);
    st = NULL;
    if (rc != SQLITE_DONE) goto fail;
    if (sqlite3_changes(d) == 0) {
        char nm[16];
        snprintf(nm, sizeof nm, "USER%d", style_preset-10);
        if (sqlite3_prepare_v2(d, "INSERT INTO PEQ (STYLE_NAME,MASTER_GAIN,PARAMS_JSON,STYLE_PRESET) VALUES (?,?,?,?);", -1, &st, NULL) != SQLITE_OK) goto fail;
        sqlite3_bind_text(st, 1, nm, -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(st, 2, master_gain);
        sqlite3_bind_text(st, 3, params_json, -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 4, style_preset);
        rc = sqlite3_step(st);
        sqlite3_finalize(st);
        st = NULL;
        if (rc != SQLITE_DONE) goto fail;
    }
    if (!fw_custom_peq_curve_writecheck(band_hz, 10)) goto fail;
    if (sqlite3_exec(d, "COMMIT;", NULL, NULL, NULL) != SQLITE_OK) goto fail;
    return 1;
    fail:
    if (st) sqlite3_finalize(st);
    sqlite3_exec(d, "ROLLBACK;", NULL, NULL, NULL);
    return 0;
}
int mdb_set_peq(int style_preset, double master_gain, const char *params_json, const int *band_hz) {
    if (!sd_io_begin()) return 0;
    /* Only the EQ save worker calls this. Its private connection cannot join a
     * main-thread transaction or publish shared sqlite3_changes state. */
    sqlite3 *d = NULL;
    int result = 0;
    if (sqlite3_open_v2(DB_PATH, &d, SQLITE_OPEN_READWRITE|SQLITE_OPEN_FULLMUTEX, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(d, 500);
        result = mdb_set_peq_transaction(d, style_preset, master_gain, params_json, band_hz);
    }
    if (d) sqlite3_close(d);
    sd_io_end();
    return result;
}
/* Read a PEQ slot's stored curve (by STYLE_PRESET). Fills *master_out (dB) and up to 10 band
 * gains (integer dB, in band order) parsed from PARAMS_JSON. Returns 1 if the slot row exists,
 * 0 if not (caller treats a missing row as a flat/empty slot). gains_out must hold >=10 ints.
 * Lets the EQ editor show + preserve an un-edited USER slot's existing curve instead of
 * overwriting a stock preset with flat. Integer-only parse (the stored gains are "N.0"). */
/* Read a slot's stored PEQ curve. Returns 1 = found (out filled), 0 = no such slot (out is a real flat
 * curve), -1 = READ FAILED (DB unavailable / prepare error - the true curve is UNKNOWN, out is flat only
 * as a placeholder). The -1 vs 0 split matters: a caller must never persist the placeholder-flat of a
 * failed read over a real stock curve. */
int mdb_get_peq(int style_preset, int *master_out, int *gains_out) {
    if (gains_out) for (int i = 0; i < 10; i++) gains_out[i] = 0;
    if (master_out) *master_out = 0;
    sqlite3 *d = db_read();
    if (!d) return -1;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT MASTER_GAIN, PARAMS_JSON FROM PEQ WHERE STYLE_PRESET=?;", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, style_preset);
    int found = 0, rc = sqlite3_step(st);
    if (rc == SQLITE_ROW) {
        found = 1;
        if (master_out) *master_out = sqlite3_column_int(st, 0);   /* stored real "N.0" -> int */
        const char *js = (const char *)sqlite3_column_text(st, 1);
        if (gains_out && js) {
            int n = 0;
            const char *p = js;
            while (n < 10 && (p = strstr(p, "\"gain\"")) != NULL) {
                p += 6;                                  /* past the "gain" key */
                while (*p == ':' || *p == ' ' || *p == '"') p++;     /* skip ':' and the opening quote/space */
                int neg = 0;
                if (*p == '-') {
                    neg = 1;
                    p++;
                }
                int g = 0;
                while (*p >= '0' && *p <= '9' && g < 100000) {
                    g = g*10+(*p-'0');
                    p++;
                }   /* bound: no signed-overflow UB on a garbage-long number */
                gains_out[n++] = neg ? -g : g;           /* integer dB part (caller clamps to -12..12) */
            }
        }
    }
    sqlite3_finalize(st);
    if (!found && rc != SQLITE_DONE) return -1;   /* a step error (BUSY/corrupt) is a read failure, not an empty slot */
    return found;
}

/* Is a PEQ slot's stored curve representable by diskOS's 10-band graphic editor (fixed freqs, peaking
 * filter, Q=0.7, integer dB)? 1 = yes (or empty/absent - nothing to lose); 0 = it uses parametric params
 * (non-zero filterType, a non-0.7 qValue, or a fractional gain) that the graphic editor would FLATTEN, so
 * the caller must not overwrite it; -1 = read failed. Lets the editor preserve a stock parametric preset
 * instead of destroying it (full parametric editing is out of scope until the filterType enum is RE'd). */
/* Parse an INTEGER-VALUED JSON number at p: [-]?digits, optionally an all-zero ".0..." fraction, and NO
 * exponent. Rejects a non-zero fraction (32.5), an exponent (1e-1, 0.7e1), or a malformed number. On success
 * store the value + the end pointer, return 1. This is why the graphic editor (integer dB) can round-trip it. */
/* Parse a jsmn token's text as an INTEGER value ([-]digits, optional all-zero fraction, NO exponent), fully
 * consumed within the token. The token bounds (from a real JSON parse) already validate delimiters/quotes/
 * escapes, so "1 junk", 32.5, 1e-1 and trailing junk are all rejected. */
static int peq_tok_int(const char *js, const jsmntok_t *t, long *out) {
    const char *p = js + t->start, *end = js + t->end;
    int neg = 0;
    if (p < end && *p == '-') {
        neg = 1;
        p++;
    }
    if (p >= end || !(*p >= '0' && *p <= '9')) return 0;
    if (*p == '0' && p+1 < end && p[1] >= '0' && p[1] <= '9') return 0;   /* leading zero (032) -> invalid */
    long v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (v > 10000000) return 0;
        v = v*10 + (*p-'0');
        p++;
    }
    if (p < end && *p == '.') {
        p++;
        if (p >= end || !(*p >= '0' && *p <= '9')) return 0;   /* "32." -> require a fraction digit */
        while (p < end && *p >= '0' && *p <= '9') {
            if (*p != '0') return 0;
            p++;
        }
    }
    if (p != end) return 0;   /* exponent / extra dot / junk inside the token */
    *out = neg ? -v : v;
    return 1;
}
static int peq_key_is(const char *js, const jsmntok_t *t, const char *s) {   /* object key == s (raw, no escapes) */
    int n = t->end - t->start;
    return n == (int)strlen(s) && strncmp(js + t->start, s, (size_t)n) == 0;
}

/* Is a PEQ slot representable by diskOS's 10-band graphic editor? Uses a REAL JSON parse (jsmn) so escaped
 * keys, nested objects, trailing junk, whitespace and quoting are all handled correctly. Graphic REQUIRES:
 * PARAMS_JSON is an array of exactly 10 flat objects; band i has filterType==0 (number), frequency==the fixed
 * GFREQ[i] (number, position-preserving), qValue=="0.7" (string), gain=an integer string in [-12,12]; and
 * MASTER_GAIN is an integer in [-12,12]. Anything else (parametric params, out-of-range gains the editor
 * would clamp, or a structure it can't round-trip) is not graphic -> the caller preserves it. */
int mdb_peq_is_graphic(int style_preset) {
    static const int GFREQ[10] = {32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    sqlite3 *d = db_read();
    if (!d) return -1;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT MASTER_GAIN, PARAMS_JSON FROM PEQ WHERE STYLE_PRESET=?;", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, style_preset);
    int rc = sqlite3_step(st), graphic = 1;
    if (rc == SQLITE_ROW) {
        /* master gain: an integer in [-12,12], fully consumed (a fraction/exponent/out-of-range would be
         * dropped or clamped by the editor on save). An empty/NULL master is 0 -> fine. */
        const char *ms = (const char *)sqlite3_column_text(st, 0);
        if (ms && ms[0]) {
            const char *p = ms;
            int neg = 0, ok = 1;
            long mv = 0;
            if (*p == '-') {
                neg = 1;
                p++;
            }
            if (!(*p >= '0' && *p <= '9')) ok = 0;
            while (*p >= '0' && *p <= '9') {
                mv = (mv < 100000) ? mv*10 + (*p-'0') : 100000;
                p++;
            }  /* saturate: no signed overflow on an oversized value; out-of-range is rejected below */
            if (*p == '.') {
                p++;
                while (*p >= '0' && *p <= '9') {
                    if (*p != '0') ok = 0;
                    p++;
                }
            }
            if (*p) ok = 0;                 /* trailing junk */
            if (neg) mv = -mv;
            if (!ok || mv < -12 || mv > 12) graphic = 0;
        }
        const char *js = (const char *)sqlite3_column_text(st, 1);
        int jlen = js ? sqlite3_column_bytes(st, 1) : 0;
        if (graphic && js) {
            jsmn_parser jp;
            jsmntok_t tok[256];
            jsmn_init(&jp);
            int nt = jsmn_parse(&jp, js, jlen, tok, (unsigned)(sizeof tok / sizeof tok[0]));
            if (nt < 1 || tok[0].type != JSMN_ARRAY || tok[0].size != 10) graphic = 0;
            else {
                /* jsmn is a lenient tokenizer: reject anything but whitespace after the array root, so a
                 * "valid curve + trailing junk / second value" can't slip through. */
                int re = tok[0].end;
                while (re < jlen && (js[re] == ' ' || js[re] == '\t' || js[re] == '\n' || js[re] == '\r')) re++;
                if (re != jlen) graphic = 0;
                int ti = 1;   /* walk the array's tokens in preorder */
                for (int band = 0; graphic && band < 10; band++) {
                    if (ti >= nt || tok[ti].type != JSMN_OBJECT) {
                        graphic = 0;
                        break;
                    }
                    int nfields = tok[ti].size;
                    ti++;
                    int have_ft = 0, have_fr = 0, have_q = 0, have_g = 0;
                    for (int f = 0; graphic && f < nfields; f++) {
                        if (ti + 1 >= nt || tok[ti].type != JSMN_STRING) {
                            graphic = 0;
                            break;
                        }
                        const jsmntok_t *k = &tok[ti], *val = &tok[ti + 1];
                        if (val->type == JSMN_OBJECT || val->type == JSMN_ARRAY) {
                            graphic = 0;
                            break;
                        }  /* no nested values */
                        long v;
                        if (peq_key_is(js, k, "filterType")) {
                            if (have_ft || val->type != JSMN_PRIMITIVE || !peq_tok_int(js, val, &v) || v != 0) graphic = 0;
                            else have_ft = 1;
                        }
                        else if (peq_key_is(js, k, "frequency")) {
                            if (have_fr || val->type != JSMN_PRIMITIVE || !peq_tok_int(js, val, &v) || v != GFREQ[band]) graphic = 0;
                            else have_fr = 1;
                        }
                        else if (peq_key_is(js, k, "qValue")) {
                            if (have_q || val->type != JSMN_STRING || !(val->end - val->start == 3 && strncmp(js + val->start, "0.7", 3) == 0)) graphic = 0;
                            else have_q = 1;
                        }
                        else if (peq_key_is(js, k, "gain")) {
                            if (have_g || val->type != JSMN_STRING || !peq_tok_int(js, val, &v) || v < -12 || v > 12) graphic = 0;
                            else have_g = 1;
                        }
                        /* "position" and any other flat field are ignored */
                        ti += 2;   /* key + flat value */
                    }
                    if (graphic && !(have_ft && have_fr && have_q && have_g)) graphic = 0;
                }
            }
        }
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) return -1;   /* step error -> read failed */
    return graphic;
}

int mdb_playlist_rename(long pid, const char *name) {
    if (pid <= 0) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    int owns_txn = sqlite3_get_autocommit(d);
    if (sqlite3_exec(d, "SAVEPOINT plrename;", 0, 0, 0) != SQLITE_OK) return 0;
    sqlite3_stmt *st;
    int ok = 0;
    if (sqlite3_prepare_v2(d, "UPDATE PLAYLIST_INFO SET NAME=? WHERE ID=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name ? name : "", -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 2, pid);
        ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(d) > 0;   /* real rename only */
        sqlite3_finalize(st);
    }
    if (ok && !stock_index_put(d, pid, name)) ok = 0;   /* stock shows the same name */
    if (ok && sqlite3_exec(d, "RELEASE plrename;", 0, 0, 0) == SQLITE_OK) return 1;
    sqlite3_exec(d, "ROLLBACK TO plrename;", 0, 0, 0);
    sqlite3_exec(d, "RELEASE plrename;", 0, 0, 0);
    if (owns_txn && !sqlite3_get_autocommit(d)) sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}
/* Delete a playlist: removes only the playlist + its membership rows; the SONG
 * table (the actual songs/files) is never touched. */
int mdb_playlist_delete(long pid) {
    if (pid <= 0) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    /* atomic: drop membership + the playlist row together, or roll back (no orphan rows).
     * Every step's rc is checked: a failed BEGIN aborts; any DELETE failure or a failed
     * COMMIT (e.g. SQLITE_BUSY) rolls back and reports failure - so the transaction can
     * never be left open on the shared g_db connection. */
    if (sqlite3_exec(d, "BEGIN;", 0, 0, 0) != SQLITE_OK) return 0;
    sqlite3_stmt *st;
    int memb_ok = 0, info_ok = 0, changed = 0;
    /* only a playlist diskOS knows: a stale or foreign id must never erase another playlist's members, or (V2.57's
     * CUSTOM_PLAYLIST -> CUSTOM_PLAYLIST_INDEX ON DELETE CASCADE) its stock row */
    char qs[80];
    snprintf(qs, sizeof qs, "SELECT COUNT(*) FROM PLAYLIST_INFO WHERE ID=%ld;", pid);
    int q;
    if (mdb_scalar_i64(d, qs, &q) != 1 || !q) {
        sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
        return 0;
    }
    if (sqlite3_prepare_v2(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, pid);
        memb_ok = (sqlite3_step(st) == SQLITE_DONE);
        sqlite3_finalize(st);
    }
    if (memb_ok && sqlite3_prepare_v2(d, "DELETE FROM PLAYLIST_INFO WHERE ID=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, pid);
        if (sqlite3_step(st) == SQLITE_DONE) {
            info_ok = 1;
            changed = (sqlite3_changes(d) > 0);
        }
        sqlite3_finalize(st);
    }
    if (memb_ok && info_ok && !stock_index_drop(d, pid)) info_ok = 0;   /* and stock's name for it */
    if (memb_ok && info_ok) {   /* and the sync's memory of it (the table may not exist yet: that is fine) */
        char fq[80];
        snprintf(fq, sizeof fq, "DELETE FROM DISKOS_PL_SYNCED WHERE PID=%ld;", pid);
        sqlite3_exec(d, fq, 0, 0, 0);
    }
    /* success only if every DELETE stepped clean AND COMMIT actually succeeded */
    if (memb_ok && info_ok && sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) return changed;
    sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}
/* List a playlist's songs in its own order - the order they were added (an imported M3U keeps its file order).
 * Display, removal, export and the play slot all use this order. A play copies the
 * members into the reserved slot in this order; the player reads that slot with no ORDER BY, which is this order
 * without a UNIQUE(PLAYLIST_ID,PATH,TRACK) index (the owner's V2.57 DB) and PATH order with one - there
 * mdb_reserved_slot_player_pos still starts the tapped song (next/prev then follow PATH order). */
int mdb_playlist_songs(long pid, mdb_song_t *out, int cap) {
    if (pid <= 0) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    const char *sql =
        "SELECT IFNULL(TITLE,IFNULL(NAME,'Untitled')),IFNULL(ARTIST,''),IFNULL(DURATION,0) "
        "FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=? ORDER BY ID;";
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    int n = 0;
    while (n < cap && sqlite3_step(st) == SQLITE_ROW) {
        snprintf(out[n].title,  MDB_STR, "%s", colt(st, 0));
        snprintf(out[n].artist, MDB_STR, "%s", colt(st, 1));
        out[n].album[0] = 0;
        out[n].album_h = 0;
        out[n].genre[0] = 0;
        out[n].dur_ms = sqlite3_column_int(st, 2);
        out[n].id = 0;
        trim(out[n].title);
        trim(out[n].artist);
        n++;
    }
    sqlite3_finalize(st);
    return n;
}

/* Zune's playlist mosaic: the playlist's length (ms) and the SONG ids of its first songs from up to `cap` different
 * albums, in playlist order. Returns the member count (0 on error). */
int mdb_playlist_cover_ids(long pid, int *ids, int cap, int *nids, long *ms) {
    if (nids) *nids = 0;
    if (ms) *ms = 0;
    if (pid <= 0) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(c.DURATION,0),(SELECT ID FROM SONG s WHERE s.PATH=c.PATH LIMIT 1),"
                             "IFNULL((SELECT ALBUM FROM SONG s WHERE s.PATH=c.PATH LIMIT 1),'') "
                             "FROM CUSTOM_PLAYLIST c WHERE c.PLAYLIST_ID=? ORDER BY c.ID;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    int n = 0, k = 0;
    unsigned seen[8];
    long t = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        n++;
        t += sqlite3_column_int(st, 0);
        int id = sqlite3_column_int(st, 1);
        if (id > 0 && k < cap && k < 8) {
            unsigned h = album_hash(colt(st, 2));
            int dup = 0;
            for (int j = 0; j < k; j++) if (seen[j] == h) dup = 1;
            if (!dup) {
                seen[k] = h;
                ids[k++] = id;
            }
        }
    }
    sqlite3_finalize(st);
    if (nids) *nids = k;
    if (ms) *ms = t;
    return n;
}
/* Track count in a playlist. */
int mdb_playlist_count(long pid) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    int n = 0;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}

/* An existing playlist whose name, with the characters exFAT cannot store in a file name ( " * / : < > ? \ | ) each
 * shown as '_', equals `stem` - so a file named after a playlist ("punjabi music_.m3u" for "punjabi music?") is
 * recognised as that playlist instead of becoming a near-duplicate. Only for names taken from a file name. */
static long playlist_id_by_file_name(const char *stem) {
    if (!strchr(stem, '_')) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    long id = 0;
    int hits = 0;
    if (sqlite3_prepare_v2(d, "SELECT ID, NAME FROM PLAYLIST_INFO;", -1, &st, NULL) != SQLITE_OK) return 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const char *nm = colt(st, 1);
        size_t k = 0;
        for (; nm[k] && stem[k]; k++) {
            char c = nm[k] && strchr("\"*/:<>?\\|", nm[k]) ? '_' : nm[k];
            if (c != stem[k]) break;
        }
        if (!nm[k] && !stem[k]) {
            id = (long)sqlite3_column_int64(st, 0);
            hits++;
        }
    }
    sqlite3_finalize(st);
    return hits == 1 ? id : 0;   /* "A?" and "A*" both read "A_": ambiguous -> not treated as already imported */
}
/* Every song's file name as a number, with its row: a playlist line finds its song in here instead of in a search through
 * the whole table (up to six of them for a line whose song is missing). Read once per import. */
typedef struct {
    uint32_t h;
    int id;
} m3u_name_t;
static struct {
    m3u_name_t *v;
    int n;
} g_names;
static uint32_t name_hash(const char *path) {              /* the part after the last '/', small and capital a-z alike */
    const char *b = strrchr(path, '/');
    uint32_t h = 2166136261u;
    for (b = b ? b + 1 : path; *b; b++) h = (h ^ (uint32_t)(*b >= 'A' && *b <= 'Z' ? *b + 32 : (unsigned char)*b)) * 16777619u;
    return h;
}
static int name_cmp(const void *a, const void *b) {
    const m3u_name_t *x = a, *y = b;
    return x->h != y->h ? (x->h < y->h ? -1 : 1) : (x->id > y->id) - (x->id < y->id);
}
static int names_read(sqlite3 *d, m3u_name_t **out) {      /* how many, -1 = failed */
    sqlite3_stmt *st;
    m3u_name_t *v = NULL;
    int n = 0, cap = 0, rc;
    if (!d || sqlite3_prepare_v2(d, "SELECT ID,PATH FROM SONG;", -1, &st, NULL) != SQLITE_OK) return -1;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        if (n == cap) {
            cap = cap ? cap * 2 : 4096;
            m3u_name_t *g = realloc(v, (size_t)cap * sizeof *v);
            if (!g) break;
            v = g;
        }
        v[n].id = sqlite3_column_int(st, 0);
        v[n++].h = name_hash(colt(st, 1));
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        free(v);
        return -1;
    }
    if (n) qsort(v, (size_t)n, sizeof *v, name_cmp);
    *out = v;
    return n;
}
/* The one song file whose path is `want` (whole = 1) or ends in "/" + want, a-z in either case; 1 = found. The rows of one
 * CUE sheet or ISO are one file. Two different files, or a path too long for out: 0. *herr = 1: the database failed. */
static int name_find(sqlite3 *d, const char *want, int whole, char *out, int cap, id_span_t *span, int *herr) {
    sqlite3_stmt *st;
    uint32_t h = name_hash(want);
    size_t wl = strlen(want);
    int lo = 0, hi = g_names.n, found = 0, many = 0;
    while (lo < hi) {
        int m = lo + (hi - lo) / 2;
        if (g_names.v[m].h < h) lo = m + 1;
        else hi = m;
    }
    if (lo == g_names.n || g_names.v[lo].h != h) return 0;
    if (sqlite3_prepare_v2(d, "SELECT PATH FROM SONG WHERE ID=?;", -1, &st, NULL) != SQLITE_OK) {
        *herr = 1;
        return 0;
    }
    for (int i = lo; i < g_names.n && g_names.v[i].h == h && !many && !*herr; i++) {
        sqlite3_bind_int(st, 1, g_names.v[i].id);
        int rc = sqlite3_step(st);
        if (rc == SQLITE_ROW) {
            const char *p = (const char *)sqlite3_column_text(st, 0);
            size_t pl = p ? strlen(p) : 0;
            int fits = whole ? p && !strcmp(p, want) : pl > wl && p[pl - wl - 1] == '/' && !strcasecmp(p + pl - wl, want);
            if (!p) *herr = 1;                             /* no memory: not an empty path */
            else if (fits && found) {
                if (strcmp(out, p)) many = 1;
                span->hi = g_names.v[i].id;                /* the IDs come in rising order */
            } else if (fits && pl >= (size_t)cap) many = 1;
            else if (fits) {
                memcpy(out, p, pl + 1);
                span->lo = span->hi = g_names.v[i].id;
                found = 1;
            }
        } else if (rc != SQLITE_DONE) *herr = 1;           /* DONE: a rescan took the song out meanwhile */
        sqlite3_reset(st);
    }
    sqlite3_finalize(st);
    return found && !many && !*herr;
}
/* Resolve an m3u entry to a real SONG.PATH: exact match first, then the most SPECIFIC path suffix the
 * entry provides (the full relative path - disambiguates the same basename in different album dirs),
 * then a bare basename. A suffix/basename match is accepted only if UNambiguous; otherwise we reject
 * rather than add the wrong track to a playlist (L36). 1=found. */
static int song_resolve(const char *entry, char *out, int cap, id_span_t *span, int *herr) {
    sqlite3 *d = db_read();
    if (!d) {
        *herr = 1;
        return 0;
    }
    if (name_find(d, entry, 1, out, cap, span, herr)) return 1;
    /* strip a leading "/" or "./" so a relative entry ("Album/Track.flac") reads as a path suffix */
    const char *rel = entry;
    while (rel[0] == '/' || (rel[0] == '.' && rel[1] == '/')) rel += (rel[0] == '/') ? 1 : 2;
    const char *base = strrchr(rel, '/');
    if (!rel[0] || (base && !base[1])) return 0;
    if (!*herr && base && name_find(d, rel, 0, out, cap, span, herr)) return 1;
    if (!*herr && name_find(d, base ? base + 1 : rel, 0, out, cap, span, herr)) return 1;
    return 0;
}
/* Import one .m3u/.m3u8 file as a playlist. The name is the file's own "#PLAYLIST:" directive if present
 * (so a file diskOS exported round-trips under its true name), else the filename stem. If a playlist of
 * that name exists it is left untouched and the file imports as "<name> (N)", unless its tracks equal one already there
 * (idempotent re-import). Returns tracks added, or 0 if skipped/empty. */
#define M3U_CLASH_MAX 100   /* an existing name plus its "(2)".."(99)" copies */
/* 1 if two playlists hold the same tracks (same PATH + TRACK set; order and duplicates ignored), 0 if they differ, -1 if
 * the comparison could not run (the caller then aborts: an unknown answer is never "different, so add a copy"). */
static int playlist_same_members(sqlite3 *d, long a, long b) {
    static const char *sql =
        "SELECT (SELECT COUNT(*) FROM (SELECT PATH,IFNULL(TRACK,0) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?1 "
        "EXCEPT SELECT PATH,IFNULL(TRACK,0) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?2)) + "
        "(SELECT COUNT(*) FROM (SELECT PATH,IFNULL(TRACK,0) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?2 "
        "EXCEPT SELECT PATH,IFNULL(TRACK,0) FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=?1));";
    sqlite3_stmt *st;
    int same = -1;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, a);
    sqlite3_bind_int64(st, 2, b);
    if (sqlite3_step(st) == SQLITE_ROW) same = (sqlite3_column_int(st, 0) == 0) ? 1 : 0;
    sqlite3_finalize(st);
    return same;
}
/* 1 if SONG has a CUE/ISO row (path, track). */
static int song_subtrack_exists(sqlite3 *d, const char *path, int track, id_span_t in) {
    sqlite3_stmt *st;
    int yes = 0;
    if (sqlite3_prepare_v2(d, "SELECT 1 FROM SONG WHERE PATH=?1 AND ID BETWEEN ?3 AND ?4 AND IFNULL(TRACK,0)=?2 AND (IFNULL(IS_CUE,0)<>0 OR IFNULL(IS_ISO,0)<>0) LIMIT 1;",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 2, track);
    sqlite3_bind_int(st, 3, in.lo);
    sqlite3_bind_int(st, 4, in.hi);
    yes = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return yes;
}
#define M3U_MAX_BYTES (4L * 1024 * 1024)   /* ~50k entries; the owner's largest is 32 KB. Bounds the synchronous import */
static int import_m3u_file(const char *m3u_path) {
    FILE *fp = fopen(m3u_path, "r");
    if (!fp) return 0;
    struct stat fst;
    if (fstat(fileno(fp), &fst) != 0 || fst.st_size > M3U_MAX_BYTES) {
        fclose(fp);
        return 0;
    }   /* too big (or unknown): skip */
    int from_directive = 0;   /* the name came from #PLAYLIST: (exact) rather than the file name (maybe sanitised) */
    const char *b = strrchr(m3u_path, '/');
    b = b ? b+1 : m3u_path;
    char name[512];
    text_copy(name, sizeof name, b);   /* roomy: a long name is shortened with a hash below, never silently cut */
    char *dot = strrchr(name, '.');
    if (dot) *dot = 0;
    /* Pre-scan the header for a "#PLAYLIST:" directive. If found, it is the canonical name - use it for both
     * the idempotency check and the created playlist, so re-importing an exported "<name>-<uid>.m3u"
     * resolves to the same "<name>" instead of a "<name>-<uid>" duplicate. Blank/whitespace-only lines and
     * other comments (#EXTM3U/#EXTINF) are skipped; the scan stops at the first real (non-comment) entry.
     * The directive value is trim()'d to the same canonical form the export writes (mdb_playlists trims the
     * displayed name), so the round-trip name is consistent. */
    /* Read the header a logical line at a time with fgetc so the byte count is exact (fgets + strlen
     * miscount an embedded NUL, and can't tell a full buffer from a real line). The directive lives in the
     * short comment header, so: an over-long line (past a small cap) is not a directive and ENDS the header
     * scan (it's a track or junk); a blank line is skipped; a real (non-#) entry ends the scan; a
     * #PLAYLIST: value is trim()'d to the display/export canonical form, and an empty one is ignored so a
     * later real directive still wins. */
    {
        char hl[192];
        for (;;) {
            int n = 0, ch, overlong = 0, binary = 0;
            while ((ch = fgetc(fp)) != EOF && ch != '\n') {
                if (ch == 0) binary = 1;                  /* a NUL byte -> this is not a text header line */
                if (n < (int)sizeof hl - 1) hl[n++] = (char)ch;
                else overlong = 1;   /* count every byte (incl '\r') */
            }
            if (ch == EOF && n == 0) break;               /* end of file */
            if (binary || overlong) break;                /* binary or too-long line -> past the text header */
            if (n > 0 && hl[n-1] == '\r') n--;            /* strip one terminal CR (CRLF); keep any interior CR */
            hl[n] = 0;
            char *q = hl;
            if ((unsigned char)q[0] == 0xEF && (unsigned char)q[1] == 0xBB && (unsigned char)q[2] == 0xBF) q += 3;
            while (*q == ' ' || *q == '\t') q++;
            if (!*q) continue;                            /* blank / whitespace-only line -> keep scanning */
            if (!strncmp(q, "#PLAYLIST:", 10)) {
                char v[192];
                snprintf(v, sizeof v, "%s", q+10);
                trim(v);                                 /* trim the whole value before the name-length limit */
                if (v[0]) {
                    snprintf(name, sizeof name, "%s", v);
                    from_directive = 1;
                    break;
                }
                continue;                                /* empty directive -> keep looking for a real one */
            }
            if (*q != '#') break;                         /* first real entry line: no directive present */
            /* any other comment (#EXTM3U, #EXTINF, ...) -> keep scanning */
        }
        rewind(fp);
    }
    text_utf8_trim(name);   /* snprintf may have cut a multi-byte character */
    trim(name);
    /* Names must fit a playlist name (MDB_STR): a longer one keeps its first 130 bytes (whole characters) plus "~" and an
     * 8-digit hash of the FULL name, so two different long names can never become the same name, and the same long name
     * always maps to the same short one (re-import stays idempotent). */
    if (strlen(name) > 139) {
        unsigned h = 2166136261u;
        for (const unsigned char *q = (const unsigned char *)name; *q; q++) {
            h ^= *q;
            h *= 16777619u;
        }
        int cut = 130;
        while (cut > 0 && ((unsigned char)name[cut] & 0xC0) == 0x80) cut--;
        snprintf(name + cut, sizeof name - (size_t)cut, "~%08x", h);
    }
    /* canonicalise the FINAL name (directive or filename stem, post-truncation) so the
                   * idempotency lookup matches what mdb_playlist_create stores (which also trims) */
    char dir[600];
    if (snprintf(dir, sizeof dir, "%s", m3u_path) >= (int)sizeof dir) {
        fclose(fp);
        return 0;
    }   /* never resolve against a cut path */
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    else dir[0] = 0;
    /* Import the whole file ATOMICALLY: the playlist row + every member commit together, or nothing
     * does. A mid-import failure (a track fails to insert, or the final COMMIT loses a lock race) then
     * leaves NO partial playlist behind, so playlist_id_by_name can't block a clean retry on the next
     * scan. This replaces a best-effort delete that could itself fail under the same lock and strand the
     * partial forever. mdb_playlist_create's inner SAVEPOINT nests cleanly inside this transaction. */
    sqlite3 *d = db();
    if (!d) {
        fclose(fp);
        return 0;
    }
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) {
        fclose(fp);
        return 0;
    }   /* writer busy -> retry next scan */
    /* A playlist of this name already exists (or, for a file-name stem, "punjabi music?" saved as "punjabi music_"): never
     * touch it. The file imports under the first free "<name> (N)" instead - unless, after reading, its tracks turn out
     * to be exactly those of the existing playlist or any of its "(N)" copies, in which case it is the same playlist
     * imported before and nothing is added (so pressing Import twice stays idempotent). The names are read once, inside
     * the write transaction (no other writer can slip a copy in between), and a failed read aborts the import. */
    long clash[M3U_CLASH_MAX];
    int nclash = 0;
    char cname[MDB_STR];
    text_copy(cname, sizeof cname, name);
    {
        unsigned char used[M3U_CLASH_MAX];
        memset(used, 0, sizeof used);
        char nb[MDB_STR];
        snprintf(nb, sizeof nb, "%.140s", name);
        text_utf8_trim(nb);   /* the base numbered copies are made from */
        size_t bl = strlen(nb), nl = strlen(name);
        sqlite3_stmt *ns;
        int rc = SQLITE_ERROR;
        if (sqlite3_prepare_v2(d, "SELECT ID,NAME FROM PLAYLIST_INFO;", -1, &ns, NULL) == SQLITE_OK) {
            while ((rc = sqlite3_step(ns)) == SQLITE_ROW) {
                const char *nm = colt(ns, 1);
                long id = (long)sqlite3_column_int64(ns, 0);
                int k = 0;
                if (!strcmp(nm, name)) k = 1;
                else if (!strncmp(nm, nb, bl) && nm[bl] == ' ' && nm[bl+1] == '(') {
                    char *e;
                    long v = strtol(nm + bl + 2, &e, 10);
                    if (v >= 2 && v < M3U_CLASH_MAX && !strcmp(e, ")")) k = (int)v;
                }
                if (k) {
                    used[k] = 1;
                    if (nclash < M3U_CLASH_MAX) clash[nclash++] = id;
                }
            }
            sqlite3_finalize(ns);
        }
        if (rc != SQLITE_DONE) {
            sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
            fclose(fp);
            return 0;
        }   /* not "no copies": unknown */
        (void)nl;
        if (!used[1] && !from_directive) {
            long id0 = playlist_id_by_file_name(name);
            if (id0 > 0 && nclash < M3U_CLASH_MAX) {
                used[1] = 1;
                clash[nclash++] = id0;
            }
        }
        if (used[1]) {
            int k = 2;
            while (k < M3U_CLASH_MAX && used[k]) k++;
            if (k >= M3U_CLASH_MAX) {
                sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
                fclose(fp);
                return 0;
            }   /* 98 copies already */
            text_format(cname, sizeof cname, "%s (%d)", nb, k);
        }
    }
    long pid = 0;
    int added = 0;
    int db_err = 0, missing = 0;
    char line[700];
    int pend_track = 0, has_pend = 0;   /* "#DISKOS-TRACK:n" applies to the next entry line only */
    while (fgets(line, sizeof line, fp)) {
        /* A logical line longer than the buffer would otherwise be split by fgets into
         * fragments, each resolved as a bogus separate track (e.g. a tail "other.flac").
         * When the buffer filled with no newline, peek the next byte: EOF or a line break
         * means the buffered content is a complete entry whose terminator just didn't fit -
         * keep it; any other byte means a genuinely over-long line - drain it and skip. */
        size_t ll = strlen(line);
        if (ll == sizeof line - 1 && line[ll-1] != '\n') {
            int ch = fgetc(fp);
            if (ch != EOF && ch != '\n' && ch != '\r') {
                while ((ch = fgetc(fp)) != '\n' && ch != EOF) {
                }
                has_pend = 0;                                /* the skipped line consumed any pending track tag */
                continue;                                    /* over-long: skip, don't fragment */
            }
        }
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = 0;
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBB && (unsigned char)p[2] == 0xBF) p += 3; /* UTF-8 BOM */
        while (*p == ' ' || *p == '\t') p++;
        for (char *q = p; *q; q++) if (*q == '\\') *q = '/';            /* Windows backslash -> '/' so paths resolve */
        if (!strncmp(p, M3U_TRACK_TAG, sizeof M3U_TRACK_TAG - 1)) {
            char *endp;
            long tv = strtol(p + sizeof M3U_TRACK_TAG - 1, &endp, 10);
            has_pend = (endp != p + sizeof M3U_TRACK_TAG - 1 && tv >= 0 && tv < 100000);
            pend_track = has_pend ? (int)tv : 0;
            continue;
        }
        if (!*p || *p == '#') continue;                            /* comment / #EXTINF / blank */
        int want_track = has_pend, track_no = pend_track;
        has_pend = 0;
        char entry[700];
        int en;
        if (*p == '/') en = snprintf(entry, sizeof entry, "%s", p);
        else        en = snprintf(entry, sizeof entry, "%s/%s", dir, p);
        int entry_ok = (en > 0 && en < (int)sizeof entry);   /* joined path fits (don't resolve a truncated one) */
        char songpath[700];
        int rherr = 0;
        id_span_t in = ANY_ID;
        int found = (entry_ok && song_resolve(entry, songpath, sizeof songpath, &in, &rherr));
        if (!found && !rherr) found = song_resolve(p, songpath, sizeof songpath, &in, &rherr);   /* still try the intact relative entry */
        if (rherr) {
            db_err = 1;
            break;
        }   /* a resolver DB error (not a clean miss) -> abandon, don't commit a partial */
        if (!found) {                      /* genuine no-match / ambiguous -> skip this line */
            missing++;
            continue;
        }
        if (want_track && !song_subtrack_exists(d, songpath, track_no, in)) {
            fprintf(stderr, "m3u import: '%s' track %d not in the library - import incomplete, rolled back\n", songpath, track_no);
            db_err = 1;
            break;   /* a tagged track that can't be found: never commit the rest as if it were whole */
        }
        if (!pid) {
            pid = mdb_playlist_create(cname);
            if (pid <= 0) {
                db_err = 1;
                break;
            }
        }
        int aerr = 0;
        /* a tagged entry is ONE CUE/ISO track; an untagged path adds every row of that file (foreign M3U: only the file is known) */
        if (want_track ? playlist_add_subtrack_in(pid, songpath, track_no, in, &aerr) : playlist_add_song_in(pid, songpath, in, &aerr)) added++;
        if (aerr) {
            db_err = 1;
            break;
        }   /* a resolved track failed to insert (DB error) -> abandon the import */
    }
    int read_err = ferror(fp);
    fclose(fp);
    if (missing) fprintf(stderr, "m3u import: %d line(s) of '%s' name no song in the library, or more than one\n", missing, m3u_path);
    /* Commit only a complete import (at least one track resolved+added, no read error, no DB error, and
     * the COMMIT itself succeeds). Anything else rolls the whole transaction back - no partial playlist
     * persists, so the next scan retries this file cleanly. */
    if (pid && added > 0 && !read_err && !db_err) {
        for (int i = 0; i < nclash; i++)
        {
            int sm = playlist_same_members(d, pid, clash[i]);
            if (sm < 0) {
                fprintf(stderr, "m3u import: could not compare with playlist %ld - import incomplete, rolled back\n", clash[i]);
                sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
                return 0;
            }
            if (sm) {
                sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
                return 0;
            }
        }   /* imported before */
        if (sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) return added;
    }
    sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    return 0;
}
/* Import .m3u/.m3u8 from anywhere on the card, like stock V2.57 (its M3U collector recurses: P257@0x4676a8). A thread walks
 * the card and reads the songs' names, which takes seconds on a full card; then the UI thread imports one file per
 * mdb_import_step, since playlists are only ever written there. Bounded so a huge or looping tree ends: at most
 * M3U_WALK_DEPTH levels below <root> and M3U_WALK_DIRS folders. Hidden folders (".x"), "System Volume Information" and
 * symlinks are never entered (a link can loop back up the tree). Folders are visited in readdir order; a playlist that is
 * there already is skipped (import_m3u_file), so a repeat import only adds new ones. */
#define M3U_WALK_DEPTH   8
#define M3U_WALK_DIRS    4096
#define M3U_WALK_FILES   512     /* M3U files opened per import */
#define M3U_WALK_ENTRIES 65536   /* directory entries read per import */
static struct {
    pthread_t th;
    int running;                 /* UI thread only */
    atomic_int done;
    char root[64];
    int dirs, entries;           /* still allowed */
    char *file[M3U_WALK_FILES];
    int nfile, next, total;
} g_imp;
static void import_m3u_walk(const char *dir, int depth) {
    if (g_imp.dirs <= 0 || g_imp.entries <= 0 || g_imp.nfile >= M3U_WALK_FILES) return;
    g_imp.dirs--;
    DIR *d = opendir(dir);
    if (!d) return;
    char (*sub)[256] = NULL;                               /* folders wait until this one is read: one open folder at a time */
    int nsub = 0, cap = 0;
    struct dirent *e;
    while (g_imp.entries > 0 && g_imp.nfile < M3U_WALK_FILES && (e = readdir(d))) {
        g_imp.entries--;
        const char *nm = e->d_name;
        size_t L = strlen(nm);
        char path[600];
        if (snprintf(path, sizeof path, "%s/%s", dir, nm) >= (int)sizeof path) continue;   /* too long: skip, never truncate */
        if ((L > 4 && !strcasecmp(nm + L - 4, ".m3u")) || (L > 5 && !strcasecmp(nm + L - 5, ".m3u8"))) {
            char *f = strdup(path);
            if (f) g_imp.file[g_imp.nfile++] = f;
            continue;
        }
        if (depth >= M3U_WALK_DEPTH || nm[0] == '.' || !strcasecmp(nm, "System Volume Information") || L >= sizeof *sub) continue;
        int isdir = e->d_type == DT_DIR;
        if (e->d_type == DT_UNKNOWN) {
            struct stat st;
            isdir = lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
        }   /* lstat: a link is not a dir */
        if (!isdir) continue;
        if (nsub == cap) {
            void *g = realloc(sub, (size_t)(cap + 32) * sizeof *sub);
            if (!g) break;
            sub = g;
            cap += 32;
        }
        memcpy(sub[nsub++], nm, L + 1);
    }
    closedir(d);
    for (int i = 0; i < nsub; i++) {
        char path[600];
        snprintf(path, sizeof path, "%s/%s", dir, sub[i]);
        import_m3u_walk(path, depth + 1);
    }
    free(sub);
}
static void *import_worker(void *arg) {
    (void)arg;
    prctl(PR_SET_NAME, (unsigned long)"playlist-find", 0, 0, 0);     /* named in the crash log */
    if (sd_io_begin()) {
        import_m3u_walk(g_imp.root, 0);
        sd_io_end();
        if (g_imp.nfile) g_names.n = names_read(db_read_wait(4000), &g_names.v);
    }
    atomic_store(&g_imp.done, 1);
    return NULL;
}
int mdb_import_start(const char *root) {
    if (g_imp.running) return -1;
    memset(&g_imp, 0, sizeof g_imp);
    snprintf(g_imp.root, sizeof g_imp.root, "%s", root);
    g_imp.dirs = M3U_WALK_DIRS;
    g_imp.entries = M3U_WALK_ENTRIES;
    g_names.v = NULL;
    g_names.n = 0;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);            /* SQLite on musl's 128 KB default would be tight */
    g_imp.running = pthread_create(&g_imp.th, &at, import_worker, NULL) == 0;
    pthread_attr_destroy(&at);
    return g_imp.running ? 0 : -1;
}
int mdb_import_step(int *total) {
    if (!g_imp.running) return 0;
    if (!atomic_load(&g_imp.done)) return 1;
    if (g_names.n > 0 && g_imp.next < g_imp.nfile && sd_io_begin()) {
        if (import_m3u_file(g_imp.file[g_imp.next++]) > 0) g_imp.total++;
        sd_io_end();
        return 1;
    }
    pthread_join(g_imp.th, NULL);
    for (int i = 0; i < g_imp.nfile; i++) free(g_imp.file[i]);
    free(g_names.v);
    g_names.v = NULL;
    *total = g_names.n < 0 ? -1 : g_imp.total;             /* -1: the library couldn't be read */
    g_names.n = 0;
    g_imp.running = 0;
    return 0;
}

/* number of playlists - lets callers size a dynamic buffer to the real count (no fixed cap). */
int mdb_playlist_num(void) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    mdb_playlist_sync_registry();   /* every playlist listing starts from agreeing registries (best-effort) */
    sqlite3_stmt *st;
    int n = 0;
    if (sqlite3_prepare_v2(d, "SELECT COUNT(*) FROM PLAYLIST_INFO;", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}

int mdb_playlists(char names[][MDB_STR], long *ids, int cap) {
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT NAME,ID FROM PLAYLIST_INFO WHERE NAME<>? ORDER BY ADD_TIME,ID;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, BOOK_SCOPE_NAME, -1, SQLITE_STATIC);   /* hide the reserved book-scope playlist */
    int n = 0;
    while (n < cap && sqlite3_step(st) == SQLITE_ROW) {
        snprintf(names[n], MDB_STR, "%s", colt(st, 0));
        trim(names[n]);
        ids[n] = (long)sqlite3_column_int64(st, 1);
        n++;
    }
    sqlite3_finalize(st);
    return n;
}

/* ---- Search ------------------------------------------------------------------------------------------------------
 * The keyboard has plain letters only, so texts are compared folded: small letters, no accents, no punctuation
 * ("beyonce" finds Beyoncé, "acdc" finds AC/DC). Every word of the query has to be in the song's title, artist or album. */
#define SQ_WORDS 8
#define SQ_FOLD (MDB_STR + 8)                               /* folding never makes a text longer */
typedef struct {
    char all[SQ_FOLD], buf[SQ_FOLD];
    const char *raw, *w[SQ_WORDS];
    int n;
    unsigned full;                                           /* a bit for every word */
} sq_t;
/* U+00C0-U+017F and U+0218-U+021B without their accents; '*' = two letters, '.' = left out */
static const char SQ_LAT[] = "aaaaaa*ceeeeiiiidnooooo.ouuuuy**aaaaaa*ceeeeiiiidnooooo.ouuuuy*y"
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii**jjkkklllllllllln" "nnnnnnnnoooooo**rrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
static const char *sq_two(unsigned u) {
    switch (u) {
        case 0xC6: case 0xE6: return "ae";
        case 0xDE: case 0xFE: return "th";
        case 0xDF: return "ss";
        case 0x132: case 0x133: return "ij";
        case 0x152: case 0x153: return "oe";
        default: return "";
    }
}
static int sq_fold(const char *s, char *out, int cap) {
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    while (*p && n < cap - 4) {
        unsigned c = *p;
        if (c < 0x80) {
            p++;
            if (c >= 'A' && c <= 'Z') out[n++] = (char)(c + 32);
            else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = (char)c;
            else if (c <= ' ' && n && out[n - 1] != ' ') out[n++] = ' ';
            continue;
        }
        if ((c & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
            unsigned u = (c & 0x1F) << 6 | (p[1] & 0x3F);
            char l = u >= 0xC0 && u < 0x180 ? SQ_LAT[u - 0xC0] : u == 0x218 || u == 0x219 ? 's' : u == 0x21A || u == 0x21B ? 't' : 0;
            if (l == '*') for (const char *t = sq_two(u); *t; t++) out[n++] = *t;
            else if (l && l != '.') out[n++] = l;
            else if (!l && u >= 0xC0 && !(u >= 0x300 && u < 0x370)) {   /* other scripts stay; loose accents go */
                if (u >= 0x410 && u < 0x430) u += 0x20;               /* Cyrillic capitals */
                else if (u >= 0x400 && u < 0x410) u += 0x50;
                out[n++] = (char)(0xC0 | u >> 6);
                out[n++] = (char)(0x80 | (u & 0x3F));
            }
            p += 2;
            continue;
        }
        if (c == 0xE2 && p[1] == 0x80 && p[2]) {                     /* typographic quotes, dashes, dots */
            p += 3;
            continue;
        }
        out[n++] = (char)c;
        p++;
    }
    while (n && out[n - 1] == ' ') n--;
    out[n] = 0;
    return n;
}
static void sq_init(sq_t *q, const char *text) {
    memset(q, 0, sizeof *q);
    q->raw = text;
    sq_fold(text, q->all, sizeof q->all);
    memcpy(q->buf, q->all, sizeof q->buf);
    for (char *p = q->buf; *p && q->n < SQ_WORDS; ) {
        q->w[q->n++] = p;
        while (*p && (*p != ' ' || q->n == SQ_WORDS)) p++;           /* the last one takes whatever is left */
        if (*p) *p++ = 0;
    }
    q->full = (1u << (q->n ? q->n : 1)) - 1;
}
/* which of the words are in s; a query of punctuation only ("!!!") is looked for as typed */
static unsigned sq_mask(const sq_t *q, const char *s, char *f) {
    if (!q->n) return strcasestr(s, q->raw) ? 1u : 0u;
    unsigned m = 0;
    sq_fold(s, f, SQ_FOLD);
    for (int i = 0; i < q->n; i++) if (strstr(f, q->w[i])) m |= 1u << i;
    return m;
}
/* how well a folded name fits: 0 the query itself, 1 starts with it, 2 has it at the start of a word, 3 has it, 4 its words apart */
static int sq_rank(const sq_t *q, const char *f) {
    size_t l = strlen(q->all);
    const char *p = q->n ? strstr(f, q->all) : NULL;
    if (!p) return q->n ? 4 : 3;
    if (p == f) return f[l] ? 1 : 0;
    for (; p; p = strstr(p + 1, q->all)) if (p[-1] == ' ') return 2;
    return 3;
}
/* artists and albums are stored once and shared by their songs: remember what was found in each */
#define SQ_SEEN 2048
typedef struct {
    const char *s;
    unsigned m;
} sq_seen_t;
static unsigned sq_mask_seen(const sq_t *q, const char *s, char *f, sq_seen_t *seen) {
    if (!s[0]) return 0;
    if (!seen) return sq_mask(q, s, f);
    sq_seen_t *e = &seen[((uintptr_t)s * 2654435761u >> 8) % SQ_SEEN];
    if (e->s != s) {
        e->m = sq_mask(q, s, f);
        e->s = s;
    }
    return e->m;
}

/* artists whose name fits q (the Artists list's own names, so a tap opens exactly that artist), the ones with the
 * most songs first (ties keep the Artists list's order). One pass over the songs counts every match, so a short query stays quick. */
typedef struct {
    int idx, songs;
} mdb_sa_t;
static int g_sa_exact;                                       /* by album artist: names compare exactly */
static int mdb_sa_name_cmp(const void *a, const void *b) {
    const char *x = g_cart[((const mdb_sa_t *)a)->idx], *y = g_cart[((const mdb_sa_t *)b)->idx];
    return g_sa_exact ? strcmp(x, y) : strcasecmp(x, y);
}
static int mdb_sa_rank_cmp(const void *a, const void *b) {
    const mdb_sa_t *x = a, *y = b;
    if (x->songs != y->songs) return y->songs - x->songs;
    return x->idx - y->idx;
}
static mdb_sa_t *mdb_sa_find(mdb_sa_t *m, int n, const char *name) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = g_sa_exact ? strcmp(name, g_cart[m[mid].idx]) : strcasecmp(name, g_cart[m[mid].idx]);
        if (!c) return &m[mid];
        if (c < 0) hi = mid - 1;
        else lo = mid + 1;
    }
    return NULL;
}
int mdb_search_artists(const char *text, char names[][MDB_STR], int cap) {
    mdb_load_wait();
    if (!text || !text[0] || cap <= 0) return 0;
    if (mdb_artist_count() <= 0 || !g_cart) return 0;
    sq_t q;
    char f[SQ_FOLD];
    sq_init(&q, text);
    mdb_sa_t *m = malloc((size_t)g_cart_n * sizeof *m);
    int n = 0;
    if (!m) {                                                  /* no memory: list order */
        for (int i = 0; i < g_cart_n && n < cap; i++) if (sq_mask(&q, g_cart[i], f) == q.full) memcpy(names[n++], g_cart[i], MDB_STR);
        return n;
    }
    for (int i = 0; i < g_cart_n; i++) if (sq_mask(&q, g_cart[i], f) == q.full) {
        m[n].idx = i;
        m[n].songs = 0;
        n++;
    }
    if (n > 1) {                                               /* count each match's songs in one pass */
        g_sa_exact = g_artist_mode;
        qsort(m, (size_t)n, sizeof *m, mdb_sa_name_cmp);
        sq_seen_t *seen = calloc(SQ_SEEN, sizeof *seen);
        char tok[16][MDB_STR];
        for (int i = 0; i < g_n; i++) {
            const char *a = g_artist_mode ? g_songs[i].artist_group : g_songs[i].artist;
            if (sq_mask_seen(&q, a, f, seen) != q.full) continue;
            if (g_artist_mode) {
                mdb_sa_t *e = mdb_sa_find(m, n, a);
                if (e) e->songs++;
            } else {
                int k = mdb_split_artists(a, tok, 16);
                for (int t = 0; t < k; t++) {
                    int dup = 0;
                    for (int u = 0; u < t; u++) if (!strcasecmp(tok[u], tok[t])) dup = 1;
                    if (dup) continue;
                    mdb_sa_t *e = mdb_sa_find(m, n, tok[t]);
                    if (e) e->songs++;
                }
            }
        }
        free(seen);
        qsort(m, (size_t)n, sizeof *m, mdb_sa_rank_cmp);
    }
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) memcpy(names[i], g_cart[m[i].idx], MDB_STR);
    free(m);
    return n;
}
/* the best `cap` songs: titles by how well they fit, then songs found by their artist, then by album or a mix; each group in
 * the list's order. Returns how many songs match in all. */
int mdb_search(const char *text, const mdb_row_t **out, int cap) {
    mdb_load_wait();
    if (!text || !text[0] || cap <= 0) return 0;
    enum { RANKS = 7 };
    int n[RANKS] = { 0 }, total = 0;
    sq_t q;
    char f[SQ_FOLD];
    const mdb_row_t **best = malloc((size_t)cap * RANKS * sizeof *best);
    if (!best) return 0;
    sq_seen_t *seen = calloc(2 * SQ_SEEN, sizeof *seen);
    sq_init(&q, text);
    for (int i = 0; i < g_n; i++) {
        const mdb_row_t *s = &g_songs[i];
        unsigned t = sq_mask(&q, s->title, f);
        int r;
        if (t == q.full) r = sq_rank(&q, f);
        else {
            unsigned a = sq_mask_seen(&q, s->artist, f, seen);
            if (a == q.full) r = 5;
            else if ((t | a | sq_mask_seen(&q, s->album, f, seen ? seen + SQ_SEEN : NULL)) == q.full) r = 6;
            else continue;
        }
        total++;
        if (n[r] < cap) best[r * cap + n[r]++] = s;
    }
    int k = 0;
    for (int r = 0; r < RANKS; r++) for (int i = 0; i < n[r] && k < cap; i++) out[k++] = best[r * cap + i];
    free(seen);
    free(best);
    return total;
}


int mdb_playlist_export(long pid, const char *name, char *outname, int cap) {
    if (!sd_io_begin()) return 0;
    int result = mdb_playlist_export_leased(pid, name, outname, cap);
    sd_io_end();
    return result;
}

/* Up Next (see musicdb.h). A dedicated READ-ONLY connection with a short busy timeout: the queue is read on the UI
 * thread, so it must never wait seconds for the player's write lock (BUSY -> "updating", retried) nor queue behind the
 * art threads on the shared handle. Each read is one statement, so the current-song lookup (pos_id, else a path only
 * one queue row has), the base order, the shuffle order, the coverage counts and the positions all come from one
 * snapshot. In shuffle, LIST_SONG_3 must be an exact permutation of LIST_SONG_0 (same count, every POS_ID distinct
 * and present) or the queue is reported as being rebuilt, never shown as a guessed order. Lengths come from the
 * queue row itself: the player copies SONG.DURATION into LIST_SONG_n when it builds a queue (0 = unknown). */
static sqlite3 *g_qdb;
static sqlite3 *qdb(void) {
    if (!g_qdb) {
        sqlite3 *tmp = NULL;
        if (sqlite3_open_v2(DB_PATH, &tmp, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
            sqlite3_busy_timeout(tmp, 200);
            g_qdb = tmp;
        } else if (tmp) sqlite3_close(tmp);
    }
    return g_qdb;
}
static int q_busy(int rc) {
    rc &= 0xFF;
    return rc == SQLITE_BUSY || rc == SQLITE_LOCKED;
}

/* Up Next, bounded: only the rows it shows are read, whatever the queue size. (It used to number the whole queue
 * with a window function and join it - on a 28,619-song shuffle that took the Disc down.) Every query here is a
 * rowid lookup or a rowid range with LIMIT; the one scan is the shuffle list's POS_ID search (ints, no temp table). */
static int q_int(sqlite3 *d, const char *sql, int a, const char *s, int *out) {   /* 1 row, 0 none, -1 busy/error */
    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(d, sql, -1, &q, NULL) != SQLITE_OK) {
        int b = q_busy(sqlite3_extended_errcode(d));
        if (q) sqlite3_finalize(q);
        return b ? -2 : -1;
    }
    sqlite3_bind_int(q, 1, a);
    if (s) sqlite3_bind_text(q, 2, s, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(q), r;
    if (rc == SQLITE_ROW) {
        *out = sqlite3_column_int(q, 0);
        r = 1;
    }
    else if (rc == SQLITE_DONE) r = 0;
    else r = q_busy(sqlite3_extended_errcode(d)) ? -2 : -1;
    sqlite3_finalize(q);
    return r;
}
/* 1-based position of LIST_SONG_0 row `base_id` in ID order (what a type-0 jump takes), if it is still `path`:
 * >0 the position, 0 the row is gone or now another song, -1 couldn't tell (busy/error). */
int mdb_queue_ord(int base_id, const char *path) {
    sqlite3 *d = qdb();
    if (!d || !path || base_id <= 0) return -1;
    int same = 0, ord = 0;
    int r = q_int(d, "SELECT PATH=?2 FROM LIST_SONG_0 WHERE ID=?1;", base_id, path, &same);
    if (r < 0) return -1;
    if (r == 0 || !same) return 0;
    if (q_int(d, "SELECT COUNT(*) FROM LIST_SONG_0 WHERE ID<=?1;", base_id, NULL, &ord) != 1) return -1;
    return ord;
}
int mdb_upnext(int shuffle, int cur_pos_id, const char *cur_path, mdb_qrow_t *out, int cap, int *more) {
    if (more) *more = 0;
    if (!out || cap < 1) return MDB_UPNEXT_ERROR;
    sqlite3 *d = qdb();
    if (!d) return MDB_UPNEXT_ERROR;
    #define QI(sql, a, s, outp) do { int _r = q_int(d, sql, a, s, outp); if(_r == -2) return MDB_UPNEXT_BUSY; if(_r < 0) return MDB_UPNEXT_ERROR; got = _r; } while(0)
    int got = 0, n0 = 0, n3 = 0, tid = 0, start = 0, left = 0;
    QI("SELECT COUNT(*) FROM LIST_SONG_0;", 0, NULL, &n0);
    if (n0 == 0) return MDB_UPNEXT_EMPTY;
    /* the current song: the a2 pos_id, else the path when exactly one queue row has it */
    if (cur_pos_id > 0) tid = cur_pos_id;
    else if (cur_path && cur_path[0]) {
        int c = 0;
        QI("SELECT COUNT(*) FROM (SELECT 1 FROM LIST_SONG_0 WHERE PATH=?2 LIMIT 2) WHERE ?1=?1;", 0, cur_path, &c);
        if (c != 1) return MDB_UPNEXT_NOTFOUND;
        QI("SELECT ID FROM LIST_SONG_0 WHERE PATH=?2 AND ?1=?1;", 0, cur_path, &tid);
    }
    if (tid <= 0) return MDB_UPNEXT_NOTFOUND;
    const char *rows_sql;
    if (shuffle) {
        QI("SELECT COUNT(*) FROM LIST_SONG_3;", 0, NULL, &n3);
        if (n3 == 0 || n3 != n0) return MDB_UPNEXT_NOTFOUND;                       /* not built yet / being rebuilt */
        int c = 0;
        QI("SELECT COUNT(*) FROM (SELECT 1 FROM LIST_SONG_3 WHERE POS_ID=?1 LIMIT 2);", tid, NULL, &c);
        if (c != 1) return MDB_UPNEXT_NOTFOUND;                                       /* not an exact permutation here */
        QI("SELECT ID FROM LIST_SONG_3 WHERE POS_ID=?1 LIMIT 1;", tid, NULL, &start);
        QI("SELECT COUNT(*) FROM LIST_SONG_3 WHERE ID>=?1;", start, NULL, &left);
        /* LIST_SONG_3 holds only the order (POS_ID): the song itself is a rowid lookup in LIST_SONG_0 per row */
        rows_sql = "SELECT R.POS_ID,S.TITLE,S.NAME,S.ARTIST,S.PATH,S.DURATION,S.ID FROM LIST_SONG_3 R "
                   "LEFT JOIN LIST_SONG_0 S ON S.ID=R.POS_ID WHERE R.ID>=?1 ORDER BY R.ID LIMIT ?2;";
    } else {
        QI("SELECT COUNT(*) FROM LIST_SONG_0 WHERE ID=?1;", tid, NULL, &got);
        if (!got) return MDB_UPNEXT_NOTFOUND;
        start = tid;
        QI("SELECT COUNT(*) FROM LIST_SONG_0 WHERE ID>=?1;", start, NULL, &left);
        rows_sql = "SELECT ID,TITLE,NAME,ARTIST,PATH,DURATION,ID FROM LIST_SONG_0 WHERE ID>=?1 ORDER BY ID LIMIT ?2;";
    }
    #undef QI
    (void)got;
    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(d, rows_sql, -1, &q, NULL) != SQLITE_OK) {
        int b = q_busy(sqlite3_extended_errcode(d));
        if (q) sqlite3_finalize(q);
        return b ? MDB_UPNEXT_BUSY : MDB_UPNEXT_ERROR;
    }
    sqlite3_bind_int(q, 1, start);
    sqlite3_bind_int(q, 2, cap);
    int n = 0, rc, first_ord = 0;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW && n < cap) {
        mdb_qrow_t *r = &out[n];
        memset(r, 0, sizeof *r);
        r->base_id = sqlite3_column_int(q, 0);
        if ((n == 0 && r->base_id != tid) || sqlite3_column_type(q, 6) == SQLITE_NULL) {
            sqlite3_finalize(q);
            return MDB_UPNEXT_NOTFOUND;
        }   /* a shuffle row with no song: being rebuilt */
        const char *t = (const char *)sqlite3_column_text(q, 1);
        if (!t || !t[0]) t = (const char *)sqlite3_column_text(q, 2);
        const char *p = (const char *)sqlite3_column_text(q, 4);
        if (!t || !t[0]) {
            const char *sl = p ? strrchr(p, '/') : NULL;
            t = sl ? sl + 1 : p;
        }
        snprintf(r->title, sizeof r->title, "%s", t ? t : "");
        const char *ar = (const char *)sqlite3_column_text(q, 3);
        snprintf(r->artist, sizeof r->artist, "%s", ar ? ar : "");
        snprintf(r->path, sizeof r->path, "%s", p ? p : "");
        sqlite3_int64 dm = sqlite3_column_int64(q, 5);
        r->dur_ms = (dm > 0 && dm <= 2147483647) ? (int)dm : 0;
        n++;
    }
    int busy = (rc != SQLITE_ROW && rc != SQLITE_DONE) && q_busy(sqlite3_extended_errcode(d));
    sqlite3_finalize(q);
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) return busy ? MDB_UPNEXT_BUSY : MDB_UPNEXT_ERROR;
    if (n == 0) return MDB_UPNEXT_NOTFOUND;
    /* sequential: positions are consecutive from the current one (IDs ascend); shuffle: found when tapped
     * (mdb_queue_ord), so the list never pays for a count per row */
    if (!shuffle) {
        if (q_int(d, "SELECT COUNT(*) FROM LIST_SONG_0 WHERE ID<=?1;", tid, NULL, &first_ord) != 1) return MDB_UPNEXT_BUSY;
        for (int i = 0; i < n; i++) out[i].ord = first_ord + i;
    }
    if (more) *more = left > n ? left - n : 0;
    return n;
}
/* Is (base_id, ord, path) still exactly that row of the live queue? 1 = yes, 0 = no, -1 = couldn't tell. */
int mdb_queue_row_valid(int base_id, int ord, const char *path) {
    int o = mdb_queue_ord(base_id, path);
    return o < 0 ? -1 : o == ord;
}

/* The player's own saved play mode (SYSCONFIG.PLAY_MODE, 0..4), -1 if unreadable. Only meaningful while diskOS has
 * never set a mode: the player loads it at start, and diskOS's 0102 sends override it from then on. */
int mdb_sysconfig_play_mode(void) {
    sqlite3 *c = NULL;
    int v = -1;
    if (sqlite3_open_v2(MDB_SYSCONFIG_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 200);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "SELECT PLAY_MODE FROM SYSCONFIG WHERE ID=1;", -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER) {
                int x = sqlite3_column_int(st, 0);
                if (x >= 0 && x <= 4) v = x;
            }
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return v;
}

/* ---- Date & Time: the stock player's automatic time switch (SYSCONFIG.AUTO_TIME) -------------------------------
 * RE (V2.57 mq_player): the player loads AUTO_TIME from SYSCONFIG only when it starts (row loader 0x4eb47c ->
 * settings byte 68), and when Wi-Fi gets an address it runs its timezone lookup (ipinfo.io) + ntpdate + ntpd only if
 * that byte is set (0x4bde78). There is no command to change it live, so a change here applies from the player's
 * next start. Returns 0/1, or -1 when unreadable. */
/* 0/1 of a SYSCONFIG on/off column the player owns, -1 when unreadable (missing, locked, NULL, other value).
 * `sql` is a fixed literal chosen by the caller, never built from input. */
static int sysconfig_flag(const char *sql) {
    sqlite3 *c = NULL;
    int v = -1;
    if (sqlite3_open_v2(MDB_SYSCONFIG_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 200);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, sql, -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER) {
                int x = sqlite3_column_int(st, 0);
                if (x == 0 || x == 1) v = x;
            }
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return v;
}
/* Play Through Folders (0687 -> SYSCONFIG.FOLDER_JUMP, default 0; docs/COMMAND_MAP.md V2.57 preference setters) */
int mdb_sysconfig_folder_jump(void) {
    return sysconfig_flag("SELECT FOLDER_JUMP FROM SYSCONFIG WHERE ID=1;");
}
/* the player's UI language index (stock uses it to pick the iTunes storefront for online covers) */
int mdb_sysconfig_language(void) {
    sqlite3 *c = NULL;
    int v = -1;
    if (sqlite3_open_v2(MDB_SYSCONFIG_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 200);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "SELECT LANGUAGE FROM SYSCONFIG WHERE ID=1;", -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER) {
                int x = sqlite3_column_int(st, 0);
                if (x >= 0 && x < 64) v = x;
            }
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return v;
}
int mdb_sysconfig_auto_time(void) {
    sqlite3 *c = NULL;
    int v = -1;
    if (sqlite3_open_v2(MDB_SYSCONFIG_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 200);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "SELECT AUTO_TIME FROM SYSCONFIG WHERE ID=1;", -1, &st, NULL) == SQLITE_OK) {
            if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER) {
                int x = sqlite3_column_int(st, 0);
                if (x == 0 || x == 1) v = x;
            }
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return v;
}
/* 0 = written and read back, -1 = not (the player may hold the database: bounded wait, never forced) */
int mdb_sysconfig_set_auto_time(int on) {
    sqlite3 *c = NULL;
    int ok = -1;
    on = on ? 1 : 0;
    if (sqlite3_open_v2(MDB_SYSCONFIG_PATH, &c, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 1500);
        sqlite3_stmt *st;
        if (sqlite3_prepare_v2(c, "UPDATE SYSCONFIG SET AUTO_TIME=? WHERE ID=1;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int(st, 1, on);
            if (sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(c) == 1) ok = 0;
            sqlite3_finalize(st);
        }
    }
    if (c) sqlite3_close(c);
    return (ok == 0 && mdb_sysconfig_auto_time() == on) ? 0 : -1;
}

/* Fork-specific queue, file tools and radial EQ, retained with card leases. */
__attribute__((unused)) static int pl_is_queue(sqlite3 *d, long pid) {
    sqlite3_stmt *st;
    int q = 0;
    if (pid <= 0 || sqlite3_prepare_v2(d, "SELECT 1 FROM PLAYLIST_INFO WHERE ID=? AND NAME='Queue' LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    q = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return q;
}
static int peq_tok_tenths(const char *js, const jsmntok_t *t, int *out) {   /* "-3.25" -> -33 (rounded) */
    const char *p = js + t->start, *end = js + t->end;
    int neg = 0;
    long ip = 0, fr = 0, fd = 0;
    if (p < end && *p == '-') {
        neg = 1;
        p++;
    }
    if (p >= end || *p < '0' || *p > '9') return 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (ip < 100000) ip = ip * 10 + (*p - '0');
        p++;
    }
    if (p < end && *p == '.') {
        p++;
        while (p < end && *p >= '0' && *p <= '9') {
            if (fd < 2) {
                fr = fr * 10 + (*p - '0');
                fd++;
            }
            p++;
        }
    }
    if (p != end) return 0;
    if (fd == 1) fr *= 10;                                  /* hundredths */
    long v = ip * 10 + (fr + 5) / 10;
    if (v > 1000) return 0;
    *out = (int)(neg ? -v : v);
    return 1;
}
static int mdb_get_peq_on(sqlite3 *d, int style_preset, double *master_out, int *tenths_out, int *freq_out, int *editable_out, double *q_out) {
    static const int GFREQ[10] = {32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000};
    for (int i = 0; i < 10; i++) {
        if (tenths_out) tenths_out[i] = 0;
        if (freq_out) freq_out[i] = GFREQ[i];
        if (q_out) q_out[i] = 0.7;
    }
    if (master_out) *master_out = 0;
    if (editable_out) *editable_out = 1;
    if (!d) return -1;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT MASTER_GAIN, PARAMS_JSON FROM PEQ WHERE STYLE_PRESET=?;", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, style_preset);
    int rc = sqlite3_step(st), found = 0, ed = 1;
    if (rc == SQLITE_ROW) {
        found = 1;
        if (master_out) *master_out = sqlite3_column_double(st, 0);
        const char *js = (const char *)sqlite3_column_text(st, 1);
        int jlen = js ? sqlite3_column_bytes(st, 1) : 0;
        if (js) {
            jsmn_parser jp;
            jsmntok_t tok[256];
            jsmn_init(&jp);
            int nt = jsmn_parse(&jp, js, jlen, tok, (unsigned)(sizeof tok / sizeof tok[0]));
            if (nt < 1 || tok[0].type != JSMN_ARRAY || tok[0].size != 10) ed = 0;
            else {
                int ti = 1;
                for (int band = 0; band < 10; band++) {
                    if (ti >= nt || tok[ti].type != JSMN_OBJECT) {
                        ed = 0;
                        break;
                    }
                    int nf = tok[ti].size, seen = 0;
                    ti++;
                    for (int f = 0; f < nf && ti + 1 < nt; f++) {
                        const jsmntok_t *k = &tok[ti], *val = &tok[ti + 1];
                        long v;
                        int tv;
                        if (val->type == JSMN_OBJECT || val->type == JSMN_ARRAY) {
                            ed = 0;
                            ti += 2;
                            continue;
                        }
                        if (peq_key_is(js, k, "filterType")) {
                            if ((seen&1) || val->type != JSMN_PRIMITIVE || !peq_tok_int(js, val, &v) || v != 0) ed = 0;
                            seen |= 1;
                        }
                        else if (peq_key_is(js, k, "frequency")) {
                            if (!(seen&2) && val->type == JSMN_PRIMITIVE && peq_tok_int(js, val, &v) && v >= 20 && v <= 20000) {
                                if (freq_out) freq_out[band] = (int)v;
                            } else ed = 0;
                            seen |= 2;
                        }
                        else if (peq_key_is(js, k, "qValue")) {
                            int len = val->end-val->start;
                            double q = (len == 3 && !strncmp(js+val->start, "0.7", 3)) || (len == 4 && !strncmp(js+val->start, "0.70", 4)) ? 0.7 :
                                len == 4 && !strncmp(js+val->start, "0.71", 4) ? 0.71 : 0;
                            if ((seen&4) || val->type != JSMN_STRING || !q) ed = 0;
                            else if (q_out) q_out[band] = q;
                            seen |= 4;
                        }
                        else if (peq_key_is(js, k, "gain")) {
                            if (!(seen&8) && val->type == JSMN_STRING && peq_tok_tenths(js, val, &tv) && tv >= -120 && tv <= 120) {
                                if (tenths_out) tenths_out[band] = tv;
                            } else ed = 0;
                            seen |= 8;
                        }
                        else if (peq_key_is(js, k, "position")) {
                            if ((seen&16) || !peq_tok_int(js, val, &v) || v != band) ed = 0;
                            seen |= 16;
                        }
                        else ed = 0; /* Do not discard an unrecognized filter parameter on edit. */
                        ti += 2;
                    }
                    if ((seen&15) != 15) ed = 0;
                }
            }
        } else ed = 0;
    }
    sqlite3_finalize(st);
    if (editable_out) *editable_out = ed;
    if (!found && rc != SQLITE_DONE) return -1;
    return found;
}
static int mdb_get_peq_ex_leased(int p, double *m, int *g, int *hz, int *ed, double *q) {
    return mdb_get_peq_on(db_read(), p, m, g, hz, ed, q);
}
/* Worker-only snapshot: no shared connection, schema writes or four-second wait. */
int mdb_get_peq_readonly(int p, double *m, int *g, int *hz, int *ed, double *q) {
    if (!sd_io_begin()) return -1;
    sqlite3 *d = NULL;
    int rc = -1;
    if (sqlite3_open_v2(DB_PATH, &d, SQLITE_OPEN_READONLY|SQLITE_OPEN_FULLMUTEX, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(d, 50);
        rc = mdb_get_peq_on(d, p, m, g, hz, ed, q);
    }
    if (d) sqlite3_close(d);
    sd_io_end();
    return rc;
}
int mdb_song_accent_readonly(const char *path) {
    if (!path || !*path || !sd_io_begin()) return 0;
    sqlite3 *d = NULL;
    sqlite3_stmt *st = NULL;
    int rgb = 0;
    if (sqlite3_open_v2(DB_PATH, &d, SQLITE_OPEN_READONLY|SQLITE_OPEN_FULLMUTEX, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(d, 50);
        if (sqlite3_prepare_v2(d, "SELECT ACCENT FROM SONG WHERE PATH=? LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
            if (sqlite3_step(st) == SQLITE_ROW) rgb = sqlite3_column_int(st, 0);
        }
    }
    if (st) sqlite3_finalize(st);
    if (d) sqlite3_close(d);
    sd_io_end();
    return rgb;
}
int mdb_get_peq_ex(int style_preset, double *master_out, int *tenths_out, int *freq_out, int *editable_out, double *q_out) {
    if (!sd_io_begin()) return -1;
    int result = mdb_get_peq_ex_leased(style_preset, master_out, tenths_out, freq_out, editable_out, q_out);
    sd_io_end();
    return result;
}
static int mdb_playlist_add_folder_leased(long pid, const char *dir) {
    if (pid <= 0 || !dir || !dir[0]) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    char pat[700];
    size_t k = 0;                                   /* dir + "/%", with LIKE's specials escaped */
    for (const char *p = dir; *p && k < sizeof pat - 4; p++) {
        if (*p == '%' || *p == '_' || *p == '\\') pat[k++] = '\\';
        pat[k++] = *p;
    }
    pat[k++] = '/';
    pat[k++] = '%';
    pat[k] = 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "INSERT OR IGNORE INTO CUSTOM_PLAYLIST (" PL_COLS ") SELECT ?," PL_SRC " FROM SONG WHERE PATH LIKE ? ESCAPE '\\' AND lower(PATH) NOT LIKE '%.m4b' ORDER BY PATH;",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    sqlite3_bind_text(st, 2, pat, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE) ? sqlite3_changes(d) : 0;
}
int mdb_playlist_add_folder(long pid, const char *dir) {
    if (!sd_io_begin()) return 0;
    int result = mdb_playlist_add_folder_leased(pid, dir);
    sd_io_end();
    return result;
}
static int mdb_folder_rows_leased(const char *dir, void (*cb)(void *ud, const char *path, const char *title, const char *artist, const char *album, long dur), void *ud) {
    if (!dir || !dir[0] || !cb) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    char pat[700];
    size_t k = 0;
    for (const char *p = dir; *p && k < sizeof pat - 4; p++) {
        if (*p == '%' || *p == '_' || *p == '\\') pat[k++] = '\\';
        pat[k++] = *p;
    }
    pat[k++] = '/';
    pat[k++] = '%';
    pat[k] = 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT PATH, IFNULL(TITLE,IFNULL(NAME,'')), IFNULL(ARTIST,''), IFNULL(ALBUM,''), IFNULL(DURATION,0) "
                             "FROM SONG WHERE PATH LIKE ? ESCAPE '\\' ORDER BY PATH;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, pat, -1, SQLITE_TRANSIENT);
    int n = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        cb(ud, (const char *)sqlite3_column_text(st, 0), (const char *)sqlite3_column_text(st, 1),
           (const char *)sqlite3_column_text(st, 2), (const char *)sqlite3_column_text(st, 3), (long)sqlite3_column_int64(st, 4));
        n++;
    }
    sqlite3_finalize(st);
    return n;
}
int mdb_folder_rows(const char *dir, void (*cb)(void *ud, const char *path, const char *title, const char *artist, const char *album, long dur), void *ud) {
    if (!sd_io_begin()) return 0;
    int result = mdb_folder_rows_leased(dir, cb, ud);
    sd_io_end();
    return result;
}
/* Every SONG row under dir, as exact IDs in file order (CUE/ISO sub-tracks each once, in track order). The caller frees
 * *out. Returns the count, 0 for none, -1 on a database or memory failure (never a silently partial list). */
#define MDB_FOLDER_IDS_MAX 20000
static int mdb_folder_ids_leased(const char *dir, int **out) {
    *out = NULL;
    if (!dir || !dir[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return -1;
    char pat[700];
    size_t k = 0;
    for (const char *p = dir; *p && k < sizeof pat - 4; p++) {
        if (*p == '%' || *p == '_' || *p == '\\') pat[k++] = '\\';
        pat[k++] = *p;
    }
    pat[k++] = '/';
    pat[k++] = '%';
    pat[k] = 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH LIKE ? ESCAPE '\\' ORDER BY PATH, IFNULL(TRACK,0), ID;", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, pat, -1, SQLITE_TRANSIENT);
    int n = 0, room = 0, *ids = NULL, rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        if (n == room) {
            int r = room ? room * 2 : 256;
            if (r > MDB_FOLDER_IDS_MAX) r = MDB_FOLDER_IDS_MAX;
            int *m = r > room ? realloc(ids, sizeof *m * (size_t)r) : NULL;
            if (!m) {
                sqlite3_finalize(st);
                free(ids);
                return -1;
            }    /* out of memory or over the ceiling: say so */
            ids = m;
            room = r;
        }
        ids[n++] = sqlite3_column_int(st, 0);
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) {
        free(ids);
        return -1;
    }
    *out = ids;
    return n;
}
int mdb_folder_ids(const char *dir, int **out) {
    if (!sd_io_begin()) {
        *out = NULL;
        return -1;
    }
    int result = mdb_folder_ids_leased(dir, out);
    sd_io_end();
    return result;
}
static int mdb_song_by_path_leased(const char *path, mdb_song_t *out) {
    if (!path || !path[0] || !out) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT ID, IFNULL(TITLE,IFNULL(NAME,'')), IFNULL(ARTIST,''), IFNULL(ALBUM,''), IFNULL(DURATION,0) FROM SONG WHERE PATH=? LIMIT 1;",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        memset(out, 0, sizeof *out);
        found = 1;
        out->id = sqlite3_column_int(st, 0);
        snprintf(out->title, sizeof out->title, "%s", (const char *)sqlite3_column_text(st, 1));
        snprintf(out->artist, sizeof out->artist, "%s", (const char *)sqlite3_column_text(st, 2));
        snprintf(out->album, sizeof out->album, "%s", (const char *)sqlite3_column_text(st, 3));
        out->dur_ms = sqlite3_column_int(st, 4);
    }
    sqlite3_finalize(st);
    return found;
}
int mdb_song_by_path(const char *path, mdb_song_t *out) {
    if (!sd_io_begin()) return 0;
    int result = mdb_song_by_path_leased(path, out);
    sd_io_end();
    return result;
}
static int mdb_song_rates_leased(const char *path, int *bitrate, int *srate) {
    if (bitrate) *bitrate = 0;
    if (srate) *srate = 0;
    if (!path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(BIT_RATE,0), IFNULL(SAMPLE_RATE,0) FROM SONG WHERE PATH=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
    int ok = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        ok = 1;
        if (bitrate) *bitrate = sqlite3_column_int(st, 0);
        if (srate) *srate = sqlite3_column_int(st, 1);
    }
    sqlite3_finalize(st);
    return ok;
}
int mdb_song_rates(const char *path, int *bitrate, int *srate) {
    if (!sd_io_begin()) return 0;
    int result = mdb_song_rates_leased(path, bitrate, srate);
    sd_io_end();
    return result;
}
static int mdb_is_favorite_path_leased(const char *path) {
    if (!path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    int r = 0;
    if (sqlite3_prepare_v2(d, "SELECT 1 FROM MY_LOVE WHERE PATH=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
    r = sqlite3_step(st) == SQLITE_ROW;
    sqlite3_finalize(st);
    return r;
}
int mdb_is_favorite_path(const char *path) {
    if (!sd_io_begin()) return 0;
    int result = mdb_is_favorite_path_leased(path);
    sd_io_end();
    return result;
}
static int mdb_set_favorite_path_leased(const char *path, int on) {
    if (!path || !path[0]) return 0;
    sqlite3 *d = db();
    if (!d) return 0;
    sqlite3_stmt *st;
    if (!on) {
        if (sqlite3_prepare_v2(d, "DELETE FROM MY_LOVE WHERE PATH=?;", -1, &st, NULL) != SQLITE_OK) return 0;
        sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(st);
        sqlite3_finalize(st);
        return rc == SQLITE_DONE;
    }
    if (mdb_is_favorite_path(path)) return 1;
    char cols[1500] = "";
    size_t cl = 0;
    if (sqlite3_prepare_v2(d, "SELECT name FROM pragma_table_info('MY_LOVE') WHERE name IN (SELECT name FROM pragma_table_info('SONG')) AND name<>'ID';",
                          -1, &st, NULL) != SQLITE_OK) return 0;
    while (sqlite3_step(st) == SQLITE_ROW && cl < sizeof cols - 80) {
        const char *c = (const char *)sqlite3_column_text(st, 0);
        int ok = 1;
        for (const char *q = c; *q; q++) if (!((*q >= 'A' && *q <= 'Z') || (*q >= 'a' && *q <= 'z') || (*q >= '0' && *q <= '9') || *q == '_')) ok = 0;
        if (ok) cl += (size_t)snprintf(cols + cl, sizeof cols - cl, "%s%s", cl ? "," : "", c);
    }
    sqlite3_finalize(st);
    if (!cl || !strstr(cols, "PATH")) return 0;
    char sql[3200];
    snprintf(sql, sizeof sql, "INSERT INTO MY_LOVE (%s) SELECT %s FROM SONG WHERE PATH=? LIMIT 1;", cols, cols);
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE && sqlite3_changes(d) > 0;
}
int mdb_set_favorite_path(const char *path, int on) {
    if (!sd_io_begin()) return 0;
    int result = mdb_set_favorite_path_leased(path, on);
    sd_io_end();
    return result;
}
static int mdb_playlist_index_of_leased(long pid, const char *path) {
    if (pid <= 0 || !path || !path[0]) return 0;
    sqlite3 *d = db_read();
    if (!d) return 0;
    sqlite3_stmt *st;
    char isql[160];
    snprintf(isql, sizeof isql, "SELECT PATH FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=? ORDER BY %s;", "ID");
    if (sqlite3_prepare_v2(d, isql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, pid);
    int i = 0, at = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        i++;
        const char *p = (const char *)sqlite3_column_text(st, 0);
        if (p && !strcmp(p, path)) {
            at = i;
            break;
        }
    }
    sqlite3_finalize(st);
    return at;
}
int mdb_playlist_index_of(long pid, const char *path) {
    if (!sd_io_begin()) return 0;
    int result = mdb_playlist_index_of_leased(pid, path);
    sd_io_end();
    return result;
}
static int mdb_listsong0_paths_leased(char (*out)[256], int cap) {
    sqlite3 *d = db_read();
    if (!d || cap <= 0) return 0;
    sqlite3_stmt *st;
    int n = 0;
    if (sqlite3_prepare_v2(d, "SELECT PATH FROM LIST_SONG_0 ORDER BY ID;", -1, &st, NULL) != SQLITE_OK) return 0;
    while (n < cap && sqlite3_step(st) == SQLITE_ROW) {
        const char *p = (const char *)sqlite3_column_text(st, 0);
        if (p && p[0]) snprintf(out[n++], 256, "%s", p);
    }
    sqlite3_finalize(st);
    return n;
}
int mdb_listsong0_paths(char (*out)[256], int cap) {
    if (!sd_io_begin()) return 0;
    int result = mdb_listsong0_paths_leased(out, cap);
    sd_io_end();
    return result;
}
static int mdb_reserved_slot_set_paths_leased(char (*paths)[256], int n, int *have_first) {
    if (have_first) *have_first = 0;
    sqlite3 *d = db();
    if (!d || n <= 0) return 0;
    if (sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) return 0;
    int ok = 1, w = 0;
    if (sqlite3_exec(d, "INSERT OR IGNORE INTO CUSTOM_PLAYLIST_INDEX (LIST_ID,LIST_NAME,M3U_PATH) VALUES ("
                       XSTR(DISKOS_RSV_LISTID) ",'diskos-book','');", 0, 0, 0) != SQLITE_OK) ok = 0;
    if (ok && sqlite3_exec(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=" XSTR(DISKOS_RSV_LISTID) ";", 0, 0, 0) != SQLITE_OK) ok = 0;
    sqlite3_stmt *st = NULL;
    if (ok && sqlite3_prepare_v2(d,
        "INSERT OR IGNORE INTO CUSTOM_PLAYLIST (PLAYLIST_ID,PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,ALBUM_ARTIST) "
        "SELECT " XSTR(DISKOS_RSV_LISTID) ",PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,"
        "(CASE WHEN DURATION>0 THEN DURATION ELSE 86400000 END),ALBUM_ARTIST FROM SONG WHERE PATH=? LIMIT 1;", -1, &st, NULL) != SQLITE_OK) ok = 0;
    for (int i = 0; ok && i < n; i++) {
        sqlite3_reset(st);
        sqlite3_bind_text(st, 1, paths[i], -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) != SQLITE_DONE) {
            ok = 0;
            break;
        }
        if (sqlite3_changes(d) > 0) {
            w++;
            if (i == 0 && have_first) *have_first = 1;
        }
    }
    if (st) sqlite3_finalize(st);
    if (ok && w > 0 && sqlite3_exec(d, "COMMIT;", 0, 0, 0) == SQLITE_OK) return w;
    sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
    if (have_first) *have_first = 0;
    return 0;
}
int mdb_reserved_slot_set_paths(char (*paths)[256], int n, int *have_first) {
    if (!sd_io_begin()) return 0;
    int result = mdb_reserved_slot_set_paths_leased(paths, n, have_first);
    sd_io_end();
    return result;
}
/* A file or folder was renamed/moved on the card: carry everything that remembers it by PATH along, so the songs keep
 * their IDs (favourites, resume, accent) and their play counts, book bookmarks and playlist places after the rescan.
 * One transaction; returns the playlist rows changed (as before), or 0 if nothing could be updated. */
#define MOVED_WHERE(col) " WHERE (" col " = ?1 OR substr(" col ", 1, length(?1) + 1) = ?1 || '/')"
#define MOVED_SET(col) col " = ?2 || substr(" col ", length(?1) + 1)"
static int moved_exec(sqlite3 *d, const char *sql, const char *oldp, const char *newp, int *changes) {
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, sql, -1, &st, NULL) != SQLITE_OK) return 1;   /* a table this database doesn't have: nothing to move */
    sqlite3_bind_text(st, 1, oldp, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, newp, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return 0;
    if (changes) *changes = sqlite3_changes(d);
    return 1;
}
static int mdb_playlist_paths_moved_leased(const char *oldp, const char *newp) {
    sqlite3 *d = db();
    if (!d || !oldp || !newp || !oldp[0]) return 0;
    int pl = 0, ok = sqlite3_exec(d, "BEGIN IMMEDIATE;", 0, 0, 0) == SQLITE_OK;
    if (!ok) return 0;
    ok = moved_exec(d, "UPDATE CUSTOM_PLAYLIST SET " MOVED_SET("PATH") MOVED_WHERE("PATH") " AND PLAYLIST_ID<>" XSTR(DISKOS_RSV_LISTID) ";", oldp, newp, &pl)
      && moved_exec(d, "UPDATE SONG SET " MOVED_SET("PATH") MOVED_WHERE("PATH") ";", oldp, newp, NULL)
      && moved_exec(d, "UPDATE MY_LOVE SET " MOVED_SET("PATH") MOVED_WHERE("PATH") ";", oldp, newp, NULL)
      && moved_exec(d, "UPDATE OR REPLACE PLAY_STATS SET " MOVED_SET("PATH") MOVED_WHERE("PATH") ";", oldp, newp, NULL)
      && moved_exec(d, "UPDATE OR IGNORE BOOKS SET " MOVED_SET("PATH") MOVED_WHERE("PATH") ";", oldp, newp, NULL)
      && moved_exec(d, "UPDATE OR REPLACE BOOK_PROGRESS SET " MOVED_SET("BOOK_KEY") MOVED_WHERE("BOOK_KEY") ";", oldp, newp, NULL)
      && moved_exec(d, "UPDATE BOOK_PROGRESS SET " MOVED_SET("MEMBER_PATH") MOVED_WHERE("MEMBER_PATH") ";", oldp, newp, NULL);
    if (!ok || sqlite3_exec(d, "COMMIT;", 0, 0, 0) != SQLITE_OK) {
        sqlite3_exec(d, "ROLLBACK;", 0, 0, 0);
        return 0;
    }
    return pl;
}
int mdb_playlist_paths_moved(const char *oldp, const char *newp) {
    if (!sd_io_begin()) return 0;
    int result = mdb_playlist_paths_moved_leased(oldp, newp);
    sd_io_end();
    return result;
}
static int mdb_playlist_paths_removed_leased(const char *p) {
    sqlite3 *d = db();
    if (!d || !p || !p[0]) return 0;
    sqlite3_stmt *st;
    if (sqlite3_prepare_v2(d, "DELETE FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID<>" XSTR(DISKOS_RSV_LISTID)
                             " AND (PATH = ?1 OR substr(PATH, 1, length(?1) + 1) = ?1 || '/');", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, p, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_changes(d) : 0;
}
int mdb_playlist_paths_removed(const char *p) {
    if (!sd_io_begin()) return 0;
    int result = mdb_playlist_paths_removed_leased(p);
    sd_io_end();
    return result;
}

/* A's editable queue uses exact SONG identities; one CUE/ISO path can name many songs. */
int mdb_queue_path_ids(const char *path, int *ids, int cap) {
    if (!path || !ids || cap <= 0 || !sd_io_begin()) return 0;
    sqlite3 *d = db_read();
    sqlite3_stmt *st = NULL;
    int n = 0, rc = SQLITE_ERROR;
    if (d && sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=? AND lower(PATH) NOT LIKE '%.m4b' ORDER BY TRACK,ID;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            if (n >= cap) {
                n = -1;
                break;
            }
            ids[n++] = sqlite3_column_int(st, 0);
        }
        if (rc != SQLITE_DONE) n = -1;
    }
    if (st) sqlite3_finalize(st);
    sd_io_end();
    return n;
}
int mdb_queue_song(int id, char *path, int cap, mdb_song_t *out) {
    if (!path || cap <= 0 || !out || !sd_io_begin()) return 0;
    sqlite3 *d = db_read_wait(QUEUE_READ_WAIT_MS);
    sqlite3_stmt *st = NULL;
    int ok = 0;
    if (d && sqlite3_prepare_v2(d, "SELECT PATH,TITLE,ARTIST,DURATION,TRACK,DISC,IS_CUE,IS_ISO FROM SONG WHERE ID=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, id);
        if (sqlite3_step(st) == SQLITE_ROW) {
            memset(out, 0, sizeof *out);
            out->id = id;
            snprintf(path, (size_t)cap, "%s", colt(st, 0));
            snprintf(out->title, sizeof out->title, "%s", colt(st, 1));
            snprintf(out->artist, sizeof out->artist, "%s", colt(st, 2));
            out->dur_ms = sqlite3_column_int(st, 3);
            out->track = sqlite3_column_int(st, 4);
            out->disc = sqlite3_column_int(st, 5);
            out->is_cue = sqlite3_column_int(st, 6);
            out->is_iso = sqlite3_column_int(st, 7);
            ok = 1;
        }
    }
    if (st) sqlite3_finalize(st);
    sd_io_end();
    return ok;
}
int mdb_queue_live_ids(int *out, int cap) {
    if (!out || cap <= 0 || !sd_io_begin()) return -1;
    /* One statement for the whole list (not one lookup per row), in the player's list order. Every row must match
     * exactly one song on the same identity as before (PATH, TRACK IS, IS_CUE IS, IS_ISO IS): none or several, or more
     * rows than fit, is an error, never a silently shorter or guessed list. */
    sqlite3 *d = db_read_wait(QUEUE_READ_WAIT_MS);
    sqlite3_stmt *st = NULL;
    int n = 0, rc = SQLITE_ERROR, ok = 0;
    if (d && sqlite3_prepare_v2(d,
        "SELECT COUNT(S.ID),MIN(S.ID) FROM LIST_SONG_0 L LEFT JOIN SONG S ON S.PATH=L.PATH AND S.TRACK IS L.TRACK "
        "AND S.IS_CUE IS L.IS_CUE AND S.IS_ISO IS L.IS_ISO GROUP BY L.ID ORDER BY L.ID;", -1, &st, NULL) == SQLITE_OK) {
        ok = 1;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            if (sqlite3_column_int(st, 0) != 1 || n >= cap) {
                ok = 0;
                break;
            }
            out[n++] = sqlite3_column_int(st, 1);
        }
        if (ok && rc != SQLITE_DONE) ok = 0;
    }
    if (st) sqlite3_finalize(st);
    sd_io_end();
    return ok ? n : -1;
}
/* The playing song's SONG.ID on connection d; *busy = the database was locked (the answer is unknown, not "none"). */
static int queue_current_id_on(sqlite3 *d, const char *path, int pos, const char *title, int *busy) {
    sqlite3_stmt *st = NULL;
    int id = 0, hits = 0, rc;
    if (d && pos > 0 && sqlite3_prepare_v2(d,
        "SELECT S.ID FROM SONG S JOIN LIST_SONG_0 L ON S.PATH=L.PATH AND S.TRACK IS L.TRACK AND S.IS_CUE IS L.IS_CUE AND S.IS_ISO IS L.IS_ISO WHERE L.ID=?1 AND L.PATH=?2 AND IFNULL(L.TITLE,'')=?3;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, pos);
        sqlite3_bind_text(st, 2, path, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(st, 3, title ? title : "", -1, SQLITE_TRANSIENT);
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            id = sqlite3_column_int(st, 0);
            hits++;
        }
        if (rc != SQLITE_DONE) {
            hits = 0;
            if (busy && (rc == SQLITE_BUSY || rc == SQLITE_LOCKED)) *busy = 1;
        }
        sqlite3_finalize(st);
        st = NULL;
    }
    /* A plain file can be resolved without pos_id; an ambiguous subtrack cannot. */
    if (hits != 1 && d && sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=?;", -1, &st, NULL) == SQLITE_OK) {
        hits = 0;
        sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            id = sqlite3_column_int(st, 0);
            hits++;
        }
        if (rc != SQLITE_DONE) {
            hits = 0;
            if (busy && (rc == SQLITE_BUSY || rc == SQLITE_LOCKED)) *busy = 1;
        }
    }
    if (st) sqlite3_finalize(st);
    return hits == 1 ? id : 0;
}
int mdb_queue_current_id(const char *path, int pos, const char *title) {
    if (!path || !sd_io_begin()) return 0;
    int id = queue_current_id_on(db_read_wait(QUEUE_READ_WAIT_MS), path, pos, title, NULL);
    sd_io_end();
    return id;
}
/* For the UI loop: its own short-lived read-only connection with a 50 ms lock wait (never the shared one, whose
 * 4 s wait and mutex a scan or a worker can hold). Returns -1 when the database was busy: keep the last answer. */
int mdb_queue_current_id_quick(const char *path, int pos, const char *title) {
    if (!path || !sd_io_begin()) return -1;
    sqlite3 *c = NULL;
    int id = -1, busy = 0;
    if (sqlite3_open_v2(DB_PATH, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 50);
        id = queue_current_id_on(c, path, pos, title, &busy);
        if (busy) id = -1;
    }
    if (c) sqlite3_close(c);
    sd_io_end();
    return id;
}
int mdb_queue_slot_set(int *ids, int n, int first) {
    if (!ids || n <= 0 || !sd_io_begin()) return 0;
    mdb_plan_t plan = {.list_type = 5, .count = n};
    plan.ids = malloc((size_t)n*sizeof *ids);
    int pos = 0;
    if (plan.ids) {
        memcpy(plan.ids, ids, (size_t)n*sizeof *ids);
        if (mdb_plan_materialize(&plan)) {
            pos = mdb_plan_pos(&plan, first);
            if (pos) memcpy(ids, plan.ids, (size_t)n*sizeof *ids);
        }
        mdb_plan_free(&plan);
    }
    sd_io_end();
    return pos;
}

int mdb_queue_resolve(const char *path, int track, int cue, int iso) {
    if (!path || !sd_io_begin()) return 0;
    sqlite3 *d = db_read_wait(QUEUE_READ_WAIT_MS);
    sqlite3_stmt *st = NULL;
    int id = 0, hits = 0;
    if (d && sqlite3_prepare_v2(d, "SELECT ID FROM SONG WHERE PATH=?1 AND IFNULL(TRACK,0)=?2 AND IFNULL(IS_CUE,0)=?3 AND IFNULL(IS_ISO,0)=?4;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(st, 2, track);
        sqlite3_bind_int(st, 3, cue);
        sqlite3_bind_int(st, 4, iso);
        int rc;
        while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
            id = sqlite3_column_int(st, 0);
            hits++;
        }
        if (rc != SQLITE_DONE) hits = 0;
    }
    if (st) sqlite3_finalize(st);
    sd_io_end();
    return hits == 1 ? id : 0;
}

/* Shutdown closes admission after stats_flush(), then polls without blocking LVGL. */
void mdb_history_hold(int hold) {
    pthread_mutex_lock(&history_mu);
    history_held = hold;
    pthread_mutex_unlock(&history_mu);
}
int mdb_history_drained(void) {
    pthread_mutex_lock(&history_mu);
    int done = history_count == 0 && !history_active;
    pthread_mutex_unlock(&history_mu);
    return done;
}
