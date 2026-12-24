/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "battmodel.h"
#include <string.h>

#define LEARN_PCT  20                          /* the printed capacity counts for this many points, less what was seen */
#define KEEP_PCT   300                         /* then the older half fades: the battery wears */
#define TAPER_FROM 80
#define TAPER_TOP  1320.0f                     /* mA the battery takes up to there, and at 100 % (2.5 min a point) */
#define TAPER_END  350.0f

void bm_init(bmodel_t *m) {
    memset(m, 0, sizeof *m);
    m->s.magic = BM_MAGIC;
    m->low = -1;
}
int bm_load(bmodel_t *m, const void *buf, unsigned len) {
    bm_saved_t s;
    if (len < sizeof s) return 0;
    memcpy(&s, buf, sizeof s);
    if (s.magic != BM_MAGIC || s.pct > KEEP_PCT * 2) return 0;
    m->s = s;
    return 1;
}
void bm_break(bmodel_t *m) {
    m->low = -1;
    m->edge = 0;
    m->uah = 0;
}
int bm_sample(bmodel_t *m, uint32_t ms, int pct, int ma, int on_battery) {
    if (!on_battery || ma >= 0 || pct < 0 || pct > 100) {
        bm_break(m);
        return 0;
    }
    if (m->low >= 0) m->uah += -ma * (double)ms / 3600.0;
    if (m->low < 0) {
        m->low = pct;
        return 0;
    }
    if (pct >= m->low) return 0;               /* a rise by a point is the gauge settling: only a new low counts */
    int learned = 0, drop = m->low - pct;
    double each = m->uah / 1000.0 / drop;
    if (m->edge && each > BM_MAH / 100.0 * 0.3 && each < BM_MAH / 100.0 * 2.5) {   /* else the gauge corrected itself */
        m->s.uah += (uint32_t)m->uah;
        m->s.pct += (uint32_t)drop;
        if (m->s.pct >= KEEP_PCT) {
            m->s.uah /= 2;
            m->s.pct /= 2;
        }
        learned = 1;
    }
    m->low = pct;
    m->edge = 1;
    m->uah = 0;
    return learned;
}
float bm_mah_per_pct(const bmodel_t *m) {
    const float print = BM_MAH / 100.0f;
    float w = m->s.pct < LEARN_PCT ? (float)(LEARN_PCT - m->s.pct) : 0.0f;
    float v = (print * w + m->s.uah / 1000.0f) / (w + (float)m->s.pct);
    return v < print * 0.4f ? print * 0.4f : v > print * 1.3f ? print * 1.3f : v;
}
float bm_left_mah(const bmodel_t *m, int pct) {
    float each = bm_mah_per_pct(m), part = 0.5f;           /* within the point: half, unless its start was seen */
    if (m->edge && pct == m->low) {
        part = 1.0f - (float)(m->uah / 1000.0) / each;
        if (part < 0) part = 0;
    }
    float points = (float)pct + part - (BM_OFF_PCT + 1);
    return points > 0 ? points * each : 0;
}
float bm_pace(const int *ma, int n, float guess) {
    float w = 1.0f, sum = 5.0f * guess, all = 5.0f;
    for (int i = 0; i < n; i++) {
        sum += w * (float)ma[i];
        all += w;
        w *= 0.965936f;                        /* 0.5 ^ (1/20) */
    }
    return sum / all;
}
static float taper(int pct) {
    if (pct <= TAPER_FROM) return TAPER_TOP;
    return TAPER_TOP - (TAPER_TOP - TAPER_END) * (float)(pct - TAPER_FROM) / (float)(100 - TAPER_FROM);
}
int bm_minutes_to(const bmodel_t *m, int pct, int target, int ma) {
    if (pct >= target) return 0;
    if (ma < 20) return -1;
    float each = bm_mah_per_pct(m), mins = 0, scale = (float)ma / taper(pct);
    if (scale < 1.0f) scale = 1.0f;            /* less than the battery would take: the source limits it, up to the taper */
    for (int p = pct; p < target; p++) {
        float i = taper(p) * scale;
        if (i > (float)ma) i = (float)ma;
        mins += each / i * 60.0f;
    }
    return (int)(mins + 0.5f);
}
