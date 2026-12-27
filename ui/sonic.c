/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Smart Playlists - see sonic.h.
 *
 * What was heard is in /usr/data/diskos_sound.db: a header, then one record of fixed size per song. A song is written as soon
 * as it is finished, so the scan can stop at any moment, also by a flat battery, and goes on with the next song. Records are
 * only added at the end, or replaced in place when a file has changed: 28,000 songs are 3 MB, written once. A record names its song
 * by a hash of path and start, so a rescan of the library changes nothing.
 *
 * The scan is one thread here and one helper process. The thread does no polling while there is nothing to do. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "sonic.h"
#include "config.h"
#include "i18n.h"
#include "memlocked.h"
#include "monotime.h"
#include "musicdb.h"
#include "scanner.h"
#include "sqlite3.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef SONIC_HELPER
#define SONIC_HELPER "/opt/diskos/bin/diskos-sonic"
#endif
#ifndef SONIC_FILE
#define SONIC_FILE "/usr/data/diskos_sound.db"
#endif
#ifndef SONIC_DB
#define SONIC_DB "/usr/data/fiio/db/song.db"
#endif

#ifndef SONIC_MEMINFO
#define SONIC_MEMINFO "/proc/meminfo"
#endif

#define NF 23
#define MEM_START_KB 24000      /* free memory needed to start the helper (it takes 8 to 17 MB) ... */
#define MEM_STOP_KB   8000      /* ... and under which it is stopped at once */
#define MEM_REST_MS  60000
#define MEM_HELPER_KB 28000     /* a file that makes the helper grow past this is given up */
#define SYNC_SONGS 20           /* the numbers reach the flash at least this often */
#define MIN_LEN_MS 20000        /* shorter: a skit or a jingle, never picked */

/* bliss's own weights (0.14, features version 2): the tempo is uncertain, and the 13 values for harmony count like 3 */
static float weight(int i) {
    return i == 0 ? 0.25f : i < 10 ? 1.0f : 3.0f / 13.0f;
}

typedef struct {
    char magic[8];
    uint32_t ms_per_s[2];       /* measured: milliseconds the scan takes per second of music, [0] in the background, [1] at full speed */
    uint32_t spare[2];
} head_t;
typedef struct __attribute__((packed, aligned(4))) {
    uint64_t key;
    uint32_t dur_ms;            /* another length later: another recording under the same name */
    uint8_t  ok;                /* 1 heard, 2 can't be read */
    uint8_t  len;               /* how much was heard: "smart_len" */
    uint16_t check;
    float    f[NF];
} rec_t;
_Static_assert(sizeof(rec_t) == 108 && sizeof(head_t) == 24, "file layout");
static const char MAGIC[8] = "DSOUND1";

typedef struct {
    int id, rec;                /* SONG.ID; the record it replaces, or -1 */
} todo_t;
typedef struct {
    uint64_t key;
    int v;
} pair_t;

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_cv = PTHREAD_COND_INITIALIZER;
static struct {                 /* what the main thread wants, under g_mu */
    int on, paused, charging_only, full, len, plugged, other, held, picking, library;
    unsigned lib_gen;
} g_want;
static sonic_status_t g_st;     /* under g_mu */
static int g_thread, g_helper_up;
static pid_t g_pid;             /* the scan's helper, under g_mu: sonic_stop() ends it from outside */
static double g_left_audio;     /* seconds of music still to hear, under g_mu */
static uint32_t g_rate[2];
static int g_rate_n[2];          /* songs in that average, up to 20 */
static int g_broken;
static long long g_mem_until;

static uint64_t song_key(const char *path, long long start_ms) {
    uint64_t h = 1469598103934665603ull;
    for (const unsigned char *p = (const unsigned char *)path; *p; p++) {
        h ^= *p;
        h *= 1099511628211ull;
    }
    for (int i = 0; i < 8; i++) {
        h ^= (unsigned char)(start_ms >> (8 * i));
        h *= 1099511628211ull;
    }
    return h;
}
static uint16_t rec_check(const rec_t *r) {
    rec_t t = *r;
    t.check = 0;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof t; i++) {
        h ^= ((const unsigned char *)&t)[i];
        h *= 16777619u;
    }
    return (uint16_t)(h ^ (h >> 16));
}
static int by_key(const void *a, const void *b) {
    uint64_t x = ((const pair_t *)a)->key, y = ((const pair_t *)b)->key;
    return x < y ? -1 : x > y;
}
static int find_key(const pair_t *p, int n, uint64_t key) {
    int a = 0, b = n;
    while (a < b) {
        int m = (a + b) / 2;
        if (p[m].key < key) a = m + 1;
        else b = m;
    }
    return a < n && p[a].key == key ? p[a].v : -1;
}
static long mem_available_kb(void) {
    FILE *f = fopen(SONIC_MEMINFO, "r");
    char line[96];
    long v = -1;
    while (f && fgets(line, sizeof line, f)) if (sscanf(line, "MemAvailable: %ld", &v) == 1) break;
    if (f) fclose(f);
    if (v < 0) return v;
    static long locked;                                /* what the kernel counts but holds back: until the next restart */
    static long long looked;
    if (!locked && (!looked || mono_ms() - looked > 10000)) {
        looked = mono_ms();
        locked = (long)mem_locked_kb();
    }
    return v > locked ? v - locked : 0;
}

/* ---- the file ------------------------------------------------------------------------------------------------------- */
typedef struct {
    const char *map;
    size_t size;
    const rec_t *r;             /* in the map: read through rec_get, records are not aligned */
    int n;
} store_t;
static int store_map(store_t *s) {                     /* 1 = there is something in it */
    memset(s, 0, sizeof *s);
    int fd = open(SONIC_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    struct stat st;
    void *m = MAP_FAILED;
    if (fstat(fd, &st) == 0 && st.st_size >= (off_t)(sizeof(head_t) + sizeof(rec_t)))
        m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return 0;
    if (memcmp(m, MAGIC, sizeof MAGIC)) {
        munmap(m, (size_t)st.st_size);
        return 0;
    }
    s->map = m;
    s->size = (size_t)st.st_size;
    s->r = (const rec_t *)(s->map + sizeof(head_t));
    s->n = (int)((s->size - sizeof(head_t)) / sizeof(rec_t));   /* half a record at the end: the power went, it is written again */
    return 1;
}
static void store_unmap(store_t *s) {
    if (s->map) munmap((void *)s->map, s->size);
    memset(s, 0, sizeof *s);
}
static int rec_get(const store_t *s, int i, rec_t *out) {     /* 1 = a whole record */
    memcpy(out, s->map + sizeof(head_t) + (size_t)i * sizeof(rec_t), sizeof *out);
    return (out->ok == 1 || out->ok == 2) && out->check == rec_check(out);
}
/* every record by song; *n 0 and NULL when there are none */
static pair_t *store_index(const store_t *s, int *n) {
    *n = 0;
    if (!s->n) return NULL;
    pair_t *p = malloc((size_t)s->n * sizeof *p);
    if (!p) return NULL;
    rec_t r;
    for (int i = 0; i < s->n; i++) if (rec_get(s, i, &r)) p[(*n)++] = (pair_t){ r.key, i };
    qsort(p, (size_t)*n, sizeof *p, by_key);
    return p;
}
static void rates_from(const head_t *h) {
    pthread_mutex_lock(&g_mu);
    for (int i = 0; i < 2; i++) if (!g_rate_n[i] && h->ms_per_s[i]) {
        g_rate[i] = h->ms_per_s[i];
        g_rate_n[i] = 20;
    }
    pthread_mutex_unlock(&g_mu);
}
static int store_open(void) {                          /* for writing; -1 = no room, or no such place */
    int fd = open(SONIC_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    head_t h;
    if (pread(fd, &h, sizeof h, 0) != sizeof h || memcmp(h.magic, MAGIC, sizeof MAGIC)) {
        memset(&h, 0, sizeof h);
        memcpy(h.magic, MAGIC, sizeof MAGIC);
        if (ftruncate(fd, 0) != 0 || pwrite(fd, &h, sizeof h, 0) != sizeof h) {
            close(fd);
            return -1;
        }
    }
    rates_from(&h);
    return fd;
}
static void store_rates(void) {                        /* the speed measured last time, without opening it for writing */
    head_t h;
    int fd = open(SONIC_FILE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    if (pread(fd, &h, sizeof h, 0) == sizeof h && !memcmp(h.magic, MAGIC, sizeof MAGIC)) rates_from(&h);
    close(fd);
}
static int store_put(int fd, int rec, rec_t *r) {
    r->check = 0;
    r->check = rec_check(r);
    if (rec < 0) {
        struct stat st;
        if (fstat(fd, &st) != 0) return 0;
        rec = (int)((st.st_size - (off_t)sizeof(head_t)) / (off_t)sizeof(rec_t));
    }
    off_t at = (off_t)sizeof(head_t) + (off_t)rec * (off_t)sizeof(rec_t);
    if (pwrite(fd, r, sizeof *r, at) == (ssize_t)sizeof *r) return 1;
    if (errno == ENOSPC) (void)!ftruncate(fd, at);
    return 0;
}
static void store_sync(int fd) {
    head_t h = { .ms_per_s = { g_rate[0], g_rate[1] } };
    memcpy(h.magic, MAGIC, sizeof MAGIC);
    (void)!pwrite(fd, &h, sizeof h, 0);
    fdatasync(fd);
}

/* ---- the helper ----------------------------------------------------------------------------------------------------- */
typedef struct {
    pid_t pid;
    int in, out;                /* its stdin and stdout */
    char buf[512];
    int len;
} helper_t;
static int helper_start(helper_t *h, int full, int len, int alone) {
    extern char **environ;
    int a[2], b[2];
    memset(h, 0, sizeof *h);
    if (pipe2(a, O_CLOEXEC) != 0) return 0;
    if (pipe2(b, O_CLOEXEC) != 0) {
        close(a[0]);
        close(a[1]);
        return 0;
    }
    /* in the background: a quarter of one of the two cores. At full speed both, but only what nothing else asks for */
    char *argv[] = { (char *)SONIC_HELPER, "--share", full || alone ? "0" : "25", "--cores", full || alone ? "0" : "1",
                     "--pieces", "1", "--piece", len == 0 ? "30" : len == 1 ? "60" : "0", NULL };
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    sigset_t none, dfl;
    posix_spawn_file_actions_init(&fa);
    posix_spawnattr_init(&at);
    posix_spawn_file_actions_adddup2(&fa, a[0], 0);
    posix_spawn_file_actions_adddup2(&fa, b[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    for (int fd = 3; fd < 256; fd++) posix_spawn_file_actions_addclose(&fa, fd);
    sigemptyset(&none);
    sigemptyset(&dfl);
    sigaddset(&dfl, SIGPIPE);
    posix_spawnattr_setsigmask(&at, &none);
    posix_spawnattr_setsigdefault(&at, &dfl);
    posix_spawnattr_setpgroup(&at, 0);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    int rc = posix_spawn(&h->pid, SONIC_HELPER, &fa, &at, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    close(a[0]);
    close(b[1]);
    if (rc != 0) {
        close(a[1]);
        close(b[0]);
        h->pid = 0;
        return 0;
    }
    h->in = a[1];
    h->out = b[0];
    return 1;
}
static int helper_stop(helper_t *h) {                  /* its wait status */
    int status = 0;
    if (h->pid <= 0) return 0;
    pthread_mutex_lock(&g_mu);
    if (g_pid == h->pid) g_pid = 0;                    /* before the number can belong to somebody else */
    pthread_mutex_unlock(&g_mu);
    kill(h->pid, SIGKILL);
    close(h->in);
    close(h->out);
    while (waitpid(h->pid, &status, 0) < 0 && errno == EINTR) {
    }
    h->pid = 0;
    return status;
}
static int helper_ask(helper_t *h, int id, long long start, long long len, const char *path) {
    char line[1200];
    int n = snprintf(line, sizeof line, "%d\t%lld\t%lld\t%s\n", id, start, len, path);
    if (n >= (int)sizeof line || strchr(path, '\n')) return -1;
    sigset_t pipe, old, got;                           /* a helper that just died: an error here, not a signal for Disco */
    sigemptyset(&pipe);
    sigaddset(&pipe, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe, &old);
    int ok = write(h->in, line, (size_t)n) == n;
    struct timespec zero = { 0, 0 };
    sigpending(&got);
    if (!ok && sigismember(&got, SIGPIPE)) sigtimedwait(&pipe, NULL, &zero);
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    h->len = 0;
    return ok;
}
static long helper_kb(const helper_t *h) {
    char p[40];
    long all = 0, rss = 0;
    snprintf(p, sizeof p, "/proc/%d/statm", (int)h->pid);
    FILE *f = fopen(p, "r");
    if (f && fscanf(f, "%ld %ld", &all, &rss) != 2) rss = 0;
    if (f) fclose(f);
    return rss * (sysconf(_SC_PAGESIZE) / 1024);
}
/* the answer: 1 heard, 2 can't be read, 0 not there yet, -1 the helper is gone, 3 it takes too much memory. Waits ms at most */
static int helper_answer(helper_t *h, int id, int ms, float *f, int *heard_s) {
    struct pollfd p = { .fd = h->out, .events = POLLIN };
    int rc = poll(&p, 1, ms);
    if (rc < 0) return errno == EINTR ? 0 : -1;
    if (rc == 0) return helper_kb(h) > MEM_HELPER_KB ? 3 : 0;
    ssize_t n = read(h->out, h->buf + h->len, sizeof h->buf - 1 - (size_t)h->len);
    if (n < 0) return errno == EINTR ? 0 : -1;
    if (n == 0) return -1;
    h->len += (int)n;
    h->buf[h->len] = 0;
    if (!strchr(h->buf, '\n')) return h->len >= (int)sizeof h->buf - 1 ? -1 : 0;
    int who = 0, heard = 0, cpu = 0, at = 0;
    if (sscanf(h->buf, "no\t%d", &who) == 1 && who == id) return 2;
    if (sscanf(h->buf, "ok\t%d\t%d\t%d\t%n", &who, &heard, &cpu, &at) < 3 || who != id || !at) return -1;
    unsigned char raw[NF * 4];
    for (int i = 0; i < NF * 4; i++) {
        unsigned v;
        if (sscanf(h->buf + at + 2 * i, "%2x", &v) != 1) return -1;
        raw[i] = (unsigned char)v;
    }
    memcpy(f, raw, sizeof raw);
    for (int i = 0; i < NF; i++) if (!isfinite(f[i])) return 2;
    if (heard_s) *heard_s = heard;
    return 1;
}

/* ---- the library ---------------------------------------------------------------------------------------------------- */
static sqlite3 *lib_open(void) {
    sqlite3 *d = NULL;
    if (sqlite3_open_v2(SONIC_DB, &d, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, NULL) != SQLITE_OK) {
        sqlite3_close(d);
        return NULL;
    }
    sqlite3_busy_timeout(d, 3000);
    sqlite3_exec(d, "PRAGMA cache_size=-256;", 0, 0, 0);
    return d;
}
#define SONG_SCAN "SELECT ID,PATH,IFNULL(OFFSET,0),IFNULL(DURATION,0),IFNULL(IS_ISO,0) OR IFNULL(IS_DSD,0)"
static double heard_of(int len, double dur_ms) {      /* seconds of a song that are listened to */
    double all = dur_ms > 0 ? dur_ms / 1000 : 200, part = len == 0 ? 30 : len == 1 ? 60 : all;
    return all < part * 1.1 ? all : part;
}
/* What is left to do, in an order that jumps about: after a quarter of the scan there is a quarter of every artist, not A to G. */
static todo_t *todo_load(int len, int *n_out) {
    *n_out = 0;
    store_t s;
    store_map(&s);
    int nk = 0, total = 0, unread = 0, n = 0, cap = 0, bad = 0;
    double audio = 0;
    pair_t *idx = store_index(&s, &nk);
    todo_t *t = NULL;
    sqlite3 *d = lib_open();
    sqlite3_stmt *q = NULL;
    int rc = SQLITE_ERROR;
    if (d && sqlite3_prepare_v2(d, SONG_SCAN " FROM SONG;", -1, &q, NULL) == SQLITE_OK) {
        while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
            const char *path = (const char *)sqlite3_column_text(q, 1);
            if (!path) continue;
            total++;
            if (sqlite3_column_int(q, 4)) {            /* SACD and DSD: nothing here reads them */
                unread++;
                continue;
            }
            double dur = sqlite3_column_double(q, 3);
            int at = find_key(idx, nk, song_key(path, sqlite3_column_int64(q, 2)));
            rec_t r;
            if (at >= 0 && rec_get(&s, at, &r) && fabs((double)r.dur_ms - dur) < 2000) {
                unread += r.ok == 2;
                continue;
            }
            if (n == cap) {
                cap = cap ? cap * 2 : 1024;
                todo_t *m = realloc(t, (size_t)cap * sizeof *m);
                if (!m) {
                    bad = 1;
                    break;
                }
                t = m;
            }
            t[n++] = (todo_t){ sqlite3_column_int(q, 0), at };
            audio += heard_of(len, dur);
        }
    }
    sqlite3_finalize(q);
    sqlite3_close(d);
    free(idx);
    store_unmap(&s);
    if (bad || rc != SQLITE_DONE) {
        free(t);
        return NULL;
    }
    uint32_t x = 2463534242u;
    for (int i = n - 1; i > 0; i--) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        int j = (int)(x % (uint32_t)(i + 1));
        todo_t k = t[i];
        t[i] = t[j];
        t[j] = k;
    }
    pthread_mutex_lock(&g_mu);
    g_st.total = total;
    g_st.done = total - n;
    g_st.unreadable = unread;
    g_left_audio = audio;
    pthread_mutex_unlock(&g_mu);
    *n_out = n;
    return t ? t : calloc(1, sizeof *t);
}
static int song_get(int id, char *path, int cap, long long *start, long long *dur) {
    sqlite3 *d = lib_open();
    sqlite3_stmt *q = NULL;
    int ok = 0;
    if (d && sqlite3_prepare_v2(d, SONG_SCAN " FROM SONG WHERE ID=?1;", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            const char *p = (const char *)sqlite3_column_text(q, 1);
            if (p && (int)strlen(p) < cap) {
                strcpy(path, p);
                *start = sqlite3_column_int64(q, 2);
                *dur = sqlite3_column_int64(q, 3);
                ok = 1;
            }
        }
    }
    sqlite3_finalize(q);
    sqlite3_close(d);
    return ok;
}
/* a track inside a file is asked for by start and length; for a file of its own the length is left to the file */
static long long ask_len(const char *path, long long start, long long dur) {
    return start > 0 || mdb_song_multi(path) ? dur : 0;
}

/* ---- the scan ------------------------------------------------------------------------------------------------------- */
static int state_now(void) {                           /* under g_mu */
    if (!g_want.on) return SONIC_OFF;
    if (g_broken) return SONIC_BROKEN;
    if (g_want.paused) return SONIC_PAUSED;
    if (g_want.held) return SONIC_CARD;
    if (!g_want.library) return SONIC_LIBRARY;
    if (g_want.other) return SONIC_MODE;
    if (g_want.charging_only && !g_want.plugged) return SONIC_CHARGER;
    if (g_mem_until > mono_ms()) return SONIC_MEMORY;
    return SONIC_RUNNING;
}
static void helper_end(void) {                          /* under g_mu: what the scan is at right now ends at once, if it may not go on */
    if (g_pid > 0 && (state_now() != SONIC_RUNNING || g_want.picking)) kill(g_pid, SIGKILL);
    pthread_cond_broadcast(&g_cv);
}
static void *scan_thread(void *arg) {
    (void)arg;
    pthread_setname_np(pthread_self(), "sonic");
    helper_t h = { 0 };
    todo_t *todo = NULL;
    int n = 0, at = 0, fd = -1, unsynced = 0, deaths = 0, h_full = 0, h_len = 0;
    unsigned gen = 0, counted = 0;                     /* the library counted: its lib_gen + 1 */
    int list_len = -1;
    for (;;) {
        /* wait until there is something to do and it may be done */
        pthread_mutex_lock(&g_mu);
        for (;;) {
            int s = state_now();
            if (s == SONIC_RUNNING && !g_want.picking) {
                if (!todo || at < n || gen != g_want.lib_gen) break;
                s = SONIC_DONE;
            }
            if (s != SONIC_RUNNING) g_st.state = s;
            if (h.pid || fd >= 0 || g_helper_up) {     /* resting: no process, no memory, everything on the flash; also when
                                                        * nothing was left to hear, or picking and stopping would wait forever */
                pthread_mutex_unlock(&g_mu);
                helper_stop(&h);
                if (fd >= 0) {
                    store_sync(fd);
                    close(fd);
                }
                fd = -1;
                unsynced = 0;
                pthread_mutex_lock(&g_mu);
                g_helper_up = 0;
                pthread_cond_broadcast(&g_cv);
                continue;
            }
            if (todo && s != SONIC_DONE) {
                free(todo);
                todo = NULL;
            }
            if ((s == SONIC_CHARGER || s == SONIC_PAUSED || s == SONIC_MODE) && counted != g_want.lib_gen + 1 && !g_want.picking) {
                int len = g_want.len;                  /* how much there is to do shows while it waits, too */
                counted = g_want.lib_gen + 1;
                pthread_mutex_unlock(&g_mu);
                store_rates();
                free(todo_load(len, &n));
                pthread_mutex_lock(&g_mu);
                continue;
            }
            if (s == SONIC_MEMORY) {
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_sec += 5;
                pthread_cond_timedwait(&g_cv, &g_mu, &ts);
            } else pthread_cond_wait(&g_cv, &g_mu);
        }
        int full = g_want.full, len = g_want.len;
        unsigned want_gen = g_want.lib_gen;
        g_st.state = SONIC_RUNNING;
        g_helper_up = 1;                               /* from here on sonic_stop() waits for us */
        pthread_mutex_unlock(&g_mu);

        if (!todo || gen != want_gen || list_len != len) {
            free(todo);
            at = 0;
            todo = todo_load(len, &n);
            gen = want_gen;
            list_len = len;
            if (!todo) {                               /* the library is busy: again in a while */
                n = 0;
                usleep(500000);
                pthread_mutex_lock(&g_mu);
                g_mem_until = mono_ms() + 10000;
                pthread_mutex_unlock(&g_mu);
            }
            continue;
        }
        if (h.pid && (h_full != full || h_len != len)) helper_stop(&h);
        long kb = mem_available_kb();
        if (kb >= 0 && kb < (h.pid ? MEM_STOP_KB : MEM_START_KB)) {
            pthread_mutex_lock(&g_mu);
            g_mem_until = mono_ms() + MEM_REST_MS;
            pthread_mutex_unlock(&g_mu);
            continue;
        }
        if ((fd < 0 && (fd = store_open()) < 0) || (!h.pid && !helper_start(&h, full, len, 0))) {
            pthread_mutex_lock(&g_mu);
            g_broken = 1;
            pthread_mutex_unlock(&g_mu);
            continue;
        }
        h_full = full;
        h_len = len;
        pthread_mutex_lock(&g_mu);
        g_pid = h.pid;
        pthread_mutex_unlock(&g_mu);

        char path[1024];
        long long start = 0, dur = 0;
        todo_t *t = &todo[at];
        rec_t r = { .ok = 0, .len = (uint8_t)len };
        int got = 0, heard = 0, gone = 0;
        if (!song_get(t->id, path, sizeof path, &start, &dur) || access(path, R_OK) != 0) gone = 1;   /* deleted since */
        long long t0 = mono_ms(), limit = 600000 + dur * 3;
        if (!gone) {
            int asked = helper_ask(&h, t->id, start, ask_len(path, start, dur), path);
            got = asked < 0 ? 2 : asked ? 0 : -1;
            for (long long mem_at = t0; !got;) {
                got = helper_answer(&h, t->id, 500, r.f, &heard);
                pthread_mutex_lock(&g_mu);
                int go = state_now() == SONIC_RUNNING && !g_want.picking && g_want.full == full && g_want.len == len;
                pthread_mutex_unlock(&g_mu);
                if (!go && got <= 0) break;            /* this song is heard again next time */
                if (!got && mono_ms() - t0 > limit) got = 3;
                if (!got && mono_ms() - mem_at > 2000) {
                    mem_at = mono_ms();
                    kb = mem_available_kb();
                    if (kb >= 0 && kb < MEM_STOP_KB) {
                        pthread_mutex_lock(&g_mu);
                        g_mem_until = mono_ms() + MEM_REST_MS;
                        pthread_mutex_unlock(&g_mu);
                    }
                }
            }
            if (got == 3) {                            /* too much memory or time: this file never again, and a fresh helper */
                helper_stop(&h);
                got = 2;
            }
            if (got == 0) {                            /* told to stop */
                helper_stop(&h);
                continue;
            }
        }
        if (got < 0) {
            int st = helper_stop(&h);
            pthread_mutex_lock(&g_mu);
            int ended = state_now() != SONIC_RUNNING || g_want.picking;
            pthread_mutex_unlock(&g_mu);
            if (ended) continue;                       /* by helper_end(): this song is heard again next time */
            if (access(path, R_OK) != 0) gone = 1;     /* the card went away */
            else if (WIFEXITED(st) && WEXITSTATUS(st) == 127) deaths = 100;
            else if (WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL && ++deaths < 5) {      /* the kernel needed its memory, not this song's fault */
                pthread_mutex_lock(&g_mu);
                g_mem_until = mono_ms() + MEM_REST_MS;
                pthread_mutex_unlock(&g_mu);
                continue;
            } else {
                got = 2;                               /* this file crashes it: never again */
                deaths++;
            }
            if (deaths > 20) {
                pthread_mutex_lock(&g_mu);
                g_broken = 1;
                pthread_mutex_unlock(&g_mu);
                continue;
            }
        } else if (got == 1) deaths = 0;
        if (!gone) {
            if (got == 2 && access(path, R_OK) != 0) continue;       /* the card: not a verdict on the file */
            r.key = song_key(path, start);
            r.dur_ms = (uint32_t)(dur > 0 ? dur : 0);
            r.ok = (uint8_t)got;
            if (got == 2) memset(r.f, 0, sizeof r.f);
            if (!store_put(fd, t->rec, &r)) {
                pthread_mutex_lock(&g_mu);
                g_broken = 1;
                pthread_mutex_unlock(&g_mu);
                continue;
            }
            if (++unsynced >= SYNC_SONGS) {
                store_sync(fd);
                unsynced = 0;
            }
        }
        double s = heard_of(len, (double)dur);
        pthread_mutex_lock(&g_mu);
        if (got == 1 && heard > 0) {                   /* an average that follows slowly */
            uint32_t now = (uint32_t)((mono_ms() - t0) / heard);
            int k = g_rate_n[full] < 20 ? ++g_rate_n[full] : 20;
            g_rate[full] = (g_rate[full] * (uint32_t)(k - 1) + now + (uint32_t)k / 2) / (uint32_t)k;
            if (!g_rate[full]) g_rate[full] = 1;
        }
        g_left_audio = g_left_audio > s ? g_left_audio - s : 0;
        g_st.done++;
        if (got == 2) g_st.unreadable++;
        pthread_mutex_unlock(&g_mu);
        at++;
    }
    return NULL;
}

/* ---- picking -------------------------------------------------------------------------------------------------------- */
static struct {
    int state, kind, seed, want, n, follow;
    int ids[128];
    int *songs, ends[128];      /* ALBUMS: every album's songs, one album after the other */
} g_pick;                       /* under g_mu */

static float dist_by(const float *w, const float *a, const float *b) {
    float s = 0;
    for (int i = 0; i < NF; i++) {
        float d = a[i] - b[i];
        s += w[i] * d * d;
    }
    return s;
}
static float dist(const float *a, const float *b) {
    float s = 0;
    for (int i = 0; i < NF; i++) {
        float d = a[i] - b[i];
        s += weight(i) * d * d;
    }
    return s;
}
static int names_get(sqlite3 *d, int id, char *title, char *artist, char *album, int cap) {
    sqlite3_stmt *q = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(d, "SELECT IFNULL(TITLE,''),IFNULL(ARTIST,''),IFNULL(ALBUM,'') FROM SONG WHERE ID=?1;", -1, &q, NULL) == SQLITE_OK) {
        sqlite3_bind_int(q, 1, id);
        if (sqlite3_step(q) == SQLITE_ROW) {
            snprintf(title, (size_t)cap, "%s", (const char *)sqlite3_column_text(q, 0));
            snprintf(artist, (size_t)cap, "%s", (const char *)sqlite3_column_text(q, 1));
            snprintf(album, (size_t)cap, "%s", (const char *)sqlite3_column_text(q, 2));
            ok = 1;
        }
    }
    sqlite3_finalize(q);
    return ok;
}
#define NAME 160
#ifndef SONIC_VARY
#define SONIC_VARY 1            /* 0: always the closest songs in order (tests) */
#endif
#define RECENT 200              /* the last songs that played stay out while there are others */
#define PER_ARTIST 3            /* in one playlist: more of the same artist is what Library > Artists is for */
typedef struct {
    int n, want;
    int *ids;
    char (*title)[NAME], (*artist)[NAME];
} chosen_t;
/* a song goes in unless it is there already (another copy, a compilation) or its artist has had enough places */
static int choose(chosen_t *c, sqlite3 *d, int id) {
    char t[NAME], a[NAME], al[NAME];
    if (!names_get(d, id, t, a, al, NAME)) return 0;
    int same = 0;
    for (int i = 0; i < c->n; i++) {
        int artist = a[0] && !strcasecmp(a, c->artist[i]);
        if (c->ids[i] == id || (artist && t[0] && !strcasecmp(t, c->title[i]))) return 0;
        same += artist;
    }
    if (same >= PER_ARTIST) return 0;
    c->ids[c->n] = id;
    strcpy(c->title[c->n], t);
    strcpy(c->artist[c->n], a);
    c->n++;
    return 1;
}
typedef struct {
    float d;
    int id, rec;
} cand_t;
static int by_dist(const void *a, const void *b) {
    float x = ((const cand_t *)a)->d, y = ((const cand_t *)b)->d;
    return x < y ? -1 : x > y;
}
static int by_int(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    return x < y ? -1 : x > y;
}
/* the songs heard last (Listening Stats' log), sorted. By their number, not by the time: the clock may be wrong. */
static int recent_get(sqlite3 *d, int *ids, int cap) {
    sqlite3_stmt *q = NULL;
    int n = 0;
    if (sqlite3_prepare_v2(d, "SELECT s.ID FROM (SELECT PATH,TITLE FROM PLAY_LOG ORDER BY ID DESC LIMIT ?1) p CROSS JOIN SONG s ON s.PATH=p.PATH "
                              "WHERE IFNULL(s.TITLE,'')='' OR s.TITLE=p.TITLE;", -1, &q, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(q, 1, RECENT);
    while (n < cap && sqlite3_step(q) == SQLITE_ROW) ids[n++] = sqlite3_column_int(q, 0);
    sqlite3_finalize(q);
    qsort(ids, (size_t)n, sizeof *ids, by_int);
    return n;
}
/* "Follow Recent Songs". What the last songs that were let play have in common counts more in a mix, what they differ in less:
 * bliss's idea (variance_based_weight_matrix), but measured against how much the library itself differs there, on top of the
 * usual weights and moved by FOLLOW_MOST times at most, before their sum is made the usual one again. Songs from the farther half of the library say nothing about this mix,
 * and with fewer than FOLLOW_MIN left the weights stay as they are. */
#define FOLLOW_MAX 5
#define FOLLOW_MIN 3
#define FOLLOW_MOST 5.0f
#define FOLLOW_S (3 * 3600)     /* listened to within this time */
static int follow_get(sqlite3 *d, const store_t *s, const pair_t *idx, int nk, int seed_id, float (*f)[NF]) {
    sqlite3_stmt *q = NULL;
    int n = 0, rec[FOLLOW_MAX];
    if (sqlite3_prepare_v2(d, "SELECT s.ID,s.PATH,IFNULL(s.OFFSET,0) FROM (SELECT ID,AT,MS,PATH,TITLE FROM PLAY_LOG ORDER BY ID DESC LIMIT 30) p "
                              "CROSS JOIN SONG s ON s.PATH=p.PATH WHERE (IFNULL(s.TITLE,'')='' OR s.TITLE=p.TITLE) AND p.AT BETWEEN ?1 AND ?2 "
                              "AND (p.MS>=240000 OR p.MS*2>=IFNULL(s.DURATION,0)) ORDER BY p.ID DESC;", -1, &q, NULL) != SQLITE_OK) return 0;
    long long now = (long long)time(NULL);
    sqlite3_bind_int64(q, 1, now - FOLLOW_S);
    sqlite3_bind_int64(q, 2, now);
    while (n < FOLLOW_MAX && sqlite3_step(q) == SQLITE_ROW) {
        const char *path = (const char *)sqlite3_column_text(q, 1);
        rec_t r;
        int at = path && sqlite3_column_int(q, 0) != seed_id ? find_key(idx, nk, song_key(path, sqlite3_column_int64(q, 2))) : -1;
        for (int i = 0; i < n; i++) if (rec[i] == at) at = -1;
        if (at < 0 || !rec_get(s, at, &r) || r.ok != 1) continue;
        rec[n] = at;
        memcpy(f[n++], r.f, sizeof r.f);
    }
    sqlite3_finalize(q);
    return n;
}
/* w: the weights for a mix from `seed`; lib: how much the library's songs differ in each number. k has the usual distances. */
static int follow_weights(float *w, const float *seed, float (*f)[NF], int nf, const cand_t *k, int n, const float *lib) {
    float v[NF], usual = 0, sum = 0, harmony = 0;
    int m = 0;
    for (int i = 0; i < nf; i++) {
        float x = dist(seed, f[i]);
        int closer = 0;
        for (int j = 0; j < n; j++) closer += k[j].d < x;
        if (closer * 2 <= n) memmove(f[m++], f[i], sizeof f[i]);
    }
    if (m < FOLLOW_MIN) return 0;
    for (int i = 0; i < NF; i++) {                     /* the starting song is one of them */
        float mean = seed[i], sq = 0;
        for (int j = 0; j < m; j++) mean += f[j][i];
        mean /= (float)(m + 1);
        for (int j = 0; j <= m; j++) {
            float x = (j < m ? f[j][i] : seed[i]) - mean;
            sq += x * x;
        }
        v[i] = lib[i] > 1e-9f ? sq / (float)m / lib[i] : 1;                 /* 1: they differ as any songs do */
        if (i >= 10) harmony += v[i] / (float)(NF - 10);
    }
    for (int i = 0; i < NF; i++) {
        float by = (float)(m + 2) / ((float)(m + 1) * (i >= 10 ? harmony : v[i]) + 1);   /* few songs: half a guess that they are any songs */
        by = by > FOLLOW_MOST ? FOLLOW_MOST : by < 1 / FOLLOW_MOST ? 1 / FOLLOW_MOST : by;
        w[i] = weight(i) * by;
        usual += weight(i);
        sum += w[i];
    }
    for (int i = 0; i < NF; i++) w[i] *= usual / sum;
    if (w[0] > weight(0)) w[0] = weight(0);            /* the tempo stays as uncertain as it is */
    return 1;
}
static int pick_songs(sqlite3 *d, const store_t *s, const pair_t *idx, int nk, const float *seed, int seed_id, int journey, int follow, int want, int *out) {
    chosen_t c = { 0, want, out, malloc((size_t)want * NAME), malloc((size_t)want * NAME) };
    cand_t *k = malloc((size_t)(nk ? nk : 1) * sizeof *k);
    int n = 0, heard[RECENT * 2], nh = recent_get(d, heard, RECENT * 2);
    unsigned rnd = (unsigned)mono_ms() * 2654435761u;
    float fol[FOLLOW_MAX][NF], sum[NF] = { 0 }, sq[NF] = { 0 }, w[NF];
    int nf = follow ? follow_get(d, s, idx, nk, seed_id, fol) : 0;
    sqlite3_stmt *q = NULL;
    if (c.title && c.artist && k && sqlite3_prepare_v2(d, SONG_SCAN " FROM SONG;", -1, &q, NULL) == SQLITE_OK) {
        rec_t r;
        while (sqlite3_step(q) == SQLITE_ROW && n < nk) {
            const char *path = (const char *)sqlite3_column_text(q, 1);
            int id = sqlite3_column_int(q, 0);
            if (!path || id == seed_id) continue;
            int at = find_key(idx, nk, song_key(path, sqlite3_column_int64(q, 2)));
            if (at < 0 || !rec_get(s, at, &r) || r.ok != 1 || (r.dur_ms && r.dur_ms < MIN_LEN_MS)) continue;
            k[n++] = (cand_t){ dist(seed, r.f), id, at };
            for (int i = 0; nf >= FOLLOW_MIN && i < NF; i++) {
                sum[i] += r.f[i];
                sq[i] += r.f[i] * r.f[i];
            }
        }
        sqlite3_finalize(q);
        for (int i = 0; nf >= FOLLOW_MIN && n && i < NF; i++) sq[i] = sq[i] / (float)n - sum[i] / (float)n * (sum[i] / (float)n);
        if (nf >= FOLLOW_MIN && follow_weights(w, seed, fol, nf, k, n, sq)) {
            for (int i = 0; i < n; i++) if (rec_get(s, k[i].rec, &r)) k[i].d = dist_by(w, seed, r.f);
        }
        choose(&c, d, seed_id);
        if (!journey) {
            qsort(k, (size_t)n, sizeof *k, by_dist);
            for (int i = 0; i < n; i++) {              /* by place, moved back by chance: from the closest 2 x want, the nearer the likelier */
                k[i].d = (float)i;
                if (SONIC_VARY) k[i].d += (float)want * (float)rand_r(&rnd) / ((float)RAND_MAX + 1.0f);
                if (bsearch(&k[i].id, heard, (size_t)nh, sizeof *heard, by_int)) k[i].d += 2.0f * (float)want;
            }
            qsort(k, (size_t)n, sizeof *k, by_dist);
            for (int i = 0; i < n && c.n < want; i++) choose(&c, d, k[i].id);
        } else {
            rec_t r2;
            int fresh = 0;
            for (int i = 0; i < n; i++) if (!bsearch(&k[i].id, heard, (size_t)nh, sizeof *heard, by_int)) {
                cand_t x = k[fresh];
                k[fresh++] = k[i];
                k[i] = x;
            }
            if (fresh >= want * 4) n = fresh;
            while (n > 0 && c.n < want) {              /* one of the three closest to the last one, again and again */
                int near[3], m = 0;
                for (int i = 0; i < n; i++) {
                    if (m == 3 && k[i].d >= k[near[2]].d) continue;
                    int at = m < 3 ? m++ : 2;
                    for (; at > 0 && k[i].d < k[near[at - 1]].d; at--) near[at] = near[at - 1];
                    near[at] = i;
                }
                int b = near[SONIC_VARY ? rand_r(&rnd) % m : 0];
                cand_t got = k[b];
                k[b] = k[--n];
                if (!choose(&c, d, got.id)) continue;
                rec_get(s, got.rec, &r2);
                for (int i = 0; i < n; i++) {
                    rec_get(s, k[i].rec, &r);
                    k[i].d = dist(r2.f, r.f);
                }
            }
        }
    }
    free(k);
    free(c.title);
    free(c.artist);
    return c.n;
}
/* An album is a name, and either one album artist (else artist) or one folder: two "Greatest Hits" are two albums, while
 * a compilation without an album artist, or an album on two discs in two folders, is one. */
typedef struct {
    uint32_t name, owner, folder;
    int id, rec, up;            /* up: another song of the same album, or itself */
} track_t;
typedef struct {
    float d, f[NF];
    int id, all, n, root;
} album_t;
static int by_folder(const void *a, const void *b) {
    const track_t *x = *(track_t *const *)a, *y = *(track_t *const *)b;
    return x->name != y->name ? x->name < y->name ? -1 : 1 : x->folder != y->folder ? x->folder < y->folder ? -1 : 1 : 0;
}
static int by_owner(const void *a, const void *b) {
    const track_t *x = *(track_t *const *)a, *y = *(track_t *const *)b;
    return x->name != y->name ? x->name < y->name ? -1 : 1 : x->owner != y->owner ? x->owner < y->owner ? -1 : 1 : 0;
}
static int by_album(const void *a, const void *b) {
    float x = ((const album_t *)a)->d, y = ((const album_t *)b)->d;
    return x < y ? -1 : x > y;
}
static int root_of(track_t *t, int i) {
    while (t[i].up != i) i = t[i].up = t[t[i].up].up;
    return i;
}
static track_t *tracks_get(sqlite3 *d, const pair_t *idx, int nk, int *count) {
    int n = 0, cap = 0;
    track_t *t = NULL;
    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(d, SONG_SCAN ",ALBUM,IFNULL(COALESCE(ALBUM_ARTIST,ARTIST),'') FROM SONG WHERE IFNULL(ALBUM,'')<>'';", -1, &q, NULL) != SQLITE_OK) return NULL;
    while (sqlite3_step(q) == SQLITE_ROW) {
        const char *path = (const char *)sqlite3_column_text(q, 1), *al = (const char *)sqlite3_column_text(q, 5), *ar = (const char *)sqlite3_column_text(q, 6);
        if (!path || !al || !ar) continue;
        if (n == cap) {
            track_t *m = realloc(t, (size_t)(cap = cap ? cap * 2 : 1024) * sizeof *t);
            if (!m) break;
            t = m;
        }
        const char *end = strrchr(path, '/');
        char folder[1024];
        snprintf(folder, sizeof folder, "%.*s", end ? (int)(end - path) : 0, path);
        uint32_t own = (uint32_t)song_key(ar, 0);
        t[n] = (track_t){ (uint32_t)song_key(al, 0), ar[0] ? own : (uint32_t)song_key(folder, 1), (uint32_t)song_key(folder, 0), sqlite3_column_int(q, 0),
                          find_key(idx, nk, song_key(path, sqlite3_column_int64(q, 2))), n };
        n++;
    }
    sqlite3_finalize(q);
    track_t **o = malloc((size_t)(n ? n : 1) * sizeof *o);
    if (!o) {
        free(t);
        return NULL;
    }
    for (int k = 0; k < 2; k++) {                      /* songs that share the folder, then those that share the artist */
        int (*cmp)(const void *, const void *) = k ? by_owner : by_folder;
        for (int i = 0; i < n; i++) o[i] = &t[i];
        qsort(o, (size_t)n, sizeof *o, cmp);
        for (int i = 1; i < n; i++) if (!cmp(&o[i - 1], &o[i])) t[root_of(t, (int)(o[i] - t))].up = root_of(t, (int)(o[i - 1] - t));
    }
    free(o);
    *count = n;
    return t;
}
static int pick_albums(sqlite3 *d, const store_t *s, const pair_t *idx, int nk, const float *seed, int seed_id, int want, int *out, int **songs, int *ends) {
    int n = 0, m = 0, picked = 0, own = -1;
    track_t *t = tracks_get(d, idx, nk, &n);
    if (!t) return 0;
    int *at = malloc((size_t)(n ? n : 1) * sizeof *at), albums = 0;      /* by root: its place in a */
    for (int i = 0; i < n; i++) {
        if (at) at[i] = -1;
        albums += t[i].up == i;
        if (t[i].id == seed_id) own = root_of(t, i);
    }
    album_t *a = calloc((size_t)(albums ? albums : 1), sizeof *a);
    int *all = malloc((size_t)(n ? n : 1) * sizeof *all);
    if (at && a && all) {
        rec_t r;
        for (int i = 0; i < n; i++) {
            int root = root_of(t, i);
            if (at[root] < 0) {
                at[root] = m;
                a[m].root = root;
                a[m++].id = t[i].id;
            }
            album_t *x = &a[at[root]];
            x->all++;
            if (t[i].rec < 0 || !rec_get(s, t[i].rec, &r) || r.ok != 1) continue;
            x->n++;
            for (int k = 0; k < NF; k++) x->f[k] += r.f[k];
        }
        float from[NF];
        memcpy(from, seed, sizeof from);
        if (own >= 0 && a[at[own]].n) for (int k = 0; k < NF; k++) from[k] = a[at[own]].f[k] / (float)a[at[own]].n;
        int good = 0;
        for (int i = 0; i < m; i++) {                  /* known well enough: three songs, or half of a short one */
            if (a[i].root == own || a[i].n * 2 < (a[i].all < 6 ? a[i].all : 6) || a[i].all < 3) continue;
            for (int k = 0; k < NF; k++) a[i].f[k] /= (float)a[i].n;
            a[i].d = dist(from, a[i].f);
            a[good++] = a[i];
        }
        qsort(a, (size_t)good, sizeof *a, by_album);
        for (int w = 0; picked < good && picked < want; picked++) {
            out[picked] = a[picked].id;
            for (int i = 0; i < n; i++) if (root_of(t, i) == a[picked].root) all[w++] = t[i].id;
            ends[picked] = w;
        }
        *songs = all;
        all = NULL;
    }
    free(all);
    free(at);
    free(a);
    free(t);
    return picked;
}
/* the numbers of the song itself: from the file, or heard right now */
static int seed_get(int id, float *f, int len) {      /* PICK_READY, PICK_NO_SONG, PICK_UNREADABLE */
    char path[1024];
    long long start, dur;
    if (!song_get(id, path, sizeof path, &start, &dur)) return PICK_NO_SONG;
    uint64_t key = song_key(path, start);
    store_t s;
    rec_t r;
    int have = 0, bad = 0;
    if (store_map(&s)) {
        for (int i = 0; i < s.n && !have; i++) {
            uint64_t k;
            memcpy(&k, s.map + sizeof(head_t) + (size_t)i * sizeof(rec_t), sizeof k);
            if (k == key && rec_get(&s, i, &r)) {
                have = 1;
                bad = r.ok == 2;
            }
        }
        store_unmap(&s);
    }
    if (have) {
        memcpy(f, r.f, sizeof r.f);
        return bad ? PICK_UNREADABLE : PICK_READY;
    }
    helper_t h;
    if (access(path, R_OK) != 0) return PICK_NO_SONG;
    if (!helper_start(&h, 1, len, 1)) return PICK_FAILED;
    int got = helper_ask(&h, id, start, ask_len(path, start, dur), path) == 1 ? 0 : -1;
    for (int i = 0; i < 120 && !got; i++) got = helper_answer(&h, id, 500, f, NULL);
    helper_stop(&h);
    return got == 1 ? PICK_READY : got >= 2 ? PICK_UNREADABLE : PICK_FAILED;
}
static void *pick_thread(void *arg) {
    (void)arg;
    pthread_mutex_lock(&g_mu);
    int kind = g_pick.kind, id = g_pick.seed, want = g_pick.want, len = g_want.len, follow = g_pick.follow;
    while (g_helper_up) pthread_cond_wait(&g_cv, &g_mu);      /* the scan steps aside: one helper at a time */
    pthread_mutex_unlock(&g_mu);
    float seed[NF];
    int ids[128], ends[128], *songs = NULL, n = 0, res = seed_get(id, seed, len == 2 ? 1 : len);
    if (res == PICK_READY) {
        store_t s;
        int nk = 0;
        store_map(&s);
        pair_t *idx = store_index(&s, &nk);
        sqlite3 *d = lib_open();
        if (d && idx) n = kind == SONIC_ALBUMS ? pick_albums(d, &s, idx, nk, seed, id, want, ids, &songs, ends)
                                               : pick_songs(d, &s, idx, nk, seed, id, kind == SONIC_JOURNEY, kind == SONIC_MIX && follow, want, ids);
        sqlite3_close(d);
        free(idx);
        store_unmap(&s);
        if (n < (kind == SONIC_ALBUMS ? 1 : 2)) res = PICK_FEW;
    }
    pthread_mutex_lock(&g_mu);
    memcpy(g_pick.ids, ids, (size_t)n * sizeof *ids);
    memcpy(g_pick.ends, ends, songs ? (size_t)n * sizeof *ends : 0);
    free(g_pick.songs);
    g_pick.songs = songs;
    g_pick.n = n;
    g_pick.state = res;
    g_want.picking = 0;
    pthread_cond_broadcast(&g_cv);
    pthread_mutex_unlock(&g_mu);
    return NULL;
}
static int start_thread(void *(*fn)(void *)) {
    pthread_t th;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    int rc = pthread_create(&th, &at, fn, NULL);
    pthread_attr_destroy(&at);
    return rc == 0;
}
int sonic_pick_start(int kind, int song_id, int want) {
    pthread_mutex_lock(&g_mu);
    int ok = g_pick.state != PICK_BUSY;
    if (ok) {
        g_pick.kind = kind;
        g_pick.seed = song_id;
        g_pick.want = want < 2 ? 2 : want > 100 ? 100 : want;
        g_pick.n = 0;
        g_pick.follow = cfg_get_int("smart_follow", 0);
        g_pick.state = PICK_BUSY;
        g_want.picking = 1;
        g_want.len = cfg_get_int("smart_len", 0);
        helper_end();
    }
    pthread_mutex_unlock(&g_mu);
    if (ok && !start_thread(pick_thread)) {
        pthread_mutex_lock(&g_mu);
        g_pick.state = PICK_FAILED;
        g_want.picking = 0;
        pthread_cond_broadcast(&g_cv);
        pthread_mutex_unlock(&g_mu);
    }
    return ok;
}
int sonic_pick_state(void) {
    pthread_mutex_lock(&g_mu);
    int s = g_pick.state;
    pthread_mutex_unlock(&g_mu);
    return s;
}
int *sonic_pick_songs(int *ends) {
    pthread_mutex_lock(&g_mu);
    int *songs = g_pick.state == PICK_READY ? g_pick.songs : NULL;
    if (songs) {
        memcpy(ends, g_pick.ends, (size_t)g_pick.n * sizeof *ends);
        g_pick.songs = NULL;
    }
    pthread_mutex_unlock(&g_mu);
    return songs;
}
int sonic_pick_take(int *ids, int cap) {
    pthread_mutex_lock(&g_mu);
    int n = g_pick.state == PICK_READY ? g_pick.n : 0;
    if (n > cap) n = cap;
    if (n > 0) memcpy(ids, g_pick.ids, (size_t)n * sizeof *ids);
    if (g_pick.state != PICK_BUSY) g_pick.state = PICK_IDLE;
    pthread_mutex_unlock(&g_mu);
    return n;
}

/* ---- the main thread's side ----------------------------------------------------------------------------------------- */
int sonic_enabled(void) {
    return cfg_get_int("smart_on", 0);
}
int sonic_paused(void) {
    return cfg_get_int("smart_pause", 0);
}
void sonic_pause(int on) {
    cfg_set_int("smart_pause", on);
}
void sonic_tick(int card, int plugged, int other) {
    int on = sonic_enabled();
    if (!g_thread && !on) return;                      /* never switched on: costs one look at the settings */
    if (!g_thread && mdb_load_busy()) return;          /* the start goes first */
    int library = !scanner_active();
    pthread_mutex_lock(&g_mu);
    int before = g_want.on | g_want.paused << 1 | g_want.charging_only << 2 | g_want.full << 3 | g_want.plugged << 4 | g_want.other << 5 |
                 g_want.library << 6 | g_want.len << 7 | g_want.held << 9;
    if (library && !g_want.library) g_want.lib_gen++;                /* the library was read again: look for what is new */
    if (card && g_want.held) g_want.lib_gen++;                       /* it may be another card */
    if (on && !g_want.on) g_broken = 0;                              /* off and on again tries again */
    g_want.on = on;
    g_want.paused = sonic_paused();
    g_want.charging_only = cfg_get_int("smart_charging", 1);
    g_want.full = cfg_get_int("smart_speed", 0) == 1;
    g_want.len = cfg_get_int("smart_len", 0);
    g_want.plugged = plugged == 1;
    g_want.other = other;
    g_want.library = library;
    g_want.held = !card;
    int after = g_want.on | g_want.paused << 1 | g_want.charging_only << 2 | g_want.full << 3 | g_want.plugged << 4 | g_want.other << 5 |
                g_want.library << 6 | g_want.len << 7 | g_want.held << 9;
    if (before != after) helper_end();
    pthread_mutex_unlock(&g_mu);
    if (!g_thread) g_thread = start_thread(scan_thread);
}
void sonic_stop(void) {
    pthread_mutex_lock(&g_mu);
    g_want.held = 1;
    helper_end();
    pthread_mutex_unlock(&g_mu);
}
void sonic_status(sonic_status_t *s) {
    pthread_mutex_lock(&g_mu);
    *s = g_st;
    if (!g_want.on) s->state = SONIC_OFF;
    uint32_t r = g_rate[g_want.full];
    double left = g_left_audio * r / 1000;
    s->left_s = !r ? -1 : left > 2e9 ? 2000000000 : (int)left;
    pthread_mutex_unlock(&g_mu);
}
static void thousands(char *b, int n, int v) {
    if (v >= 1000) snprintf(b, (size_t)n, "%d,%03d", v / 1000, v % 1000);
    else snprintf(b, (size_t)n, "%d", v);
}
void sonic_status_text(char *state, int sn, char *detail, int dn) {
    static const char *const NAME_OF[] = { "Off", "Scanning", "Paused", "Waiting for the charger", "Waiting for the library", "Waiting for the card",
        "Waiting for Playback mode", "Waiting for free memory", "All songs scanned", "Scan can't run" };
    sonic_status_t s;
    sonic_status(&s);
    snprintf(state, (size_t)sn, "%s", tr(NAME_OF[s.state]));
    detail[0] = 0;
    if (s.total <= 0) return;
    char a[16], b[16];
    thousands(a, sizeof a, s.done);
    thousands(b, sizeof b, s.total);
    if (s.state == SONIC_RUNNING && s.done < s.total && s.left_s >= 0) {
        int m = (s.left_s + 59) / 60, h = (m + 30) / 60;
        if (h >= 48) snprintf(state, (size_t)sn, "Scan: %d days left", (h + 12) / 24);
        else if (m >= 90) snprintf(state, (size_t)sn, "Scan: %d h left", h);
        else snprintf(state, (size_t)sn, "Scan: %d min left", m < 1 ? 1 : m);
    }
    if (s.state == SONIC_DONE && s.unreadable > 0) {
        thousands(a, sizeof a, s.unreadable);
        snprintf(detail, (size_t)dn, "%s songs, %s can't be read", b, a);
    } else if (s.state == SONIC_DONE) snprintf(detail, (size_t)dn, "%s songs", b);
    else snprintf(detail, (size_t)dn, "%s of %s", a, b);
}
const char *sonic_pick_error(int state) {
    return state == PICK_NO_SONG ? "This song isn't in the library" : state == PICK_UNREADABLE ? "Can't read this song's sound" :
           state == PICK_FEW ? "Not enough songs scanned yet" : "Couldn't do that - try again";
}
int sonic_count(void) {
    static const int COUNT[] = { 20, 30, 50, 100 };
    int c = cfg_get_int("smart_count", 1);
    return COUNT[c < 0 || c > 3 ? 1 : c];
}
