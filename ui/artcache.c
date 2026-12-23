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
/* One folder per song, <root>/<first two digits>/<fingerprint>. Up to 774c3c2 they all lay side by side in the root:
 * exFAT and FAT look a name up by reading the folder from the start, so with thousands of songs every lookup read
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
static void cache_dir(const char *fp, char *out, int cap) {
    struct stat st;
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
static int enough_free(void) {
    struct statvfs v;
    if (statvfs(ART_SD_ROOT, &v) != 0) return 0;     /* unknown -> don't cache */
    return ((uint64_t)v.f_bavail * v.f_frsize) > MIN_FREE_BYTES;
}

static int artcache_has_leased(const char *track) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return 0;
    char cv[600], th[600], bg[600];
    cache_paths(fp, cv, th, bg, 600);
    return CV_OK(cv) && TH_OK(th) && BG_OK(bg);
}

static int artcache_get_leased(const char *track, const char *cover_out, const char *thumb_out, const char *bg_out) {
    char fp[24];
    if (fingerprint(track, fp, sizeof fp) != 0) return -1;
    char cv[600], th[600], bg[600];
    cache_paths(fp, cv, th, bg, 600);
    if (!(CV_OK(cv) && TH_OK(th) && BG_OK(bg))) return -1;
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
    if (!sd_write_begin()) return;   /* card is host-owned or an export is in progress -> skip the SD write */
    char dir[600];
    cache_dir(fp, dir, sizeof dir);
    shard_make(fp);
    mkdir(dir, 0755);
    char cv[600], th[600], bg2[600];
    cache_paths(fp, cv, th, bg2, 600);
    int cover_ok = (copy_file(cover, cv) == 0);
    copy_file(thumb, th);
    copy_file(bg, bg2);
    sd_write_end();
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

void artcache_put(const char *track, const char *cover, const char *thumb, const char *bg) {
    if (!sd_io_begin()) return;
    artcache_put_leased(track, NULL, cover, thumb, bg);
    sd_io_end();
}
int artcache_key(const char *track, char *out, int cap) {
    if (cap < 24 || !sd_io_begin()) return -1;
    int r = fingerprint(track, out, cap);
    sd_io_end();
    return r;
}

static int sharp_valid(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 364 * 364 * 4;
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
        shard_make(fp);
        mkdir(dir, 0755);
        snprintf(path, sizeof path, "%s/p7.bgra", dir);
        copy_file(source, path);
        sd_write_end();
    }
    sd_io_end();
}
void artcache_put_if(const char *track, const char *fp_before, const char *cover, const char *thumb, const char *bg) {
    if (!sd_io_begin()) return;
    artcache_put_leased(track, fp_before, cover, thumb, bg);
    sd_io_end();
}
