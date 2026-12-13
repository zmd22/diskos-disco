/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screens.h"
#include "sdio.h"
#include "theme.h"
#include "musicdb.h"
#include "artcache.h"
#include "config.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <unistd.h>
#include "art.h"
#include "zune_dial.h"
#include "theme_kit.h"
LV_FONT_DECLARE(font_zune_light_21) LV_FONT_DECLARE(font_zune_regular_13) LV_FONT_DECLARE(font_zune_light_50)

/* Shared Coverflow: Zune's curved carousel, with colours and labels from the active theme.
 * Decode covers on the existing bounded worker/cache path; animate only visible card geometry.
 * Tap the centre cover to open its tracks; hold it to play (main.c dispatches the gesture).
 */

#define AW_SRC    148      /* cached cover native size (must match artcache's c.bmp) */
#define AW_REFL   32       /* reflection height */
#define AW_GAP    2        /* gap between a cover and its reflection */
#define AW_SPR_H  (AW_SRC + AW_GAP + AW_REFL)   /* 182: baked sprite height (cover + gap + reflection) */
#define AW_SIDE_W 64       /* turned (side) sprite width */
#define AW_DIM    174      /* side brightness: RGB * 174/256 ~= 0.68 */
#define AW_CARDS  9        /* rendered cards: bases -4..+4 (buffers for entering/leaving) */
#define AW_LRU    13       /* baked sprites resident (9 visible span + prefetch) */
#define AW_PREFETCH 5      /* decode this far each side while browsing */


static lv_obj_t *g_root;
static lv_obj_t *g_front[AW_CARDS];   /* facing sprite widget per card */
static lv_obj_t *g_side[AW_CARDS];    /* turned sprite widget per card */
static lv_obj_t *g_initial;
static lv_obj_t *g_name, *g_artist, *g_counter, *g_zpos;   /* g_zpos: Zune's position arc at the bottom */
#define AW_Y 103   /* the facing cover's top (Zune, Figma 31:105: under the pivot title) */

static char  (*g_names)[MDB_STR];
static char  (*g_artists)[MDB_STR];
static int    *g_counts;
static int     g_names_cap = 0;   /* allocated entries in the three album buffers (grows with the library) */
static int     g_aw_inited = 0;   /* one-time blank-sprite + LRU init done */
static int     g_nalb;
static int     g_cur;
static float    g_off;                /* strip offset during a step animation (0 at rest) */
static int      g_animating;
static uint32_t g_tickctr;

/* a baked cover: facing sprite (front) + turned sprite (side), each cover + reflection */
typedef struct {
    int      idx;
    int      has_cover;
    uint8_t *fbuf;                     /* AW_SRC   * AW_SPR_H * 4 ARGB */
    uint8_t *sbuf;                     /* AW_SIDE_W* AW_SPR_H * 4 ARGB */
    lv_image_dsc_t fdsc, sdsc;
    uint32_t tick, serial, retry_at;
    int pending;
} sprite_t;
static sprite_t g_lru[AW_LRU];
static sprite_t g_blank;               /* dark placeholder (no art) */

/* ---- decode + bake ------------------------------------------------------------------------------ */
static int aw_read_bmp(const char *path, uint8_t *buf) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t hdr[54];
    if (fread(hdr, 1, 54, f) != 54) {
        fclose(f);
        return -1;
    }
    uint32_t off = hdr[10]|(hdr[11]<<8)|(hdr[12]<<16)|((uint32_t)hdr[13]<<24);
    int w = hdr[18]|(hdr[19]<<8), h = hdr[22]|(hdr[23]<<8), bpp = hdr[28]|(hdr[29]<<8);
    uint32_t comp = hdr[30]|(hdr[31]<<8)|(hdr[32]<<16)|((uint32_t)hdr[33]<<24);
    if (w != AW_SRC || h != AW_SRC || bpp != 24 || comp != 0) {
        fclose(f);
        return -1;
    }
    uint8_t row[AW_SRC*3];
    if (fseek(f, off, SEEK_SET) != 0) {
        fclose(f);
        return -1;
    }
    for (int yy = 0; yy < AW_SRC; yy++) {
        if (fread(row, 1, AW_SRC*3, f) != (size_t)(AW_SRC*3)) {
            fclose(f);
            return -1;
        }
        uint8_t *d = buf + (AW_SRC-1-yy)*AW_SRC*4;
        for (int x = 0; x < AW_SRC; x++) {
            d[x*4] = row[x*3];
            d[x*4+1] = row[x*3+1];
            d[x*4+2] = row[x*3+2];
            d[x*4+3] = 0xFF;
        }
    }
    fclose(f);
    return 0;
}
static void aw_set_dsc(lv_image_dsc_t *d, uint8_t *buf, int w, int h) {
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_ARGB8888;
    d->header.w = w;
    d->header.h = h;
    d->header.stride = w*4;
    d->data = buf;
    d->data_size = (uint32_t)w*h*4;
}
static inline int refl_alpha(int y) {
    return 64 - (64*y)/(AW_REFL-1);
}   /* 64 -> 0 */

/* facing sprite: cover rows, a transparent gap, then the mirrored+faded reflection */
static void aw_bake_front(const uint8_t *src, uint8_t *f) {
    for (int y = 0; y < AW_SRC; y++) memcpy(f + y*AW_SRC*4, src + y*AW_SRC*4, AW_SRC*4);   /* cover, opaque */
    memset(f + AW_SRC*AW_SRC*4, 0, AW_GAP*AW_SRC*4);                                /* gap */
    for (int y = 0; y < AW_REFL; y++) {
        const uint8_t *s = src + (AW_SRC-1-y)*AW_SRC*4;
        int a = refl_alpha(y);
        uint8_t *d = f + (AW_SRC+AW_GAP+y)*AW_SRC*4;
        for (int x = 0; x < AW_SRC; x++) {
            d[x*4] = s[x*4];
            d[x*4+1] = s[x*4+1];
            d[x*4+2] = s[x*4+2];
            d[x*4+3] = (uint8_t)a;
        }
    }
}
/* turned sprite: horizontally squashed 148->64 + dimmed, same cover/gap/reflection structure */
static void aw_bake_side(const uint8_t *src, uint8_t *s) {
    for (int y = 0; y < AW_SRC; y++) {
        const uint8_t *sr = src + y*AW_SRC*4;
        uint8_t *d = s + y*AW_SIDE_W*4;
        for (int dx = 0; dx < AW_SIDE_W; dx++) {
            const uint8_t *p = sr + (dx*AW_SRC/AW_SIDE_W)*4;
            d[dx*4+0] = (uint8_t)(p[0]*AW_DIM>>8);
            d[dx*4+1] = (uint8_t)(p[1]*AW_DIM>>8);
            d[dx*4+2] = (uint8_t)(p[2]*AW_DIM>>8);
            d[dx*4+3] = 0xFF;
        }
    }
    memset(s + AW_SRC*AW_SIDE_W*4, 0, AW_GAP*AW_SIDE_W*4);
    for (int y = 0; y < AW_REFL; y++) {
        const uint8_t *sr = src + (AW_SRC-1-y)*AW_SRC*4;
        int a = refl_alpha(y);
        uint8_t *d = s + (AW_SRC+AW_GAP+y)*AW_SIDE_W*4;
        for (int dx = 0; dx < AW_SIDE_W; dx++) {
            const uint8_t *p = sr + (dx*AW_SRC/AW_SIDE_W)*4;
            d[dx*4+0] = (uint8_t)(p[0]*AW_DIM>>8);
            d[dx*4+1] = (uint8_t)(p[1]*AW_DIM>>8);
            d[dx*4+2] = (uint8_t)(p[2]*AW_DIM>>8);
            d[dx*4+3] = (uint8_t)a;
        }
    }
}

/* One bounded worker owns SD reads/decoding/baking. Only the UI owns widgets and
 * LRU descriptors. A single completed result bounds scratch even while leaving. */
typedef struct {
    int slot, idx, n, ids[6];
    unsigned epoch, serial;
} aw_job_t;
typedef struct {
    aw_job_t job;
    uint8_t *front, *side;
    int ok;
} aw_result_t;
static pthread_mutex_t aw_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t aw_cond = PTHREAD_COND_INITIALIZER;
static aw_job_t aw_jobs[AW_LRU];
static int aw_head, aw_tail, aw_count, aw_worker_started;
static aw_result_t aw_result;
static int aw_result_ready;
static atomic_uint aw_epoch = 1;
static atomic_int aw_on;
void ui_decode_lock(void);
void ui_decode_unlock(void);
int ui_art_foreground_busy(void);
static void aw_labels(void);
static void aw_result_free(aw_result_t *r) {
    free(r->front);
    free(r->side);
    memset(r, 0, sizeof*r);
}
static void aw_cancel_jobs(void) {
    atomic_fetch_add(&aw_epoch, 1);
    pthread_mutex_lock(&aw_mu);
    aw_head = aw_tail = aw_count = 0;
    if (aw_result_ready) {
        aw_result_free(&aw_result);
        aw_result_ready = 0;
    }
    pthread_cond_broadcast(&aw_cond);
    pthread_mutex_unlock(&aw_mu);
    for (int i = 0; i < AW_LRU; i++) g_lru[i].pending = 0;
}
static int aw_job_current(const aw_job_t *j) {
    return atomic_load(&aw_on) && atomic_load(&aw_epoch) == j->epoch;
}
static void *aw_worker(void *unused) {
    (void)unused;
    nice(15);
    for (;;) {
        pthread_mutex_lock(&aw_mu);
        while (!aw_count || aw_result_ready) pthread_cond_wait(&aw_cond, &aw_mu);
        aw_job_t j = aw_jobs[aw_head];
        aw_head = (aw_head+1)%AW_LRU;
        aw_count--;
        pthread_mutex_unlock(&aw_mu);
        aw_result_t result = {.job = j};
        uint8_t *src = malloc(AW_SRC*AW_SRC*4);
        if (src && aw_job_current(&j) && sd_io_begin()) {
            for (int i = 0; i < j.n && aw_job_current(&j); i++) {
                char path[512], cover[600];
                int loaded = 0;
                if (!mdb_song_path(j.ids[i], path, sizeof path) || !path[0]) continue;
                loaded = artcache_cover_path(path, cover, sizeof cover) == 0 && aw_read_bmp(cover, src) == 0;
                if (!loaded && !ui_art_foreground_busy() && aw_job_current(&j)) {
                    char dir[] = "/tmp/.diskos-wall-XXXXXX";
                    if (mkdtemp(dir)) {
                        char c[128], t[128], bg[128], fp[24];
                        snprintf(c, sizeof c, "%s/c.bmp", dir);
                        snprintf(t, sizeof t, "%s/t.bmp", dir);
                        snprintf(bg, sizeof bg, "%s/b.bmp", dir);
                        int keyed = artcache_key(path, fp, sizeof fp) == 0;
                        ui_decode_lock();
                        int rc = aw_job_current(&j) && !ui_art_foreground_busy() ? art_make_all_ex_gen(path, c, t, bg, 1, art_cancel_gen()) : -2;
                        ui_decode_unlock();
                        if (!rc && aw_job_current(&j)) {
                            loaded = aw_read_bmp(c, src) == 0;
                            if (keyed) artcache_put_if(path, fp, c, t, bg);
                        }
                        unlink(c);
                        unlink(t);
                        unlink(bg);
                        rmdir(dir);
                    }
                }
                if (loaded) {
                    result.front = malloc(AW_SRC*AW_SPR_H*4);
                    result.side = malloc(AW_SIDE_W*AW_SPR_H*4);
                    if (result.front && result.side) {
                        aw_bake_front(src, result.front);
                        aw_bake_side(src, result.side);
                        result.ok = 1;
                    }
                    break;
                }
            }
            sd_io_end();
        }
        free(src);
        pthread_mutex_lock(&aw_mu);
        if (aw_job_current(&j)) {
            aw_result = result;
            aw_result_ready = 1;
        } else aw_result_free(&result);
        pthread_cond_broadcast(&aw_cond);
        pthread_mutex_unlock(&aw_mu);
        /* Demand covers still yield between albums rather than saturating playback. */
        usleep(100000);
    }
    return NULL;
}
static void aw_apply_ready(void) {
    pthread_mutex_lock(&aw_mu);
    if (!aw_result_ready) {
        pthread_mutex_unlock(&aw_mu);
        return;
    }
    aw_result_t r = aw_result;
    memset(&aw_result, 0, sizeof aw_result);
    aw_result_ready = 0;
    pthread_cond_broadcast(&aw_cond);
    pthread_mutex_unlock(&aw_mu);
    sprite_t *sp = &g_lru[r.job.slot];
    if (aw_job_current(&r.job) && sp->serial == r.job.serial && sp->idx == r.job.idx) {
        sp->pending = 0;
        sp->retry_at = r.ok ? 0 : (lv_tick_get()|1);
        if (r.ok) {
            lv_image_cache_drop(&sp->fdsc);
            lv_image_cache_drop(&sp->sdsc);
            free(sp->fbuf);
            free(sp->sbuf);
            sp->fbuf = r.front;
            sp->sbuf = r.side;
            r.front = r.side = NULL;
            aw_set_dsc(&sp->fdsc, sp->fbuf, AW_SRC, AW_SPR_H);
            aw_set_dsc(&sp->sdsc, sp->sbuf, AW_SIDE_W, AW_SPR_H);
            sp->has_cover = 1;
            for (int i = 0; i < AW_CARDS; i++) {
                if (g_front[i]) lv_obj_invalidate(g_front[i]);
                if (g_side[i]) lv_obj_invalidate(g_side[i]);
            }
            if (r.job.idx == g_cur) aw_labels();                 /* the centre's cover arrived: drop its initial */
        }
    }
    aw_result_free(&r);
}
static void aw_bake(sprite_t *sp, int idx) {
    if (sp->idx == idx && sp->retry_at && lv_tick_elaps(sp->retry_at) < 1500) return;
    if (sp->idx != idx) sp->retry_at = 0;
    sp->idx = idx;
    sp->has_cover = 0;
    sp->fdsc = g_blank.fdsc;
    sp->sdsc = g_blank.sdsc;
    if (idx < 0 || idx >= g_nalb || sp->pending) return;
    aw_job_t j = {.slot = (int)(sp-g_lru), .idx = idx, .epoch = atomic_load(&aw_epoch), .serial = ++sp->serial};
    j.n = mdb_album_track_ids(g_names[idx], j.ids, 6);
    if (j.n <= 0) return;
    if (!aw_worker_started) {
        pthread_t th;
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 256*1024);
        if (!pthread_create(&th, &attr, aw_worker, NULL)) {
            pthread_detach(th);
            aw_worker_started = 1;
        }
        pthread_attr_destroy(&attr);
    }
    if (!aw_worker_started) return;
    pthread_mutex_lock(&aw_mu);
    if (aw_count < AW_LRU) {
        aw_jobs[aw_tail] = j;
        aw_tail = (aw_tail+1)%AW_LRU;
        aw_count++;
        sp->pending = 1;
        pthread_cond_broadcast(&aw_cond);
    }
    pthread_mutex_unlock(&aw_mu);
}
/* is this album currently on screen (a card)? Such entries must never be evicted while their image
 * widget still points at their pixel buffer, or the prefetch would swap the cover under a visible card. */
static int aw_visible(int idx) {
    if (g_nalb <= 0 || idx < 0) return 0;
    int d = ((idx - g_cur) % g_nalb + g_nalb) % g_nalb;   /* circular distance 0..g_nalb-1 */
    int half = AW_CARDS/2;
    return d <= half || d >= g_nalb - half;
}
static sprite_t *aw_sprite(int idx) {
    for (int i = 0; i < AW_LRU; i++)
        if (g_lru[i].idx == idx) {
            g_lru[i].tick = ++g_tickctr;
            if (!g_lru[i].has_cover && !g_lru[i].pending) aw_bake(&g_lru[i], idx);
            return &g_lru[i];
        }
    sprite_t *lru = NULL;
    for (int i = 0; i < AW_LRU; i++) {                              /* evict the oldest NON-visible entry */
        if (aw_visible(g_lru[i].idx)) continue;
        if (!lru || g_lru[i].tick < lru->tick) lru = &g_lru[i];
    }
    if (!lru) lru = &g_lru[0];                               /* unreachable: AW_LRU > visible span */
    if (lru->pending) {
        lru->serial++;
        lru->pending = 0;
    }
    aw_bake(lru, idx);
    lru->tick = ++g_tickctr;
    return lru;
}

/* ---- flow geometry ------------------------------------------------------------------------------ */
static int aw_wrap(int idx) {
    return ((idx % g_nalb) + g_nalb) % g_nalb;
}
/* render one card at continuous position epos (0 = centre). Sets both its sprites' pos + opacity. */
static void aw_render_card(int c) {
    float epos = c - (AW_CARDS/2) + g_off;      /* card c's base is (c - centre) */
    lv_obj_t *fi = g_front[c], *si = g_side[c];
    float a = fabsf(epos);
    if (a > 2.75f) {
        lv_obj_add_flag(fi, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(si, LV_OBJ_FLAG_HIDDEN);
        return;
    }

    int album = aw_wrap(g_cur + (c - AW_CARDS/2));
    sprite_t *sp = aw_sprite(album);
    if (!sp) sp = &g_blank;
    lv_image_set_src(fi, &sp->fdsc);
    lv_image_set_src(si, &sp->sdsc);

    int fade = 255;                              /* edge fade in/out */
    if (a > 2.25f) {
        fade = (int)((2.75f - a)/0.5f * 255);
        if (fade < 0) fade = 0;
    }
    { /* Shared Coverflow: flat covers sweep down an arc, shrinking and dimming. */
        float b = a > 2.0f ? 2.0f : a, sd = epos < 0 ? -1.0f : 1.0f;
        float sz = b <= 1 ? 150 - 54 * b : 96 - 32 * (b - 1);
        float xc = 180 + sd * (b <= 1 ? 82 * b : 82 + 49 * (b - 1));
        float yc = 178 + (b <= 1 ? 15 * b : 15 + 41 * (b - 1));
        int op = (int)(b <= 1 ? 255 - 105 * b : 150 - 70 * (b - 1));
        op = op * fade / 255;
        lv_obj_set_style_transform_pivot_x(fi, AW_SRC/2, 0);
        lv_obj_set_style_transform_pivot_y(fi, AW_SRC/2, 0);
        lv_obj_set_style_transform_scale(fi, (int32_t)(sz * 256 / AW_SRC), 0);
        lv_obj_set_pos(fi, (int)(xc - AW_SRC/2), (int)(yc - AW_SRC/2));
        lv_obj_set_style_image_opa(fi, (lv_opa_t)op, 0);
        if (op > 0) lv_obj_clear_flag(fi, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(fi, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(si, LV_OBJ_FLAG_HIDDEN);
        return;
    }

}
static void aw_labels(void) {
    if (g_nalb <= 0) return;
    sprite_t *c = aw_sprite(g_cur);
    if (c && !c->has_cover) {
        char in[8] = {0};
        const char *nm = g_names[g_cur];
        if (nm && nm[0]) {
            unsigned char c0 = (unsigned char)nm[0];
            int len = (c0 < 0x80) ? 1 : ((c0>>5) == 0x6) ? 2 : ((c0>>4) == 0xE) ? 3 : ((c0>>3) == 0x1E) ? 4 : 1;
            for (int i = 0; i < len && nm[i]; i++) in[i] = nm[i];
            if (len == 1 && in[0] >= 'a' && in[0] <= 'z') in[0] -= 32;
        } else in[0] = '?';
        lv_label_set_text(g_initial, in);
        lv_obj_clear_flag(g_initial, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(g_initial, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text(g_name, g_names[g_cur]);
    lv_label_set_text(g_artist, g_artists[g_cur][0] ? g_artists[g_cur] : "Unknown artist");
    char cc[24];
    snprintf(cc, sizeof cc, "%d / %d", g_cur+1, g_nalb);
    lv_label_set_text(g_counter, cc);
    if (g_zpos) {
        int st = 112 - (g_nalb > 1 ? g_cur * 62 / (g_nalb - 1) : 31);   /* Zune: a short arc travelling along the bottom rim */
                lv_arc_set_bg_angles(g_zpos, st, st + 18);
            }
}
static void aw_render_all(void) {
    for (int c = 0; c < AW_CARDS; c++) aw_render_card(c);
}

/* ---- continuous position + animation ------------------------------------------------------------
 * The strip is a single continuous coordinate g_posf (fractional album index, wraps mod g_nalb).
 * Everything - finger drag, inertial fling, discrete step, rim scroll - just moves g_posf; the render
 * derives g_cur (nearest album, drives the labels) and g_off (sub-album offset, drives the slide). */
static float g_posf;                     /* continuous album position; g_cur=round(g_posf), g_off=g_cur-g_posf */
static void aw_apply_pos(float P) {
    if (g_nalb <= 0) return;
    while (P < 0)          P += g_nalb;
    while (P >= g_nalb)    P -= g_nalb;
    g_posf = P;
    int r = (int)lroundf(P);                             /* nearest album (0..g_nalb) */
    int newcur = aw_wrap(r);
    g_off = (float)r - P;                                /* in [-0.5,0.5]; see aw_render_card sign */
    if (newcur != g_cur) {
        g_cur = newcur;
        aw_render_all();
        aw_labels();
    }  /* label only when the centre album flips */
    else                 aw_render_all();
}
static int   g_anim_tag;
static float g_anim_from, g_anim_to;
static void aw_anim_exec(void *v, int32_t val) {
    (void)v;
    float k = val/1000.0f;
    aw_apply_pos(g_anim_from + (g_anim_to-g_anim_from)*k);
}
static void aw_anim_done(lv_anim_t *a) {
    (void)a;
    aw_apply_pos(g_anim_to);
    g_animating = 0;
}
static void aw_anim_to(float to, uint32_t dur) {          /* glide g_posf -> to (ease-out), then snap exact */
    lv_anim_delete(&g_anim_tag, NULL);
    g_anim_from = g_posf;
    g_anim_to = to;
    g_animating = 1;
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, &g_anim_tag);
    lv_anim_set_values(&a, 0, 1000);
    lv_anim_set_duration(&a, dur);
    lv_anim_set_exec_cb(&a, aw_anim_exec);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_completed_cb(&a, aw_anim_done);
    lv_anim_start(&a);
}
void albumwall_step(int dir) {                            /* discrete: one album (keys / demo) */
    if (g_nalb <= 0) return;
    aw_anim_to(roundf(g_posf) + (dir >= 0 ? 1.0f : -1.0f), 210);
}
/* continuous nudge (rim scroll) + snap-to-nearest (rim release) */
void albumwall_scroll_rel(float d_alb) {
    if (g_nalb <= 0) return;
    lv_anim_delete(&g_anim_tag, NULL);
    g_animating = 0;
    aw_apply_pos(g_posf + d_alb);
}
void albumwall_settle(void) {
    if (g_nalb <= 0) return;
    aw_anim_to(roundf(g_posf), 200);
}

/* ---- finger drag + inertial fling --------------------------------------------------------------- */
#define AW_PX_PER_ALB 110.0f                             /* horizontal finger travel that advances one album */
static int      g_drag_on;
static float    g_drag_base;                             /* g_posf at press */
static int      g_drag_sx;                               /* press x */
static float    g_drag_vel;                              /* smoothed velocity, albums/ms (>0 = toward next) */
static int      g_drag_lastx, g_drag_renderx;
static uint32_t g_drag_lastt;
void albumwall_drag_begin(int px) {
    if (g_nalb <= 0) return;
    lv_anim_delete(&g_anim_tag, NULL);
    g_animating = 0;  /* grab: stop any fling/step in flight */
    g_drag_on = 1;
    g_drag_base = g_posf;
    g_drag_sx = px;
    g_drag_vel = 0;
    g_drag_lastx = px;
    g_drag_renderx = px;
    g_drag_lastt = lv_tick_get();
}
void albumwall_drag(int px) {
    if (!g_drag_on || g_nalb <= 0) return;
    if (px != g_drag_renderx) {                            /* only re-render when the finger actually moved */
        aw_apply_pos(g_drag_base - (float)(px - g_drag_sx)/AW_PX_PER_ALB);  /* finger left => next */
        g_drag_renderx = px;
    }
    uint32_t now = lv_tick_get(), dt = now - g_drag_lastt;
    if (dt >= 8) {                                         /* resample velocity on a stable interval */
        float v = -(float)(px - g_drag_lastx)/AW_PX_PER_ALB/(float)dt;
        g_drag_vel = g_drag_vel*0.4f + v*0.6f;
        g_drag_lastx = px;
        g_drag_lastt = now;
    }
}
void albumwall_drag_cancel(void) {
    g_drag_on = 0;
}
void albumwall_drag_end(void) {                           /* release: throw a few albums, decelerate, snap */
    if (!g_drag_on || g_nalb <= 0) {
        g_drag_on = 0;
        return;
    }
    g_drag_on = 0;
    float thr = g_drag_vel * 220.0f;                     /* coast ~220ms of the release velocity */
    if (thr >  8) thr =  8;
    else if (thr < -8) thr = -8;   /* cap the throw so a hard flick stays controllable */
    float target = roundf(g_posf + thr);
    float dist = target - g_posf;
    if (dist < 0) dist = -dist;
    uint32_t dur = (uint32_t)(dist*120.0f) + 130;
    if (dur > 700) dur = 700;
    aw_anim_to(target, dur);
}
void albumwall_play(void) {
    if (g_nalb <= 0) return;
    cfg_set_int("work_mode", 0);
    ui_set_workmode(0);
    if (ui_play_list(3, g_names[g_cur], 1)) screen_show(SCR_NOWPLAYING);
}
void albumwall_open(void) {
    if (g_nalb <= 0) return;
    library_open_album(g_names[g_cur]);
    screen_show(SCR_LIBRARY);
}

/* ---- prefetch ----------------------------------------------------------------------------------- */
/* When the background prewarm lands a new cover, drop any placeholder sprites so they re-bake with the
 * now-available art. Re-baking a still-coverless album reproduces the same placeholder pixels, so this
 * is visually a no-op for albums whose art hasn't arrived yet (no flicker). */
static unsigned g_last_ac_gen;
static void aw_rebake_new_covers(void) {
    int vis_changed = 0;
    for (int i = 0; i < AW_LRU; i++) {
        if (g_lru[i].idx >= 0 && !g_lru[i].has_cover) {        /* only placeholders can gain art */
            if (aw_visible(g_lru[i].idx)) vis_changed = 1;
            g_lru[i].idx = -1;                             /* evict -> fresh bake (with cover if now cached) on next access */
        }
    }
    if (vis_changed) {
        aw_render_all();
        aw_labels();
    }       /* repaint the on-screen cards + centre initial */
}

/* ---- background album-cover prewarm seed (decoupled from the Cover Flow view) --------------------
 * Enumerates the album list on the MAIN thread (mdb in-memory caches are not thread-safe) and enqueues
 * the representative track of every album lacking a cached cover, for the ui.c worker to decode. Runs
 * incrementally off its own timer so it never hitches boot/scan, re-walks the whole list each start
 * (cheap: one indexed lookup per album - the WORKER skips albums whose cover is already cached, so no SD
 * file checks run on the UI thread) so it catches same-count library changes, and needs no visit to the
 * Album view. Started at boot, after each scan, and on Cover Flow open. */
static char (*g_seed_names)[MDB_STR], (*g_seed_artists)[MDB_STR];
static int *g_seed_counts, g_seed_cap;
static int         g_seed_n, g_seed_cur;
static lv_timer_t *g_seed_timer;
static int *g_seed_rep;                                     /* per album: representative SONG.ID (0 = none) */
static void aw_seed_free(void) {
    free(g_seed_names);
    free(g_seed_artists);
    free(g_seed_counts);
    free(g_seed_rep);
    g_seed_names = g_seed_artists = NULL;
    g_seed_counts = g_seed_rep = NULL;
    g_seed_cap = g_seed_n = g_seed_cur = 0;
}
static void aw_seed_cb(lv_timer_t *t) {
    if (!g_seed_names || g_seed_cur >= g_seed_n) {
        lv_timer_delete(t);
        g_seed_timer = NULL;
        aw_seed_free();
        return;
    }
    lv_timer_set_period(t, 50);                                 /* back to full pace (a full queue slows it below) */
    for (int k = 0; k < 3 && g_seed_cur < g_seed_n; k++) {
        /* The album's representative song (its first in library order, recorded when the album cache was built):
         * one indexed ID lookup instead of comparing the album name against every song. Only if that path can't
         * be read fall back to the album's other songs, as before. */
        int ids[6], m = 0;
        if (g_seed_rep && g_seed_rep[g_seed_cur] > 0) {
            ids[0] = g_seed_rep[g_seed_cur];
            m = 1;
        }
        for (int pass = 0; pass < 2; pass++) {
            int found = 0;
            for (int i = 0; i < m; i++) {
                char track[512];
                track[0] = 0;
                if (mdb_song_path(ids[i], track, sizeof track) && track[0]) {
                    found = 1;
                    if (!ui_prewarm_enqueue(track)) {            /* queue full: the worker isn't draining it right now
                                                                 * (heat, card access, a live decode) - retry this album
                                                                 * slowly instead of re-querying it 20x a second */
                        lv_timer_set_period(t, 2000);
                        return;
                    }
                    break;                                      /* one representative track per album */
                }
            }
            if (found || pass) break;
            m = mdb_album_track_ids(g_seed_names[g_seed_cur], ids, 6);   /* fallback: the slow scan */
        }
        g_seed_cur++;
    }
}
void albumwall_prewarm_seed(void) {                          /* MAIN thread: (re)start the incremental enqueue walk */
    int want = mdb_album_count();
    if (want < 1) return;
    aw_seed_free();
    g_seed_names = malloc((size_t)want*MDB_STR);
    g_seed_artists = malloc((size_t)want*MDB_STR);
    g_seed_counts = malloc((size_t)want*sizeof(int));
    g_seed_rep = malloc((size_t)want*sizeof(int));
    if (!g_seed_names || !g_seed_artists || !g_seed_counts || !g_seed_rep) {
        aw_seed_free();
        return;
    }
    g_seed_cap = want;
    g_seed_n = mdb_albums(g_seed_names, g_seed_artists, g_seed_counts, want);
    if (mdb_album_rep_ids(g_seed_rep, want) != g_seed_n) memset(g_seed_rep, 0, (size_t)want*sizeof(int));
    /* These fields are outputs only; enumeration needs names and representative IDs. */
    free(g_seed_artists);
    g_seed_artists = NULL;
    free(g_seed_counts);
    g_seed_counts = NULL;
    if (g_seed_n > 0 && !g_seed_timer) g_seed_timer = lv_timer_create(aw_seed_cb, 50, NULL);
    if (!g_seed_timer) aw_seed_free();
}

static lv_timer_t *g_prefetch, *g_cache_trim;
static void aw_trim_cb(lv_timer_t *t) {
    lv_timer_pause(t);
    if (screen_current() == SCR_ALBUMWALL) return;
    for (int i = 0; i < AW_CARDS; i++) {
        if (g_front[i]) lv_image_set_src(g_front[i], NULL);
        if (g_side[i]) lv_image_set_src(g_side[i], NULL);
    }
    for (int i = 0; i < AW_LRU; i++) {
        lv_image_cache_drop(&g_lru[i].fdsc);
        lv_image_cache_drop(&g_lru[i].sdsc);
        free(g_lru[i].fbuf);
        free(g_lru[i].sbuf);
        memset(&g_lru[i], 0, sizeof g_lru[i]);
        g_lru[i].idx = -1;
    }
    free(g_names);
    free(g_artists);
    free(g_counts);
    g_names = g_artists = NULL;
    g_counts = NULL;
    g_names_cap = 0;
}
void albumwall_visible(int visible) {
    atomic_store(&aw_on, !!visible);
    if (!visible) aw_cancel_jobs();
    if (g_prefetch) {
        if (visible) {
            lv_timer_reset(g_prefetch);
            lv_timer_resume(g_prefetch);
        } else lv_timer_pause(g_prefetch);
    }
    if (visible) {
        if (g_cache_trim) lv_timer_pause(g_cache_trim);
    }
    else if (g_aw_inited) {
        if (!g_cache_trim) g_cache_trim = lv_timer_create(aw_trim_cb, 30000, NULL);
        else {
            lv_timer_reset(g_cache_trim);
            lv_timer_resume(g_cache_trim);
        }
    }
}
static void aw_prefetch_cb(lv_timer_t *t) {
    (void)t;
    aw_apply_ready();
    if (screen_current() != SCR_ALBUMWALL || g_nalb <= 0) return;
    unsigned g = artcache_gen();
    if (g != g_last_ac_gen) {
        g_last_ac_gen = g;
        aw_rebake_new_covers();
    }   /* pick up freshly-decoded covers */
    for (int d = 1; d <= AW_PREFETCH; d++) for (int s = -1; s <= 1; s += 2) {
        int idx = aw_wrap(g_cur + s*d), res = 0;
        for (int i = 0; i < AW_LRU; i++) if (g_lru[i].idx == idx) {
            res = 1;
            break;
        }
        if (!res) {
            aw_sprite(idx);
            return;
        }
    }
}


/* ---- lifecycle ---------------------------------------------------------------------------------- */
static void aw_back_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        void library_open_overview(void);
        library_open_overview();
    }
}
static lv_obj_t *aw_img(void) {
    lv_obj_t *im = lv_image_create(g_root);
    lv_obj_add_flag(im, LV_OBJ_FLAG_HIDDEN);
    lv_image_set_inner_align(im, LV_IMAGE_ALIGN_TOP_LEFT);
    lv_obj_set_height(im, AW_SRC); /* square cover, no reflection */
    return im;
}

void albumwall_create(lv_obj_t *root) {
    g_root = root;
    if (!g_prefetch) {
        g_prefetch = lv_timer_create(aw_prefetch_cb, 40, NULL);
        if (g_prefetch) lv_timer_pause(g_prefetch);
    }
}

void albumwall_refresh(void) {
    if (!g_root) return;
    aw_cancel_jobs();
    atomic_store(&aw_on, 1);
    if (!g_aw_inited) {
        /* placeholder sprites (built once; BGRA from the theme's art-wall roles) */
        static uint8_t fb[AW_SRC*AW_SPR_H*4], sb[AW_SIDE_W*AW_SPR_H*4];
        memset(fb, 0, sizeof fb);
        memset(sb, 0, sizeof sb);
        uint32_t fc = theme_rgb(THEME_CLR_ART_WALL_FRONT), sc = theme_rgb(THEME_CLR_ART_WALL_SIDE);
        for (int y = 0; y < AW_SRC; y++) {
            for (int x = 0; x < AW_SRC; x++) {
                uint8_t *d = fb+(y*AW_SRC+x)*4;
                d[0] = fc&255;
                d[1] = fc>>8&255;
                d[2] = fc>>16&255;
                d[3] = 0xFF;
            }
                                   for (int x = 0; x < AW_SIDE_W; x++) {
                                       uint8_t *d = sb+(y*AW_SIDE_W+x)*4;
                                       d[0] = sc&255;
                                       d[1] = sc>>8&255;
                                       d[2] = sc>>16&255;
                                       d[3] = 0xFF;
                                   }
                               }
        g_blank.has_cover = 0;
        g_blank.idx = -2;
        aw_set_dsc(&g_blank.fdsc, fb, AW_SRC, AW_SPR_H);
        aw_set_dsc(&g_blank.sdsc, sb, AW_SIDE_W, AW_SPR_H);
        for (int i = 0; i < AW_LRU; i++) g_lru[i].idx = -1;
        g_aw_inited = 1;
    }
    /* Size the album buffers to the real album count so a >600-album library is never truncated (the
     * Library list sizes dynamically too). They're repopulated fresh below, so free+malloc on grow is safe. */
    {
        int want = mdb_album_count();
      if (want < 0) {                       /* album cache couldn't be built (OOM) -> don't fake a capacity-1 buffer;
                                           * drop to the "Out of memory" path below instead of a 1-album list */
          free(g_names);
          free(g_artists);
          free(g_counts);
          g_names = NULL;
          g_artists = NULL;
          g_counts = NULL;
          g_names_cap = 0;
      } else {
          if (want < 1) want = 1;
          if (!g_names || g_names_cap < want) {
              free(g_names);
              free(g_artists);
              free(g_counts);
              g_names   = malloc((size_t)want * MDB_STR);
              g_artists = malloc((size_t)want * MDB_STR);
              g_counts  = malloc((size_t)want * sizeof(int));
              if (!g_names || !g_artists || !g_counts) {
                  free(g_names);
                  free(g_artists);
                  free(g_counts);
                  g_names = NULL;
                  g_artists = NULL;
                  g_counts = NULL;
                  g_names_cap = 0;
              }
              else g_names_cap = want;
          }
      }
    }
    lv_anim_delete(&g_anim_tag, NULL);           /* stop any in-flight fling before lv_obj_clean frees the widgets it animates */
    for (int i = 0; i < AW_LRU; i++) g_lru[i].idx = -1;   /* album list may have changed -> reload */
    g_off = 0;
    g_animating = 0;
    g_drag_on = 0;

    lv_obj_clean(g_root);
    for (int c = 0; c < AW_CARDS; c++) {
        g_front[c] = NULL;
        g_side[c] = NULL;
    }
    lv_obj_set_style_bg_color(g_root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_root, LV_OPA_COVER, 0);
    g_zpos = NULL;
    lv_obj_t *heading = th_zune() ? zune_pivot(g_root, "albums", aw_back_cb) : ui_header_cb(g_root, "Albums", aw_back_cb);
    void library_category_nav(lv_obj_t *, int, lv_obj_t *);
    library_category_nav(g_root, 1, heading);
    if (th_zune()) zune_status(g_root, SCR_ALBUMWALL);

    g_nalb = g_names ? mdb_albums(g_names, g_artists, g_counts, g_names_cap) : 0;
    if (g_nalb <= 0) {
        lv_obj_t *e = lv_label_create(g_root);
        lv_label_set_text(e, g_names ? "No albums found" : "Out of memory");
        lv_obj_center(e);
        lv_obj_set_style_text_color(e, TC(TEXT_MUTED), 0);
        return;
    }
    if (g_cur >= g_nalb) g_cur = 0;
    g_posf = g_cur;
    g_drag_on = 0;   /* sync the continuous coordinate to the (possibly clamped) centre album */
    albumwall_prewarm_seed();        /* (re)kick the background cover fill for the current album set */

    /* create cards: sides (turned) first, then fronts (facing) so a facing cover draws over a turned one;
     * within each, outer cards first so the centre is on top */
    static const int zc[AW_CARDS] = { 0, 8, 1, 7, 2, 6, 3, 5, 4 };
    for (int k = 0; k < AW_CARDS; k++) g_side[zc[k]]  = aw_img();
    for (int k = 0; k < AW_CARDS; k++) g_front[zc[k]] = aw_img();

    g_initial = lv_label_create(g_root);
    lv_obj_set_style_text_font(g_initial, ui_text_font(20), 0);
    lv_obj_set_style_text_color(g_initial, TC(TEXT_MUTED), 0);
    lv_obj_align(g_initial, LV_ALIGN_TOP_MID, 0, AW_Y + AW_SRC/2 - 12);
    if (th_zune()) {
        lv_obj_set_style_text_font(g_initial, zune_font(&font_zune_light_50), 0);
        lv_obj_align(g_initial, LV_ALIGN_TOP_MID, 0, AW_Y + AW_SRC/2 - 34);
    }
    lv_obj_add_flag(g_initial, LV_OBJ_FLAG_HIDDEN);

    g_name = lv_label_create(g_root);
    lv_label_set_long_mode(g_name, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_size(g_name, 260, 24);
    lv_obj_set_style_text_align(g_name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_name, LV_ALIGN_TOP_MID, 0, 266);
    lv_obj_set_style_text_font(g_name, ui_text_font(18), 0);
    lv_obj_set_style_text_color(g_name, TC(TEXT_PRIMARY), 0);

    g_artist = lv_label_create(g_root);
    lv_label_set_long_mode(g_artist, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_size(g_artist, 220, 20);
    lv_obj_set_style_text_align(g_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(g_artist, LV_ALIGN_TOP_MID, 0, 292);
    lv_obj_set_style_text_font(g_artist, ui_text_font(16), 0);
    lv_obj_set_style_text_color(g_artist, TC(TEXT_MUTED), 0);

    g_counter = lv_label_create(g_root);
    lv_obj_align(g_counter, LV_ALIGN_TOP_MID, 0, 318);
    lv_obj_set_style_text_font(g_counter, TF(UI_14), 0);
    lv_obj_set_style_text_color(g_counter, TC(TEXT_DISABLED), 0);

    if (th_zune()) {                                      /* Zune: Light title, quiet artist, an arc instead of "3 / 12" */
        lv_obj_set_style_text_font(g_name, zune_font(&font_zune_light_21), 0);
        lv_obj_set_height(g_name, 30);
        lv_obj_align(g_name, LV_ALIGN_TOP_MID, 0, 270);
        lv_obj_set_style_text_font(g_artist, zune_font(&font_zune_regular_13), 0);
        lv_obj_align(g_artist, LV_ALIGN_TOP_MID, 0, 298);
        lv_obj_add_flag(g_counter, LV_OBJ_FLAG_HIDDEN);
        g_zpos = lv_arc_create(g_root);
        kit_keep(g_zpos);
        lv_obj_remove_style(g_zpos, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(g_zpos, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(g_zpos, 344, 344);
        lv_obj_center(g_zpos);
        lv_obj_set_style_arc_width(g_zpos, 3, LV_PART_MAIN);
        lv_obj_set_style_arc_rounded(g_zpos, true, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_zpos, TC(TEXT_PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_arc_width(g_zpos, 0, LV_PART_INDICATOR);
    }
    aw_render_all();
    aw_labels();
}
