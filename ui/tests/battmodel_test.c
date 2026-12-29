/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Time left and time to full (battmodel.c) on a made-up battery with a known capacity, and the sessions with the
 * charger's own word (battcycle.c). */
#include "../battmodel.h"
#include "../battcycle.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>

static bmodel_t m;
static double charge;                          /* mAh in the made-up battery */
static int noise;
static void drain(double cap, int ma, double hours) {
    for (int i = 0; i < hours * 240; i++) {    /* a reading every 15 s */
        int now = ma + (noise ? (i * 37 % 21) - 10 : 0);
        charge -= now / 240.0;
        int pct = (int)(charge / cap * 100);
        if (noise && i % 97 == 5) pct++;       /* the gauge settling */
        bm_sample(&m, 15000, pct, -now, 1);
    }
}
static double truth(double cap, int ma) {      /* minutes until the level reads 3 % */
    return (charge - cap * 0.04) / ma * 60;
}
static int level(double cap) {
    return (int)(charge / cap * 100);
}
static void near(const char *what, double got, double want, double tol) {
    printf("%s %-58s %6.0f min, really %6.0f\n", fabs(got - want) <= want * tol ? "PASS" : "FAIL", what, got, want);
    assert(fabs(got - want) <= want * tol);
}
static double guess(double cap, int ma) {
    return bm_left_mah(&m, level(cap)) / ma * 60;
}

static void sessions(void) {
    bcycle_t c;
    uint32_t t = 1793000000u;
#define AT(p, lim, powered, done) (&(bc_reading_t){ t += 60, p, lim, powered, done })
    bc_init(&c);
    assert(!bc_step(&c, AT(60, 0, 0, 0), 1, 60));
    assert(bc_step(&c, AT(60, 0, 1, 0), 0, -1) == BC_EV_START);
    for (int p = 61; p < 95; p++) assert(!bc_step(&c, AT(p, 0, 1, 0), 0, -1));
    assert(bc_step(&c, AT(95, 0, 1, 0), 0, -1) == BC_EV_FULL);
    assert(!bc_step(&c, AT(100, 0, 1, 1), 0, -1));
    uint32_t last = t;
    assert(bc_step(&c, AT(100, 0, 0, 0), 0, -1) == BC_EV_END_FULL && c.power_at == last);
    puts("PASS a full charge ends the moment the cable is out, still at 100 %");
    bc_init(&c);
    bc_step(&c, AT(96, 0, 0, 0), 1, 96);
    assert(bc_step(&c, AT(96, 0, 1, 0), 0, -1) == BC_EV_START && bc_step(&c, AT(96, 0, 0, 0), 0, -1) == BC_EV_END);
    puts("PASS a cable for a moment at 96 % is not a full charge");
    bc_init(&c);
    bc_step(&c, AT(50, 80, 1, 0), 0, -1);
    assert(bc_step(&c, AT(80, 80, 1, 1), 0, -1) == BC_EV_FULL && bc_step(&c, AT(80, 80, 0, 0), 0, -1) == BC_EV_END_FULL);
    puts("PASS held at the Charging Limit counts as full");
    bc_init(&c);
    bc_step(&c, AT(30, 50, 1, 0), 0, -1);
    assert(bc_step(&c, AT(50, 50, 1, 1), 0, -1) == BC_EV_FULL && bc_step(&c, AT(50, 50, 0, 0), 0, -1) == BC_EV_END_FULL);
    puts("PASS so does a limit of 50 %");
    bc_init(&c);
    bc_step(&c, AT(70, 60, 0, 0), 1, 70);
    assert(bc_step(&c, AT(70, 60, 1, 1), 0, -1) == BC_EV_START && bc_step(&c, AT(70, 60, 0, 0), 0, -1) == BC_EV_END);
    puts("PASS plugged in above the limit is not a full charge");
    bc_init(&c);
    bc_step(&c, AT(40, 0, 0, 0), 1, 40);
    assert(bc_step(&c, AT(99, 0, 0, 0), 1, 40) == BC_EV_END_FULL && !c.pwr && c.power_at == t);
    assert(!bc_step(&c, AT(98, 0, 0, 0), 0, -1));
    puts("PASS charged while switched off: the totals start now");
    bc_init(&c);
    bc_step(&c, AT(40, 0, 0, 0), 1, 40);
    assert(!bc_step(&c, AT(42, 0, 0, 0), 1, 40) && !bc_step(&c, AT(43, 0, 0, 0), 0, -1));
    puts("PASS the gauge settling on battery starts nothing");
}

static void records(void) {
    uint32_t old[5] = { BC_MAGIC1, 1793409044u, 538, 593, 0 };
    bcycle_t l, w, r;
    bc_load(&l, old, sizeof old);
    assert(l.full_at == 1793409044u && l.play_min == 538 && !l.pwr && l.low == BC_NONE);
    bc_init(&w);
    w.full_at = 5;
    w.pwr = 1;
    w.peak = 93;
    bc_load(&r, &w, sizeof w);
    assert(r.pwr == 1 && r.peak == 93 && r.magic == BC_MAGIC1);
    w.rules = 0;
    w.play_min = 77;
    bc_load(&r, &w, sizeof w);
    assert(!r.pwr && r.play_min == 77 && r.rules == BC_RULES);
    puts("PASS totals of older versions carry over, and the full record keeps the old start for a downgrade");
}

int main(void) {
    bm_init(&m);
    charge = 1450 * 0.90;
    drain(1450, 105, 0.02);
    near("new battery, one minute in, playing", guess(1450, 105), truth(1450, 105), 0.03);
    noise = 1;
    bm_init(&m);
    charge = 1100 * 0.95;                      /* a worn one: the printed capacity is wrong for it */
    drain(1100, 105, 0.1);
    printf("     worn battery before anything is learned: %.0f, really %.0f\n", guess(1100, 105), truth(1100, 105));
    drain(1100, 105, 4);
    near("worn battery after 4 hours", guess(1100, 105), truth(1100, 105), 0.05);
    drain(1100, 74, 2);
    near("the same, after 2 hours not playing", guess(1100, 74), truth(1100, 74), 0.05);
    bmodel_t n;
    bm_init(&n);
    assert(bm_load(&n, &m.s, sizeof m.s) && fabsf(bm_mah_per_pct(&n) - 11.0f) < 0.6f);
    assert(!bm_load(&n, &(bm_saved_t){ 1, 2, 3, 0 }, sizeof(bm_saved_t)));
    m.s = (bm_saved_t){ BM_MAGIC, 0, 0, 0 };
    bm_break(&m);
    assert(bm_left_mah(&m, 3) == 0 && bm_left_mah(&m, 0) == 0);

    int ma[60];
    for (int i = 0; i < 60; i++) ma[i] = 100;
    assert(fabsf(bm_pace(ma, 60, 110) - 101) < 1.5f && bm_pace(ma, 0, 110) == 110);
    puts("PASS pace: the last minutes, a stand-in while there are none");

    bm_init(&m);                               /* a review measured 30 min for 25 to 75 %; the rest is this sum by hand */
    near("charging 25 to 75 % at 1.3 A", bm_minutes_to(&m, 25, 75, 1320), 32, 0.1);
    near("charging 0 to 100 % at 1.3 A", bm_minutes_to(&m, 0, 100, 1320), 75, 0.1);
    near("charging 0 to 100 % at a computer, 450 mA", bm_minutes_to(&m, 0, 100, 450), 194, 0.05);
    assert(bm_minutes_to(&m, 80, 80, 500) == 0 && bm_minutes_to(&m, 50, 100, 0) == -1);
    sessions();
    records();
    return 0;
}
