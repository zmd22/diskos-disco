/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Charge cycles: when the Disc was on a charger, and if that made it full. A session lasts from the cable in to the cable
 * out, as discfw reads it from the charger chip. One that reached full - the top of the scale, the charger's own "full", or
 * held at the Charging Limit - restarts the "since full charge" totals at the moment it was unplugged. Pure logic, no LVGL. */
#ifndef DISKOS_BATTCYCLE_H
#define DISKOS_BATTCYCLE_H
#include <stdint.h>

/* "USC1". Firmware before 3.4.2 wrote only the first five fields and reads only those, so the record keeps that start and
 * that magic: a file written here still loads its totals after a downgrade, and an old file loads here. */
#define BC_MAGIC1 0x31435355u
#define BC_NONE   0xFFFFFFFFu

typedef struct {
    uint32_t magic, full_at, play_min, scr_min, full_seen;   /* the USC1 layout, kept first */
    uint32_t pwr;        /* in a charger session */
    uint32_t peak;       /* highest level of the session */
    uint32_t peak_at;    /* when it first reached that level */
    uint32_t low;        /* lowest level on battery since the last session (BC_NONE = unknown) */
    uint32_t last_pct;   /* the previous reading (BC_NONE = none yet) */
    uint32_t power_at;   /* last time it was on external power */
    uint32_t rules;      /* BC_RULES the session was found with: with others only the totals are taken over */
    uint32_t play_s, scr_s;   /* seconds beyond play_min and scr_min (0 in older files) */
} bcycle_t;
#define BC_RULES 2       /* 0: none or the 3.4.2-batt1 test build, 2: this */

typedef struct {
    uint32_t now;        /* unix seconds */
    int pct;             /* 0..100 */
    int limit;           /* Charging Limit in percent, 0 = none */
    int powered;         /* on external power */
    int done;            /* the charger is done: full, or held at the limit */
} bc_reading_t;

enum { BC_EV_NONE = 0, BC_EV_START = 1, BC_EV_FULL = 2, BC_EV_END = 4, BC_EV_END_FULL = 8 };

void bc_init(bcycle_t *c);
void bc_load(bcycle_t *c, const void *buf, unsigned len);   /* a short or older record: its totals, no session */
/* BC_EV_* bits; the caller saves on any event. resume = the first reading after a start, last_pct = the level recorded
 * before it (-1 unknown): one well above it means the Disc charged while it was off. */
int  bc_step(bcycle_t *c, const bc_reading_t *r, int resume, int last_pct);
#endif
