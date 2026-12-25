/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Album Roulette: the draw and the covers.
 *
 * The draw comes from the song list in memory (mdb_album_sample): up to DRAW_MAX albums with 4+ songs in random order,
 * every album of the library with the same chance. The winners are simply the first, second, ... of them. The other
 * pockets are taken from the same draw, those first whose cover is already on the card, so the wheel fills quickly.
 *
 * A pocket keeps a 32 x 40 picture (2.5 KB). Large covers are read one at a time, when the ball comes by: there are three
 * buffers, for the one shown, the one being read and the winner's. A cover comes from the roulette's own files on the
 * card (.diskos/album-roulette), else the player's cover cache, else it is decoded (artdec, 4-16 MB while it runs) and
 * kept on the card. An album without one gets a drawn record in a colour of its own. */
#include "memlocked.h"
#include "roulette_backend.h"
#include "artcache.h"
#include "musicdb.h"
#include "sdio.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <time.h>
#include <unistd.h>
#ifndef SD_ROOT
#define SD_ROOT "/tmp/sdcard"
#endif
#define CACHE_DIR SD_ROOT "/.diskos/album-roulette"
#define CACHE_FILES 240                              /* about 24 MB */
#define COVER_BYTES (COVER * COVER * 2)
#define WALL 148                                     /* the player's own cached cover */
int artdec_roulette(const char *, const char *, size_t, const atomic_int *);   /* writes COVER x COVER BGRA */

typedef struct roulette_work {
    pthread_mutex_t mu;
    pthread_cond_t wake;
    int refs;
    atomic_int cancelled;
    int spinning;                                    /* these four and `back` under mu */
    int want, got;                                   /* a pocket, or -1 */
    int win_want, win_ready;                         /* a pocket, or -1 / 1 = r->winner is its cover */
    uint16_t *back;                                  /* the worker's while got < 0 */
    int draw[DRAW_MAX], ndraw, next;                 /* the albums drawn; the next winner */
    unsigned char used[DRAW_MAX];                    /* worker: is, or has been, on the wheel */
    int cache;                                       /* worker: the card takes files */
} work_t;

atomic_int roulette_visits;

/* ---- chance ---- */
uint32_t random_below(uint32_t n) {
    static uint32_t rng;
    if (!n) return 0;
    if (!rng) {
        int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) {
            if (read(fd, &rng, 4) != 4) rng = 0;
            close(fd);
        }
        if (!rng) rng = (uint32_t)time(NULL) ^ (uint32_t)getpid() ^ 0x934873u;
    }
    uint32_t r, threshold = (uint32_t)(-n) % n;
    do {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        r = rng;
    } while (r < threshold);
    return r % n;
}

/* ---- pixels ---- */
/* 8 bits a channel to RGB565 with a fine pattern, so that soft gradients don't show steps */
static uint16_t pack(int r, int g, int b, int x, int y) {
    static const uint8_t bayer[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };
    int d = bayer[(y & 3) * 4 + (x & 3)];
    r += d >> 1;
    g += d >> 2;
    b += d >> 1;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}
static void make_tile(const uint16_t *cover, uint16_t *tile) {   /* the middle of the cover, averaged */
    enum { X0 = 28, X1 = COVER - 28, Y0 = 7, Y1 = COVER - 7 };
    for (int y = 0; y < TILE_H; y++) for (int x = 0; x < TILE_W; x++) {
        int ax = X0 + x * (X1 - X0) / TILE_W, bx = X0 + (x + 1) * (X1 - X0) / TILE_W;
        int ay = Y0 + y * (Y1 - Y0) / TILE_H, by = Y0 + (y + 1) * (Y1 - Y0) / TILE_H, r = 0, g = 0, b = 0;
        for (int v = ay; v < by; v++) for (int u = ax; u < bx; u++) {
            unsigned p = cover[v * COVER + u];
            r += (int)(p >> 11);
            g += (int)(p >> 5 & 63);
            b += (int)(p & 31);
        }
        int n = (bx - ax) * (by - ay);
        tile[y * TILE_W + x] = pack(r * 255 / (31 * n), g * 255 / (63 * n), b * 255 / (31 * n), x, y);
    }
}
/* no cover: a record in a colour that belongs to this album */
static void draw_record(uint16_t *px, unsigned hash) {
    static const uint8_t HUE[8][3] = { { 214, 84, 72 }, { 226, 142, 58 }, { 206, 176, 74 }, { 92, 168, 110 }, { 62, 156, 164 }, { 84, 122, 208 }, { 146, 98, 200 }, { 204, 92, 150 } };
    const uint8_t *c = HUE[(hash ^ hash >> 8 ^ hash >> 16) & 7];
    for (int y = 0; y < COVER; y++) for (int x = 0; x < COVER; x++) {
        int dx = 2 * x - COVER + 1, dy = 2 * y - COVER + 1, d = dx * dx + dy * dy, r, g, b;
        if (d < 14 * 14) r = g = b = 18;
        else if (d < 72 * 72 || d > 196 * 196) {
            int k = d < 72 * 72 ? 256 : 150 + (y * 90) / COVER;
            r = c[0] * k >> 8;
            g = c[1] * k >> 8;
            b = c[2] * k >> 8;
        } else {
            int s = dx * dy, groove = (d / 1100) & 1;
            r = g = b = 24 + groove * 7 + (s > 0 ? s / 420 : 0);
        }
        px[y * COVER + x] = pack(r, g, b, x, y);
    }
}

/* ---- the card ---- */
static uint64_t available_kib(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return 0;
    char line[128];
    unsigned long long v = 0;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "MemAvailable: %llu kB", &v) == 1) break;
    fclose(f);
    uint64_t locked = mem_locked_kb();
    return v > locked ? v - locked : 0;
}
static int cache_open(void) {
    struct statfs fs;
    struct statvfs room;
    /* an unmounted card's folder is in memory: never fill that */
    if (statfs(SD_ROOT, &fs) || fs.f_type == 0x01021994 || (unsigned long)fs.f_type == 0x858458f6u) return 0;
    if (statvfs(SD_ROOT, &room) || (uint64_t)room.f_bavail * room.f_frsize < 64u * 1024u * 1024u) return 0;
    if (!sd_write_begin()) return 0;
    int ok = !(mkdir(SD_ROOT "/.diskos", 0755) && errno != EEXIST) && !(mkdir(CACHE_DIR, 0755) && errno != EEXIST);
    sd_write_end();
    return ok;
}
/* Room for one more visit: the oldest files go. The files of Disco before 5.1.0 (.argb, twice the size) all go. */
static void cache_trim(void) {
    typedef struct {
        time_t t;
        char name[24];
    } file_t;
    DIR *d = opendir(CACHE_DIR);
    file_t *f = d ? malloc((CACHE_FILES + 1) * sizeof *f) : NULL;
    if (f && sd_write_begin()) {
        int n = 0;
        struct dirent *e;
        char p[300];
        while ((e = readdir(d))) {
            struct stat st;
            size_t len = strlen(e->d_name);
            snprintf(p, sizeof p, CACHE_DIR "/%.200s", e->d_name);
            if (len == 21 && !strcmp(e->d_name + 16, ".argb")) unlink(p);
            if (len != 20 || strcmp(e->d_name + 16, ".565") || stat(p, &st)) continue;
            f[n].t = st.st_mtime;
            memcpy(f[n].name, e->d_name, 21);
            if (++n <= CACHE_FILES - WHEEL_MAX) continue;
            int old = 0;
            for (int i = 1; i < n; i++) if (f[i].t < f[old].t) old = i;
            snprintf(p, sizeof p, CACHE_DIR "/%s", f[old].name);
            unlink(p);
            f[old] = f[--n];
        }
        sd_write_end();
    }
    free(f);
    if (d) closedir(d);
}
static int read_all(int fd, void *to, size_t n) {
    for (char *p = to; n; ) {
        ssize_t k = read(fd, p, n);
        if (k <= 0) return 0;
        p += k;
        n -= (size_t)k;
    }
    return 1;
}
/* A kept file: the cover, then its tile. Either may be NULL. */
static int cache_read(const char *key, uint16_t *cover, uint16_t *tile) {
    char p[300];
    snprintf(p, sizeof p, CACHE_DIR "/%s.565", key);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    struct stat st;
    int ok = !fstat(fd, &st) && st.st_size == COVER_BYTES + (off_t)sizeof(tile_t);
    if (ok && cover) ok = read_all(fd, cover, COVER_BYTES);
    if (ok && tile) ok = lseek(fd, COVER_BYTES, SEEK_SET) == COVER_BYTES && read_all(fd, tile, sizeof(tile_t));
    close(fd);
    return ok;
}
static void cache_write(const char *key, const uint16_t *cover, const uint16_t *tile) {
    char p[300], t[320];
    if (!sd_write_begin()) return;
    snprintf(p, sizeof p, CACHE_DIR "/%s.565", key);
    snprintf(t, sizeof t, "%s.new", p);
    FILE *f = fopen(t, "wb");
    if (f) {
        int ok = fwrite(cover, COVER_BYTES, 1, f) == 1 && fwrite(tile, sizeof(tile_t), 1, f) == 1;
        if (fclose(f)) ok = 0;
        if (!ok || rename(t, p)) unlink(t);
    }
    sd_write_end();
}
/* The player's cached cover, enlarged: soft, but there at once. */
static int wall_read(const char *track, uint16_t *cover) {
    char path[600];
    uint8_t head[54], *px;
    if (artcache_cover_path(track, path, sizeof path)) return 0;   /* checks the file's whole layout */
    int fd = open(path, O_RDONLY | O_CLOEXEC), ok = 0;
    if (fd < 0) return 0;
    if ((px = malloc(WALL * WALL * 3))) {
        off_t off = read_all(fd, head, sizeof head) ? head[10] | head[11] << 8 : 0;
        ok = off >= 54 && lseek(fd, off, SEEK_SET) == off && read_all(fd, px, WALL * WALL * 3);
        for (int y = 0; ok && y < COVER; y++) {
            int v = y * (WALL - 1) * 256 / (COVER - 1), v0 = v >> 8, fy = v & 255, v1 = v0 + (v0 < WALL - 1);
            const uint8_t *a = px + (WALL - 1 - v0) * WALL * 3, *b = px + (WALL - 1 - v1) * WALL * 3;   /* stored bottom up */
            for (int x = 0; x < COVER; x++) {
                int u = x * (WALL - 1) * 256 / (COVER - 1), u0 = (u >> 8) * 3, fx = u & 255, u1 = u0 + (u0 < (WALL - 1) * 3 ? 3 : 0), c[3];
                for (int k = 0; k < 3; k++)
                    c[k] = ((a[u0 + k] * (256 - fx) + a[u1 + k] * fx) * (256 - fy) + (b[u0 + k] * (256 - fx) + b[u1 + k] * fx) * fy) >> 16;
                cover[y * COVER + x] = pack(c[2], c[1], c[0], x, y);
            }
        }
        free(px);
    }
    close(fd);
    return ok;
}
static int decode_file(work_t *w, const char *input, uint16_t *cover) {
    uint64_t kib = available_kib();
    if (kib < 16u * 1024u || atomic_load(&w->cancelled)) return 0;   /* the rest of Disco comes first */
    kib -= 12u * 1024u;
    if (kib > 16u * 1024u) kib = 16u * 1024u;
    char out[] = "/tmp/album-roulette-XXXXXX";
    int fd = mkstemp(out);
    if (fd < 0) return 0;
    close(fd);
    unlink(out);                                     /* the decoder makes the file itself */
    int ok = 0;
    if (artdec_roulette(input, out, (size_t)kib * 1024u, &w->cancelled) == 0 && (fd = open(out, O_RDONLY | O_CLOEXEC)) >= 0) {
        uint8_t row[COVER * 4];
        ok = 1;
        for (int y = 0; ok && y < COVER; y++) {
            ok = read_all(fd, row, sizeof row);
            for (int x = 0; ok && x < COVER; x++) cover[y * COVER + x] = pack(row[x * 4 + 2], row[x * 4 + 1], row[x * 4], x, y);
        }
        close(fd);
    }
    unlink(out);
    return ok;
}
static int decode(work_t *w, const char *track, uint16_t *cover) {
    static const char *const SIDE[] = { "cover.jpg", "folder.jpg", "cover.jpeg", "folder.jpeg", "cover.png", "folder.png", "cover.bmp", "folder.bmp", "Cover.jpg", "Folder.jpg", "Cover.png", "Folder.png" };
    if (decode_file(w, track, cover)) return 1;
    const char *slash = strrchr(track, '/');
    char side[1100];
    for (unsigned i = 0; slash && i < sizeof SIDE / sizeof *SIDE && !atomic_load(&w->cancelled); i++) {
        snprintf(side, sizeof side, "%.*s/%s", (int)(slash - track), track, SIDE[i]);
        if (!access(side, R_OK) && decode_file(w, side, cover)) return 1;
    }
    return 0;
}

/* ---- the worker ---- */
enum { QUICK, SHOW, FULL };                          /* only what is on the card / that, else a record / decode it, and as sharp as can be */
/* An album's cover and tile; tile may be NULL. 0 = QUICK found nothing. */
static int cover_get(work_t *w, int id, int how, uint16_t *cover, uint16_t *tile) {
    char track[1024], key[24] = "";
    int ok = 0;
    if (mdb_song_path(id, track, sizeof track) && sd_io_begin()) {
        int kept = w->cache && artcache_key(track, key, sizeof key) == 0;
        ok = kept && cache_read(key, cover, tile);
        if (ok) tile = NULL;                         /* it came with the file */
        if (!ok && how == FULL && (ok = decode(w, track, cover)) && kept) {
            tile_t own;
            make_tile(cover, own);
            cache_write(key, cover, own);
        }
        if (!ok) ok = wall_read(track, cover);
        sd_io_end();
    }
    if (!ok && how == QUICK) return 0;
    if (!ok) draw_record(cover, (unsigned)id * 2654435761u >> 7);
    if (tile) make_tile(cover, tile);
    return 1;
}
static void unref(roulette_t *r) {
    work_t *w = r->work;
    pthread_mutex_lock(&w->mu);
    int left = --w->refs;
    pthread_mutex_unlock(&w->mu);
    if (left) return;
    atomic_fetch_sub(&roulette_visits, 1);
    pthread_cond_destroy(&w->wake);
    pthread_mutex_destroy(&w->mu);
    free(w->back);
    free(w);
    free(r->front);
    free(r->winner);
    free(r->tile);
    free(r);
}
/* What the UI thread waits for: the winner's cover first, then the middle's. Holds mu; 1 = did something. */
static int serve(roulette_t *r) {
    work_t *w = r->work;
    int p;
    if ((p = w->win_want) >= 0) {
        w->win_want = -1;
        pthread_mutex_unlock(&w->mu);
        tile_t tile;
        int id = atomic_load(&r->id[p]);
        cover_get(w, id, FULL, r->winner, tile);
        memcpy(r->tile[p], tile, sizeof tile);
        atomic_store(&r->state[p], POCKET_READY);
        pthread_mutex_lock(&w->mu);
        if (w->win_want < 0) w->win_ready = 1;
        return 1;
    }
    if (w->got < 0 && (p = w->want) >= 0) {
        w->want = -1;
        pthread_mutex_unlock(&w->mu);
        cover_get(w, atomic_load(&r->id[p]), SHOW, w->back, NULL);
        pthread_mutex_lock(&w->mu);
        w->got = p;
        return 1;
    }
    return 0;
}
static int on_wheel(const roulette_t *r, int id) {
    for (int i = 0; i < r->n; i++) if (atomic_load(&r->id[i]) == id) return i;
    return -1;
}
/* Fills the next empty pocket. The albums whose cover is on the card go first; after eight tries without one, an album
 * is decoded in between, so that the wheel never stands still. 0 = all done. */
typedef struct {
    int quick, misses, pocket;
} fill_t;
static int fill_one(roulette_t *r, fill_t *f, uint16_t *cover) {
    work_t *w = r->work;
    while (f->pocket < r->n && atomic_load(&r->id[f->pocket])) f->pocket++;
    if (f->pocket == r->n) return 0;
    int full = f->quick == w->ndraw || f->misses == 8, i = full ? 0 : f->quick++;
    while (full && i < w->ndraw && w->used[i]) i++;
    if (i == w->ndraw) return 0;
    if (full) f->misses = 0;
    if (w->used[i] || on_wheel(r, w->draw[i]) >= 0) {
        w->used[i] = 1;
        return 1;
    }
    tile_t tile;
    if (!cover_get(w, w->draw[i], full ? FULL : QUICK, cover, tile)) {
        f->misses++;
        return 1;
    }
    w->used[i] = 1;
    pthread_mutex_lock(&w->mu);                      /* a winner may have taken the pocket, or be this album */
    if (!atomic_load(&r->id[f->pocket]) && on_wheel(r, w->draw[i]) < 0) {
        memcpy(r->tile[f->pocket], tile, sizeof tile);
        atomic_store(&r->id[f->pocket], w->draw[i]);
        atomic_store(&r->state[f->pocket], POCKET_READY);
    }
    pthread_mutex_unlock(&w->mu);
    return 1;
}
static void *worker(void *arg) {
    roulette_t *r = arg;
    work_t *w = r->work;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);     /* the ball never waits for a cover */
    if (sd_io_begin()) {
        if ((w->cache = cache_open())) cache_trim();
        sd_io_end();
    }
    fill_t fill = { 0, 0, 0 };
    uint16_t *cover = malloc(COVER_BYTES);
    pthread_mutex_lock(&w->mu);
    while (!atomic_load(&w->cancelled)) {
        if (serve(r)) continue;
        if (cover && !w->spinning) {
            pthread_mutex_unlock(&w->mu);
            if (!fill_one(r, &fill, cover)) {
                free(cover);
                cover = NULL;
            }
            pthread_mutex_lock(&w->mu);
            continue;
        }
        pthread_cond_wait(&w->wake, &w->mu);
    }
    pthread_mutex_unlock(&w->mu);
    free(cover);
    unref(r);
    return NULL;
}

/* ---- for the UI thread ---- */
roulette_t *roulette_open(const char **error) {
    *error = "Not enough memory.\nTry again in a moment.";
    roulette_t *r = calloc(1, sizeof *r);
    work_t *w = calloc(1, sizeof *w);
    if (!r || !w) {
        free(r);
        free(w);
        return NULL;
    }
    r->work = w;
    atomic_fetch_add(&roulette_visits, 1);
    pthread_mutex_init(&w->mu, NULL);
    pthread_cond_init(&w->wake, NULL);
    w->refs = 1;
    w->want = w->got = w->win_want = -1;
    w->ndraw = mdb_album_sample(MIN_TRACKS, random_below, w->draw, DRAW_MAX, &r->total);
    r->n = w->ndraw < WHEEL_MAX ? w->ndraw : WHEEL_MAX;
    if (!w->ndraw) *error = "No albums with 4 or more\nsongs in your library.";
    else if ((r->tile = calloc(WHEEL_MAX, sizeof *r->tile)) && (r->front = malloc(COVER_BYTES)) && (r->winner = malloc(COVER_BYTES)) && (w->back = malloc(COVER_BYTES))) {
        pthread_t th;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 256 * 1024);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        w->refs = 2;
        int bad = pthread_create(&th, &at, worker, r);
        pthread_attr_destroy(&at);
        if (!bad) return r;
        w->refs = 1;
    }
    unref(r);
    return NULL;
}
void roulette_close(roulette_t *r) {
    if (!r) return;
    pthread_mutex_lock(&r->work->mu);
    atomic_store(&r->work->cancelled, 1);
    pthread_cond_signal(&r->work->wake);
    pthread_mutex_unlock(&r->work->mu);
    unref(r);
}
int roulette_ready(const roulette_t *r) {
    int k = 0;
    for (int i = 0; i < r->n; i++) k += atomic_load(&r->state[i]) == POCKET_READY;
    return k;
}
int roulette_draw_winner(roulette_t *r) {
    static int recent[3];                            /* the last winners, also of the visits before */
    work_t *w = r->work;
    int id = 0, skip = w->ndraw > 3 ? 3 : w->ndraw - 1;
    for (int tries = 0; tries < w->ndraw; tries++) {
        id = w->draw[w->next];
        w->next = (w->next + 1) % w->ndraw;
        int seen = 0;
        for (int i = 0; i < skip; i++) seen |= recent[i] == id;
        if (!seen) break;
    }
    recent[2] = recent[1];
    recent[1] = recent[0];
    recent[0] = id;
    pthread_mutex_lock(&w->mu);
    int p = on_wheel(r, id);
    if (p < 0) {                                     /* into an empty pocket, else in place of another album */
        for (p = 0; p < r->n && atomic_load(&r->id[p]); p++) {
        }
        if (p == r->n) p = (int)random_below((uint32_t)r->n);
        atomic_store(&r->id[p], id);
    }
    w->win_want = p;
    w->win_ready = 0;
    pthread_cond_signal(&w->wake);
    pthread_mutex_unlock(&w->mu);
    return p;
}
int roulette_winner_ready(roulette_t *r) {
    pthread_mutex_lock(&r->work->mu);
    int ok = r->work->win_ready;
    pthread_mutex_unlock(&r->work->mu);
    return ok;
}
void roulette_spinning(roulette_t *r, int on) {
    pthread_mutex_lock(&r->work->mu);
    r->work->spinning = on;
    pthread_cond_signal(&r->work->wake);
    pthread_mutex_unlock(&r->work->mu);
}
void roulette_want(roulette_t *r, int pocket) {
    pthread_mutex_lock(&r->work->mu);
    r->work->want = pocket;
    pthread_cond_signal(&r->work->wake);
    pthread_mutex_unlock(&r->work->mu);
}
int roulette_take(roulette_t *r) {
    work_t *w = r->work;
    pthread_mutex_lock(&w->mu);
    int p = w->got;
    if (p >= 0) {
        uint16_t *t = r->front;
        r->front = w->back;
        w->back = t;
        w->got = -1;
        pthread_cond_signal(&w->wake);
    }
    pthread_mutex_unlock(&w->mu);
    return p;
}
