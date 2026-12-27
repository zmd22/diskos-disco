/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "eqstore.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef EQ_FILE
#define EQ_FILE "/usr/data/diskos_eq.txt"
#endif
#define HEAD "diskos-eq 1"
#define SAVE_WAIT_US 700000                /* several changes in a row become one write */
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

int mdb_get_peq_readonly(int p, double *m, int *g, int *hz, int *ed, double *q);   /* musicdb.c */

/* The faders of Simple. The widths are chosen so that all five at the same height come out nearly level. */
static const eqb_t FADER[EQ_NS] = {
    { EQT_LOW_SHELF, 1, 130, 0, 70 }, { EQT_BELL, 1, 260, 0, 80 }, { EQT_BELL, 1, 1000, 0, 65 },
    { EQT_BELL, 1, 3600, 0, 75 }, { EQT_HIGH_SHELF, 1, 7000, 0, 70 },
};
static const int GRAPHIC[EQ_NB] = { 32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
static const char *const TYPE[EQT_COUNT] = { "PK", "LSC", "HSC", "HPQ", "LPQ" };

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t g_io = PTHREAD_MUTEX_INITIALIZER;   /* one load or save at a time */
static eqset_t g_set[EQ_LAST_ID + 1];
static int g_loaded, g_loading, g_dirty, g_saving, g_error;
static unsigned g_keep;

static int clamp(int v, int lo, int hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* ================================ the maths ================================ */
int eqt_has_gain(int type) {
    return type == EQT_BELL || type == EQT_LOW_SHELF || type == EQT_HIGH_SHELF;
}
/* The same filters discfw runs (the RBJ cookbook ones), at 48 kHz. c[]: b0 b1 b2 a0 a1 a2 */
static void design(const eqb_t *f, double c[6]) {
    double q = f->q / 100.0, w = 2 * M_PI * f->hz / 48000.0, cw = cos(w), al = sin(w) / (2 * q);
    double a = pow(10.0, f->gain / 400.0), s = 2 * sqrt(a) * al;
    if (f->type == EQT_LOW_SHELF || f->type == EQT_HIGH_SHELF) {
        double k = f->type == EQT_LOW_SHELF ? 1 : -1;      /* the high shelf is the low one mirrored */
        c[0] = a * ((a + 1) - k * (a - 1) * cw + s);
        c[1] = k * 2 * a * ((a - 1) - k * (a + 1) * cw);
        c[2] = a * ((a + 1) - k * (a - 1) * cw - s);
        c[3] = (a + 1) + k * (a - 1) * cw + s;
        c[4] = -k * 2 * ((a - 1) + k * (a + 1) * cw);
        c[5] = (a + 1) + k * (a - 1) * cw - s;
        return;
    }
    c[1] = c[4] = -2 * cw;
    if (f->type == EQT_BELL) {
        c[0] = 1 + al * a;
        c[2] = 1 - al * a;
        c[3] = 1 + al / a;
        c[5] = 1 - al / a;
        return;
    }
    c[1] = f->type == EQT_LOW_CUT ? -(1 + cw) : 1 - cw;
    c[0] = c[2] = fabs(c[1]) / 2;
    c[3] = 1 + al;
    c[5] = 1 - al;
}
static double level(const double c[6], double hz) {
    double w = 2 * M_PI * hz / 48000.0, c1 = cos(w), s1 = sin(w), c2 = 2 * c1 * c1 - 1, s2 = 2 * s1 * c1;
    double nr = c[0] + c[1] * c1 + c[2] * c2, ni = c[1] * s1 + c[2] * s2;
    double dr = c[3] + c[4] * c1 + c[5] * c2, di = c[4] * s1 + c[5] * s2;
    double num = nr * nr + ni * ni, den = dr * dr + di * di;
    return num > 0 && den > 0 ? 10 * log10(num / den) : -200;
}
static int silent(const eqb_t *b) {                        /* does nothing at all */
    return !b->on || (eqt_has_gain(b->type) && !b->gain);
}
double eqb_db(const eqb_t *b, double hz) {
    double c[6];
    if (silent(b)) return 0;
    design(b, c);
    return level(c, hz);
}
void eqb_curve(const eqb_t *b, const float *hz, float *db, int n) {
    double c[6];
    int quiet = silent(b);
    if (!quiet) design(b, c);
    for (int i = 0; i < n; i++) db[i] = quiet ? 0 : (float)level(c, hz[i]);
}

/* ================================ a preset's two modes ================================ */
void eqset_flat(eqset_t *s) {
    memset(s, 0, sizeof *s);
    s->used = 1;
}
int eqset_level(const eqset_t *s) {
    if (!s->peq) {
        for (int i = 0; i < EQ_NS; i++) if (s->simple[i]) return 0;
        return 1;
    }
    for (int i = 0; i < s->nb; i++) if (eqt_has_gain(s->b[i].type) ? s->b[i].gain : s->b[i].on) return 0;
    return !s->has_pre;
}
void eqset_reset(eqset_t *s) {
    if (!s->peq) {
        memset(s->simple, 0, sizeof s->simple);
        return;
    }
    s->has_pre = 0;
    for (int i = 0; i < s->nb; i++) {
        if (eqt_has_gain(s->b[i].type)) s->b[i].gain = 0;
        else s->b[i].on = 0;                               /* a cut has no gain: off is its zero */
    }
}
static int simple_bands(const eqset_t *s, eqb_t *out) {
    for (int i = 0; i < EQ_NS; i++) {
        out[i] = FADER[i];
        out[i].gain = s->simple[i];
    }
    return EQ_NS;
}
int eqset_bands(const eqset_t *s, eqb_t *out) {
    if (!s->peq) return simple_bands(s, out);
    memcpy(out, s->b, sizeof s->b);
    return s->nb;
}
void eqset_to_peq(eqset_t *s) {
    if (s->peq) return;
    if (!s->peq_own) {
        s->nb = (short)simple_bands(s, s->b);
        s->has_pre = 0;
    }
    s->peq = 1;
}
#define FIT_N 40
void eqset_to_simple(eqset_t *s) {
    if (!s->peq) return;
    if (!s->simple_own) {                                  /* the faders whose curve comes closest */
        float hz[FIT_N], want[FIT_N] = { 0 }, one[FIT_N], part[EQ_NS][FIT_N];
        for (int i = 0; i < FIT_N; i++) hz[i] = (float)(25 * pow(16000.0 / 25, i / (FIT_N - 1.0)));
        for (int b = 0; b < s->nb; b++) {
            eqb_curve(&s->b[b], hz, one, FIT_N);
            for (int i = 0; i < FIT_N; i++) want[i] += one[i] < -15 ? -15 : one[i];
        }
        eqb_t f[EQ_NS];
        memset(s->simple, 0, sizeof s->simple);
        simple_bands(s, f);
        memset(part, 0, sizeof part);
        for (int step = 20; step >= 5; step = step > 5 ? step / 2 : 0) {
            for (int round = 0, moved = 1; moved && round < 12; round++) {
                moved = 0;
                for (int k = 0; k < EQ_NS; k++) {
                    double best = -1;
                    int at = f[k].gain, was = at;
                    for (int d = -1; d <= 1; d++) {
                        eqb_t t = f[k];
                        t.gain = (short)clamp(was + d * step, -EQ_GAIN_MAX, EQ_GAIN_MAX);
                        eqb_curve(&t, hz, one, FIT_N);
                        double err = 0;
                        for (int i = 0; i < FIT_N; i++) {
                            double e = one[i] - want[i];
                            for (int j = 0; j < EQ_NS; j++) if (j != k) e += part[j][i];
                            err += e * e;
                        }
                        if (best < 0 || err < best - 1e-9 || (err <= best + 1e-9 && t.gain == was)) {
                            best = err;
                            at = t.gain;
                        }
                    }
                    if (at != was) moved = 1;
                    f[k].gain = (short)at;
                    eqb_curve(&f[k], hz, part[k], FIT_N);
                }
            }
        }
        for (int k = 0; k < EQ_NS; k++) s->simple[k] = f[k].gain;
    }
    s->peq = 0;
}

/* ================================ the file ================================ */
static void check_band(eqb_t *b) {                         /* old presets reach 12 dB: they keep it until they are changed */
    b->type = (short)clamp(b->type, 0, EQT_COUNT - 1);
    b->on = b->on != 0;
    b->hz = clamp(b->hz, EQ_HZ_MIN, EQ_HZ_MAX);
    b->gain = (short)clamp(b->gain, -120, 120);
    b->q = (short)clamp(b->q, EQ_Q_MIN, EQ_Q_MAX);
}
/* 1 = read, 0 = there is none, -1 = it is not what it should be, -2 = it can't be read now */
static int file_read(eqset_t *out) {
    FILE *f = fopen(EQ_FILE, "r");
    if (!f) return errno == ENOENT ? 0 : -2;
    char line[200];
    int p = 0, ended = 0;
    if (!fgets(line, sizeof line, f) || strncmp(line, HEAD "\n", sizeof HEAD)) {
        int bad = ferror(f) ? -2 : -1;
        fclose(f);
        return bad;
    }
    while (fgets(line, sizeof line, f)) {
        int id, m, so, po, hp, pre, v[EQ_NS], t, on, hz, g, q;
        if (sscanf(line, "preset %d %d %d %d %d %d %d %d %d %d %d", &id, &m, &so, &po, &hp, &pre, &v[0], &v[1], &v[2], &v[3], &v[4]) == 11) {
            p = id >= EQ_OWN && id <= EQ_LAST_ID ? id : 0;
            if (!p) continue;
            eqset_t *s = &out[p];
            memset(s, 0, sizeof *s);
            s->used = 1;
            s->peq = m != 0;
            s->simple_own = so != 0;
            s->peq_own = po != 0;
            s->has_pre = hp != 0;
            s->pre = (short)clamp(pre, -300, 120);
            for (int i = 0; i < EQ_NS; i++) s->simple[i] = (short)clamp(v[i], -EQ_GAIN_MAX, EQ_GAIN_MAX);
        } else if (p && out[p].nb < EQ_NB && sscanf(line, "band %d %d %d %d %d", &t, &on, &hz, &g, &q) == 5) {
            eqb_t *b = &out[p].b[out[p].nb++];
            *b = (eqb_t){ (short)clamp(t, 0, 99), (short)on, hz, (short)clamp(g, -999, 999), (short)clamp(q, 0, 9999) };
            check_band(b);
        } else if (!strncmp(line, "end", 3)) ended = 1;
    }
    int err = ferror(f);
    fclose(f);
    return err ? -2 : ended ? 1 : -1;
}
static int file_write(const eqset_t *set) {
    FILE *f = fopen(EQ_FILE ".tmp", "w");
    if (!f) return -1;
    fprintf(f, HEAD "\n");
    for (int p = EQ_OWN; p <= EQ_LAST_ID; p++) {
        const eqset_t *s = &set[p];
        if (!s->used) continue;
        fprintf(f, "preset %d %d %d %d %d %d %d %d %d %d %d\n", p, s->peq, s->simple_own, s->peq_own, s->has_pre, s->pre,
                s->simple[0], s->simple[1], s->simple[2], s->simple[3], s->simple[4]);
        for (int i = 0; i < s->nb; i++) {
            const eqb_t *b = &s->b[i];
            fprintf(f, "band %d %d %d %d %d\n", b->type, b->on, b->hz, b->gain, b->q);
        }
    }
    fprintf(f, "end\n");
    int ok = !ferror(f) && fflush(f) == 0 && fsync(fileno(f)) == 0;
    if (fclose(f) != 0) ok = 0;
    if (!ok || rename(EQ_FILE ".tmp", EQ_FILE) != 0) {
        unlink(EQ_FILE ".tmp");
        return -1;
    }
    char dir[sizeof EQ_FILE] = EQ_FILE;                    /* the rename itself must survive a power cut too */
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0;
    int d = open(dir, O_RDONLY | O_DIRECTORY);
    if (d >= 0) {
        fsync(d);
        close(d);
    }
    return 0;
}

/* A preset from the player's own table, where Disco kept them up to 5.0.3. 1 = found, 0 = none, -1 = couldn't be read */
static int old_read(int p, eqset_t *s) {
    double master = 0, q[EQ_NB];
    int gain[EQ_NB], hz[EQ_NB], ed = 0, plain = 1;
    int rc = mdb_get_peq_readonly(p, &master, gain, hz, &ed, q);
    memset(s, 0, sizeof *s);
    if (rc != 1) return rc;
    s->peq = s->peq_own = 1;
    s->nb = EQ_NB;
    s->pre = (short)clamp((int)lround(master * 10), -300, 120);
    s->has_pre = s->pre != 0;
    for (int i = 0; i < EQ_NB; i++) {
        s->b[i] = (eqb_t){ EQT_BELL, 1, hz[i], (short)gain[i], (short)lround(q[i] * 100) };
        check_band(&s->b[i]);
        if (gain[i] || hz[i] != GRAPHIC[i]) plain = 0;
    }
    s->used = !plain || s->has_pre || p < EQ_OWN || (g_keep >> p & 1);
    if (!s->used) memset(s, 0, sizeof *s);
    return 1;
}
void eqstore_init(unsigned keep) {
    pthread_mutex_lock(&g_mu);
    g_keep = keep;
    pthread_mutex_unlock(&g_mu);
}
int eqstore_load(void) {
    pthread_mutex_lock(&g_io);
    pthread_mutex_lock(&g_mu);
    int done = g_loaded;
    pthread_mutex_unlock(&g_mu);
    eqset_t *set = done ? NULL : calloc(EQ_LAST_ID + 1, sizeof *set);
    int moved = 0;
    if (set) {
        done = 1;
        for (int p = 1; p < EQ_OWN && done; p++) done = old_read(p, &set[p]) >= 0;
        int rc = done ? file_read(set) : -2;
        if (rc == -1) {                                    /* keep the damaged file for a look, start over from the old presets */
            fprintf(stderr, "eq: %s is damaged, kept as .bad\n", EQ_FILE);
            rename(EQ_FILE, EQ_FILE ".bad");
            memset(&set[EQ_OWN], 0, (EQ_LAST_ID + 1 - EQ_OWN) * sizeof *set);
            rc = 0;
        }
        if (rc == -2) done = 0;
        if (rc == 0) {
            for (int p = EQ_OWN; p <= EQ_LAST_ID && done; p++) done = old_read(p, &set[p]) >= 0;
            moved = done;
        }
        if (done) {
            pthread_mutex_lock(&g_mu);
            memcpy(g_set, set, sizeof g_set);
            g_loaded = 1;
            pthread_mutex_unlock(&g_mu);
            if (moved && file_write(set) != 0) {
                pthread_mutex_lock(&g_mu);
                g_error = 1;
                pthread_mutex_unlock(&g_mu);
            }
        }
        free(set);
    }
    pthread_mutex_unlock(&g_io);
    return done ? 0 : -1;
}
static int spawn(void *(*run)(void *)) {
    pthread_attr_t a;
    pthread_t t;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    int rc = pthread_create(&t, &a, run, NULL);
    pthread_attr_destroy(&a);
    return rc;
}
static void *load_run(void *u) {
    (void)u;
    for (int i = 0; i < 40 && eqstore_load() != 0; i++) usleep(250000);   /* the library may be busy for a while */
    pthread_mutex_lock(&g_mu);
    g_loading = 0;
    pthread_mutex_unlock(&g_mu);
    return NULL;
}
int eqstore_ready(void) {
    pthread_mutex_lock(&g_mu);
    int ok = g_loaded, start = !ok && !g_loading;
    if (start) g_loading = 1;
    pthread_mutex_unlock(&g_mu);
    if (start && spawn(load_run) != 0) {
        pthread_mutex_lock(&g_mu);
        g_loading = 0;
        pthread_mutex_unlock(&g_mu);
    }
    return ok;
}

/* ================================ using them ================================ */
int eqstore_get(int p, eqset_t *out) {
    if (p < 1 || p > EQ_LAST_ID) return -1;
    pthread_mutex_lock(&g_mu);
    int ok = g_loaded;
    if (ok) *out = g_set[p];
    pthread_mutex_unlock(&g_mu);
    return ok ? 0 : -1;
}
int eqstore_free_slot(void) {
    int at = 0;
    pthread_mutex_lock(&g_mu);
    for (int p = EQ_LAST_ID; p >= EQ_OWN && g_loaded; p--) if (!g_set[p].used) at = p;
    pthread_mutex_unlock(&g_mu);
    return at;
}
static void save_now(void) {
    pthread_mutex_lock(&g_io);
    eqset_t *set = malloc(sizeof g_set);
    pthread_mutex_lock(&g_mu);
    int go = g_dirty && set;
    if (go) {
        memcpy(set, g_set, sizeof g_set);
        g_dirty = 0;
    }
    pthread_mutex_unlock(&g_mu);
    if (go && file_write(set) != 0) {
        pthread_mutex_lock(&g_mu);
        g_dirty = g_error = 1;                             /* the next change tries again */
        pthread_mutex_unlock(&g_mu);
    }
    free(set);
    pthread_mutex_unlock(&g_io);
}
void eqstore_flush(void) {
    save_now();
}
static void *save_run(void *u) {
    (void)u;
    for (;;) {
        usleep(SAVE_WAIT_US);
        save_now();
        pthread_mutex_lock(&g_mu);
        int more = g_dirty && !g_error;
        if (!more) g_saving = 0;
        pthread_mutex_unlock(&g_mu);
        if (!more) return NULL;
    }
}
int eqstore_put(int p, const eqset_t *s) {
    if (p < EQ_OWN || p > EQ_LAST_ID) return -1;
    pthread_mutex_lock(&g_mu);
    int ok = g_loaded, start = 0;
    if (ok) {
        g_set[p] = *s;
        g_dirty = 1;
        start = !g_saving;
        if (start) g_saving = 1;
    }
    pthread_mutex_unlock(&g_mu);
    if (start && spawn(save_run) != 0) {
        pthread_mutex_lock(&g_mu);
        g_saving = 0;
        pthread_mutex_unlock(&g_mu);
        save_now();
    }
    return ok ? 0 : -1;
}
int eqstore_take_error(void) {
    pthread_mutex_lock(&g_mu);
    int e = g_error;
    g_error = 0;
    pthread_mutex_unlock(&g_mu);
    return e;
}
int eqstore_text(int p, char *out, size_t n) {
    eqset_t s;
    eqb_t b[EQ_NB];
    if (eqstore_get(p, &s) != 0) return -1;
    int count = eqset_bands(&s, b);
    size_t at = 0;
    out[0] = 0;
    /* without a level of its own, discfw lowers the preset by what it adds, so nothing clips */
    if (s.peq && s.has_pre) at = (size_t)snprintf(out, n, "Preamp:%%20%.1f%%20dB%%0A", s.pre / 10.0);
    else if (!count) at = (size_t)snprintf(out, n, "Preamp:%%200%%20dB%%0A");
    for (int i = 0; i < count && at < n; i++) {
        at += (size_t)snprintf(out + at, n - at, "Filter%%20%d:%%20%s%%20%s%%20Fc%%20%d%%20Hz", i + 1, b[i].on ? "ON" : "OFF", TYPE[b[i].type], b[i].hz);
        if (at < n && eqt_has_gain(b[i].type)) at += (size_t)snprintf(out + at, n - at, "%%20Gain%%20%.1f%%20dB", b[i].gain / 10.0);
        if (at < n) at += (size_t)snprintf(out + at, n - at, "%%20Q%%20%.2f%%0A", b[i].q / 100.0);
    }
    return at < n ? (int)at : -1;
}
