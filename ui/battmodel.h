/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Time left and time to full from the measured battery current (discfw; FiiO's kernel driver doesn't pass it on).
 * What one percent holds is counted while the battery drains: the charge that left between two level drops. Until
 * enough of that is seen, it is the battery's printed 1450 mAh. Pure logic, no LVGL. */
#ifndef DISKOS_BATTMODEL_H
#define DISKOS_BATTMODEL_H
#include <stdint.h>

#define BM_MAGIC   0x314C4D42u                 /* "BML1" */
#define BM_MAH     1450                        /* printed capacity */
#define BM_OFF_PCT 3                           /* discfw switches the Disc off at this level */

typedef struct {
    uint32_t magic, uah, pct;                  /* saved: the charge that left while the level fell by pct points */
    uint32_t pad;
} bm_saved_t;
typedef struct {
    bm_saved_t s;
    int low;                                   /* lowest level of this unbroken stretch, -1 = none */
    int edge;                                  /* the stretch has seen a level drop: `uah` counts from there */
    double uah;                                /* charge that left since the level reached `low` */
} bmodel_t;

void  bm_init(bmodel_t *m);
int   bm_load(bmodel_t *m, const void *buf, unsigned len);        /* 1 = used */
/* one reading: ms since the previous one, the current (negative = drawn), on battery. 1 = a drop was learned from */
int   bm_sample(bmodel_t *m, uint32_t ms, int pct, int ma, int on_battery);
void  bm_break(bmodel_t *m);                                      /* readings were missed */
float bm_mah_per_pct(const bmodel_t *m);
float bm_left_mah(const bmodel_t *m, int pct);                    /* until the Disc switches itself off */
/* the usual current of the minutes given, newest first: half the weight every 20 minutes; `guess` counts as 5 more */
float bm_pace(const int *ma, int n, float guess);
/* minutes until `target`; ma = the current flowing in now. Above 80 % the battery takes less and less. */
int   bm_minutes_to(const bmodel_t *m, int pct, int target, int ma);
#endif
