/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Levels of the music (soundtap.h). Whole numbers only while it runs: the Disc draws 20 of these a second. */
#include "soundtap.h"
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#define FN SOUNDTAP_FFT
#define HN (FN / 2)
static int16_t f_sin[FN], f_win[FN];

static void tables(void) {
    if (f_win[HN]) return;
    for (int i = 0; i < FN; i++) {
        double a = 2 * 3.14159265358979 * i / FN;
        f_sin[i] = (int16_t)lrint(32767 * sin(a));
        f_win[i] = (int16_t)lrint(32767 * (.5 - .5 * cos(a)));
    }
}
static int log2_16(uint32_t v) {                    /* 16 * log2(v) */
    if (v < 2) return 0;
    int e = 31 - __builtin_clz(v);
    return e * 16 + (int)((e >= 4 ? v >> (e - 4) : v << (4 - e)) & 15);
}
static int32_t mul(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * b) >> 15);
}
/* FN real samples as FN/2 complex ones, and their spectrum taken apart again: half the work */
static void spectrum(const int16_t *x, int32_t *re, int32_t *im) {
    static int32_t a[HN], b[HN];
    for (int i = 0; i < HN; i++) {
        a[i] = x[2 * i] * f_win[2 * i] >> 15;
        b[i] = x[2 * i + 1] * f_win[2 * i + 1] >> 15;
    }
    for (int i = 1, j = 0; i < HN; i++) {           /* bit-reversed order */
        int bit = HN >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            int32_t t = a[i];
            a[i] = a[j];
            a[j] = t;
            t = b[i];
            b[i] = b[j];
            b[j] = t;
        }
    }
    for (int len = 2; len <= HN; len <<= 1) {
        int half = len / 2, step = FN / len;
        for (int k = 0; k < half; k++) {
            int32_t wr = f_sin[(k * step + FN / 4) & (FN - 1)], wi = -f_sin[k * step];
            for (int i = k; i < HN; i += len) {
                int32_t p = a[i + half], q = b[i + half], tr = mul(p, wr) - mul(q, wi), ti = mul(p, wi) + mul(q, wr);
                a[i + half] = a[i] - tr;
                b[i + half] = b[i] - ti;
                a[i] += tr;
                b[i] += ti;
            }
        }
    }
    re[0] = a[0] + b[0];
    im[0] = 0;
    for (int k = 1; k < HN; k++) {
        int32_t er = (a[k] + a[HN - k]) / 2, ei = (b[k] - b[HN - k]) / 2, or = (b[k] + b[HN - k]) / 2, oi = (a[HN - k] - a[k]) / 2;
        int32_t wr = f_sin[(k + FN / 4) & (FN - 1)], wi = -f_sin[k];
        re[k] = er + mul(or, wr) - mul(oi, wi);
        im[k] = ei + mul(or, wi) + mul(oi, wr);
    }
}
void soundtap_bands(const int16_t *x, int *out, int n, int rate) {
    static int32_t re[HN], im[HN];
    static int edge[SOUNDTAP_BANDS + 1], en, er, peak[SOUNDTAP_BANDS];
    if (n > SOUNDTAP_BANDS) n = SOUNDTAP_BANDS;
    if (n < 1 || rate < 1000) return;
    tables();
    if (en != n || er != rate) {                    /* equal steps in pitch, from 45 Hz up, each at least one line wide */
        double lo = 45, hi = rate * .45;
        for (int i = 0; i <= n; i++) {
            edge[i] = (int)(lo * pow(hi / lo, (double)i / n) * FN / rate + .5);
            if (edge[i] <= (i ? edge[i - 1] : 0)) edge[i] = (i ? edge[i - 1] : 0) + 1;
            if (edge[i] > HN) edge[i] = HN;
        }
        en = n;
        er = rate;
        memset(peak, 0, sizeof peak);
    }
    spectrum(x, re, im);
    for (int b = 0; b < n; b++) {
        uint32_t most = 0;
        for (int k = edge[b]; k < edge[b + 1]; k++) {
            uint32_t r = (uint32_t)abs(re[k]) >> 2, i = (uint32_t)abs(im[k]) >> 2, len = r > i ? r + i / 2 : i + r / 2;
            if (len > most) most = len;
        }
        /* a band's own loudest of the last seconds is full, 28 dB below that is empty: all stay lively, however loud the song is */
        int l = log2_16(most), top;
        if (l * 12 > peak[b]) peak[b] = l * 12;
        else peak[b] -= 2;
        top = peak[b] / 12 < 100 ? 100 : peak[b] / 12;
        l = (l - (top - 74)) * 256 / 74;
        out[b] = l < 0 ? 0 : l > 256 ? 256 : l;
    }
}

/* ---- the shared copy ---------------------------------------------------------------------------------------------- */
static soundtap_t *g_t;
static uint32_t g_head, g_seen_ms, g_pos_ms;
static int64_t g_pos;                               /* what is heard now, in 1/1000 samples */
static int g_known;
static uint32_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000);
}
static int tap_open(void) {
    static int failed;
    if (g_t) return 1;
    if (failed) return 0;
    /* never cut short or removed: the player may have it mapped from before this program was restarted */
    int fd = open(SOUNDTAP_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    void *m = MAP_FAILED;
    if (fd >= 0 && ftruncate(fd, sizeof *g_t) == 0) m = mmap(NULL, sizeof *g_t, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fd >= 0) close(fd);
    if (m == MAP_FAILED) {
        failed = 1;
        return 0;
    }
    g_t = m;
    g_t->magic = SOUNDTAP_MAGIC;
    g_head = g_t->head;
    return 1;
}
static void follow(void) {                          /* new sound comes in blocks; what is heard goes on evenly */
    uint32_t now = now_ms(), head = g_t->head, rate = g_t->rate;
    if (g_known) g_pos += (int64_t)(now - g_pos_ms) * rate;
    g_pos_ms = now;
    if (head == g_head) return;
    int64_t want = ((int64_t)head - g_t->delay) * 1000, off = want - g_pos;
    if (!g_known || off > 250 * (int64_t)rate || off < -250 * (int64_t)rate) g_pos = want;   /* a new song or a seek */
    else g_pos += off / 8;
    g_known = 1;
    g_head = head;
    g_seen_ms = now;
}
void soundtap_look(void) {
    if (tap_open()) g_t->wanted++;
}
int soundtap_alive(void) {
    if (!tap_open()) return 0;
    follow();
    return g_known && g_t->rate >= 1000 && now_ms() - g_seen_ms < 1000;
}
int soundtap_levels(int *out, int n) {
    static int16_t x[FN];
    if (!soundtap_alive()) {
        g_known = 0;
        return 0;
    }
    int64_t end = g_pos / 1000;
    if (end > g_head) end = g_head;
    if (end < FN || g_head - end > SOUNDTAP_N - 2 * FN) return 0;   /* not that far back in the copy */
    for (int i = 0; i < FN; i++) x[i] = g_t->s[(uint32_t)(end - FN + i) & (SOUNDTAP_N - 1)];
    soundtap_bands(x, out, n, (int)g_t->rate);
    return 1;
}
