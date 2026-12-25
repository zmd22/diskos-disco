/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "simple_theme.h"
/* Battery & usage: an open charge gauge around the navigation side.
 * Right: 100% upper-right, counter-clockwise down to 0%; Left mirrors it.
 * The centre shows charge and an estimate; two pills show playback/screen-on totals.
 * All colours/fonts use theme roles. Pill backgrounds sit below the gauge.
 * The recorder runs inside the UI: one sample a minute (battery %, charging, screen on at any point in that
 * minute, playing at any point), kept in RAM for a little over a day (all the screen uses) and saved to
 * /usr/data/usage.bin every 10 minutes
 * (and before an auto power-off). Nothing is recorded while the clock isn't set.
 * On discfw the current is recorded too, and the time left comes from it (battmodel.h); elsewhere from the level.
 * Since the last full charge: two running totals (minutes playing, minutes with the screen on), restarted when the
 * Disc is unplugged after a full charge. What counts as a charger session and a full charge on this hardware is in
 * battcycle.h. A few bytes in /usr/data/usage.bin_charge, saved with the rest. */
#include "screens.h"
#include "zune_dial.h"
#include "config.h"
#include "theme.h"
#include "braun.h"
#include "battcycle.h"
#include "battmodel.h"
#include "discfw.h"
#include <math.h>
#include <stdint.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef USAGE_FILE
#define USAGE_FILE "/usr/data/usage.bin"
#endif
#define US_CAP   1500                       /* 25 h of minutes: the last 24 h + margin (12 KB, not 80 KB, per save) */
#define FL_CHG   1
#define FL_SCR   2
#define FL_PLAY  4
#define FL_PWR   8                         /* on external power during the minute (charging, rising, held by the charger) */

typedef struct {
    uint32_t t;
    uint8_t pct, fl;
    uint16_t mv;
} usmp_t;   /* mv: battery voltage (0 in files before 3.4.2) */
static usmp_t g_s[US_CAP];                 /* ring, oldest at g_head when full */
/* What 5.0.2 added to a minute. Kept behind the samples in the file, where older versions don't look. */
typedef struct {
    int16_t ma;                            /* average current, negative = drawn; 0 = not measured */
    uint8_t play_s, scr_s;                 /* seconds of it */
} uext_t;
#define EXT_MAGIC 0x31585355u              /* "USX1" */
static uext_t g_x[US_CAP];                 /* same places as g_s */
static int g_head, g_n;
static int g_batt = -1, g_chg, g_mv;
static uint32_t g_cur_min;                 /* minute being accumulated */
static uint8_t g_acc;                      /* flags seen during it */
static int g_unsaved;
#define USAGE_CHG_FILE USAGE_FILE "_charge"
static bcycle_t g_cy;                      /* the since-full totals and the charger session (battcycle.h) */
static bmodel_t g_bm;                      /* what a percent holds (battmodel.h), in USAGE_FILE "_model" */
#define USAGE_MODEL_FILE USAGE_FILE "_model"
static discfw_battery_t g_rep;             /* discfw's latest battery reading; g_rep_ok = it is a fresh one */
static int g_rep_ok;
static long g_ma_sum;                      /* the minute being accumulated: current x ms, and the milliseconds */
static uint32_t g_ma_ms, g_play_ms, g_scr_ms;
static uint32_t g_played_at;               /* last time something played (0 = not since the start) */
static uint32_t g_rise_at;                 /* last time the level rose on power (RAM only: "charging" on the screen) */

static usmp_t *at(int i) {
    return &g_s[(g_head + i) % US_CAP];
}   /* i = 0 oldest .. g_n-1 newest */
static uext_t *xat(int i) {
    return &g_x[(g_head + i) % US_CAP];
}
static void push(uint32_t t, int pct, uint8_t fl, int mv, uext_t x) {
    usmp_t s = { t, (uint8_t)pct, fl, (uint16_t)(mv > 0 && mv < 65536 ? mv : 0) };
    if (g_n < US_CAP) {
        g_s[(g_head + g_n) % US_CAP] = s;
        g_x[(g_head + g_n) % US_CAP] = x;
        g_n++;
    }
    else {
        g_s[g_head] = s;
        g_x[g_head] = x;
        g_head = (g_head + 1) % US_CAP;
    }
}
static void save_small(const char *path, const void *rec, size_t len) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int ok = fwrite(rec, len, 1, f) == 1;
    if (fflush(f) != 0) ok = 0;
    fsync(fileno(f));
    if (fclose(f) != 0) ok = 0;
    if (ok) rename(tmp, path);
    else unlink(tmp);
}
void usage_save(void) {
    char tmp[128];
    snprintf(tmp, sizeof tmp, "%s.tmp", USAGE_FILE);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    uint32_t hdr[2] = { 0x31475355u /* "USG1" */, (uint32_t)g_n };
    int ok = fwrite(hdr, sizeof hdr, 1, f) == 1;
    for (int i = 0; ok && i < g_n; i++) ok = fwrite(at(i), sizeof(usmp_t), 1, f) == 1;
    uint32_t xh[2] = { EXT_MAGIC, (uint32_t)g_n };
    if (ok) ok = fwrite(xh, sizeof xh, 1, f) == 1;
    for (int i = 0; ok && i < g_n; i++) ok = fwrite(xat(i), sizeof(uext_t), 1, f) == 1;
    if (fflush(f) != 0) ok = 0;
    fsync(fileno(f));
    if (fclose(f) != 0) ok = 0;
    if (ok) rename(tmp, USAGE_FILE);
    else unlink(tmp);
    g_unsaved = 0;
    save_small(USAGE_CHG_FILE, &g_cy, sizeof g_cy);        /* the since-full-charge totals */
    static uint32_t saved = 0xFFFFFFFFu;                   /* what a percent holds: changes a few times an hour at most */
    if (saved != g_bm.s.uah && (g_bm.s.pct || saved != 0xFFFFFFFFu)) {
        saved = g_bm.s.uah;
        save_small(USAGE_MODEL_FILE, &g_bm.s, sizeof g_bm.s);
    }
}
/* First start after an update from firmware that kept no charge sessions: replay the recorded history (the last
 * 25 h) through the same rules, so a full charge made just before the update still restarts the totals - now if it
 * already ended, or when it ends (a charge still on, or unplugged at the top, carries on as the live session). */
/* The Charging Limit in percent, 0 = none. FiiO's player only knows 80 %. */
static int limit_saved(void) {
    if (!ON_DISCFW) return simple_cfg_get_int("charge_protect", 0) ? 80 : 0;
    int v = simple_cfg_get_int("charge_limit", 100);
    return v < 100 ? v : 0;
}
static int limit_now(void) {                               /* 0 also while it is skipped once */
    return !g_rep_ok ? limit_saved() : g_rep.limit < 100 ? g_rep.limit : 0;
}
static void restart_totals_at(uint32_t from);
static void draw(void);
static void rebuild_sessions(void) {
    int lim = limit_saved();
    uint32_t prev_t = 0;
    int prev_pct = -1;
    for (int i = 0; i < g_n; i++) {
        const usmp_t *s = at(i);
        bc_reading_t r = { s->t, s->pct, (s->fl & FL_CHG) != 0, s->mv, lim };
        int ev = bc_feed(&g_cy, &r, prev_t, prev_pct);
        if ((ev & BC_EV_END_FULL) && g_cy.power_at > g_cy.full_at) restart_totals_at(g_cy.power_at - g_cy.power_at % 60u);
        prev_t = s->t;
        prev_pct = s->pct;
    }
    usage_save();                                          /* the full record from now on: this runs once */
}
static void load(void) {
    bc_init(&g_cy);
    bm_init(&g_bm);
    FILE *c = fopen(USAGE_MODEL_FILE, "rb");
    if (c) {
        bm_saved_t b;
        size_t n = fread(&b, 1, sizeof b, c);
        bm_load(&g_bm, &b, (unsigned)n);
        fclose(c);
    }
    c = fopen(USAGE_CHG_FILE, "rb");
    int kind = 0;
    if (c) {
        unsigned char b[sizeof(bcycle_t)];
        size_t n = fread(b, 1, sizeof b, c);
        kind = bc_load(&g_cy, b, (unsigned)n);
        fclose(c);
    }
    FILE *f = fopen(USAGE_FILE, "rb");
    if (!f) return;
    uint32_t hdr[2];
    if (fread(hdr, sizeof hdr, 1, f) == 1 && hdr[0] == 0x31475355u) {
        uint32_t n = hdr[1] > US_CAP ? US_CAP : hdr[1];
        /* a file with more than we keep: skip to its newest US_CAP samples */
        if (hdr[1] > US_CAP) fseek(f, (long)(hdr[1] - US_CAP) * (long)sizeof(usmp_t), SEEK_CUR);
        n = (uint32_t)fread(g_s, sizeof(usmp_t), n, f);
        uint32_t xh[2], x = 0;
        if (fread(xh, sizeof xh, 1, f) == 1 && xh[0] == EXT_MAGIC && xh[1] == hdr[1]) {
            if (hdr[1] > US_CAP) fseek(f, (long)(hdr[1] - US_CAP) * (long)sizeof(uext_t), SEEK_CUR);
            x = (uint32_t)fread(g_x, sizeof(uext_t), n, f);
        }
        g_head = g_n = 0;
        for (uint32_t i = 0; i < n; i++) {
            usmp_t s = g_s[i];
            /* a minute from an older version: it only says that something played or was on */
            uext_t e = i < x ? g_x[i] : (uext_t){ 0, s.fl & FL_PLAY ? 60 : 0, s.fl & FL_SCR ? 60 : 0 };
            if (s.pct <= 100) push(s.t, s.pct, s.fl, s.mv, e);
        }
    }
    fclose(f);
    if (kind == 2) rebuild_sessions();
}
/* from the 3 s status poll */
void usage_note_battery(int pct, int charging) {
    if (pct >= 0 && pct <= 100) {
        g_batt = pct;
        g_chg = charging;
    }
}
int usage_charging(void) {
    return g_chg;
}   /* the battery is being charged (positive charge current) */
/* Plugged in: any power source other than the battery reports online=1 (USB, a charger: whatever the kernel calls it,
 * so no name is assumed). Catches a full battery on the charger, which draws no charge current. Read at most every
 * 5 s; -1 when the Disc lists no such source (callers then rely on usage_charging()). */
#ifndef POWER_SUPPLY_DIR
#define POWER_SUPPLY_DIR "/sys/class/power_supply"
#endif
static int usb_to_computer(void) {   /* read at most every 5 s */
    static uint32_t at;
    static int have, on;
    if (have && lv_tick_get() - at < 5000u) return on;
    have = 1;
    at = lv_tick_get();
    char v[24] = "";
    FILE *f = fopen("/sys/class/android_usb/android0/state", "r");
    if (f) {
        if (!fgets(v, sizeof v, f)) v[0] = 0;
        fclose(f);
    }
    on = !strncmp(v, "CONFIGURED", 10);
    return on;
}
static int plugged_listed(void);
int usage_plugged_in(void) {
    if (g_rep_ok) return g_rep.powered;
    int r = plugged_listed();
    if (r == 1) return 1;
    /* on a charger right now (battcycle.h), or on a computer's USB */
    if (bc_on_power(&g_cy, (uint32_t)time(NULL), limit_saved()) || usb_to_computer()) return 1;
    return r;
}
static int plugged_listed(void) {
    static uint32_t at;
    static int have, cached = -1;
    uint32_t now = lv_tick_get();
    if (have && now - at < 5000u) return cached;
    have = 1;
    at = now;
    cached = -1;
    DIR *d = opendir(POWER_SUPPLY_DIR);
    if (!d) return cached;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[320], v[32] = "";
        FILE *f;
        snprintf(p, sizeof p, POWER_SUPPLY_DIR "/%s/type", e->d_name);
        if ((f = fopen(p, "r"))) {
            if (!fgets(v, sizeof v, f)) v[0] = 0;
            fclose(f);
        }
        if (!strncmp(v, "Battery", 7)) continue;                    /* the battery itself doesn't count */
        snprintf(p, sizeof p, POWER_SUPPLY_DIR "/%s/online", e->d_name);
        if (!(f = fopen(p, "r"))) continue;
        int on = 0;
        if (fscanf(f, "%d", &on) != 1) on = -1;
        fclose(f);
        if (on < 0) continue;
        if (cached < 0) cached = 0;                                 /* at least one source tells us */
        if (on == 1) {
            cached = 1;
            break;
        }
    }
    closedir(d);
    return cached;
}
/* The status poll that feeds usage_note_battery stops while the screen is off, so on its own the level and the
 * charger state froze there: a charge made with the screen off was never seen (the since-full totals never reset)
 * and screen-off minutes were logged at a stale level. So the recorder reads the gauge itself, once a minute. */
static void report_apply(void) {
    g_batt = g_rep.pct;
    g_chg = !strcmp(g_rep.state, "charging");
    if (g_rep.mv > 0) g_mv = g_rep.mv;
}
static void read_gauge(void) {
#ifndef USAGE_NO_SYSFS
    int pct = -1;
    long cur = 0, uv = 0;
    FILE *f = fopen("/sys/class/power_supply/cw221X-bat/capacity", "r");
    if (f) {
        if (fscanf(f, "%d", &pct) != 1) pct = -1;
        fclose(f);
    }
    f = fopen("/sys/class/power_supply/cw221X-bat/current_now", "r");
    if (f) {
        if (fscanf(f, "%ld", &cur) != 1) cur = 0;
        fclose(f);
    }
    f = fopen("/sys/class/power_supply/cw221X-bat/voltage_now", "r");   /* microvolts */
    if (f) {
        if (fscanf(f, "%ld", &uv) != 1) uv = 0;
        fclose(f);
    }
    if (pct >= 0 && pct <= 100) {
        g_batt = pct;
        g_chg = cur > 0;
    }
    g_mv = uv > 0 ? (int)(uv / 1000) : 0;
#endif
    if (g_rep_ok) report_apply();                          /* the charger chip's word, not a guess from the level */
}
/* A full charge ended (unplugged): the totals start again at the unplug - the last minute with power - counted
 * from the minutes recorded since, because the unplug is only noticed once the level falls. */
static void totals_zero(void) {
    g_cy.play_min = g_cy.scr_min = g_cy.play_s = g_cy.scr_s = 0;
}
static void totals_add(const uext_t *x) {
    uint32_t p = g_cy.play_s + x->play_s, s = g_cy.scr_s + x->scr_s;
    g_cy.play_min += p / 60;
    g_cy.play_s = p % 60;
    g_cy.scr_min += s / 60;
    g_cy.scr_s = s % 60;
}
static void restart_totals_at(uint32_t from) {
    g_cy.full_at = from;
    totals_zero();
    for (int i = 0; i < g_n; i++) if (at(i)->t >= from) totals_add(xat(i));
    if (cfg_get_int("batt_manual", 0)) cfg_set_int("batt_manual", 0);   /* a real full charge again */
}
static void cycle_events(int ev) {
    if (!ev) return;
    if (ev & BC_EV_END_FULL) restart_totals_at(g_cy.power_at - g_cy.power_at % 60u);
    usage_save();                                          /* every change of session is kept at once: a restart of */
}                                                          /* the interface in between must not forget it */
static void cycle_step(uint32_t now, int resume) {
    if (g_batt < 0) return;
    bc_reading_t r = { now, g_batt, g_chg, g_mv, limit_saved() };
    int was = g_cy.last_pct == BC_NONE ? -1 : (int)g_cy.last_pct, ev;
    if (g_rep_ok) {
        r.limit = limit_now();
        ev = bc_step_known(&g_cy, &r, g_rep.powered, !strcmp(g_rep.state, "full") || !strcmp(g_rep.state, "held"),
                           resume, g_n ? at(g_n - 1)->pct : -1);
    } else if (resume) ev = bc_resume(&g_cy, &r, g_n ? at(g_n - 1)->pct : -1, g_n ? (at(g_n - 1)->fl & (FL_CHG | FL_PWR)) != 0 : 0);
    else ev = bc_step(&g_cy, &r);
    if (g_cy.pwr && (g_chg || (was >= 0 && g_batt > was))) g_rise_at = now;
    if (g_cy.pwr && g_cy.power_at == now) g_acc |= FL_PWR;   /* this reading showed external power */
    cycle_events(ev);
}
static int playing_lately(void) {                          /* a pause to look at this screen doesn't count as not playing */
    uint32_t now = (uint32_t)time(NULL);
    return g_played_at && now >= g_played_at && now - g_played_at < 5 * 60;
}
/* A new reading from discfw. 1 = the cable was plugged in or out, or charging started or ended: worth acting on now */
static int report_take(void) {
    static uint32_t seq;
    discfw_battery_t was = g_rep;
    int had = g_rep_ok;
    g_rep_ok = discfw_battery(&g_rep);
    if (!g_rep_ok) {
        if (had) bm_break(&g_bm);
        return 0;
    }
    if (g_rep.seq == seq) return 0;
    seq = g_rep.seq;
    uint32_t ms = had ? g_rep.ms - was.ms : 0;
    if (ms > 60000u) ms = 0;
    if (!had || !ms) bm_break(&g_bm);
    bm_sample(&g_bm, ms, g_rep.pct, g_rep.ma, !g_rep.powered);
    int same = had && was.powered == g_rep.powered;
    if (same && g_rep.ma && ms) {                          /* a minute with a change of cable keeps both sides apart */
        g_ma_sum += (long)g_rep.ma * (long)ms;
        g_ma_ms += ms;
    } else if (!same) {
        g_ma_sum = 0;
        g_ma_ms = 0;
    }
    report_apply();
    int news = !had || strcmp(was.state, g_rep.state) != 0;
    if ((news || was.pct != g_rep.pct) && screen_current() == SCR_USAGE) draw();
    return had && news;
}
static uint8_t secs(uint32_t ms) {
    uint32_t s = (ms + 500) / 1000;
    return (uint8_t)(s > 60 ? 60 : s);
}
/* from every main-loop pass: cheap unless the minute just turned over */
void usage_tick(int screen_on, int playing) {
    static int loaded, resumed;
    static uint32_t tick_at, start_at;
    if (!loaded) {
        loaded = 1;
        load();
        read_gauge();
        tick_at = start_at = lv_tick_get();
    }
    uint32_t dt = lv_tick_elaps(tick_at);
    tick_at = lv_tick_get();
    int news = report_take();
    if (dt > 60000u) dt = 60000u;
    if (playing) g_play_ms += dt;
    if (screen_on) g_scr_ms += dt;
    time_t now = time(NULL);
    if (now < 1600000000) return;                           /* the clock isn't set yet: record nothing */
    if (playing) g_played_at = (uint32_t)now;
    static int was_play;
    int play = playing_lately();
    if (play != was_play && screen_current() == SCR_USAGE) draw();   /* the estimate goes by it */
    was_play = play;
    uint32_t m = (uint32_t)(now / 60);
    if (!g_cur_min) g_cur_min = m;
    if (ON_DISCFW && !resumed && !g_rep_ok && lv_tick_elaps(start_at) < 20000u) return;   /* discfw's first reading is on its way */
    if (m != g_cur_min) read_gauge();                       /* a fresh level for the minute being closed */
    if (!resumed || m != g_cur_min || news) {               /* once a minute, with the fresh reading; the first one */
        cycle_step((uint32_t)now, !resumed);
        resumed = 1;  /* after a start says the Disc was off */
        if (news && screen_current() == SCR_USAGE) draw();   /* a full charge just ended: the totals with it */
    }
    if (m != g_cur_min) {
        uext_t x = { g_ma_ms ? (int16_t)(g_ma_sum / (long)g_ma_ms) : 0, secs(g_play_ms), secs(g_scr_ms) };
        g_ma_sum = 0;
        g_ma_ms = g_play_ms = g_scr_ms = 0;
        totals_add(&x);
        if (g_batt >= 0) push(g_cur_min * 60u, g_batt, g_acc, g_mv, x);
        g_cur_min = m;
        g_acc = 0;
        if (++g_unsaved >= 10) usage_save();
    }
    g_acc |= (g_chg ? FL_CHG : 0) | (screen_on ? FL_SCR : 0) | (playing ? FL_PLAY : 0);
}

/* ================================ the screen ================================
 * One clear page in every theme: the charge on a ring around the rim, the percentage big in the middle, the time
 * left at the recent pace (or "Charging"), and two figures for the last 24 hours: playing and screen on. */
static lv_obj_t *g_ring, *g_pct, *g_chg_ic, *g_sub, *g_play_v, *g_scr_v, *g_cap;
static lv_timer_t *g_tmr;

static void fmt_about(char *b, size_t n, int mins) {
    if (mins >= 120) snprintf(b, n, "%d h", (mins + 30) / 60);
    else snprintf(b, n, "%d min", mins >= 20 ? (mins + 5) / 10 * 10 : mins);
}
static void fmt_dur(char *b, size_t n, int mins) {
    if (mins < 60) snprintf(b, n, "%d min", mins);
    else snprintf(b, n, "%d h %02d m", mins / 60, mins % 60);
}
/* the time left from the drain over the last 3 h of battery-only samples (-1 = not enough data yet, -2 = barely draining).
 * The run stops at a charge, at a gap (the Disc was off: no drain was measured then) and where the level rose (a charge
 * that wasn't seen), so only one unbroken stretch of discharge is measured. */
#define US_GAP_S (5 * 60)
static int left_minutes(void) {
    if (g_n < 2) return -1;
    int last = g_n - 1;
    uint32_t tl = at(last)->t, lim = tl > 3 * 3600 ? tl - 3 * 3600 : 0;
    if (at(last)->fl & (FL_CHG | FL_PWR)) return -1;
    int j = last;
    while (j > 0) {
        const usmp_t *p = at(j - 1), *c = at(j);
        if ((p->fl & (FL_CHG | FL_PWR)) || p->t < lim || c->t < p->t || c->t - p->t > US_GAP_S || p->pct < c->pct) break;
        j--;
    }
    float mins = (tl - at(j)->t) / 60.0f, drop = (float)at(j)->pct - at(last)->pct;
    if (mins < 30) return -1;
    if (drop < 1) return -2;
    int pct = g_batt >= 0 ? g_batt : at(last)->pct;
    return (int)(pct / (drop / mins));
}
/* The current to reckon with when it goes on like now (playing, or not), from the last minutes on battery that were
 * the same; while there are few of them, discfw's measurements stand in: 110 mA playing, 75 mA not. 0 = no current known. */
#define PACE_MIN 60
static float pace(int play) {
    int ma[PACE_MIN], n = 0, any = g_rep_ok && g_rep.ma && !g_rep.powered;
    for (int i = g_n - 1; i >= 0 && n < PACE_MIN; i--) {
        const usmp_t *s = at(i);
        const uext_t *x = xat(i);
        if (x->ma >= 0 || (s->fl & (FL_CHG | FL_PWR))) continue;
        any = 1;
        if ((x->play_s >= 30) == play) ma[n++] = -x->ma;
    }
    return any ? bm_pace(ma, n, play ? 110.0f : 75.0f) : 0.0f;
}
/* minutes left if it goes on like now, or playing all the time; -1 = no current known */
static int measured_minutes(int play, float *ma) {
    float p = pace(play);
    int pct = g_batt >= 0 ? g_batt : g_n ? at(g_n - 1)->pct : -1;
    if (ma) *ma = p;
    if (p < 1.0f || pct < 0) return -1;
    return (int)(bm_left_mah(&g_bm, pct) / p * 60.0f);
}
/* minutes until full while charging, from the rise over the last unbroken charging stretch (-1 = not enough yet).
 * "Full" is the Charging Limit when there is one, else 100%. */
static int full_minutes(int target) {
    if (g_rep_ok && g_rep.ma > 0) return bm_minutes_to(&g_bm, g_rep.pct, target, g_rep.ma);
    if (g_n < 2 || !(at(g_n - 1)->fl & (FL_CHG | FL_PWR))) return -1;
    int last = g_n - 1;
    uint32_t tl = at(last)->t, lim = tl > 2 * 3600 ? tl - 2 * 3600 : 0;
    int j = last;
    while (j > 0) {
        const usmp_t *p = at(j - 1), *c = at(j);
        if (!(p->fl & (FL_CHG | FL_PWR)) || p->t < lim || c->t < p->t || c->t - p->t > US_GAP_S || p->pct > c->pct) break;
        j--;
    }
    float mins = (tl - at(j)->t) / 60.0f, rise = (float)at(last)->pct - at(j)->pct;
    if (mins < 10 || rise < 1) return -1;
    int pct = g_batt >= 0 ? g_batt : at(last)->pct;
    if (pct >= target) return 0;
    return (int)((target - pct) / (rise / mins) + 0.5f);
}
/* "14:30" / "2:30 PM", with the weekday when it isn't today */
static void fmt_clock(char *b, size_t n, time_t t) {
    struct tm tm, now_tm;
    time_t now = time(NULL);
    localtime_r(&t, &tm);
    localtime_r(&now, &now_tm);
    static const char *const WD[7] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    char hm[16];
    if (simple_cfg_get_int("time_24h", 1)) snprintf(hm, sizeof hm, "%02d:%02d", tm.tm_hour, tm.tm_min);
    else snprintf(hm, sizeof hm, "%d:%02d %s", tm.tm_hour % 12 ? tm.tm_hour % 12 : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
    if (tm.tm_yday == now_tm.tm_yday && tm.tm_year == now_tm.tm_year) snprintf(b, n, "%s", hm);
    else snprintf(b, n, "%s %s", WD[tm.tm_wday], hm);
}
/* the glowing tip at the charge level: angle along the ring for pct */
static lv_obj_t *g_tip, *g_sub2;
static int g_left, g_start = 40;
static void place_tip(int pct, lv_color_t c) {
    if (!g_tip) return;
    float deg = g_left ? g_start + 280.0f - 2.8f * pct : g_start + 2.8f * pct, a = deg * 3.14159265f / 180.0f;
    int x = 180 + (int)lroundf(cosf(a) * 169), y = 180 + (int)lroundf(sinf(a) * 169);
    lv_obj_set_pos(g_tip, x - 7, y - 7);
    lv_obj_set_style_bg_color(g_tip, c, 0);
    lv_obj_set_style_shadow_color(g_tip, c, 0);
    if (pct >= 0) lv_obj_remove_flag(g_tip, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_tip, LV_OBJ_FLAG_HIDDEN);
}
static int g_zu;
static void zu_draw(void);
/* What the Disc is doing with power, for the words on the screen (battcycle.h has the evidence behind it). */
enum { PS_BATTERY, PS_CHARGING, PS_CHARGED, PS_HELD, PS_PLUGGED, PS_HOT };
static int power_state(void) {
    if (g_rep_ok) return !g_rep.powered ? PS_BATTERY : !strcmp(g_rep.state, "charging") ? PS_CHARGING : !strcmp(g_rep.state, "full") ? PS_CHARGED :
                         !strcmp(g_rep.state, "held") ? PS_HELD : !strcmp(g_rep.state, "hot") ? PS_HOT : PS_PLUGGED;
    uint32_t now = (uint32_t)time(NULL);
    if (!bc_on_power(&g_cy, now, limit_saved())) return g_chg ? PS_CHARGING : PS_BATTERY;
    int rising = g_chg || (g_rise_at && now - g_rise_at < 10 * 60);
    if (g_cy.full_seen) return limit_saved() ? PS_HELD : PS_CHARGED;
    return rising ? PS_CHARGING : PS_PLUGGED;
}
/* the last 24 hours as 48 half-hour bars: the level at the end of each half hour, green where it was on power,
 * nothing where the Disc was off */
#define GR_N 48
#define GR_H 52
#define GR_P 4                              /* bar pitch: 3 px bar, 1 px gap */
static lv_obj_t *g_graph, *g_bar[GR_N], *g_gr_l, *g_gr_r;
static uint32_t g_bar_key[GR_N];                    /* what each bar shows now: only changed bars are touched */
static void graph_draw(lv_color_t acc) {
    if (!g_graph) return;
    uint32_t now = (uint32_t)time(NULL), from = now - GR_N * 1800u;
    int lvl[GR_N], pwr[GR_N];
    for (int b = 0; b < GR_N; b++) {
        lvl[b] = -1;
        pwr[b] = 0;
    }
    for (int i = 0; i < g_n; i++) {
        const usmp_t *s = at(i);
        if (s->t < from || s->t >= now) continue;
        int b = (int)((s->t - from) / 1800u);
        if (b < 0 || b >= GR_N) continue;
        lvl[b] = s->pct;
        if (s->fl & (FL_CHG | FL_PWR)) pwr[b] = 1;
    }
    if (g_batt >= 0) {
        lvl[GR_N - 1] = g_batt;
        if (power_state() != PS_BATTERY) pwr[GR_N - 1] = 1;
    }
    for (int b = 0; b < GR_N; b++) {
        lv_obj_t *o = g_bar[b];
        int h = lvl[b] < 0 ? 2 : 2 + (GR_H - 2) * lvl[b] / 100;
        lv_color_t c = lvl[b] < 0 ? TC(CONTROL_TRACK) : pwr[b] ? TC(STATUS_SUCCESS) : lvl[b] <= 15 ? TC(STATUS_DANGER) : acc;
        uint32_t key = ((uint32_t)h << 24) | (lv_color_to_u32(c) & 0xFFFFFFu);
        if (g_bar_key[b] == key) continue;
        g_bar_key[b] = key;
        lv_obj_set_height(o, h);
        lv_obj_set_y(o, GR_H - h);
        lv_obj_set_style_bg_color(o, c, 0);
        lv_obj_set_style_bg_opa(o, lvl[b] < 0 ? LV_OPA_60 : b == GR_N - 1 ? LV_OPA_COVER : LV_OPA_70, 0);
    }
}
static void last_day(uint32_t from, uint32_t to, int *play, int *scr) {   /* minutes */
    int p = 0, s = 0;
    for (int i = 0; i < g_n; i++) {
        if (at(i)->t < from || at(i)->t > to) continue;
        p += xat(i)->play_s;
        s += xat(i)->scr_s;
    }
    *play = p / 60;
    *scr = s / 60;
}
/* The charge starts again a few points under the limit; a battery that was fuller when the cable came stays as it is. */
static void held_text(char *b, size_t n, const char *held, int pct, int lim) {
    if (pct > lim) snprintf(b, n, "%s at %d%%", held, pct);
    else snprintf(b, n, pct >= 0 && pct < lim - 1 ? "%s near %d%%" : "%s at %d%%", held, lim);
}
static void draw(void) {
    if (g_zu) {
        zu_draw();
        return;
    }
    if (!g_pct) return;
    int pct = g_batt >= 0 ? g_batt : (g_n ? at(g_n - 1)->pct : -1), ps = power_state();
    int lim = limit_now();
    char b[64], b2[64];
    b2[0] = 0;
    if (pct >= 0) snprintf(b, sizeof b, "%d%%", pct);
    else snprintf(b, sizeof b, "-");
    lv_label_set_text(g_pct, b);
    lv_arc_set_value(g_ring, pct >= 0 ? pct : 0);
    int on_power = ps != PS_BATTERY;
    lv_color_t acc = th_braun() ? TC(ACCENT_PRIMARY) : ui_current_accent();
    lv_color_t c = on_power ? (th_braun() ? acc : TC(STATUS_SUCCESS)) : (pct >= 0 && pct <= 15) ? TC(STATUS_DANGER) : th_braun() ? TC(TEXT_PRIMARY) : acc;
    lv_obj_set_style_arc_color(g_ring, c, LV_PART_INDICATOR);
    if (on_power) lv_obj_remove_flag(g_chg_ic, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_chg_ic, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(g_chg_ic, c, 0);
    char t[24], d[24];
    if (ps == PS_CHARGING) {
        int target = lim ? lim : 100, m = full_minutes(target);
        if (m < 0) {
            snprintf(b, sizeof b, "Charging");
            snprintf(b2, sizeof b2, "Estimating time to full...");
        }
        else {
            fmt_clock(t, sizeof t, time(NULL) + (time_t)m * 60);
            fmt_dur(d, sizeof d, m < 1 ? 1 : m);
            if (lim) snprintf(b, sizeof b, "%d%% at %s", lim, t);
            else snprintf(b, sizeof b, "Full at %s", t);
            snprintf(b2, sizeof b2, "Charging, %s to go", d);
        }
    } else if (ps == PS_CHARGED) {
        snprintf(b, sizeof b, "Charged");
        snprintf(b2, sizeof b2, !g_rep_ok && g_rise_at && time(NULL) - g_rise_at < 600 ? "Topping up" : "On the charger");
    } else if (ps == PS_HELD) {
        held_text(b, sizeof b, "Held", pct, lim);
        snprintf(b2, sizeof b2, "Charging Limit is %d%%", lim);
    }
    else if (ps == PS_HOT) {
        snprintf(b, sizeof b, "Too warm to charge");
        snprintf(b2, sizeof b2, "Goes on when it has cooled");
    }
    else if (ps == PS_PLUGGED) {
        snprintf(b, sizeof b, "Plugged in");
        snprintf(b2, sizeof b2, "Not charging right now");
    }
    else {
        float ma;
        int play = playing_lately(), mm = measured_minutes(play, &ma), m = mm >= 0 ? mm : left_minutes();
        if (mm >= 0 && mm < 5) {
            snprintf(b, sizeof b, "Nearly empty");
            snprintf(b2, sizeof b2, "Switches off soon");
        }
        else if (m == -1) {
            snprintf(b, sizeof b, "Estimating...");
            snprintf(b2, sizeof b2, "After 30 min on battery");
        }
        else if (m == -2) {
            snprintf(b, sizeof b, "Barely draining");
            snprintf(b2, sizeof b2, "Very little in use lately");
        }
        else if (m >= 48 * 60) {
            snprintf(b, sizeof b, "About %d days left", (m / 60 + 12) / 24);
            if (mm >= 0) {
                fmt_about(d, sizeof d, measured_minutes(1, NULL));
                snprintf(b2, sizeof b2, "Or about %s of music", d);
            } else snprintf(b2, sizeof b2, "At your recent pace");
        }
        else {
            time_t end = time(NULL) + (time_t)m * 60;
            if (mm >= 0) end = (end + 300) / 600 * 600;     /* no more exact than it can be */
            fmt_clock(t, sizeof t, end);
            snprintf(b, sizeof b, "Lasts until %s", t);
            if (mm >= 0) {
                fmt_about(d, sizeof d, play ? m : measured_minutes(1, NULL));
                if (play) snprintf(b2, sizeof b2, "About %s at %d mA", d, (int)(ma + 0.5f));
                else snprintf(b2, sizeof b2, "Or about %s of music", d);
            }
            else if (m >= 120) snprintf(b2, sizeof b2, "About %d h at this pace", (m + 30) / 60);
            else {
                fmt_dur(d, sizeof d, m);
                snprintf(b2, sizeof b2, "About %s at this pace", d);
            }
        }
    }
    lv_label_set_text(g_sub, b);
    lv_label_set_text(g_sub2, b2);
    place_tip(pct, c);
    graph_draw(acc);
    time_t nowt = time(NULL);
    if (nowt < 1600000000) {
        lv_label_set_text(g_cap, "Set the clock to see totals");
        lv_label_set_text(g_play_v, "-");
        lv_label_set_text(g_scr_v, "-");
        return;
    }
    if (g_cy.full_at && g_cy.full_at <= (uint32_t)nowt) {         /* since the last full charge, at its clock time */
        fmt_clock(t, sizeof t, (time_t)g_cy.full_at);
        snprintf(b, sizeof b, "%s %s", cfg_get_int("batt_manual", 0) ? "Since reset," : "Since full charge,", t);
        lv_label_set_text(g_cap, b);
        fmt_dur(b, sizeof b, (int)g_cy.play_min);
        lv_label_set_text(g_play_v, b);
        fmt_dur(b, sizeof b, (int)g_cy.scr_min);
        lv_label_set_text(g_scr_v, b);
        return;
    }
    lv_label_set_text(g_cap, "Last 24 hours");                   /* no full charge seen yet */
    uint32_t to = (uint32_t)nowt, from = to > 86400 ? to - 86400 : 0;
    int scr = 0, play = 0;
    last_day(from, to, &play, &scr);
    fmt_dur(b, sizeof b, play);
    lv_label_set_text(g_play_v, b);
    fmt_dur(b, sizeof b, scr);
    lv_label_set_text(g_scr_v, b);
}
/* Hold the caption under the hairline: restart the totals from now (for when the full charge wasn't noticed) */
static void cap_hold_cb(lv_event_t *e) {
    (void)e;
    time_t now = time(NULL);
    if (now < 1600000000) {
        ui_toast("Set the clock first");
        return;
    }
    g_cy.full_at = (uint32_t)now;
    totals_zero();                      /* the charger session itself is untouched */
    usage_save();
    cfg_set_int("batt_manual", 1);
    ui_toast("Battery totals restarted");
    draw();
}
static void us_tick_cb(lv_timer_t *t) {
    (void)t;
    if (screen_current() == SCR_USAGE) draw();
}
LV_FONT_DECLARE(font_zune_regular_17) LV_FONT_DECLARE(font_zune_regular_16) LV_FONT_DECLARE(font_zune_light_96) LV_FONT_DECLARE(font_zune_regular_14) LV_FONT_DECLARE(font_zune_regular_12)
LV_FONT_DECLARE(font_zune_regular_13) LV_FONT_DECLARE(font_zune_semibold_11)
static lv_obj_t *g_zu_cap, *g_zu_l1, *g_zu_l2, *g_zu_l3, *g_zu_lim, *g_zu_tick;
static void zdur(char *b, size_t n, int m) {
    if (m < 60) snprintf(b, n, "%dm", m);
    else if (m % 60 == 0 || m >= 600) snprintf(b, n, "%dh", (m + 30) / 60);
    else snprintf(b, n, "%dh %dm", m / 60, m % 60);
}
static lv_obj_t *zu_lab(lv_obj_t *root, const lv_font_t *f, lv_color_t c, int y) {
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, "");
    lv_obj_set_width(l, 260);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, zune_font(f), 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
static void zu_limit(int lim) {
    float a = (270.0f + 3.6f * lim) * 3.14159265f / 180.0f;
    lv_obj_set_pos(g_zu_tick, 180 + (int)lroundf(cosf(a) * 170.5f) - 4, 180 + (int)lroundf(sinf(a) * 170.5f) - 4);
    lv_label_set_text_fmt(g_zu_lim, "charge limit %d%%", lim);
}
static void zu_draw(void) {
    int pct = g_batt >= 0 ? g_batt : (g_n ? at(g_n - 1)->pct : -1);
    int lim = limit_now();
    char b[80], d[24];
    if (pct >= 0) snprintf(b, sizeof b, "%d%%", pct);
    else snprintf(b, sizeof b, "-");
    lv_label_set_text(g_pct, b);
    lv_arc_set_value(g_ring, pct >= 0 ? pct : 0);
    lv_color_t c = (power_state() == PS_BATTERY && pct >= 0 && pct <= 15) ? TC(STATUS_DANGER) : th_braun() ? TC(TEXT_PRIMARY) : TC(ACCENT_PRIMARY);
    lv_obj_set_style_arc_color(g_ring, c, LV_PART_INDICATOR);
    if (lim) {
        zu_limit(lim);
        lv_obj_remove_flag(g_zu_tick, LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(g_zu_tick, LV_OBJ_FLAG_HIDDEN);
    int ps = power_state();
    if (ps != PS_BATTERY) {
        lv_obj_add_flag(g_zu_cap, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_chg_ic, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_zu_l2, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_zu_l3, LV_OBJ_FLAG_HIDDEN);
        if (lim) lv_obj_remove_flag(g_zu_lim, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_zu_lim, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(g_pct, LV_ALIGN_TOP_MID, 0, 96);
        int target = lim ? lim : 100, m = full_minutes(target);
        if (ps == PS_HELD) held_text(b, sizeof b, "plugged in · held", pct, lim);
        else if (ps == PS_HOT) snprintf(b, sizeof b, "too warm to charge");
        else if (ps == PS_CHARGED) snprintf(b, sizeof b, !g_rep_ok && g_rise_at && time(NULL) - g_rise_at < 600 ? "charged · topping up" : "plugged in · charged");
        else if (ps == PS_PLUGGED) snprintf(b, sizeof b, "plugged in · not charging");
        else if (m < 0) snprintf(b, sizeof b, "charging · estimating");
        else {
            zdur(d, sizeof d, m < 1 ? 1 : m);
            if (lim) snprintf(b, sizeof b, "charging · %d%% in %s", lim, d);
            else snprintf(b, sizeof b, "charging · full in %s", d);
        }
        lv_label_set_text(g_zu_l1, b);
        lv_obj_align(g_zu_l1, LV_ALIGN_TOP_MID, 0, 204);
        return;
    }
    lv_obj_remove_flag(g_zu_cap, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_chg_ic, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_zu_l2, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(g_zu_l3, LV_OBJ_FLAG_HIDDEN);
    if (lim) lv_obj_remove_flag(g_zu_lim, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_zu_lim, LV_OBJ_FLAG_HIDDEN);
    lv_obj_align(g_pct, LV_ALIGN_TOP_MID, 0, 88);
    int m = measured_minutes(1, NULL), known = m >= 0;     /* the line says playback, so reckon with playing */
    if (!known) m = left_minutes();
    if (known && m < 5) snprintf(b, sizeof b, "nearly empty");
    else if (m == -1) snprintf(b, sizeof b, "estimating time left...");
    else if (m == -2) snprintf(b, sizeof b, "barely draining lately");
    else if (m >= 48 * 60) snprintf(b, sizeof b, "about %d days left", (m / 60 + 12) / 24);
    else {
        zdur(d, sizeof d, m >= 120 ? (m + 30) / 60 * 60 : m);
        snprintf(b, sizeof b, "about %s playback left", d);
    }
    lv_label_set_text(g_zu_l1, b);
    lv_obj_align(g_zu_l1, LV_ALIGN_TOP_MID, 0, 184);
    time_t nowt = time(NULL);
    int play = -1, scr = -1;
    if (nowt < 1600000000) {
        lv_label_set_text(g_zu_l2, "set the clock to see totals");
        lv_label_set_text(g_zu_l3, "");
        return;
    }
    if (g_cy.full_at && g_cy.full_at <= (uint32_t)nowt) {
        lv_label_set_text(g_zu_l2, cfg_get_int("batt_manual", 0) ? "since reset" : "since full charge");
        play = (int)g_cy.play_min;
        scr = (int)g_cy.scr_min;
    } else {
        lv_label_set_text(g_zu_l2, "last 24 hours");
        uint32_t to = (uint32_t)nowt, from = to > 86400 ? to - 86400 : 0;
        play = scr = 0;
        last_day(from, to, &play, &scr);
    }
    char p[24], s2[24];
    zdur(p, sizeof p, play);
    zdur(s2, sizeof s2, scr);
    snprintf(b, sizeof b, "play %s · screen %s", p, s2);
    lv_label_set_text(g_zu_l3, b);
}
static void zu_cap_hold_cb(lv_event_t *e);
static void zusage_create(lv_obj_t *root) {
    g_zu = 1;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    g_ring = lv_arc_create(root);
    lv_obj_remove_style(g_ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(g_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_ring, 344, 344);
    lv_obj_center(g_ring);
    lv_arc_set_rotation(g_ring, 270);
    lv_arc_set_bg_angles(g_ring, 0, 360);
    lv_arc_set_range(g_ring, 0, 100);
    lv_obj_set_style_arc_width(g_ring, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_ring, 6, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_ring, false, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(g_ring, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_ring, TC(CONTROL_TRACK), LV_PART_MAIN);
    /* the Charging Limit mark on the ring (zu_limit puts it in place) */
    g_zu_tick = lv_obj_create(root);
    lv_obj_remove_style_all(g_zu_tick);
    lv_obj_set_size(g_zu_tick, 8, 8);
    lv_obj_set_style_radius(g_zu_tick, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(g_zu_tick, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(g_zu_tick, TC(TEXT_PRIMARY), 0);
    lv_obj_clear_flag(g_zu_tick, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    g_zu_cap = zu_lab(root, &font_zune_regular_16, TC(TEXT_MUTED), 70);
    lv_label_set_text(g_zu_cap, "BATTERY");
    lv_obj_set_style_text_letter_space(g_zu_cap, 2, 0);
    g_chg_ic = lv_label_create(root);
    lv_label_set_text(g_chg_ic, LV_SYMBOL_CHARGE);
    lv_obj_set_style_text_font(g_chg_ic, TF(UI_20), 0);
    lv_obj_set_style_text_color(g_chg_ic, TC(ACCENT_PRIMARY), 0);
    lv_obj_align(g_chg_ic, LV_ALIGN_TOP_MID, 0, 64);
    g_pct = lv_label_create(root);
    lv_obj_set_style_text_font(g_pct, zune_font(&font_zune_light_96), 0);
    lv_obj_set_style_text_color(g_pct, TC(TEXT_PRIMARY), 0);
    g_zu_l1 = zu_lab(root, &font_zune_regular_17, TC(TEXT_SECONDARY), 184);
    g_zu_l2 = zu_lab(root, &font_zune_regular_16, TC(TEXT_MUTED), 218);
    lv_obj_add_flag(g_zu_l2, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(g_zu_l2, 12);   /* hold: restart the totals */
    lv_obj_add_event_cb(g_zu_l2, zu_cap_hold_cb, LV_EVENT_LONG_PRESSED, NULL);
    g_zu_l3 = zu_lab(root, &font_zune_regular_16, TC(TEXT_PRIMARY), 244);
    g_zu_lim = zu_lab(root, &font_zune_regular_16, TC(TEXT_MUTED), 276);
    /* keep the stock statics non-NULL so shared code paths stay safe */
    g_sub = g_sub2 = g_zu_l1;
    g_cap = g_zu_l2;
    g_play_v = g_scr_v = g_zu_l3;
    if (!g_tmr) g_tmr = lv_timer_create(us_tick_cb, 30000, NULL);
    draw();
}
static void zu_cap_hold_cb(lv_event_t *e) {
    cap_hold_cb(e);
}

static lv_obj_t *centre_label(lv_obj_t *root, const lv_font_t *f, lv_color_t col, int w, int dx, int y) {
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, "");
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, dx, y);
    return l;
}
void usage_create(lv_obj_t *root) {
    if (th_zune()) {
        zusage_create(root);
        return;
    }
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    if (th_braun()) br_face(root);
    int centered = th_simple() || th_null();
    int left = centered ? 0 : disco_mirror(), dx = centered ? 0 : (left ? 30 : -30);
    g_start = centered ? 130 : (left ? 220 : 40);
    g_ring = lv_arc_create(root);
    lv_obj_remove_style(g_ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(g_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_ring, 344, 344);
    lv_obj_center(g_ring);
    lv_arc_set_rotation(g_ring, g_start);
    lv_arc_set_bg_angles(g_ring, 0, 280);
    lv_arc_set_mode(g_ring, left ? LV_ARC_MODE_REVERSE : LV_ARC_MODE_NORMAL);
    lv_arc_set_range(g_ring, 0, 100);
    lv_obj_set_style_arc_width(g_ring, 6, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_ring, 6, LV_PART_INDICATOR);
    g_left = left;
    lv_obj_set_style_arc_rounded(g_ring, true, LV_PART_MAIN);
    lv_obj_set_style_arc_rounded(g_ring, true, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_ring, TC(CONTROL_TRACK), LV_PART_MAIN);
    /* the level, big; the bolt beside it on power */
    g_pct = lv_label_create(root);
    lv_obj_set_style_text_font(g_pct, TF(UI_46), 0);
    lv_obj_set_style_text_color(g_pct, TC(TEXT_PRIMARY), 0);
    lv_obj_align(g_pct, LV_ALIGN_TOP_MID, dx, 46);
    g_chg_ic = lv_label_create(root);
    lv_label_set_text(g_chg_ic, LV_SYMBOL_CHARGE);
    lv_obj_set_style_text_font(g_chg_ic, TF(UI_20), 0);
    lv_obj_align(g_chg_ic, LV_ALIGN_TOP_MID, dx+(left ? -80 : 80), 62);
    /* one status line in clock time, one line of detail */
    g_sub = centre_label(root, TF(UI_20), TC(TEXT_PRIMARY), 236, dx, 108);
    g_sub2 = centre_label(root, th_simple() ? TF(UI_16) : TF(UI_14), TC(TEXT_SECONDARY), 236, dx, 134);
    /* the last 24 hours */
    g_graph = lv_obj_create(root);
    lv_obj_remove_style_all(g_graph);
    lv_obj_set_size(g_graph, GR_N*GR_P-1, GR_H);
    lv_obj_align(g_graph, LV_ALIGN_TOP_MID, dx, 164);
    lv_obj_clear_flag(g_graph, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    for (int b = 0; b < GR_N; b++) {
        lv_obj_t *o = g_bar[b] = lv_obj_create(g_graph);
        lv_obj_remove_style_all(o);
        g_bar_key[b] = 0;
        lv_obj_set_size(o, 3, 2);
        lv_obj_set_pos(o, b*GR_P, GR_H-2);
        lv_obj_set_style_radius(o, 1, 0);
        lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    }
    g_gr_l = centre_label(root, th_simple() ? TF(UI_14) : TF(UI_12), TC(TEXT_MUTED), 70, dx-GR_N*GR_P/2+35, 220);
    lv_label_set_text(g_gr_l, "24 h ago");
    lv_obj_set_style_text_align(g_gr_l, LV_TEXT_ALIGN_LEFT, 0);
    g_gr_r = centre_label(root, th_simple() ? TF(UI_14) : TF(UI_12), TC(TEXT_MUTED), 60, dx+GR_N*GR_P/2-30, 220);
    lv_label_set_text(g_gr_r, "now");
    lv_obj_set_style_text_align(g_gr_r, LV_TEXT_ALIGN_RIGHT, 0);
    /* the totals: since the last full charge (hold the caption to restart them) */
    /* the lower block sits below the side bubble, where the ring is narrow: keep it near the centre */
    int ldx = dx/3;
    g_cap = centre_label(root, th_simple() ? TF(UI_16) : TF(UI_14), TC(TEXT_MUTED), 262, ldx, th_simple() ? 240 : 244);
    lv_obj_add_flag(g_cap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(g_cap, 14);
    lv_obj_add_event_cb(g_cap, cap_hold_cb, LV_EVENT_LONG_PRESSED, NULL);
    g_play_v = centre_label(root, TF(UI_20), TC(TEXT_PRIMARY), 110, ldx-56, 264);
    g_scr_v = centre_label(root, TF(UI_20), TC(TEXT_PRIMARY), 110, ldx+56, 264);
    lv_label_set_text(centre_label(root, th_simple() ? TF(UI_16) : TF(UI_14), TC(TEXT_SECONDARY), 110, ldx-56, 290), "playing");
    lv_label_set_text(centre_label(root, th_simple() ? TF(UI_16) : TF(UI_14), TC(TEXT_SECONDARY), 110, ldx+56, 290), "screen on");
    g_tip = lv_obj_create(root);
    lv_obj_remove_style_all(g_tip);
    lv_obj_set_size(g_tip, 14, 14);   /* the glowing tip at the level */
    lv_obj_set_style_radius(g_tip, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(g_tip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(g_tip, 3, 0);
    lv_obj_set_style_border_color(g_tip, TC(CANVAS), 0);
    lv_obj_set_style_shadow_width(g_tip, 16, 0);
    lv_obj_set_style_shadow_opa(g_tip, LV_OPA_70, 0);
    lv_obj_clear_flag(g_tip, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    if (!g_tmr) g_tmr = lv_timer_create(us_tick_cb, 30000, NULL);
    draw();
}
void usage_refresh(void) {
    draw();
}
/* host renders only: a made-up day (never called on the Disc). USAGE_STATE: battery (default), charging, charged,
 * held, plugged. A charge to full 17 h ago, a night switched off, a day of listening. */
void usage_demo(int charging) {
    uint32_t now = (uint32_t)time(NULL);
    now -= now % 60;
    const char *st = getenv("USAGE_STATE");
    if (!st) st = charging ? "charging" : "battery";
    int chg_now = !strcmp(st, "charging");
    g_n = 0;
    g_head = 0;
    for (int m = 24 * 60; m > 0; m--) {
        uint32_t t = now - (uint32_t)m * 60u;
        int pct;
        uint8_t fl = 0;
        if (m > 18 * 60) pct = 58 - (24 * 60 - m) / 20;                         /* evening on battery */
        else if (m > 17 * 60) {
            pct = 40 + (18 * 60 - m);
            if (pct > 100) pct = 100;
            fl = FL_CHG | FL_PWR;
        }   /* charged */
        else if (m > 13 * 60) pct = 100 - (17 * 60 - m) / 16;                   /* late evening */
        else if (m > 7 * 60) continue;                                          /* switched off overnight */
        else pct = 85 - (7 * 60 - m) / 17;                                     /* the day */
        if (chg_now && m <= 45) {
            pct = 52 + (45 - m) / 3;
            fl = FL_CHG | FL_PWR;
        }
        if (m % 90 < 50 && !(fl & FL_CHG)) fl |= FL_PLAY;
        if (m % 120 < 12) fl |= FL_SCR;
        push(t, pct, fl, 0, (uext_t){ fl & FL_CHG ? 0 : fl & FL_PLAY ? -105 : -75, fl & FL_PLAY ? 60 : 0, fl & FL_SCR ? 20 : 0 });
    }
    bc_init(&g_cy);
    g_rise_at = 0;
    g_batt = chg_now ? 67 : 61;
    g_chg = chg_now;
    if (chg_now) {
        g_cy.pwr = 1;
        g_rise_at = now;
    }
    if (!strcmp(st, "charged")) {
        g_batt = 100;
        g_cy.pwr = 1;
        g_cy.full_seen = 1;
    }
    if (!strcmp(st, "held")) {
        g_batt = 80;
        g_cy.pwr = 1;
        g_cy.full_seen = 1;
        simple_cfg_set_int(ON_DISCFW ? "charge_limit" : "charge_protect", ON_DISCFW ? 80 : 1);
    }
    if (!strcmp(st, "plugged")) {
        g_batt = 74;
        g_cy.pwr = 1;
    }
    if (g_cy.pwr) g_cy.power_at = (uint32_t)now;
    g_cy.full_at = now - 17u * 3600u;
    g_cy.play_min = 412;
    g_cy.scr_min = 75;
    if (getenv("USAGE_NOCYCLE")) g_cy.full_at = 0;
    draw();
}
