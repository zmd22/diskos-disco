/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The ipc.h API on discfw (make DISCFW=1; ipc.c is the same API for FiiO's mq_player).
 *
 * Disco speaks FiiO's player commands everywhere. Here a worker thread translates them for MPD, which does the
 * decoding and output, and for discsys (discfw.c), which has the volume and the DAC settings.
 *
 * The queue stays Disco's: a play builds LIST_SONG_0 (and LIST_SONG_3, the shuffle order) in song.db with the order
 * the screens expect, and MPD only holds a small window of it: the current song, a few before and some after, topped
 * up as playback moves on. So a list of any size starts at once and MPD's own library isn't needed.
 *
 * Songs the user queued (queue.c) are lined up in that window between the current song and the rest of the list. The
 * list, its shuffle order and the place in it (g_cur) stay as they are meanwhile, so it simply goes on afterwards.
 */
#include "ipc.h"
#ifdef DISKOS_DISCFW
#include "discfw.h"
#include "eqstore.h"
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

#ifndef DISCFW_DATA                /* the tests use their own folder */
#define DISCFW_DATA  "/usr/data"
#endif
#define SONG_DB      DISCFW_DATA "/fiio/db/song.db"
#define SYSCONFIG_DB DISCFW_DATA "/fiio/db/sysconfig.db"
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
    char title[160], artist[160], album[160], path[256];
    long dur, pos;
    long long at_ms;
    unsigned bump, path_seq;
} g_ext;
static void (*g_rx_notify)(void);
static _Atomic unsigned g_rx_frames, g_generation;
static _Atomic int g_ready, g_reconnected, g_send_err;
static int g_quiet_n, g_quiet_fails;
static _Atomic int g_vol_cap = VOL_MAX;
static int g_sent_vol = -1, g_sent_pct = -1;               /* 0..120 as Disco asked, and the percentage it became */

#define CMDS 64
typedef struct { char f[448]; } frame_t;
static frame_t g_cmds[CMDS];
static int g_cmd_h, g_cmd_n;
static int g_wake[2] = { -1, -1 };

static long long mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void notify(void) {
    atomic_fetch_add(&g_rx_frames, 1);
    if (g_rx_notify) g_rx_notify();
}
static void do_volume(int v);
static void on_volume(int pct) {
    int cap = atomic_load(&g_vol_cap);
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
    int state, songid, pos, len, rate, error, random, repeat, single, xfade;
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
    else if (!strcmp(k, "xfade")) s->xfade = atoi(v);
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
static win_t g_win[AHEAD + BEHIND + 8];
static int g_wn;
#define WIN_MAX (int)(sizeof g_win / sizeof *g_win)
static int g_play_state = ST_STOP;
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
static void sysconfig_put(const char *column, int v) {
    sqlite3 *c = NULL;
    char sql[128];
    snprintf(sql, sizeof sql, "UPDATE SYSCONFIG SET %s=%d WHERE ID=1 AND %s IS NOT %d;", column, v, column, v);
    if (sqlite3_open(SYSCONFIG_DB, &c) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 3000);
        if (sqlite3_exec(c, sql, NULL, NULL, NULL) != SQLITE_OK) fprintf(stderr, "settings: %s\n", sqlite3_errmsg(c));
    }
    sqlite3_close(c);
}

/* These orders are the ones Disco computes positions with (musicdb.c: mdb_play_pos, MDB_ALBUM_ORDER, MDB_FAV_ORDER). */
#define ORDER_TITLE "CASE WHEN IS_CUE=0 AND IS_ISO=0 THEN 1 WHEN IS_CUE=1 OR IS_ISO=1 THEN 2 END," \
    "CASE WHEN (IS_CUE=0 AND IS_ISO=0) THEN CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN NAME_CODE END,CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN ID END," \
    "CASE WHEN (IS_CUE=1 OR IS_ISO=1) THEN TRACK END"
#define ORDER_ALBUM "CASE WHEN DISC=0 THEN 1 ELSE 0 END,DISC,CASE WHEN TRACK=0 THEN 1 ELSE 0 END,TRACK," \
    "CASE WHEN TITLE IS NOT NULL THEN TITLE_CODE ELSE NAME_CODE END"
#define FROM_SONG(where) "FROM SONG WHERE " where " AND lower(PATH) NOT LIKE '%.m4b' "

static int album_artist_mode(void) {
    sqlite3 *c = NULL;
    sqlite3_stmt *st = NULL;
    int v = 0;
    if (sqlite3_open_v2(SYSCONFIG_DB, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK &&
        sqlite3_prepare_v2(c, "SELECT ARTIST_CLASS_TYPE FROM SYSCONFIG WHERE ID=1;", -1, &st, NULL) == SQLITE_OK &&
        sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    sqlite3_close(c);
    return v;
}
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
    int cue, dsd, loved, disc, track;
    long offset, dur;
} song_t;
static int song_read(int base_id, song_t *s) {
    sqlite3_stmt *st = NULL;
    memset(s, 0, sizeof *s);
    if (db_open() != 0) return -1;
    int ok = 0;
    if (sqlite3_prepare_v2(g_db, "SELECT PATH,IFNULL(NULLIF(TITLE,''),IFNULL(NAME,'')),IFNULL(ARTIST,''),IFNULL(ALBUM,''),IFNULL(IS_CUE,0),"
                                 "IFNULL(IS_DSD,0),IFNULL(OFFSET,0),IFNULL(DURATION,0),"
                                 "EXISTS(SELECT 1 FROM MY_LOVE M WHERE M.PATH=L.PATH AND IFNULL(M.TRACK,0)=IFNULL(L.TRACK,0)),IFNULL(DISC,0),IFNULL(TRACK,0) "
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
            s->disc = sqlite3_column_int(st, 9);
            s->track = sqlite3_column_int(st, 10);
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
                                 "EXISTS(SELECT 1 FROM MY_LOVE M WHERE M.PATH=S.PATH AND IFNULL(M.TRACK,0)=IFNULL(S.TRACK,0)),IFNULL(DISC,0),IFNULL(TRACK,0) "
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
            s->disc = sqlite3_column_int(st, 8);
            s->track = sqlite3_column_int(st, 9);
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
        case 2: src = album_artist_mode() ? FROM_SONG("COALESCE(ALBUM_ARTIST,ARTIST)=?1") "ORDER BY " ORDER_TITLE
                                          : FROM_SONG("ARTIST=?1") "ORDER BY " ORDER_TITLE; break;
        case 3: src = FROM_SONG("ALBUM=?1") "ORDER BY " ORDER_ALBUM; break;
        case 4: src = FROM_SONG(MDB_FOLDER_WHERE) "ORDER BY " MDB_FOLDER_ORDER; break;
        case 5: src = "FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=(SELECT LIST_ID FROM CUSTOM_PLAYLIST_INDEX ORDER BY LIST_ID LIMIT 1)"; break;
        case 6: src = "FROM MY_LOVE WHERE lower(PATH) NOT LIKE '%.m4b' ORDER BY " ORDER_TITLE; break;
        case 7: src = album_artist_mode() ? FROM_SONG("COALESCE(ALBUM_ARTIST,ARTIST)=?1 AND ALBUM=?2") "ORDER BY " ORDER_ALBUM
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
/* ---- what comes after this song: crossfade, and the sleep timer's "End of song" / "End of album" */
static int g_xfade;                                        /* seconds, 0 = off */
static int g_xfade_now;                                    /* for the song playing: 0 where an album runs on */
static int g_stop;                                         /* IPC_STOP_* */
static int g_album_ends;                                   /* the song playing is the last of its album */
static _Atomic int g_stopped;                              /* told to the UI once */

static int win_song(const win_t *w, song_t *s) {
    if (w->q.uid) song_read_queued(&w->q, s);
    else if (w->at < 0 || w->at >= g_n || song_read(g_base[g_order[w->at]], s) != 0) return -1;
    return 0;
}
/* does b carry on where a ends on the same album? Unknown track numbers: the list's own order has to do */
static int album_runs_on(const song_t *a, const song_t *b) {
    if (!a->album[0] || strcmp(a->album, b->album)) return 0;
    if (!a->track && !b->track) return g_mode != MODE_SHUFFLE;
    if (a->disc == b->disc) return b->track == a->track + 1;
    return b->disc == a->disc + 1 && b->track <= 1;
}
/* entry i of the window plays: look at it and the one after it, once for each pair */
static void next_look(int i) {
    static int id[2] = { -1, -1 }, mode = -1, runs_on;
    int next = i + 1 < g_wn ? g_win[i + 1].id : -1;
    if (g_win[i].id != id[0] || next != id[1] || g_mode != mode) {
        song_t a, b;
        id[0] = g_win[i].id;
        id[1] = next;
        mode = g_mode;
        runs_on = 0;
        g_album_ends = 1;
        if (next >= 0 && win_song(&g_win[i], &a) == 0 && win_song(&g_win[i + 1], &b) == 0) {
            int wraps = !g_win[i].q.uid && !g_win[i + 1].q.uid && g_win[i + 1].at <= g_win[i].at;
            int back = mode != MODE_SHUFFLE && a.track && b.track && (b.disc < a.disc || (b.disc == a.disc && b.track <= a.track));
            runs_on = album_runs_on(&a, &b);
            g_album_ends = wraps || back || !a.album[0] || strcmp(a.album, b.album) || mode == MODE_REPEAT_ONE || mode == MODE_SINGLE;
        }
    }
    g_xfade_now = runs_on ? 0 : g_xfade;
}
static int stops_here(void) {                              /* playback ends with the song playing */
    return g_stop == IPC_STOP_SONG || (g_stop == IPC_STOP_ALBUM && g_album_ends);
}
static int mode_single(void) {
    if (stops_here()) return 1;
    return (g_mode == MODE_REPEAT_ONE || g_mode == MODE_SINGLE) && !g_playq.uid && !q_waiting();
}
static int mode_repeat(void) {                             /* MPD's repeat and single wait while queued songs play */
    return g_mode == MODE_REPEAT_ONE && mode_single() && !stops_here();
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
    pthread_mutex_lock(&g_mu);
    int new_path = strcmp(g_state.path, s.path) != 0 || g_state.queued != g_playq.uid;   /* the same song again is a new play */
    int changed = new_path || g_state.pos_id != base || strcmp(g_state.title, s.title) != 0;
    g_state.seq++;
    snprintf(g_state.title, sizeof g_state.title, "%s", s.title);
    snprintf(g_state.artist, sizeof g_state.artist, "%s", s.artist);
    snprintf(g_state.album, sizeof g_state.album, "%s", s.album);
    snprintf(g_state.path, sizeof g_state.path, "%.255s", s.path);
    if (base) snprintf(g_state.playing_num, sizeof g_state.playing_num, "%d/%d", g_order[g_cur] + 1, g_n);
    else g_state.playing_num[0] = 0;
    g_state.pos_id = base;
    g_state.queued = g_playq.uid;
    g_state.list_id = row;
    g_state.is_dsd = s.dsd;
    g_state.is_favorite = s.loved;
    g_state.duration_ms = mpd_dur > 0 ? mpd_dur : s.dur;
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
    if (stops_here() && was == ST_PLAY && (s.state == ST_STOP || (s.state == ST_PAUSE && i >= 0 && g_win[i].id != last_id && s.elapsed < 1000))) {
        if (g_mode == MODE_REPEAT_ONE && s.state == ST_PAUSE && !g_playq.uid) {
            mpd_cmd(NULL, NULL, "stop");                   /* the song that repeats stays the one that's shown */
            s.state = ST_STOP;
        }
        g_stop = IPC_STOP_OFF;
        atomic_store(&g_stopped, 1);
    }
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
        next_look(i);
    }
    /* discsys sets its own order when it (re)connects to MPD; Disco's queue is the one that counts */
    if (s.random || s.repeat != mode_repeat() || s.single != mode_single()) mode_to_mpd();
    if (s.xfade != g_xfade_now) mpd_cmd(NULL, NULL, "crossfade %d", g_xfade_now);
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
        else if (fscanf(f, "%d %d %d %255[^\n]", &q.track, &q.cue, &q.iso, q.path) == 4) q.uid = -1;   /* a queued song played */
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
static unsigned hex(const char *s, int n) {
    unsigned v = 0;
    for (int i = 0; i < n && s[i]; i++) {
        char c = s[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (d < 0) break;
        v = v * 16 + (unsigned)d;
    }
    return v;
}
static void set_mode(int mode) {
    if (mode < MODE_SEQ || mode > MODE_SINGLE) return;
    int was = g_mode;
    g_mode = mode;
    sysconfig_put("PLAY_MODE", mode);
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
static void do_play(const char *f) {
    int start = (int)hex(f + 8, 4), type = (int)hex(f + 12, 4);
    ma_yield();
    if (type == 0) {                                       /* a jump inside the queue, by its place in the list */
        if (start < g_n) {
            int at = start;
            while (g_mode == MODE_SHUFFLE && at < g_n && g_order[at] != start) at++;
            if (g_mode == MODE_SHUFFLE && at == g_n)
                for (at = 0; at < g_n && g_order[at] != start;) at++;
            if (at < g_n) play_at(at);
        }
        return;
    }
    int first = queue_build(type, start, f + 16);
    if (first < 0) return;                                 /* Disco reports "Couldn't start playback" when nothing plays */
    mpd_cmd(NULL, NULL, "clear");
    g_wn = 0;
    order_make(first);
    play_at(g_cur);
}
static int skip_follows(void) {
    pthread_mutex_lock(&g_mu);
    const char *f = g_cmd_n > 0 ? g_cmds[g_cmd_h].f : "";
    int yes = !strcmp(f, "0201000C0001") || !strcmp(f, "0201000C0002");
    pthread_mutex_unlock(&g_mu);
    return yes;
}
static void do_transport(int what) {
    static int skipped = -1;                               /* where the presses so far lead, while more are waiting */
    if (what || g_play_state != ST_PLAY) ma_yield();       /* Sendspin gives the output back first */
    if (what == 0) {
        if (g_play_state == ST_PLAY) mpd_cmd(NULL, NULL, "pause 1");
        else if (g_play_state == ST_PAUSE) mpd_cmd(NULL, NULL, "pause 0");
        else if (g_cur >= 0 && g_cur < g_n) play_at(g_cur);
        else if (g_playq.uid) {
            ipc_qsong_t q = g_playq;
            play_queued_song(&q);
        } else play_queued(0);
    } else if (what == 1 && skipped < 0 && q_waiting() > 0) {   /* the queue comes first */
        if (skip_follows()) q_take(0);
        else if (play_queued(0) != 0 && list_next() >= 0) play_at(list_next());
    } else if (g_n > 0 && g_cur >= 0) {
        int from = skipped >= 0 && skipped < g_n ? skipped : g_cur, at = step_from(from, what == 1 ? 1 : -1);
        if (g_playq.uid && skipped < 0 && (what != 1 || g_mode == MODE_REPEAT_ONE)) at = g_cur;   /* back to the song before the queue */
        if (at < 0) at = what == 1 ? 0 : from;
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
static void do_volume(int v) {
    int cap = atomic_load(&g_vol_cap);
    if (v > cap) v = cap;
    int pct = (v * 100 + VOL_MAX / 2) / VOL_MAX;
    if (v > 0 && pct == 0) pct = 1;
    if (pct * VOL_MAX + 50 >= (cap + 1) * 100 && pct > 0) pct--;   /* rounded up past the maximum */
    pthread_mutex_lock(&g_mu);
    g_sent_vol = v;
    g_sent_pct = pct;
    pthread_mutex_unlock(&g_mu);
    discfw_send("vol %d", pct);
}
/* The equalizer: discfw does the filtering. The chosen preset becomes one discfw preset, "Disco", used on every output.
 * live: only its values changed (a finger on the equalizer), the outputs have it already. */
static void do_eq(int preset, int live) {
    static const char *const OUT[] = { "jack35", "jack44", "spdif", "bt", "usb" };
    char text[1700];
    if (preset > 0) {
        /* while the presets can't be read, discfw keeps what it had */
        if (eqstore_load() != 0 || eqstore_text(preset, text, sizeof text) < 0) return;
        if (discfw_send("eq put name=Disco text=%s", text) != 0 || live) return;
    }
    for (unsigned i = 0; i < sizeof OUT / sizeof *OUT; i++) discfw_send("set eq.%s %s", OUT[i], preset > 0 ? "my:Disco" : "");
}
static void run_frame(const char *f) {
    char tag[5] = "";
    snprintf(tag, sizeof tag, "%.4s", f);
    int v = strlen(f) >= 12 ? (int)hex(f + 8, 4) : 0;
    q_sync();
    if (!strcmp(tag, "0100") && strlen(f) >= 16) do_play(f);
    else if (!strcmp(tag, "0201")) do_transport(v);
    else if (!strcmp(tag, "0102")) set_mode(v);
    else if (!strcmp(tag, "0103") && strlen(f) >= 16) {
        unsigned ms = hex(f + 8, 8);
        if (g_play_state != ST_STOP) mpd_cmd(NULL, NULL, "seekcur %u.%03u", ms / 1000, ms % 1000);
    }
    else if (!strcmp(tag, "0104")) do_favourite(v);
    else if (!strcmp(tag, "0Q00")) return;                 /* the queue changed: q_sync has it, the refresh lines it up */
    else if (!strcmp(tag, "0Q01")) {
        int i = q_find((int)hex(f + 8, 8));
        ma_yield();
        if (i >= 0) play_queued(i);
    }
    else if (!strcmp(tag, "0Q02")) g_stop = v;             /* the refresh after this tells MPD */
    else if (!strcmp(tag, "0Q03")) g_xfade = v;
    else if (!strcmp(tag, "0202")) return;                 /* "what's playing?": the refresh after every command answers */
    else if (!strcmp(tag, "0715")) do_volume(v);
    else if (!strcmp(tag, "0711")) {
        /* a ceiling on Disco's scale; discfw's own maximum would stretch the whole scale instead */
        discfw_state_t d;
        atomic_store(&g_vol_cap, v > VOL_MAX ? VOL_MAX : v);
        discfw_get_state(&d);
        if (d.volume_pct >= 0) on_volume(d.volume_pct);
    }
    else if (!strcmp(tag, "0713")) discfw_set("audio.balance", v & 0x100 ? -(v & 0xFF) : v & 0xFF);
    else if (!strcmp(tag, "0812")) discfw_set("audio.dre", v == 0);
    else if (!strcmp(tag, "0653")) {
        static const char *const FILTER[] = { "fast_ll", "slow_ll", "slow_pc", "fast_pc", "nos", "wideband" };
        if (v >= 0 && v < 6) discfw_send("set audio.filter %s", FILTER[v]);
    }
    else if (!strcmp(tag, "0689")) do_eq(v & 0xFF, v >> 8);
    else if (!strcmp(tag, "0718")) discfw_send("set play.replaygain %s", v == 1 ? "track" : v == 2 ? "album" : "off");
    else if (!strcmp(tag, "0684")) discfw_send("set play.resume %s", v == 1 ? "position" : v == 2 ? "song" : "off");
    else if (!strcmp(tag, "0648")) sysconfig_put("ARTIST_CLASS_TYPE", v == 1);
    else if (!strcmp(tag, "0646")) sysconfig_put("SCREEN_ROT", v);
    else if (!strncmp(tag, "082", 3) && tag[3] >= '0' && tag[3] <= '2') {
        static const char *const KEY[] = { "KEY_SINGLE_CLICK_SLE", "KEY_DOUBLE_CLICK_SLE", "KEY_LONG_PRESS_SLE" };
        sysconfig_put(KEY[tag[3] - '0'], v);
        discfw_keys_send();
    }
    else if (!strcmp(tag, "0664")) sysconfig_put("POWER_SAVE", v);
    else if (!strcmp(tag, "0808")) {
        sysconfig_put("CHARGE_PROTECT", v == 1);
        discfw_set("battery.limit", v == 1 ? 80 : 100);
    }
    else if (!strcmp(tag, "0806")) {
        if (v > 0) discfw_send("poweroff");
    }
    /* 0642/0657/0666/06xx: FiiO's player modes and output routes, which discfw handles by itself */
}
static int frame_take(frame_t *out) {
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
        atomic_store(&g_ready, 1);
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
            frame_t f;
            while (g_fd >= 0 && frame_take(&f)) {
                run_frame(f.f);
                if (strncmp(f.f, "07", 2)) refresh();      /* the next one may be a toggle: it needs the state now */
            }
            refresh();
        }
        mpd_close();
        g_play_state = ST_STOP;
        atomic_store(&g_ready, 0);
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
static int send_frame(const char *frame) {
    if (strlen(frame) >= sizeof g_cmds[0].f) return -1;
    pthread_mutex_lock(&g_mu);
    int ok = g_cmd_n < CMDS;
    int last = (g_cmd_h + g_cmd_n - 1 + CMDS) % CMDS;
    if (g_cmd_n > 0 && !strncmp(frame, "0715", 4) && !strncmp(g_cmds[last].f, "0715", 4)) {
        snprintf(g_cmds[last].f, sizeof g_cmds[0].f, "%s", frame);   /* a volume drag: only the newest level matters */
        ok = 1;
    } else if (ok) snprintf(g_cmds[(g_cmd_h + g_cmd_n++) % CMDS].f, sizeof g_cmds[0].f, "%s", frame);
    pthread_mutex_unlock(&g_mu);
    char c = 1;
    ssize_t w = write(g_wake[1], &c, 1);
    (void)w;                                               /* a full pipe already means "wake up" */
    return ok ? 0 : -1;
}
int ipc_send_cmd(const char *frame) {
    int rc = send_frame(frame);
    if (rc < 0 && g_quiet_n > 0) g_quiet_fails++;
    else if (rc < 0) atomic_store(&g_send_err, 1);
    return rc;
}
void ipc_queue_set(const ipc_qsong_t *q, int n) {
    ipc_qsong_t *copy = n > 0 ? malloc((size_t)n * sizeof *copy) : NULL;
    if (n > 0 && !copy) return;
    if (n > 0) memcpy(copy, q, (size_t)n * sizeof *copy);
    pthread_mutex_lock(&g_mu);
    free(g_q_new);
    g_q_new = copy;
    g_q_new_n = n;
    pthread_mutex_unlock(&g_mu);
    send_frame("0Q00000C0000");                            /* only a wake-up: the next command brings it along as well */
}
int ipc_queue_play(int uid) {
    char f[20];
    snprintf(f, sizeof f, "0Q010010%08X", (unsigned)uid);
    return ipc_send_cmd(f);
}
void ipc_stop_after(int what) {
    char f[20];
    atomic_store(&g_stopped, 0);
    snprintf(f, sizeof f, "0Q02000C%04X", (unsigned)what);
    send_frame(f);
}
int ipc_take_stopped(void) {
    return atomic_exchange(&g_stopped, 0);
}
void ipc_set_crossfade(int seconds) {
    char f[20];
    snprintf(f, sizeof f, "0Q03000C%04X", (unsigned)seconds);
    send_frame(f);
}
int ipc_queue_took(void) {
    return atomic_load(&g_took);
}
int ipc_send_quiet(const char *frame) {
    return send_frame(frame);
}
int ipc_send_probe(const char *frame) {
    return ipc_is_ready() ? send_frame(frame) : 0;
}
void ipc_quiet_begin(void) {
    g_quiet_n++;
}
int ipc_quiet_end(void) {
    if (g_quiet_n > 0) g_quiet_n--;
    int f = g_quiet_fails;
    if (!g_quiet_n) g_quiet_fails = 0;
    return f;
}
int ipc_drop_queued(const char *prefix) {
    int dropped = 0;
    size_t n = strlen(prefix);
    pthread_mutex_lock(&g_mu);
    int total = g_cmd_n;
    g_cmd_n = 0;
    for (int i = 0; i < total; i++) {                      /* move the rest up in place: never past the one being read */
        frame_t *e = &g_cmds[(g_cmd_h + i) % CMDS];
        if (!strncmp(e->f, prefix, n)) dropped++;
        else {
            frame_t *to = &g_cmds[(g_cmd_h + g_cmd_n++) % CMDS];
            if (to != e) *to = *e;
        }
    }
    pthread_mutex_unlock(&g_mu);
    return dropped;
}
void ipc_tx_pump(void) {
}
int ipc_tx_waiting(void) {
    return 0;
}
int ipc_is_ready(void) {
    return atomic_load(&g_ready);
}
int ipc_take_send_error(void) {
    return atomic_exchange(&g_send_err, 0);
}
void ipc_health_check(void) {
}
int ipc_take_reconnected(void) {
    return atomic_exchange(&g_reconnected, 0);
}
unsigned ipc_rx_frames(void) {
    return atomic_load(&g_rx_frames);
}
unsigned ipc_generation(void) {
    return atomic_load(&g_generation);
}
int ipc_player_mode(void) {
    return 8;                                              /* local playback */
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
#endif
