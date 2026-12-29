/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The player side of the interface (ipc.h): playback, the queue and the sound settings, on MPD and discfw.
 *
 * MPD does the decoding and output. A worker thread has the connection to it; requests stand in line for that thread.
 * discsys (discfw.c) has the volume, which goes there directly.
 *
 * The queue stays Disco's: a play builds LIST_SONG_0 (and LIST_SONG_3, the shuffle order) in song.db with the order
 * the screens expect, and MPD only holds a small window of it: the current song, a few before and some after, topped
 * up as playback moves on. So a list of any size starts at once and MPD's own library isn't needed.
 *
 * Songs the user queued (queue.c) are lined up in that window between the current song and the rest of the list. The
 * list, its shuffle order and the place in it (g_cur) stay as they are meanwhile, so it simply goes on afterwards.
 */
#include "ipc.h"
#include "discfw.h"
#include "sysconfig.h"
#include "ma.h"
#include "musicdb.h"
#include "jsmn.h"         /* the parser itself: musicdb.c only has the header part (as ipc.c on stock) */
#include "sqlite3.h"
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define SONG_DB      DISCFW_DATA "/fiio/db/song.db"
#define SAVED_AT     DISCFW_DATA "/disco_queue_pos"
#define AHEAD        12        /* songs kept in MPD after the current one */
#define BEHIND       3
#define POS_MS       500       /* position reports while playing: Disco sees "playing" as the position moving */

enum { MODE_SEQ, MODE_SHUFFLE, MODE_REPEAT_ONE, MODE_REPEAT_ALL, MODE_SINGLE };
enum { ST_STOP, ST_PAUSE, ST_PLAY };

/* ---------------------------------------------------------------- shared with the UI thread */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static track_state_t g_state;
static struct {
    int on, speed;
    char title[160], artist[160], album[160], path[TRACK_PATH];
    long dur, pos;
    long long at_ms;
    unsigned bump, path_seq;
} g_ext;
static void (*g_rx_notify)(void);
static _Atomic unsigned g_generation;
static _Atomic int g_reconnected, g_send_err;
static _Atomic int g_vol_cap = VOL_MAX;
static int g_sent_vol = -1, g_sent_pct = -1;               /* 0..120 as Disco asked, and the percentage it became */

#define CMDS 64
enum { C_KEY, C_SEEK, C_LIST, C_AT, C_MODE, C_FAVOURITE, C_QUEUE, C_QUEUED, C_FOLLOW, C_HOLD, C_HOLD_END };
typedef struct {
    int what, a, b;
    char name[384];                                        /* C_LIST: an artist and an album can be two times 160 */
} cmd_t;
static cmd_t g_cmds[CMDS];
static int g_cmd_h, g_cmd_n;
static int g_wake[2] = { -1, -1 };

static long long mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void notify(void) {
    if (g_rx_notify) g_rx_notify();
}
static int do_volume(int v);
static int vol_cap(void) {
    return ma_send_unlimited() ? VOL_MAX : atomic_load(&g_vol_cap);
}
static void on_volume(int pct) {
    ma_send_volume_seen();
    int cap = vol_cap();
    pthread_mutex_lock(&g_mu);
    /* the same percentage we asked for: keep Disco's finer 0..120 level instead of rounding it back */
    g_state.volume = pct == g_sent_pct ? g_sent_vol : (pct * VOL_MAX + 50) / 100;
    g_state.volume_seq++;
    g_state.seq++;
    int over = g_state.volume > cap;
    pthread_mutex_unlock(&g_mu);
    if (over) do_volume(cap);                              /* the volume buttons went past Disco's maximum */
    notify();
}

/* ---------------------------------------------------------------- MPD connection (worker thread only) */
static int g_fd = -1;
static char g_in[8192];
static size_t g_in_n;

static void mpd_close(void) {
    if (g_fd >= 0) close(g_fd);
    g_fd = -1;
    g_in_n = 0;
}
/* one line without its newline; 0 = ok, -1 = connection lost (closed here) */
static int mpd_line(char *out, size_t cap) {
    for (;;) {
        char *e = memchr(g_in, '\n', g_in_n);
        if (e) {
            size_t n = (size_t)(e - g_in);
            snprintf(out, cap, "%.*s", (int)n, g_in);
            g_in_n -= n + 1;
            memmove(g_in, e + 1, g_in_n);
            return 0;
        }
        if (g_in_n == sizeof g_in) g_in_n = 0;             /* no line of ours is this long */
        ssize_t r = read(g_fd, g_in + g_in_n, sizeof g_in - g_in_n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) {
            fprintf(stderr, "mpd: connection lost\n");
            mpd_close();
            return -1;
        }
        g_in_n += (size_t)r;
    }
}
static int mpd_write(const char *s) {
    size_t n = strlen(s);
    while (n && g_fd >= 0) {
        ssize_t w = send(g_fd, s, n, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            mpd_close();
            break;
        }
        s += w;
        n -= (size_t)w;
    }
    return g_fd >= 0 ? 0 : -1;
}
/* the reply up to OK/ACK: 0 = OK, 1 = MPD refused, -1 = connection lost */
typedef void (*kv_cb)(const char *key, const char *val, void *ctx);
static int mpd_reply(kv_cb cb, void *ctx) {
    char l[4096];
    while (mpd_line(l, sizeof l) == 0) {
        if (!strcmp(l, "OK")) return 0;
        if (!strncmp(l, "ACK ", 4)) {
            fprintf(stderr, "mpd: %s\n", l);
            return 1;
        }
        char *c = strstr(l, ": ");
        if (c && cb) {
            *c = 0;
            cb(l, c + 2, ctx);
        }
    }
    return -1;
}
static int mpd_cmd(kv_cb cb, void *ctx, const char *fmt, ...) {
    char l[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(l, sizeof l - 1, fmt, ap);
    va_end(ap);
    if (g_fd < 0 || n < 0 || n >= (int)sizeof l - 1) return -1;
    strcpy(l + n, "\n");
    return mpd_write(l) == 0 ? mpd_reply(cb, ctx) : -1;
}
static int mpd_open(void) {
    const char *path = getenv("DISCO_MPD_SOCK");
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", path ? path : "/run/mpd.sock");
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct timeval tv = { 10, 0 };                         /* a hung MPD must not hold the worker forever */
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    char l[128];
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        close(fd);
        return -1;
    }
    g_fd = fd;
    g_in_n = 0;
    if (mpd_line(l, sizeof l) != 0) return -1;
    if (strncmp(l, "OK MPD ", 7)) {
        mpd_close();
        return -1;
    }
    return 0;
}

typedef struct {
    int state, songid, pos, len, rate, error, random, repeat, single;
    long elapsed, duration;
} mpd_status_t;
static void status_kv(const char *k, const char *v, void *ctx) {
    mpd_status_t *s = ctx;
    if (!strcmp(k, "state")) s->state = !strcmp(v, "play") ? ST_PLAY : !strcmp(v, "pause") ? ST_PAUSE : ST_STOP;
    else if (!strcmp(k, "songid")) s->songid = atoi(v);
    else if (!strcmp(k, "song")) s->pos = atoi(v);
    else if (!strcmp(k, "playlistlength")) s->len = atoi(v);
    else if (!strcmp(k, "elapsed")) s->elapsed = (long)(atof(v) * 1000);
    else if (!strcmp(k, "duration")) s->duration = (long)(atof(v) * 1000);
    else if (!strcmp(k, "random")) s->random = atoi(v);
    else if (!strcmp(k, "repeat")) s->repeat = atoi(v);
    else if (!strcmp(k, "single")) s->single = strcmp(v, "0") != 0;
    else if (!strcmp(k, "audio")) s->rate = atoi(v);
    else if (!strcmp(k, "error")) {
        s->error = 1;
        fprintf(stderr, "mpd: playback error: %s\n", v);
    }
}
static int mpd_status(mpd_status_t *s) {
    memset(s, 0, sizeof *s);
    s->songid = s->pos = -1;
    int rc = mpd_cmd(status_kv, s, "status");
    if (rc == 0 && s->error) mpd_cmd(NULL, NULL, "clearerror");
    return rc;
}

/* ---------------------------------------------------------------- the queue */
static sqlite3 *g_db;
static int *g_base;            /* LIST_SONG_0.ID in list order */
static int *g_order;           /* indexes into g_base in play order */
static int g_n, g_cur = -1;    /* songs, and the current place in g_order */
static int g_mode;
typedef struct {
    int id;                                                /* MPD song id */
    int at, want;                                          /* place in g_order, and the one meant before missing files were passed over */
    ipc_qsong_t q;                                         /* a queued song (q.uid != 0); it has no place, at = -1 */
} win_t;
typedef struct { ipc_qsong_t s; int bad; } qwait_t;        /* bad: MPD can't open it */
static qwait_t *g_q;                                       /* queued songs still to come */
static int g_qn;
static ipc_qsong_t g_playq;                                /* the queued song playing now (uid 0 = none) */
static int g_book;                                         /* an audiobook plays: the queue waits */
static ipc_qsong_t *g_q_new;                               /* handed over by the UI thread, under g_mu */
static int g_q_new_n = -1;                                 /* -1 = nothing new */
static _Atomic int g_took;
static _Atomic unsigned g_list_rev;                        /* the list was exchanged behind the song that plays */
static win_t g_win[AHEAD + BEHIND + 8];
static int g_wn;
#define WIN_MAX (int)(sizeof g_win / sizeof *g_win)
static int g_play_state = ST_STOP;
static atomic_int g_held;      /* paused, but not by the user (ipc_hold) */
static atomic_uint g_held_at;
static long g_pos;                                         /* position at g_pos_at */
static long long g_pos_at;

static int db_open(void) {
    if (g_db) return 0;
    if (sqlite3_open(SONG_DB, &g_db) != SQLITE_OK) {
        fprintf(stderr, "queue: can't open the library\n");
        sqlite3_close(g_db);
        g_db = NULL;
        return -1;
    }
    sqlite3_busy_timeout(g_db, 8000);
    return 0;
}
static int db_exec(const char *sql) {
    char *e = NULL;
    int rc = sqlite3_exec(g_db, sql, NULL, NULL, &e);
    if (rc != SQLITE_OK) fprintf(stderr, "queue: %s\n", e ? e : "database error");
    sqlite3_free(e);
    return rc == SQLITE_OK ? 0 : -1;
}

#define LIST_COLS "PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,DURATION,ALBUM_ARTIST"

/* Disco reads a few settings back from FiiO's settings table to confirm them. */
/* These orders are the ones Disco computes positions with (musicdb.c: mdb_play_pos, MDB_ALBUM_ORDER, MDB_FAV_ORDER). */
#define ORDER_TITLE "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END," \
    "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END,CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END"
#define ORDER_ALBUM "CASE WHEN DISC=0 THEN 1 ELSE 0 END,DISC,CASE WHEN TRACK=0 THEN 1 ELSE 0 END,TRACK," \
    "CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END"
#define FROM_SONG(where) "FROM SONG WHERE " where " AND lower(PATH) NOT LIKE '%.m4b' "

/* {"artist":"A", "album":"B"} or {"style":"G", "album":"B"}: Disco never sends a name with a quote in it */
static int two_names(const char *json, char *a, char *b, size_t cap) {
    const char *p = strstr(json, "\":\""), *q = p ? strstr(p + 3, "\", \"album\":\"") : NULL;
    size_t n = strlen(json);
    if (!q || n < 2 || strcmp(json + n - 2, "\"}")) return -1;
    snprintf(a, cap, "%.*s", (int)(q - p - 3), p + 3);
    q += strlen("\", \"album\":\"");
    snprintf(b, cap, "%.*s", (int)(json + n - 2 - q), q);
    return 0;
}

static void queue_free(void) {
    free(g_base);
    free(g_order);
    g_base = g_order = NULL;
    g_n = 0;
}
/* read LIST_SONG_0 / LIST_SONG_3 into memory; the play order falls back to the list order if the shuffle doesn't fit */
static int queue_read(void) {
    sqlite3_stmt *st = NULL;
    queue_free();
    if (db_open() != 0) return -1;
    int n = 0;
    if (sqlite3_prepare_v2(g_db, "SELECT COUNT(*) FROM LIST_SONG_0;", -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
        n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    st = NULL;
    if (n <= 0) return -1;
    g_base = malloc((size_t)n * sizeof *g_base);
    g_order = malloc((size_t)n * sizeof *g_order);
    if (!g_base || !g_order) {
        queue_free();
        return -1;
    }
    if (sqlite3_prepare_v2(g_db, "SELECT ID FROM LIST_SONG_0 ORDER BY ID;", -1, &st, NULL) == SQLITE_OK)
        while (g_n < n && sqlite3_step(st) == SQLITE_ROW) g_base[g_n++] = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    for (int i = 0; i < g_n; i++) g_order[i] = i;
    return g_n > 0 ? 0 : -1;
}
static int base_index(int base_id) {                       /* g_base is ascending */
    int lo = 0, hi = g_n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g_base[mid] == base_id) return mid;
        if (g_base[mid] < base_id) lo = mid + 1;
        else hi = mid - 1;
    }
    return -1;
}
/* set the play order for the mode with `first` (an index into g_base) as the current song, and save the shuffle */
static void order_make(int first) {
    if (g_n <= 0) return;
    if (first < 0 || first >= g_n) first = 0;
    for (int i = 0; i < g_n; i++) g_order[i] = i;
    g_cur = first;
    if (g_mode != MODE_SHUFFLE) return;
    g_order[0] = first;
    g_order[first] = 0;
    for (int i = g_n - 1; i > 1; i--) {
        int j = 1 + rand() % i;
        int t = g_order[i];
        g_order[i] = g_order[j];
        g_order[j] = t;
    }
    g_cur = 0;
    sqlite3_stmt *st = NULL;
    if (db_exec("BEGIN IMMEDIATE; DELETE FROM LIST_SONG_3;") != 0) return;
    int ok = sqlite3_prepare_v2(g_db, "INSERT INTO LIST_SONG_3 (ID,POS_ID) VALUES (?,?);", -1, &st, NULL) == SQLITE_OK;
    for (int i = 0; ok && i < g_n; i++) {
        sqlite3_bind_int(st, 1, i + 1);
        sqlite3_bind_int(st, 2, g_base[g_order[i]]);
        ok = sqlite3_step(st) == SQLITE_DONE;
        sqlite3_reset(st);
    }
    sqlite3_finalize(st);
    db_exec(ok ? "COMMIT;" : "ROLLBACK;");
}
/* the saved shuffle order, after a restart of the interface; 0 = usable */
static int order_read(void) {
    sqlite3_stmt *st = NULL;
    int n = 0;
    if (g_mode != MODE_SHUFFLE) return 0;
    if (sqlite3_prepare_v2(g_db, "SELECT POS_ID FROM LIST_SONG_3 ORDER BY ID;", -1, &st, NULL) == SQLITE_OK)
        while (n < g_n && sqlite3_step(st) == SQLITE_ROW) {
            int b = base_index(sqlite3_column_int(st, 0));
            if (b < 0) break;
            g_order[n++] = b;
        }
    sqlite3_finalize(st);
    if (n == g_n) return 0;
    for (int i = 0; i < g_n; i++) g_order[i] = i;
    return -1;
}

typedef struct {
    char path[1024], title[160], artist[160], album[160];
    int cue, dsd, loved;
    long offset, dur;
} song_t;
static int song_read(int base_id, song_t *s) {
    sqlite3_stmt *st = NULL;
    memset(s, 0, sizeof *s);
    if (db_open() != 0) return -1;
    int ok = 0;
    if (sqlite3_prepare_v2(g_db, "SELECT PATH,IFNULL(NULLIF(TITLE,''),IFNULL(NAME,'')),IFNULL(ARTIST,''),IFNULL(ALBUM,''),IFNULL(IS_CUE,0),"
                                 "IFNULL(IS_DSD,0),IFNULL(OFFSET,0),IFNULL(DURATION,0),"
                                 "EXISTS(SELECT 1 FROM MY_LOVE M WHERE M.PATH=L.PATH AND IFNULL(M.TRACK,0)=IFNULL(L.TRACK,0)) "
                                 "FROM LIST_SONG_0 L WHERE ID=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int(st, 1, base_id);
        if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0)) {
            snprintf(s->path, sizeof s->path, "%s", (const char *)sqlite3_column_text(st, 0));
            snprintf(s->title, sizeof s->title, "%s", (const char *)sqlite3_column_text(st, 1));
            snprintf(s->artist, sizeof s->artist, "%s", (const char *)sqlite3_column_text(st, 2));
            snprintf(s->album, sizeof s->album, "%s", (const char *)sqlite3_column_text(st, 3));
            s->cue = sqlite3_column_int(st, 4);
            s->dsd = sqlite3_column_int(st, 5);
            s->offset = (long)sqlite3_column_int64(st, 6);
            s->dur = (long)sqlite3_column_int64(st, 7);
            s->loved = sqlite3_column_int(st, 8);
            ok = 1;
        }
    }
    sqlite3_finalize(st);
    if (!s->title[0]) {
        const char *sl = strrchr(s->path, '/');
        snprintf(s->title, sizeof s->title, "%s", sl ? sl + 1 : s->path);
    }
    return ok ? 0 : -1;
}

/* the same for a queued song, which is looked up in the library; a file that isn't there can still play */
static void song_read_queued(const ipc_qsong_t *q, song_t *s) {
    sqlite3_stmt *st = NULL;
    memset(s, 0, sizeof *s);
    snprintf(s->path, sizeof s->path, "%s", q->path);
    if (db_open() == 0 &&
        sqlite3_prepare_v2(g_db, "SELECT IFNULL(NULLIF(TITLE,''),IFNULL(NAME,'')),IFNULL(ARTIST,''),IFNULL(ALBUM,''),IFNULL(IS_CUE,0),"
                                 "IFNULL(IS_DSD,0),IFNULL(OFFSET,0),IFNULL(DURATION,0),"
                                 "EXISTS(SELECT 1 FROM MY_LOVE M WHERE M.PATH=S.PATH AND IFNULL(M.TRACK,0)=IFNULL(S.TRACK,0)) "
                                 "FROM SONG S WHERE PATH=?1 AND (?2<0 OR (IFNULL(TRACK,0)=?2 AND IFNULL(IS_CUE,0)=?3 AND IFNULL(IS_ISO,0)=?4)) "
                                 "ORDER BY ID LIMIT 1;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, q->path, -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 2, q->track);
        sqlite3_bind_int(st, 3, q->cue);
        sqlite3_bind_int(st, 4, q->iso);
        if (sqlite3_step(st) == SQLITE_ROW) {
            snprintf(s->title, sizeof s->title, "%s", (const char *)sqlite3_column_text(st, 0));
            snprintf(s->artist, sizeof s->artist, "%s", (const char *)sqlite3_column_text(st, 1));
            snprintf(s->album, sizeof s->album, "%s", (const char *)sqlite3_column_text(st, 2));
            s->cue = sqlite3_column_int(st, 3);
            s->dsd = sqlite3_column_int(st, 4);
            s->offset = (long)sqlite3_column_int64(st, 5);
            s->dur = (long)sqlite3_column_int64(st, 6);
            s->loved = sqlite3_column_int(st, 7);
        }
    }
    sqlite3_finalize(st);
    if (!s->title[0]) {
        const char *sl = strrchr(s->path, '/');
        snprintf(s->title, sizeof s->title, "%s", sl ? sl + 1 : s->path);
    }
}

/* Build LIST_SONG_0 for a play command. Returns the start as an index into the new list, or -1 (the old list stays). */
static int queue_build(int type, int start, const char *name) {
    char a[512] = "", b[512] = "", sql[2600];
    const char *src;
    switch (type) {
        case 1: src = FROM_SONG("1") "ORDER BY " ORDER_TITLE; break;
        case 2: src = sysconfig_get("ARTIST_CLASS_TYPE") == 1 ? FROM_SONG("COALESCE(ALBUM_ARTIST,ARTIST)=?1") "ORDER BY " ORDER_TITLE
                                          : FROM_SONG("ARTIST=?1") "ORDER BY " ORDER_TITLE; break;
        case 3: src = FROM_SONG("ALBUM=?1") "ORDER BY " ORDER_ALBUM; break;
        case 4: src = FROM_SONG(MDB_FOLDER_WHERE) "ORDER BY " MDB_FOLDER_ORDER; break;
        case 5: src = "FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=(SELECT LIST_ID FROM CUSTOM_PLAYLIST_INDEX ORDER BY LIST_ID LIMIT 1)"; break;
        case 6: src = "FROM MY_LOVE WHERE lower(PATH) NOT LIKE '%.m4b' ORDER BY " ORDER_TITLE; break;
        case 7: src = sysconfig_get("ARTIST_CLASS_TYPE") == 1 ? FROM_SONG("COALESCE(ALBUM_ARTIST,ARTIST)=?1 AND ALBUM=?2") "ORDER BY " ORDER_ALBUM
                                          : FROM_SONG("ARTIST=?1 AND ALBUM=?2") "ORDER BY " ORDER_ALBUM; break;
        case 8: src = FROM_SONG("GENRE=?1 AND ALBUM=?2") "ORDER BY " ORDER_ALBUM; break;
        case 10: src = FROM_SONG("GENRE=?1") "ORDER BY " ORDER_TITLE; break;
        default:
            fprintf(stderr, "queue: unknown list type %d\n", type);
            return -1;
    }
    if (type == 7 || type == 8) {
        if (two_names(name, a, b, sizeof a) != 0) return -1;
    } else snprintf(a, sizeof a, "%s", name);
    if (db_open() != 0) return -1;
    if (type == 6) {                                       /* the start is the favourite's own ID, not a position */
        sqlite3_stmt *st = NULL;
        int at = -1, i = 0;
        snprintf(sql, sizeof sql, "SELECT ID %s;", src);
        if (sqlite3_prepare_v2(g_db, sql, -1, &st, NULL) == SQLITE_OK)
            for (; sqlite3_step(st) == SQLITE_ROW; i++) if (sqlite3_column_int(st, 0) == start) {
                at = i;
                break;
            }
        sqlite3_finalize(st);
        if (at < 0) return -1;
        start = at;
    }
    sqlite3_stmt *st = NULL;
    if (db_exec("BEGIN IMMEDIATE;") != 0) return -1;
    int ok = db_exec("DROP TABLE IF EXISTS LIST_SONG_0; CREATE TABLE LIST_SONG_0 (ID INTEGER PRIMARY KEY, " DISCFW_SONG_COLS ");") == 0;
    snprintf(sql, sizeof sql, "INSERT INTO LIST_SONG_0 (" LIST_COLS ") SELECT " LIST_COLS " %s;", src);
    if (ok) ok = sqlite3_prepare_v2(g_db, sql, -1, &st, NULL) == SQLITE_OK;
    if (ok && sqlite3_bind_parameter_count(st) >= 1) sqlite3_bind_text(st, 1, a, -1, SQLITE_STATIC);
    if (ok && sqlite3_bind_parameter_count(st) >= 2) sqlite3_bind_text(st, 2, b, -1, SQLITE_STATIC);
    if (ok) ok = sqlite3_step(st) == SQLITE_DONE && sqlite3_changes(g_db) > 0;
    if (!ok) fprintf(stderr, "queue: list type %d is empty or failed (%s)\n", type, sqlite3_errmsg(g_db));
    sqlite3_finalize(st);
    if (!ok) {
        db_exec("ROLLBACK;");
        return -1;
    }
    if (db_exec("COMMIT;") != 0 || queue_read() != 0) return -1;
    return start >= 0 && start < g_n ? start : 0;
}

/* ---------------------------------------------------------------- the window of the queue that MPD holds */
static void addid_kv(const char *k, const char *v, void *ctx) {
    if (!strcmp(k, "Id")) *(int *)ctx = atoi(v);
}
/* The song's address for MPD, quoted. It is the path in song.db, on purpose not the one below MPD's music folder: for
 * those MPD insists on its own library, which may not know a new card yet. Any other file it simply opens. */
static int song_uri(const song_t *s, char *out, size_t cap) {
    size_t n = 0;
    for (const char *p = s->path; *p; p++) {
        if (*p == '\n' || n + 3 >= cap) return -1;
        if (*p == '"' || *p == '\\') out[n++] = '\\';
        out[n++] = *p;
    }
    out[n] = 0;
    return 0;
}
/* add a song to MPD at `where` (-1 = end); returns its id, -1 if it can't be added */
static int song_add(const song_t *s, int where) {
    char uri[1300];
    int id = -1;
    if (song_uri(s, uri, sizeof uri) != 0) return -1;
    if (where < 0) mpd_cmd(addid_kv, &id, "addid \"%s\"", uri);
    else mpd_cmd(addid_kv, &id, "addid \"%s\" %d", uri, where);
    if (id >= 0 && s->cue) {                               /* one track of a CUE sheet: a part of the file */
        if (s->dur > 0) mpd_cmd(NULL, NULL, "rangeid %d %ld.%03ld:%ld.%03ld", id, s->offset / 1000, s->offset % 1000,
                                (s->offset + s->dur) / 1000, (s->offset + s->dur) % 1000);
        else mpd_cmd(NULL, NULL, "rangeid %d %ld.%03ld:", id, s->offset / 1000, s->offset % 1000);
    }
    return id;
}
static int window_add(int at, int where) {                 /* the song at place `at` of the play order */
    song_t s;
    return song_read(g_base[g_order[at]], &s) == 0 ? song_add(&s, where) : -1;
}
static int window_add_queued(const ipc_qsong_t *q, int where) {
    song_t s;
    song_read_queued(q, &s);
    return song_add(&s, where);
}
static int loops(void) {
    return g_mode == MODE_REPEAT_ALL || g_mode == MODE_SHUFFLE;
}
static int step_from(int at, int dir) {                    /* the next / previous place, -1 = the queue ends there */
    int n = at + dir;
    if (n >= 0 && n < g_n) return n;
    return loops() && g_n > 1 ? (n < 0 ? g_n - 1 : 0) : -1;
}
/* ---- the user's queue */
static int q_waiting(void) {                               /* songs that play before the list goes on */
    return g_book ? 0 : g_qn;
}
static int q_find(int uid) {
    for (int i = 0; i < g_qn; i++) if (g_q[i].s.uid == uid) return i;
    return -1;
}
static void q_take(int i) {                                /* song i starts (or is passed over): it and those before it are done */
    if (i < 0 || i >= g_qn) return;
    int uid = g_q[i].s.uid;
    g_qn -= i + 1;
    memmove(g_q, g_q + i + 1, (size_t)g_qn * sizeof *g_q);
    atomic_store(&g_took, uid);
}
static void q_sync(void) {                                 /* take over what the UI handed in */
    pthread_mutex_lock(&g_mu);
    ipc_qsong_t *in = g_q_new;
    int n = g_q_new_n;
    g_q_new = NULL;
    g_q_new_n = -1;
    pthread_mutex_unlock(&g_mu);
    if (n < 0) return;
    int from = 0, took = atomic_load(&g_took);
    for (int i = 0; took && i < n; i++) if (in[i].uid == took) from = i + 1;   /* started before the UI knew */
    qwait_t *q = n > from ? calloc((size_t)(n - from), sizeof *q) : NULL;
    if (n > from && !q) {
        free(in);
        return;
    }
    for (int i = from; i < n; i++) q[i - from].s = in[i];
    free(in);
    free(g_q);
    g_q = q;
    g_qn = n - from;
}
static int list_next(void) {                               /* where the list goes on once the queue is done, -1 = nowhere */
    if (g_n <= 0 || g_cur < 0 || g_cur >= g_n || g_mode == MODE_SINGLE) return -1;
    if (g_mode == MODE_REPEAT_ONE) return g_cur;
    int at = step_from(g_cur, 1);
    return at < 0 && loops() ? g_cur : at;
}
static int window_find(int mpd_id) {
    for (int i = 0; i < g_wn; i++) if (g_win[i].id == mpd_id) return i;
    return -1;
}
static void window_drop(int i) {
    mpd_cmd(NULL, NULL, "deleteid %d", g_win[i].id);
    memmove(&g_win[i], &g_win[i + 1], (size_t)(--g_wn - i) * sizeof *g_win);
}
static void window_put(int p, win_t w) {
    memmove(&g_win[p + 1], &g_win[p], (size_t)(g_wn++ - p) * sizeof *g_win);
    g_win[p] = w;
}
/* keep up to BEHIND songs before entry `i`, the current one, and AHEAD after it: the queue, then the list */
static void window_fill(int i) {
    int bad = 0, k = 0;
    for (int j = i - 1; j >= 0; j--) if (g_win[j].q.uid) { /* played: Previous goes back to the list's song */
        window_drop(j);
        i--;
    }
    while (i > BEHIND && g_fd >= 0) {
        window_drop(0);
        i--;
    }
    int p = i + 1;                                         /* the entry being looked at */
    for (; k < q_waiting() && p - i <= AHEAD && g_fd >= 0; k++) {
        if (g_q[k].bad) continue;
        while (p < g_wn && g_win[p].q.uid && g_win[p].q.uid != g_q[k].s.uid) window_drop(p);
        if (p < g_wn && g_win[p].q.uid) {
            p++;
            continue;
        }
        if (g_wn == WIN_MAX) window_drop(g_wn - 1);
        int id = window_add_queued(&g_q[k].s, p);
        if (id < 0) g_q[k].bad = 1;
        else window_put(p++, (win_t){ id, -1, -1, g_q[k].s });
    }
    while (p < g_wn && g_win[p].q.uid) window_drop(p);
    int queue = p > i + 1 || g_win[i].q.uid;               /* the list goes on after queued songs */
    int first = k < q_waiting() ? -1 : queue ? list_next() : step_from(g_win[i].at, 1);
    if (!queue && first == g_win[i].at) first = -1;
    if (p < g_wn && g_win[p].want != first) while (g_wn > p && g_fd >= 0) window_drop(g_wn - 1);
    for (int at = p < g_wn ? step_from(g_win[g_wn - 1].at, 1) : first, want = at; at >= 0 && g_wn - i <= AHEAD && g_wn < WIN_MAX && g_fd >= 0 && bad < 50;) {
        if ((g_wn > p && at == first) || (!queue && at == g_win[i].at)) break;   /* once around a short list */
        int id = window_add(at, -1);
        if (id >= 0) g_win[g_wn++] = (win_t){ id, at, want, { 0 } };
        else bad++;                                        /* a missing file: skip it, but don't walk a whole lost card */
        at = step_from(at, 1);
        if (id >= 0) want = at;
    }
    if (i == 0 && g_wn < WIN_MAX && g_n > 0) {             /* something for the Previous button to go back to */
        int at = g_win[0].q.uid ? g_cur : step_from(g_win[0].at, -1);
        int id = at >= 0 && at < g_n && at != g_win[0].at ? window_add(at, 0) : -1;
        if (id >= 0) window_put(0, (win_t){ id, at, at, { 0 } });
    }
}
static int mode_single(void) {
    return (g_mode == MODE_REPEAT_ONE || g_mode == MODE_SINGLE) && !g_playq.uid && !q_waiting();
}
static int mode_repeat(void) {                             /* MPD's repeat and single wait while queued songs play */
    return g_mode == MODE_REPEAT_ONE && mode_single();
}
static void mode_to_mpd(void) {
    mpd_cmd(NULL, NULL, "random 0");
    mpd_cmd(NULL, NULL, "consume 0");
    mpd_cmd(NULL, NULL, "repeat %d", mode_repeat());
    mpd_cmd(NULL, NULL, "single %d", mode_single());
}
/* start the song at place `at` of the play order; songs that MPD can't open are passed over */
static int play_at(int at) {
    for (int tries = 0; at >= 0 && tries < 50 && g_fd >= 0; tries++, at = step_from(at, 1)) {
        for (int i = 0; i < g_wn; i++) if (g_win[i].at == at && mpd_cmd(NULL, NULL, "playid %d", g_win[i].id) == 0) {
            g_playq.uid = 0;
            g_cur = at;
            return 0;
        }
        mpd_cmd(NULL, NULL, "clear");
        g_wn = 0;
        int id = window_add(at, -1);
        if (id < 0) continue;
        g_win[g_wn++] = (win_t){ id, at, at, { 0 } };
        g_playq.uid = 0;
        mode_to_mpd();
        g_cur = at;
        return mpd_cmd(NULL, NULL, "playid %d", id);
    }
    fprintf(stderr, "queue: nothing playable from here\n");
    return -1;
}

/* start this queued song now */
static int play_queued_song(const ipc_qsong_t *q) {
    int i = 0;
    while (i < g_wn && g_win[i].q.uid != q->uid) i++;
    if (i == g_wn) {
        mpd_cmd(NULL, NULL, "clear");
        g_wn = 0;
        int id = window_add_queued(q, -1);
        if (id < 0) return -1;
        g_win[g_wn++] = (win_t){ id, -1, -1, *q };
        i = 0;
    }
    g_playq = *q;
    g_book = 0;
    mode_to_mpd();
    return mpd_cmd(NULL, NULL, "playid %d", g_win[i].id);
}
/* start waiting song i, or the first one after it that MPD can open; -1 = none */
static int play_queued(int i) {
    while (i >= 0 && i < g_qn && g_fd >= 0) {
        ipc_qsong_t q = g_q[i].s;
        q_take(i);
        if (play_queued_song(&q) == 0) return 0;
        i = 0;
    }
    return -1;
}

/* ---------------------------------------------------------------- what Disco sees */
static void saved_write(void) {
    FILE *f = fopen(SAVED_AT ".new", "w");
    if (!f) return;
    int ok = fprintf(f, "%d %d\n", g_mode, g_cur) > 0;
    if (ok && g_playq.uid) ok = fprintf(f, "%d %d %d %s\n", g_playq.track, g_playq.cue, g_playq.iso, g_playq.path) > 0;
    if (fclose(f) == 0 && ok) rename(SAVED_AT ".new", SAVED_AT);
}
static void publish_song(long mpd_dur, int rate) {
    song_t s;
    int row = g_cur >= 0 && g_cur < g_n ? g_base[g_order[g_cur]] : 0, base = g_playq.uid ? 0 : row;
    if (g_playq.uid) song_read_queued(&g_playq, &s);
    else if (!row || song_read(row, &s) != 0) return;
    size_t len = strlen(s.path);
    g_book = len > 4 && !strcasecmp(s.path + len - 4, ".m4b");
    s.path[sizeof g_state.path - 1] = 0;                   /* as Disco knows it, or a longer one is a new song at every look */
    pthread_mutex_lock(&g_mu);
    int new_path = strcmp(g_state.path, s.path) != 0 || g_state.queued != g_playq.uid;   /* the same song again is a new play */
    int changed = new_path || g_state.pos_id != base || strcmp(g_state.title, s.title) != 0;
    g_state.seq++;
    snprintf(g_state.title, sizeof g_state.title, "%s", s.title);
    snprintf(g_state.artist, sizeof g_state.artist, "%s", s.artist);
    snprintf(g_state.album, sizeof g_state.album, "%s", s.album);
    snprintf(g_state.path, sizeof g_state.path, "%s", s.path);
    if (base) snprintf(g_state.playing_num, sizeof g_state.playing_num, "%d/%d", g_order[g_cur] + 1, g_n);
    else g_state.playing_num[0] = 0;
    g_state.pos_id = base;
    g_state.queued = g_playq.uid;
    g_state.list_id = row;
    g_state.is_dsd = s.dsd;
    g_state.is_favorite = s.loved;
    /* one track of a CUE sheet: until MPD has the file open it reports the whole file's length, and says nothing after */
    g_state.duration_ms = mpd_dur > 0 && !(s.cue && s.dur > 0) ? mpd_dur : s.dur;
    if (rate > 0) g_state.sample_rate = rate;
    else if (changed) g_state.sample_rate = 0;
    g_state.have_track = 1;
    if (new_path) g_state.path_seq = g_state.seq;
    pthread_mutex_unlock(&g_mu);
    if (changed) saved_write();
}
static void publish_pos(void) {
    long p = g_pos + (g_play_state == ST_PLAY ? (long)(mono_ms() - g_pos_at) : 0);
    pthread_mutex_lock(&g_mu);
    if (g_state.have_track) {
        if (g_state.duration_ms > 0 && p > g_state.duration_ms) p = g_state.duration_ms;
        g_state.position_ms = p;
        g_state.state = g_play_state == ST_PLAY ? 2 : 1;
        g_state.pos_seq = ++g_state.seq;
    }
    pthread_mutex_unlock(&g_mu);
    notify();
}
static void held_set(int why) {
    atomic_store(&g_held_at, (unsigned)mono_ms());
    atomic_store(&g_held, why);
}
static void refresh(void) {
    mpd_status_t s;
    static int last_id = -1;
    q_sync();
    if (mpd_status(&s) != 0) return;
    int was = g_play_state, i = window_find(s.songid);
    static long long remote_at;
    if (was != ST_PLAY && (s.state == ST_PLAY || s.error) && g_ext.on && mono_ms() - remote_at > 1500) {
        /* Not from Disco, which makes Sendspin give way first: a button on headphones, meant for what's shown. discsys
         * only knows MPD, and that can't have the output now. */
        int at = i < 0 ? g_cur : !g_win[i].q.uid ? g_win[i].at : g_win[i].q.uid == g_playq.uid ? g_cur : g_cur + 1;
        remote_at = mono_ms();
        mpd_cmd(NULL, NULL, "pause 1");
        ma_send(at == g_cur ? "toggle" : at == g_cur + 1 || (at == 0 && g_cur > 1) ? "next" : "previous");
        s.state = ST_PAUSE;
    }
    if (g_mode == MODE_SINGLE && was == ST_PLAY && s.state == ST_PAUSE && i >= 0 && !g_win[i].q.uid && g_win[i].at != g_cur && s.elapsed < 100) {
        mpd_cmd(NULL, NULL, "stop");                       /* the song ended: MPD then waits, paused, at the next one */
        s.state = ST_STOP;
    }
    static long long failed_at = -1000;                    /* MPD writes its answer in two steps: "play" can still stand beside the error */
    if (s.error) failed_at = mono_ms();
    if (s.state != ST_PAUSE) held_set(0);
    else if (was == ST_PLAY && mono_ms() - failed_at < 500) held_set(IPC_HELD_ERROR);
    g_play_state = s.state;
    g_pos = s.elapsed;
    g_pos_at = mono_ms();
    if (s.state == ST_STOP) {                              /* the queue ended: Disco stays on its last song */
        g_pos = 0;
        if (g_n > 0 && g_cur >= 0) g_playq.uid = 0;        /* after a queue at the very end: on the list's last song */
        if (was != ST_STOP) publish_song(0, 0);
    } else if (i >= 0) {
        if (g_win[i].q.uid) {
            g_playq = g_win[i].q;
            q_take(q_find(g_playq.uid));
        } else {
            g_playq.uid = 0;
            g_cur = g_win[i].at;
        }
        if (g_win[i].id != last_id) while (g_qn > 0 && g_q[0].bad) q_take(0);   /* passed over: MPD can't open them */
        last_id = g_win[i].id;
        publish_song(s.duration, s.rate);
        window_fill(i);
    }
    /* discsys sets its own order when it (re)connects to MPD; Disco's queue is the one that counts */
    if (s.random || s.repeat != mode_repeat() || s.single != mode_single()) mode_to_mpd();
    publish_pos();
}

static void list_kv(const char *k, const char *v, void *ctx) {
    struct { int n, id[WIN_MAX]; char file[WIN_MAX][1024]; } *l = ctx;
    if (!strcmp(k, "file") && l->n < WIN_MAX) {
        snprintf(l->file[l->n], sizeof l->file[0], "%s", v);
        l->id[l->n++] = -1;
    } else if (!strcmp(k, "Id") && l->n > 0) l->id[l->n - 1] = atoi(v);
}
static int same_file(int at, const char *file) {
    song_t s;
    return song_read(g_base[g_order[at]], &s) == 0 && !strcmp(s.path, file);
}
/* After a restart of the interface (or of the Disc) MPD still holds its window: line it up with the saved queue. */
static void adopt(void) {
    int mode = 0, cur = -1;
    ipc_qsong_t q = { 0 };
    FILE *f = fopen(SAVED_AT, "r");
    if (f) {
        if (fscanf(f, "%d %d", &mode, &cur) != 2) cur = -1;
        else if (fscanf(f, "%d %d %d %511[^\n]", &q.track, &q.cue, &q.iso, q.path) == 4) q.uid = -1;   /* a queued song played */
        fclose(f);
    }
    if (mode >= MODE_SEQ && mode <= MODE_SINGLE) g_mode = mode;
    g_wn = 0;
    if (g_n <= 0 && (queue_read() != 0 || order_read() != 0)) cur = -1;
    if (cur < 0 || cur >= g_n) cur = -1;
    if (cur < 0 && !q.uid) return;
    mpd_status_t s;
    static struct { int n, id[WIN_MAX]; char file[WIN_MAX][1024]; } l;
    l.n = 0;
    if (mpd_status(&s) != 0 || mpd_cmd(list_kv, &l, "playlistinfo") != 0) return;
    int song = s.pos >= 0 && s.pos < l.n ? s.pos : -1;
    if (song >= 0 && l.id[song] >= 0 && q.uid && !strcmp(q.path, l.file[song])) {   /* on a queued song: the rest is lined up again */
        g_cur = cur;
        g_playq = q;
        for (int i = 0; i < l.n; i++) if (i != song) mpd_cmd(NULL, NULL, "deleteid %d", l.id[i]);
        g_win[g_wn++] = (win_t){ l.id[song], -1, -1, q };
        return;
    }
    if (cur < 0) return;
    /* the saved place may be a few songs old: look around it for the song MPD is on */
    for (int d = 0; song >= 0 && d <= AHEAD; d++) {
        if (cur + d < g_n && same_file(cur + d, l.file[song])) {
            cur += d;
            break;
        }
        if (cur - d >= 0 && same_file(cur - d, l.file[song])) {
            cur -= d;
            break;
        }
        if (d == AHEAD) song = -1;
    }
    g_cur = cur;
    if (song < 0) {
        mpd_cmd(NULL, NULL, "clear");                      /* not our queue: show the last song, ready to start */
        publish_song(0, 0);
        return;
    }
    for (int i = 0, at, off = 0; i < l.n; i++) {           /* what isn't the list as it stands goes: queued songs come back in window_fill */
        at = cur + i - song;
        if (i > song && !off) off = at >= g_n || !same_file(at, l.file[i]);
        if (!off && at >= 0 && at < g_n && l.id[i] >= 0 && same_file(at, l.file[i])) g_win[g_wn++] = (win_t){ l.id[i], at, at, { 0 } };
        else mpd_cmd(NULL, NULL, "deleteid %d", l.id[i]);
    }
}

/* ---------------------------------------------------------------- commands */
static void set_mode(int mode) {
    if (mode < MODE_SEQ || mode > MODE_SINGLE) return;
    int was = g_mode;
    g_mode = mode;
    sysconfig_set("PLAY_MODE", mode);
    if (g_n > 0 && g_cur >= 0 && (was == MODE_SHUFFLE) != (mode == MODE_SHUFFLE)) order_make(g_order[g_cur]);
    if (was != mode) {                                     /* what follows changed; the song playing is not touched */
        mpd_status_t s;
        int i = mpd_status(&s) == 0 ? window_find(s.songid) : -1;
        if (i >= 0) {
            while (g_wn - 1 > i && g_fd >= 0) window_drop(g_wn - 1);
            while (i > 0 && g_fd >= 0) {
                window_drop(0);
                i--;
            }
            if (g_wn == 1 && !g_win[0].q.uid) g_win[0].at = g_win[0].want = g_cur;
        } else {
            mpd_cmd(NULL, NULL, "clear");
            g_wn = 0;
        }
        saved_write();
    }
    mode_to_mpd();
}
static void do_play_at(int start) {                         /* a jump inside the list, by its place in it */
    ma_yield();
    if (start < 0 || start >= g_n) return;
    int at = start;
    if (g_mode == MODE_SHUFFLE) for (at = 0; at < g_n && g_order[at] != start;) at++;
    if (at < g_n) play_at(at);
}
static void do_play_list(int type, int start, const char *name) {
    ma_yield();
    int first = queue_build(type, start, name);
    if (first < 0) return;                                 /* Disco reports "Couldn't start playback" when nothing plays */
    mpd_cmd(NULL, NULL, "clear");
    g_wn = 0;
    order_make(first);
    play_at(g_cur);
}
/* The reserved slot becomes the list and the song playing now goes on as its song `start`: Mix. Waiting songs of the
 * user's queue still play first. If another song has started since the list was made, the list starts with its own. */
static void do_follow(int start) {
    song_t was, now;
    int had = g_playq.uid != 0;
    if (had) song_read_queued(&g_playq, &was);
    else had = g_n > 0 && g_cur >= 0 && g_cur < g_n && song_read(g_base[g_order[g_cur]], &was) == 0;
    int first = queue_build(5, start, "");
    if (first < 0) return;
    order_make(first);
    int same = had && song_read(g_base[g_order[g_cur]], &now) == 0 && !strcmp(was.path, now.path) && was.offset == now.offset;
    mpd_status_t s;
    int i = same && mpd_status(&s) == 0 && s.state != ST_STOP ? window_find(s.songid) : -1;
    atomic_fetch_add(&g_list_rev, 1);
    if (i >= 0) {
        while (g_wn - 1 > i && g_fd >= 0) window_drop(g_wn - 1);
        for (; i > 0 && g_fd >= 0; i--) window_drop(0);
        g_win[0].at = g_win[0].want = g_cur;
        g_win[0].q.uid = 0;
    } else {
        mpd_cmd(NULL, NULL, "clear");
        g_wn = 0;
    }
    g_playq.uid = 0;
    if (same) {
        pthread_mutex_lock(&g_mu);
        g_state.queued = 0;                                /* the same play goes on: not a new song for whoever counts */
        pthread_mutex_unlock(&g_mu);
    }
    mode_to_mpd();
    saved_write();
    if (i < 0 && g_play_state == ST_PLAY) play_at(g_cur);
    else if (i < 0) publish_song(0, 0);                    /* stopped: Play starts it */
}
static int skip_follows(void) {
    pthread_mutex_lock(&g_mu);
    const cmd_t *c = &g_cmds[g_cmd_h];
    int yes = g_cmd_n > 0 && c->what == C_KEY && c->a != PLAYER_TOGGLE;
    pthread_mutex_unlock(&g_mu);
    return yes;
}
static void do_transport(player_key_t key) {
    static int skipped = -1;                               /* where the presses so far lead, while more are waiting */
    if (key != PLAYER_TOGGLE || g_play_state != ST_PLAY) ma_yield();       /* Sendspin gives the output back first */
    if (key == PLAYER_TOGGLE) {
        if (g_play_state == ST_PLAY) mpd_cmd(NULL, NULL, "pause 1");
        else if (g_play_state == ST_PAUSE) mpd_cmd(NULL, NULL, "pause 0");
        else if (g_cur >= 0 && g_cur < g_n) play_at(g_cur);
        else if (g_playq.uid) {
            ipc_qsong_t q = g_playq;
            play_queued_song(&q);
        } else play_queued(0);
    } else if (key == PLAYER_NEXT && skipped < 0 && q_waiting() > 0) {   /* the queue comes first */
        if (skip_follows()) q_take(0);
        else if (play_queued(0) != 0 && list_next() >= 0) play_at(list_next());
    } else if (g_n > 0 && g_cur >= 0) {
        int from = skipped >= 0 && skipped < g_n ? skipped : g_cur, at = step_from(from, key == PLAYER_NEXT ? 1 : -1);
        if (g_playq.uid && skipped < 0 && (key != PLAYER_NEXT || g_mode == MODE_REPEAT_ONE)) at = g_cur;   /* back to the song before the queue */
        if (at < 0) at = key == PLAYER_NEXT ? 0 : from;
        skipped = skip_follows() ? at : -1;                /* only the last of several quick presses starts a song */
        if (skipped < 0) play_at(at);
    }
}
static void do_favourite(int on) {
    char *sql, *which;
    if (db_open() != 0) return;
    if (g_playq.uid) which = sqlite3_mprintf("SELECT %Q,%d", g_playq.path, g_playq.track);
    else if (g_cur >= 0 && g_cur < g_n) which = sqlite3_mprintf("SELECT PATH,IFNULL(TRACK,0) FROM LIST_SONG_0 WHERE ID=%d", g_base[g_order[g_cur]]);
    else return;
    if (on) sql = sqlite3_mprintf("INSERT OR IGNORE INTO MY_LOVE (" LIST_COLS ",NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ADD_TIME) "
                                  "SELECT " LIST_COLS ",NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,strftime('%%s','now') FROM SONG "
                                  "WHERE (PATH,IFNULL(TRACK,0))=(%s) LIMIT 1;", which);
    else sql = sqlite3_mprintf("DELETE FROM MY_LOVE WHERE (PATH,IFNULL(TRACK,0))=(%s);", which);
    if (sql) db_exec(sql);
    sqlite3_free(sql);
    sqlite3_free(which);
}
static int do_volume(int v) {
    int cap = vol_cap();
    if (v > cap) v = cap;
    int pct = (v * 100 + VOL_MAX / 2) / VOL_MAX;
    if (v > 0 && pct == 0) pct = 1;
    if (pct * VOL_MAX + 50 >= (cap + 1) * 100 && pct > 0) pct--;   /* rounded up past the maximum */
    pthread_mutex_lock(&g_mu);
    g_sent_vol = v;
    g_sent_pct = pct;
    pthread_mutex_unlock(&g_mu);
    return discfw_send("vol %d", pct);
}
static void do_seek(long ms) {
    pthread_mutex_lock(&g_mu);
    long last = g_state.duration_ms - 1000;                /* MPD can't seek to the very end of a FLAC, and stops there */
    pthread_mutex_unlock(&g_mu);
    if (last > 0 && ms > last) ms = last;
    if (g_play_state != ST_STOP) mpd_cmd(NULL, NULL, "seekcur %ld.%03ld", ms / 1000, ms % 1000);
}
static void run(const cmd_t *c) {
    q_sync();
    if (c->what == C_KEY || c->what == C_LIST || c->what == C_AT || c->what == C_QUEUED) held_set(0);   /* the user decides */
    switch (c->what) {
        case C_KEY:       do_transport(c->a); break;
        case C_SEEK:      do_seek(c->a); break;
        case C_LIST:      do_play_list(c->a, c->b, c->name); break;
        case C_AT:        do_play_at(c->a); break;
        case C_MODE:      set_mode(c->a); break;
        case C_FAVOURITE: do_favourite(c->a); break;
        case C_FOLLOW:    do_follow(c->a); break;
        case C_HOLD:
            refresh();                                     /* a pause from elsewhere may not have been seen yet */
            if (g_play_state == ST_PLAY && mpd_cmd(NULL, NULL, "pause 1") == 0) {
                g_play_state = ST_PAUSE;                   /* the refresh keeps it held */
                held_set(IPC_HELD_ASKED);
            }
            break;
        case C_HOLD_END:
            if (atomic_load(&g_held) && c->a && g_play_state == ST_PAUSE) mpd_cmd(NULL, NULL, "pause 0");
            held_set(0);
            break;
        case C_QUEUE:     break;                           /* q_sync has the new queue, the refresh lines it up */
        case C_QUEUED: {
            int i = q_find(c->a);
            ma_yield();
            if (i >= 0) play_queued(i);
        }
    }
}
static int cmd_take(cmd_t *out) {
    pthread_mutex_lock(&g_mu);
    int have = g_cmd_n > 0;
    if (have) {
        *out = g_cmds[g_cmd_h];
        g_cmd_h = (g_cmd_h + 1) % CMDS;
        g_cmd_n--;
    }
    pthread_mutex_unlock(&g_mu);
    return have;
}

static void *worker(void *arg) {
    (void)arg;
    int sessions = 0;
    long long checked = 0;
    int tries = 0;
    for (;;) {
        if (mpd_open() != 0) {
            if (tries < 100) tries++;                      /* at startup MPD is ready a moment after Disco */
            usleep(tries < 100 ? 100000 : 1000000);
            continue;
        }
        adopt();
        mode_to_mpd();
        refresh();
        atomic_fetch_add(&g_generation, 1);
        atomic_store(&g_reconnected, 1);                   /* also the first time: Disco then sends its audio settings */
        sessions++;
        fprintf(stderr, "mpd: connected (session %d, %d songs in the queue)\n", sessions, g_n);
        notify();
        while (g_fd >= 0) {
            if (mpd_write("idle player playlist options\n") != 0) break;
            int events = 0;
            for (;;) {                                     /* rest until MPD, Disco or the position clock has something */
                struct pollfd p[2] = { { g_fd, POLLIN, 0 }, { g_wake[0], POLLIN, 0 } };
                int r = poll(p, 2, g_play_state == ST_PLAY ? POS_MS : 10000);
                if (r == 0 && g_play_state == ST_PLAY) publish_pos();
                if (r == 0 && mono_ms() - checked < 9000) continue;
                if (r == 0) checked = mono_ms();           /* now and then compare the position with MPD's */
                if (r > 0 && (p[0].revents & (POLLIN | POLLHUP | POLLERR))) events = 1;
                if (r > 0 && (p[1].revents & POLLIN)) {
                    char c[64];
                    while (read(g_wake[0], c, sizeof c) > 0) {
                    }
                }
                break;
            }
            if (!events) mpd_write("noidle\n");
            if (g_fd < 0 || mpd_reply(NULL, NULL) != 0) {
                mpd_close();
                break;
            }
            cmd_t c;
            while (g_fd >= 0 && cmd_take(&c)) {
                run(&c);
                refresh();                                 /* the next one may be a toggle: it needs the state now */
            }
            refresh();
        }
        mpd_close();
        g_play_state = ST_STOP;
        pthread_mutex_lock(&g_mu);
        g_state.state = 1;                                 /* nothing plays without MPD, and it can't say so any more */
        pthread_mutex_unlock(&g_mu);
        notify();
        sleep(1);
    }
    return NULL;
}

/* ---------------------------------------------------------------- the API */
int ipc_start(void) {
    static int started;
    if (started) return 0;
    if (pipe2(g_wake, O_NONBLOCK | O_CLOEXEC) != 0) return -1;
    discfw_on_volume(on_volume);
    discfw_start();
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 256 * 1024);
    int rc = pthread_create(&t, &at, worker, NULL);
    pthread_attr_destroy(&at);
    if (rc != 0) return -1;
    pthread_detach(t);
    started = 1;
    return 0;
}
static int cmd_put(int what, int a, int b, const char *name) {
    if (strlen(name) >= sizeof g_cmds[0].name) return -1;
    pthread_mutex_lock(&g_mu);
    int ok = g_cmd_n < CMDS;
    if (ok) {
        cmd_t *c = &g_cmds[(g_cmd_h + g_cmd_n++) % CMDS];
        c->what = what;
        c->a = a;
        c->b = b;
        strcpy(c->name, name);
    }
    pthread_mutex_unlock(&g_mu);
    char c = 1;
    ssize_t w = write(g_wake[1], &c, 1);
    (void)w;                                               /* a full pipe already means "wake up" */
    if (!ok) atomic_store(&g_send_err, 1);
    return ok ? 0 : -1;
}
int ipc_transport(player_key_t key) {
    return cmd_put(C_KEY, (int)key, 0, "");
}
int ipc_hold(void) {
    return cmd_put(C_HOLD, 0, 0, "");
}
int ipc_hold_end(int play) {
    return cmd_put(C_HOLD_END, play, 0, "");
}
int ipc_held(uint32_t *ms) {
    if (ms) *ms = (unsigned)mono_ms() - atomic_load(&g_held_at);
    return atomic_load(&g_held);
}
int ipc_seek(long ms) {
    return cmd_put(C_SEEK, (int)ms, 0, "");
}
int ipc_play_list(int type, int start, const char *name) {
    return cmd_put(C_LIST, type, start, name);
}
int ipc_play_at(int index) {
    return cmd_put(C_AT, index, 0, "");
}
int ipc_play_mode(int mode) {
    return cmd_put(C_MODE, mode, 0, "");
}
int ipc_favourite(int on) {
    return cmd_put(C_FAVOURITE, on, 0, "");
}
int ipc_volume(int v) {
    return do_volume(v);
}
void ipc_volume_max(int v) {
    discfw_state_t d;
    atomic_store(&g_vol_cap, v > VOL_MAX ? VOL_MAX : v);
    discfw_get_state(&d);
    if (d.volume_pct >= 0) on_volume(d.volume_pct);
}
void ipc_queue_set(const ipc_qsong_t *q, int n) {
    ipc_qsong_t *copy = n > 0 ? malloc((size_t)n * sizeof *copy) : NULL;
    if (n > 0 && !copy) return;
    if (n > 0) memcpy(copy, q, (size_t)n * sizeof *copy);
    pthread_mutex_lock(&g_mu);
    free(g_q_new);
    g_q_new = copy;
    g_q_new_n = n;
    int room = g_cmd_n < CMDS;
    pthread_mutex_unlock(&g_mu);
    if (room) cmd_put(C_QUEUE, 0, 0, "");                  /* only a wake-up: with a full line the next request brings it along */
}
int ipc_queue_play(int uid) {
    return cmd_put(C_QUEUED, uid, 0, "");
}
int ipc_queue_took(void) {
    return atomic_load(&g_took);
}
int ipc_list_follow(int start) {
    return cmd_put(C_FOLLOW, start, 0, "");
}
unsigned ipc_list_rev(void) {
    return atomic_load(&g_list_rev);
}
int ipc_take_send_error(void) {
    return atomic_exchange(&g_send_err, 0);
}
int ipc_take_reconnected(void) {
    return atomic_exchange(&g_reconnected, 0);
}
unsigned ipc_generation(void) {
    return atomic_load(&g_generation);
}
void ipc_set_rx_notify(void (*cb)(void)) {
    g_rx_notify = cb;
}
void ipc_seed_state(const track_state_t *s) {
    if (!s) return;
    pthread_mutex_lock(&g_mu);
    if (!g_state.have_track) {
        snprintf(g_state.title,  sizeof g_state.title,  "%s", s->title);
        snprintf(g_state.artist, sizeof g_state.artist, "%s", s->artist);
        snprintf(g_state.album,  sizeof g_state.album,  "%s", s->album);
        snprintf(g_state.path,   sizeof g_state.path,   "%s", s->path);
        g_state.duration_ms = s->duration_ms;
        g_state.position_ms = s->position_ms;
        g_state.state       = s->state;
        g_state.is_favorite = s->is_favorite;
        g_state.have_track  = 1;
        g_state.seq++;
    }
    pthread_mutex_unlock(&g_mu);
}
/* A SendSpin track is shown in place of MPD's (ma.c); the same as in ipc.c. */
void ipc_set_external(const char *title, const char *artist, const char *album, const char *path,
                      long dur_ms, long pos_ms, long long pos_at_ms, int speed) {
    pthread_mutex_lock(&g_mu);
    int changed = !g_ext.on || strcmp(g_ext.title, title) || strcmp(g_ext.artist, artist) || strcmp(g_ext.album, album)
                  || strcmp(g_ext.path, path) || g_ext.dur != dur_ms || g_ext.speed != speed;
    int newpath = !g_ext.on || strcmp(g_ext.path, path) || strcmp(g_ext.title, title);
    snprintf(g_ext.title, sizeof g_ext.title, "%s", title);
    snprintf(g_ext.artist, sizeof g_ext.artist, "%s", artist);
    snprintf(g_ext.album, sizeof g_ext.album, "%s", album);
    snprintf(g_ext.path, sizeof g_ext.path, "%s", path);
    g_ext.dur = dur_ms;
    g_ext.pos = pos_ms;
    g_ext.at_ms = pos_at_ms;
    g_ext.speed = speed;
    g_ext.on = 1;
    if (changed) g_ext.bump++;
    if (newpath) g_ext.path_seq = g_state.seq + g_ext.bump;
    pthread_mutex_unlock(&g_mu);
}
void ipc_clear_external(void) {
    pthread_mutex_lock(&g_mu);
    if (g_ext.on) {
        g_ext.on = 0;
        g_ext.bump++;
    }
    pthread_mutex_unlock(&g_mu);
}
int ipc_external_active(void) {
    return g_ext.on;
}
void ipc_get_state(track_state_t *out) {
    pthread_mutex_lock(&g_mu);
    *out = g_state;
    out->seq += g_ext.bump;
    if (g_ext.on) {
        snprintf(out->title, sizeof out->title, "%s", g_ext.title);
        snprintf(out->artist, sizeof out->artist, "%s", g_ext.artist);
        snprintf(out->album, sizeof out->album, "%s", g_ext.album);
        snprintf(out->path, sizeof out->path, "%s", g_ext.path);
        long long p = g_ext.pos + (g_ext.speed > 0 ? (mono_ms() - g_ext.at_ms) * g_ext.speed / 1000 : 0);
        if (p < 0) p = 0;
        if (g_ext.dur > 0 && p > g_ext.dur) p = g_ext.dur;
        out->duration_ms = g_ext.dur;
        out->position_ms = (long)p;
        out->have_track = g_ext.title[0] != 0;
        out->path_seq = g_ext.path_seq;
        out->pos_seq = out->seq;
        out->pos_id = 0;
        out->is_favorite = 0;
        out->state = g_ext.speed > 0 ? 2 : 1;
    }
    pthread_mutex_unlock(&g_mu);
}
