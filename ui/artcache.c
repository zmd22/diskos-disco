/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "sdio.h"
#include "artcache.h"
#include "art.h"
#include <dirent.h>
#include <stdlib.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/vfs.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <stdatomic.h>

/* cache lives on the (large) SD card so it persists across reboots */
#ifndef ART_SD_ROOT
#define ART_SD_ROOT "/tmp/sdcard"
#endif
#define CACHE_ROOT ART_SD_ROOT "/.diskos/artcache"
#define MIN_FREE_BYTES (500ULL*1024*1024)    /* stop caching if < 500 MB free (was 1 GB: nearly full cards got no covers) */
/* Bump when the art RECIPE changes (cover/thumb/backdrop generation in art.c) so old
 * cached files auto-invalidate: it's mixed into the fingerprint -> all keys change ->
 * miss -> re-decode. v2 = axis-wash backdrop (was gblur). v3 = 2x2 smooth colour gradient.
 * v4 = blurred cover art (gblur sigma 28). v5 = sharper blur (sigma 14). v6 = sigma 19. */
#define ART_RECIPE_VER 7   /* 7: diskos-artdec replaces the stock ffmpeg recipe (orientation, alpha, blur changed) */

/* fingerprint = FNV-1a(path + size + mtime) -> 16 hex chars. Changes if the file
 * is replaced/edited, so a stale cache entry simply misses (and is orphaned).
 * NO inode: exfat/vfat hand out inode numbers from a counter when a file is looked up, so the same file gets
 * a new number after every mount or icache eviction - a key built on it misses the whole cache every boot. */
static int fingerprint(const char *track, char *out, int cap) {
    struct stat stt;
    if (!track || stat(track, &stt) != 0) return -1;
    uint64_t h = 1469598103934665603ULL;
    h ^= (unsigned)ART_RECIPE_VER;
    h *= 1099511628211ULL;   /* recipe salt -> bump invalidates old cache */
    for (const char *p = track; *p; p++) {
        h ^= (unsigned char)*p;
        h *= 1099511628211ULL;
    }
    uint64_t sz = (uint64_t)stt.st_size, mt = (uint64_t)stt.st_mtime;
    for (int i = 0; i < 8; i++) {
        h ^= (sz>>(i*8))&0xff;
        h *= 1099511628211ULL;
    }
    for (int i = 0; i < 8; i++) {
        h ^= (mt>>(i*8))&0xff;
        h *= 1099511628211ULL;
    }
    art_sidecar_signature(track, &h);                       /* sidecar covers replaced/added/removed -> new key */
    snprintf(out, cap, "%016llx", (unsigned long long)h);
    return 0;
}
/* fsync the directory that CONTAINS `path` so a just-completed rename is durable: on a non-journaled
 * FS a power cut can otherwise leave the directory block without the new entry even though the file
 * data hit the disk. Best-effort - a driver that doesn't implement directory fsync just no-ops. */
static void fsync_parent_dir(const char *path) {
    char d[600];
    snprintf(d, sizeof d, "%s", path);
    char *slash = strrchr(d, '/');
    if (!slash) return;
    if (slash == d) slash[1] = 0;
    else slash[0] = 0;   /* keep a leading "/" as the dir */
    int fd = open(d, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return;
    fsync(fd);                                         /* errors (incl. unsupported) are non-fatal */
    close(fd);
}
/* A cache entry is used only if it has the exact layout a fresh decode must have (see art_bmp_valid). */
#define CV_OK(p) art_bmp_valid(p, 148)
#define TH_OK(p) art_bmp_valid(p, 42)
#define BG_OK(p) art_bmp_valid(p, 360)
/* One folder per picture (up to 5.3.0: per song), <root>/<first two digits>/<fingerprint>. Up to 774c3c2 they all lay side
 * by side in the root: exFAT and FAT look a name up by reading the folder from the start, so with thousands of songs every lookup read
 * megabytes from the card. A folder still there is moved to its new place the first time its song is asked for. Which
 * ones are there is read once: asking the card for each song would cost that same search again. */
static uint64_t *g_flat;                                    /* sorted fingerprints of the old folders */
static int g_flat_n = -1;                                   /* -1: not read yet */
static pthread_mutex_t g_flat_mu = PTHREAD_MUTEX_INITIALIZER;
static int u64_cmp(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}
static void flat_read(void) {
    DIR *d = opendir(CACHE_ROOT);
    struct dirent *e;
    int cap = 0;
    if (!d) return;                                         /* no cache yet, or no card: look again next time */
    g_flat_n = 0;
    while ((e = readdir(d))) {
        char *end;
        if (strlen(e->d_name) != 16) continue;              /* the new folders have two digits */
        uint64_t v = strtoull(e->d_name, &end, 16);
        if (*end) continue;
        if (g_flat_n == cap) {
            uint64_t *p = realloc(g_flat, (size_t)(cap = cap ? cap * 2 : 256) * sizeof *p);
            if (!p) break;                                  /* the rest is decoded again when needed */
            g_flat = p;
        }
        g_flat[g_flat_n++] = v;
    }
    closedir(d);
    if (g_flat_n) qsort(g_flat, (size_t)g_flat_n, sizeof *g_flat, u64_cmp);
}
static int flat_has(const char *fp) {
    uint64_t v = strtoull(fp, NULL, 16);
    pthread_mutex_lock(&g_flat_mu);
    if (g_flat_n < 0) flat_read();
    int has = g_flat_n > 0 && bsearch(&v, g_flat, (size_t)g_flat_n, sizeof v, u64_cmp);
    pthread_mutex_unlock(&g_flat_mu);
    return has;
}
static void shard_make(const char *fp) {
    char d[600];
    mkdir(ART_SD_ROOT "/.diskos", 0755);                    /* ignore EEXIST */
    mkdir(CACHE_ROOT, 0755);
    snprintf(d, sizeof d, "%s/%.2s", CACHE_ROOT, fp);
    mkdir(d, 0755);
}
/* The songs of an album mostly carry the same picture, and each used to keep its own copies: on a big card that is up to
 * 1 MB a song. Now a picture lies in the cache once, in <root>/<first two digits>/<its own fingerprint>, and a song only has
 * a line in <root>/<first two digits>/songs that names its picture. A folder in the song's own name is from before. */
typedef struct {
    uint64_t song, pic, check;                              /* check: a line torn by a power cut counts for nothing */
} song_line_t;
static pthread_mutex_t g_pic_mu = PTHREAD_MUTEX_INITIALIZER;   /* one thread at a time adds pictures and lines */
static uint64_t line_check(uint64_t song, uint64_t pic) {
    return (song ^ 0x6469736f61727431ULL) * 1099511628211ULL ^ pic;
}
static uint64_t pic_of(const char *fp) {                    /* the song's picture, 0 = no line */
    char f[600];
    song_line_t b[64];
    uint64_t song = strtoull(fp, NULL, 16), pic = 0;
    size_t n;
    snprintf(f, sizeof f, "%s/%.2s/songs", CACHE_ROOT, fp);
    int fd = open(f, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    for (ssize_t got; (got = read(fd, b, sizeof b)) >= (ssize_t)sizeof *b; ) {
        n = (size_t)got / sizeof *b;
        for (size_t i = 0; i < n; i++) if (b[i].song == song && b[i].check == line_check(song, b[i].pic)) pic = b[i].pic;   /* the last one counts */
        if ((size_t)got % sizeof *b) break;
    }
    close(fd);
    return pic;
}
static void pic_dir(uint64_t pic, char *out, int cap) {
    snprintf(out, cap, "%s/%02x/%016llx", CACHE_ROOT, (unsigned)(pic >> 56), (unsigned long long)pic);
}
static void line_add(const char *fp, uint64_t pic) {        /* g_pic_mu and the right to write the card are held */
    if (pic_of(fp) == pic) return;
    char f[600];
    struct stat st;
    song_line_t l = { strtoull(fp, NULL, 16), pic, 0 };
    l.check = line_check(l.song, l.pic);
    shard_make(fp);
    snprintf(f, sizeof f, "%s/%.2s/songs", CACHE_ROOT, fp);
    int fd = open(f, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (fstat(fd, &st) == 0) {
        off_t at = st.st_size - st.st_size % (off_t)sizeof l;            /* over a torn end */
        if (pwrite(fd, &l, sizeof l, at) == (ssize_t)sizeof l) fsync(fd);
    }
    close(fd);
}
static uint64_t pic_read(const char *cover) {               /* the fingerprint of a cover file, 0 = unreadable */
    FILE *f = fopen(cover, "rb");
    if (!f) return 0;
    unsigned char b[8192];
    uint64_t h = 1469598103934665603ULL ^ ART_RECIPE_VER;     /* a new recipe is a new picture, even with the same small cover */
    size_t n;
    while ((n = fread(b, 1, sizeof b, f)) > 0) for (size_t i = 0; i < n; i++) h = (h ^ b[i]) * 1099511628211ULL;
    int bad = ferror(f);
    fclose(f);
    return bad ? 0 : h ? h : 1;
}
static void cache_dir(const char *fp, char *out, int cap) {
    struct stat st;
    uint64_t pic = pic_of(fp);
    if (pic) {
        pic_dir(pic, out, cap);
        if (stat(out, &st) == 0) return;
    }
    snprintf(out, cap, "%s/%.2s/%s", CACHE_ROOT, fp, fp);
    if (stat(out, &st) == 0) return;
    if (!flat_has(fp)) return;
    char flat[600];
    snprintf(flat, sizeof flat, "%s/%s", CACHE_ROOT, fp);
    if (stat(flat, &st) != 0) return;                       /* moved earlier */
    int moved = 0;
    if (sd_write_begin()) {
        shard_make(fp);
        moved = rename(flat, out) == 0 || stat(out, &st) == 0;       /* another thread may have been first */
        sd_write_end();
    }
    if (!moved) snprintf(out, cap, "%s", flat);             /* the card can't be written now: use it where it is */
}
static void cache_paths(const char *fp, char *cv, char *th, char *bg, int cap) {
    char d[600];
    cache_dir(fp, d, sizeof d);
    snprintf(cv, cap, "%s/c.bmp", d);
    snprintf(th, cap, "%s/t.bmp", d);
    snprintf(bg, cap, "%s/b.bmp", d);
}
static int copy_file_ex(const char *src, const char *dst, int durable) {
    FILE *in = fopen(src, "rb");
    if (!in) return -1;
    /* unique tmp per call: a live decode + a prewarm decode can copy the same dst
     * concurrently; a shared "<dst>.tmp" would let them interleave and expose a
     * partial file. Unique tmp + the atomic rename below means dst is only ever
     * replaced by a complete file. */
    static _Atomic unsigned g_tmp_ctr = 0;
    unsigned seq = atomic_fetch_add(&g_tmp_ctr, 1u);
    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp%u", dst, seq);
    FILE *out = fopen(tmp, "wb");
    if (!out) {
        fclose(in);
        return -1;
    }
    char buf[16384];
    size_t n;
    int ok = 1;
    while ((n = fread(buf, 1, sizeof buf, in)) > 0) {
        if (fwrite(buf, 1, n, out) != n) {
            ok = 0;
            break;
        }
    }
    if (ferror(in)) ok = 0;                       /* read error mid-copy -> don't publish a truncated file */
    fclose(in);
    if (fflush(out) != 0) ok = 0;
    /* fsync the data onto the card before the rename publishes it, so a power cut / yanked card can't
     * surface a rename pointing at unflushed content (the exact non-journaled-exFAT corruption window).
     * A driver that doesn't implement fsync (EINVAL/ENOSYS/EOPNOTSUPP) is tolerated. */
    if (ok && durable) {
        int fd = fileno(out);
        if (fd >= 0 && fsync(fd) != 0 && errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP) ok = 0;
    }
    fclose(out);
    if (!ok) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, dst) != 0) {
        unlink(tmp);
        return -1;
    }
    if (durable) fsync_parent_dir(dst);                     /* make the rename itself durable */
    return 0;
}
static int copy_file(const char *src, const char *dst) {
    return copy_file_ex(src, dst, 1);
}
static int copy_temporary(const char *src, const char *dst) {
    /* Only known RAM-backed destinations skip durability; arbitrary caller paths
     * still use the durable SD publication contract. */
    char parent[600];
    snprintf(parent, sizeof parent, "%s", dst);
    char *slash = strrchr(parent, '/');
    struct statfs fs;
    int ram = 0;
    if (slash) {
        if (slash == parent) slash[1] = 0;
        else *slash = 0;
        if (!statfs(parent, &fs)) ram = fs.f_type == 0x01021994 || (unsigned long)fs.f_type == 0x858458f6u;
    }
    return copy_file_ex(src, dst, !ram);
}
static int pic_whole(const char *dir) {
    char cv[600], th[600], bg[600];
    snprintf(cv, sizeof cv, "%s/c.bmp", dir);
    snprintf(th, sizeof th, "%s/t.bmp", dir);
    snprintf(bg, sizeof bg, "%s/b.bmp", dir);
    return CV_OK(cv) && TH_OK(th) && BG_OK(bg);
}
static int sharp_valid(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 364 * 364 * 4;
}
/* A folder in the song's own name goes: its sharp picture moves to the shared one if that has none, the rest is there twice. */
static void old_drop(const char *old, const char *dir) {
    static const char *const NAME[] = { "c.bmp", "t.bmp", "b.bmp", "p7.bgra" };
    char a[600], b[600];
    snprintf(a, sizeof a, "%s/p7.bgra", old);
    snprintf(b, sizeof b, "%s/p7.bgra", dir);
    if (sharp_valid(a) && !sharp_valid(b)) rename(a, b);
    for (int i = 0; i < 4; i++) {
        snprintf(a, sizeof a, "%s/%s", old, NAME[i]);
        unlink(a);
    }
    rmdir(old);
}
/* An entry from before, whole and in `dir`: it becomes the shared picture, or goes when that is there already. */
static void share_old(const char *fp, const char *dir) {
    char cv[600], pd[600], own[600];
    snprintf(own, sizeof own, "%s/%.2s/%s", CACHE_ROOT, fp, fp);
    if (strcmp(own, dir)) return;                           /* shared already */
    snprintf(cv, sizeof cv, "%s/c.bmp", dir);
    pthread_mutex_lock(&g_pic_mu);
    uint64_t pic = pic_read(cv);
    if (pic && sd_write_begin()) {
        char id[24];
        snprintf(id, sizeof id, "%016llx", (unsigned long long)pic);
        pic_dir(pic, pd, sizeof pd);
        shard_make(id);
        if (pic_whole(pd)) old_drop(dir, pd);
        else if (rename(dir, pd) != 0) old_drop(pd, dir);   /* a damaged one was in the way: next time then */
        if (pic_whole(pd)) line_add(fp, pic);
        sd_write_end();
    }
    pthread_mutex_unlock(&g_pic_mu);
}
static int enough_free(void) {
    struct statvfs v;
    if (statvfs(ART_SD_ROOT, &v) != 0) return 0;     /* unknown -> don't cache */
    return ((uint64_t)v.f_bavail * v.f_frsize) > MIN_FREE_BYTES;
}

static int artcache_has_leased(const char *track) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return 0;
    char dir[600];
    cache_dir(fp, dir, sizeof dir);
    if (!pic_whole(dir)) return 0;
    share_old(fp, dir);
    return 1;
}

static int artcache_get_leased(const char *track, const char *cover_out, const char *thumb_out, const char *bg_out) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return -1;
    char cv[600], th[600], bg[600];
    cache_paths(fp, cv, th, bg, 600);
    if (!(CV_OK(cv) && TH_OK(th) && BG_OK(bg))) return -1;
    char dir[600];
    snprintf(dir, sizeof dir, "%.*s", (int)(strrchr(cv, '/') - cv), cv);
    share_old(fp, dir);
    cache_paths(fp, cv, th, bg, 600);
    /* copy cache -> the worker's /tmp output paths (fast vs ffmpeg) */
    if (copy_temporary(cv, cover_out) != 0) return -1;
    if (copy_temporary(th, thumb_out) != 0) return -1;
    if (copy_temporary(bg, bg_out) != 0)    return -1;
    return 0;
}

static int artcache_get_thumb_leased(const char *track, const char *thumb_out) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return -1;
    char cv[600], th[600], bg[600];
    cache_paths(fp, cv, th, bg, 600);
    if (!TH_OK(th)) return -1;            /* thumb not cached (or damaged) */
    if (copy_temporary(th, thumb_out) != 0) return -1;
    return 0;
}

/* Return the native path of the cached 148px cover for a track (no copy), so a caller can read/decode it
 * directly (e.g. an off-thread cover loader). Returns 0 + fills out on a cache hit, -1 if not cached. */
static int artcache_cover_path_leased(const char *track, char *out, int cap) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return -1;
    char cv[600], th[600], bg[600];
    cache_paths(fp, cv, th, bg, 600);
    if (!CV_OK(cv)) return -1;
    snprintf(out, cap, "%s", cv);
    return 0;
}

/* Copy JUST the cached 148px cover (no thumb/backdrop) - used by the Album Wall, which only needs the
 * cover, so it avoids copying the ~360px backdrop every step. Returns 0 on hit, -1 if not cached. */
static int artcache_get_cover_leased(const char *track, const char *cover_out) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return -1;
    char cv[600], th[600], bg[600];
    cache_paths(fp, cv, th, bg, 600);
    if (!CV_OK(cv)) return -1;
    if (copy_temporary(cv, cover_out) != 0) return -1;
    return 0;
}

/* Monotonic counter bumped whenever a new cover lands in the cache (any decoder: live NP art,
 * per-track prewarm, or the album prewarm). The cover flow watches it to re-bake placeholders. */
static _Atomic unsigned g_ac_gen;
unsigned artcache_gen(void) {
    return atomic_load(&g_ac_gen);
}

/* fp_before: the key captured before the decode. If the track or its sidecar covers changed while decoding, the
 * key is different now and the (old) pixels are not stored under the new identity. NULL = no such check. */
static void artcache_put_leased(const char *track, const char *fp_before, const char *cover, const char *thumb, const char *bg) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return;
    if (fp_before && strcmp(fp, fp_before) != 0) return;
    if (!enough_free()) return;
    uint64_t pic = pic_read(cover);
    if (!pic) return;
    pthread_mutex_lock(&g_pic_mu);
    if (!sd_write_begin()) {         /* card is host-owned or an export is in progress -> skip the SD write */
        pthread_mutex_unlock(&g_pic_mu);
        return;
    }
    char dir[600], own[600], id[24];
    struct stat st;
    int cover_ok = 1;
    pic_dir(pic, dir, sizeof dir);
    if (!pic_whole(dir)) {
        char cv[600], th[600], bg2[600];
        snprintf(id, sizeof id, "%016llx", (unsigned long long)pic);
        shard_make(id);
        mkdir(dir, 0755);
        snprintf(cv, sizeof cv, "%s/c.bmp", dir);
        snprintf(th, sizeof th, "%s/t.bmp", dir);
        snprintf(bg2, sizeof bg2, "%s/b.bmp", dir);
        cover_ok = copy_file(cover, cv) == 0;
        copy_file(thumb, th);
        copy_file(bg, bg2);
    }
    if (cover_ok) {
        snprintf(own, sizeof own, "%s/%.2s/%s", CACHE_ROOT, fp, fp);
        if (stat(own, &st) == 0 && strcmp(own, dir)) old_drop(own, dir);
        line_add(fp, pic);
    }
    sd_write_end();
    pthread_mutex_unlock(&g_pic_mu);
    if (cover_ok) atomic_fetch_add(&g_ac_gen, 1);   /* signal the cover flow that a new cover is available */
}

int artcache_has(const char *track) {
    if (!sd_io_begin()) return 0;
    int result = artcache_has_leased(track);
    sd_io_end();
    return result;
}

int artcache_get(const char *track, const char *cover_out, const char *thumb_out, const char *bg_out) {
    if (!sd_io_begin()) return -1;
    int result = artcache_get_leased(track, cover_out, thumb_out, bg_out);
    sd_io_end();
    return result;
}

int artcache_get_thumb(const char *track, const char *thumb_out) {
    if (!sd_io_begin()) return -1;
    int result = artcache_get_thumb_leased(track, thumb_out);
    sd_io_end();
    return result;
}

int artcache_get_cover(const char *track, const char *cover_out) {
    if (!sd_io_begin()) return -1;
    int result = artcache_get_cover_leased(track, cover_out);
    sd_io_end();
    return result;
}

int artcache_cover_path(const char *track, char *out, int cap) {
    if (!sd_io_begin()) return -1;
    int result = artcache_cover_path_leased(track, out, cap);
    sd_io_end();
    return result;
}

int artcache_key(const char *track, char *out, int cap) {
    if (cap < 24 || !sd_io_begin()) return -1;
    int r = fingerprint(track, out, cap);
    sd_io_end();
    return r;
}

int artcache_get_sharp(const char *track, const char *out) {
    if (!sd_io_begin()) return -1;
    char fp[24], path[600];
    int r = -1;
    if (fingerprint(track, fp, sizeof fp) == 0) {
        char dir[560];
        cache_dir(fp, dir, sizeof dir);
        snprintf(path, sizeof path, "%s/p7.bgra", dir);
        if (sharp_valid(path) && copy_temporary(path, out) == 0 && sharp_valid(out)) r = 0;
    }
    sd_io_end();
    return r;
}
void artcache_put_sharp_if(const char *track, const char *before, const char *source) {
    if (!before || !before[0] || !sd_io_begin()) return;
    char fp[24], dir[560], path[600];
    if (fingerprint(track, fp, sizeof fp) == 0 && !strcmp(fp, before) &&
       sharp_valid(source) && enough_free() && sd_write_begin()) {
        cache_dir(fp, dir, sizeof dir);
        snprintf(path, sizeof path, "%s/p7.bgra", dir);
        if (!sharp_valid(path)) {                           /* else another song of the album brought it */
            shard_make(fp);
            mkdir(dir, 0755);
            copy_file(source, path);
        }
        sd_write_end();
    }
    sd_io_end();
}
void artcache_put_if(const char *track, const char *fp_before, const char *cover, const char *thumb, const char *bg) {
    if (!sd_io_begin()) return;
    artcache_put_leased(track, fp_before, cover, thumb, bg);
    sd_io_end();
}

/* ---- the albums that are done ---- */
#define DONE_FILE CACHE_ROOT "/albums"
static pthread_mutex_t g_done_mu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t *g_done, g_done_new[32];                    /* sorted; and those the card doesn't have yet */
static int g_done_n = -1, g_done_cap, g_done_fresh;         /* -1: not read yet */
uint64_t artcache_album_key(const char *name, int song) {
    uint64_t h = 1469598103934665603ULL ^ ART_RECIPE_VER;
    for (; *name; name++) h = (h ^ (unsigned char)*name) * 1099511628211ULL;
    for (int i = 0; i < 4; i++) h = (h ^ ((unsigned)song >> (i * 8) & 0xff)) * 1099511628211ULL;
    return h;
}
static int done_at(uint64_t key) {                          /* where it is, or would be */
    int lo = 0, hi = g_done_n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (g_done[mid] < key) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}
static void done_read(int albums) {
    struct stat st;
    if (!sd_io_begin()) return;                             /* no card now: look again next time */
    g_done_n = 0;
    int fd = open(DONE_FILE, O_RDONLY | O_CLOEXEC);
    if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0) {
        if (st.st_size / 8 > 4LL * albums + 1000) {         /* mostly albums that are gone */
            if (sd_write_begin()) {
                unlink(DONE_FILE);
                sd_write_end();
            }
        } else if ((g_done = malloc((size_t)st.st_size))) {
            ssize_t got = read(fd, g_done, (size_t)st.st_size);
            g_done_n = g_done_cap = got > 0 ? (int)(got / 8) : 0;
            qsort(g_done, (size_t)g_done_n, sizeof *g_done, u64_cmp);
        }
    }
    if (fd >= 0) close(fd);
    sd_io_end();
}
int artcache_album_done(uint64_t key, int albums) {
    pthread_mutex_lock(&g_done_mu);
    if (g_done_n < 0) done_read(albums);
    int at = done_at(key), has = at < g_done_n && g_done[at] == key;
    pthread_mutex_unlock(&g_done_mu);
    return has;
}
static void done_write(void) {
    if (!g_done_fresh || !sd_io_begin()) return;
    if (sd_write_begin()) {
        struct stat st;
        mkdir(ART_SD_ROOT "/.diskos", 0755);
        mkdir(CACHE_ROOT, 0755);
        int fd = open(DONE_FILE, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
        if (fd >= 0) {
            size_t n = (size_t)g_done_fresh * 8;
            if (fstat(fd, &st) == 0 && pwrite(fd, g_done_new, n, st.st_size - st.st_size % 8) == (ssize_t)n) g_done_fresh = 0;   /* over a torn end */
            close(fd);
        }
        sd_write_end();
    }
    sd_io_end();
}
void artcache_album_add(uint64_t key) {
    pthread_mutex_lock(&g_done_mu);
    int at = g_done_n < 0 ? 0 : done_at(key);
    if (g_done_n >= 0 && !(at < g_done_n && g_done[at] == key)) {
        if (g_done_n == g_done_cap) {
            uint64_t *p = realloc(g_done, (size_t)(g_done_cap + 512) * sizeof *p);
            if (p) {
                g_done = p;
                g_done_cap += 512;
            }
        }
        if (g_done_n < g_done_cap) {
            memmove(g_done + at + 1, g_done + at, (size_t)(g_done_n - at) * sizeof *g_done);
            g_done[at] = key;
            g_done_n++;
            if (g_done_fresh < 32) g_done_new[g_done_fresh++] = key;
        }
    }
    if (g_done_fresh == 32) done_write();
    pthread_mutex_unlock(&g_done_mu);
}
void artcache_album_flush(void) {
    pthread_mutex_lock(&g_done_mu);
    done_write();
    pthread_mutex_unlock(&g_done_mu);
}
