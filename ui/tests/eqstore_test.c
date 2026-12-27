/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The equalizer's preset store; see eqstore_test.py. */
#include "../eqstore.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef WITH_DISCFW
#include <disc/eq.h>
#endif

static int g_db = 1, g_fail;                               /* what the player's table answers: -1 = busy */
int mdb_get_peq_readonly(int p, double *m, int *g, int *hz, int *ed, double *q) {
    static const int HZ[10] = { 32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
    for (int i = 0; i < 10; i++) {
        g[i] = p < 11 ? p - i : p == 11 ? 120 - i * 20 : 0;
        hz[i] = HZ[i] + (p == 12 && i == 3);
        q[i] = p == 11 ? 0.71 : 0.7;
    }
    *m = p == 13 ? -3.5 : 0;
    *ed = 1;
    return p == 20 && g_db == 1 ? 0 : g_db;
}
static void check(int ok, const char *what) {
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    g_fail += !ok;
}
static double total(const eqset_t *s, double hz) {
    eqb_t b[EQ_NB];
    double d = 0;
    for (int i = 0, n = eqset_bands(s, b); i < n; i++) d += eqb_db(&b[i], hz);
    return d;
}
static double worst(const eqset_t *a, const eqset_t *b) {
    double w = 0;
    for (double hz = 25; hz < 16000; hz *= 1.05) w = fmax(w, fabs(total(a, hz) - total(b, hz)));
    return w;
}
#ifdef WITH_DISCFW
static void decode(char *s) {
    char *o = s;
    for (; *s; s++, o++) {
        if (*s != '%') {
            *o = *s;
            continue;
        }
        char h[3] = { s[1], s[2], 0 };
        *o = (char)strtol(h, NULL, 16);
        s += 2;
    }
    *o = 0;
}
/* discfw must read the text as the preset it came from, and hear the curve Disco draws */
static double against_discfw(int p) {
    char text[2000];
    eqset_t s;
    struct eq_preset e;
    struct eq_filter f[EQ_MAX_FILTERS];
    if (eqstore_get(p, &s) || eqstore_text(p, text, sizeof text) < 0) return 99;
    if (strlen(text) > 1950) return 98;                    /* the link's line holds 2048 */
    decode(text);
    eq_preset_init(&e);
    if (eq_parse(text, &e) < 0) return 97;
    if (e.auto_preamp == (s.peq && s.has_pre) && s.nb) return 96;
    int n = eq_flatten(&e, true, true, f);
    double w = 0;
    for (double hz = 20; hz < 20000; hz *= 1.03) w = fmax(w, fabs(eq_response_db(f, n, 48000, hz) - total(&s, hz)));
    return w;
}
#endif
int main(int argc, char **argv) {
    const char *step = argc > 1 ? argv[1] : "";
    eqset_t s, t;
    if (!strcmp(step, "busy")) {
        g_db = -1;
        check(eqstore_load() == -1, "a busy library loads nothing");
        check(eqstore_get(11, &s) == -1 && eqstore_put(11, &s) == -1, "and nothing can be read or written then");
        return g_fail != 0;
    }
    if (!strcmp(step, "move")) {
        eqstore_init(1u << 14);
        check(eqstore_load() == 0, "old presets are read");
        check(!eqstore_get(11, &s) && s.used && s.peq && s.nb == 10 && s.b[0].gain == 120 && s.b[9].gain == -60 && s.b[4].q == 71, "one keeps its values, 12 dB too");
        check(!eqstore_get(12, &s) && s.used && s.b[3].hz == 251, "a flat one with a moved band stays");
        check(!eqstore_get(13, &s) && s.used && s.has_pre && s.pre == -35, "so does one with a level");
        check(!eqstore_get(14, &s) && s.used, "and the one marked as in use");
        check(!eqstore_get(15, &s) && !s.used && !eqstore_get(20, &s) && !s.used, "untouched ones are empty");
        check(!eqstore_get(3, &s) && s.used && s.b[0].gain == 3, "built-in presets are there");
        check(eqstore_free_slot() == 15, "the first empty one");
        eqset_flat(&t);
        check(eqstore_put(3, &t) == -1, "built-in presets can't be changed");
        t.simple[0] = 40;
        t.simple[4] = -35;
        t.simple_own = 1;
        check(eqstore_put(15, &t) == 0, "a new preset");
        eqset_to_peq(&t);
        eqset_t back = t;
        check(!eqstore_get(15, &s) && worst(&s, &t) < 1e-9 && t.nb == 5, "Simple to PEQ sounds the same");
        t.b[t.nb++] = (eqb_t){ EQT_LOW_CUT, 1, 30, 0, 71 };
        t.b[t.nb++] = (eqb_t){ EQT_HIGH_CUT, 1, 17000, 0, 50 };
        t.b[t.nb++] = (eqb_t){ EQT_BELL, 0, 500, 80, 1000 };
        t.b[t.nb++] = (eqb_t){ EQT_BELL, 1, 3150, -100, 1000 };
        t.b[t.nb++] = (eqb_t){ EQT_HIGH_SHELF, 1, 20000, 55, 10 };
        t.peq_own = 1;
        check(eqstore_put(16, &t) == 0, "one with every type of band");
        eqset_t r = t;
        r.has_pre = 1;
        check(!eqset_level(&r), "it changes the sound");
        eqset_reset(&r);
        eqset_t none;
        eqset_flat(&none);
        check(eqset_level(&r) && !r.has_pre && worst(&r, &none) < 1e-9, "reset, it changes nothing");
        check(r.nb == t.nb && r.b[5].hz == 30 && !r.b[5].on && r.b[8].hz == 3150 && r.b[8].on && r.b[8].q == 1000, "its bands keep their place");
        check(r.simple[0] == 40 && r.simple[4] == -35, "and Simple its faders");
        r = t;
        eqset_to_simple(&r);
        eqset_reset(&r);
        check(eqset_level(&r) && !r.simple[0] && r.nb == t.nb && r.b[8].gain == -100 && r.b[5].on, "resetting Simple leaves the PEQ alone");
        back.simple_own = 0;
        eqset_to_simple(&back);
        printf("     fitted: %d %d %d %d %d\n", back.simple[0], back.simple[1], back.simple[2], back.simple[3], back.simple[4]);
        check(back.simple[0] == 40 && !back.simple[1] && !back.simple[2] && !back.simple[3] && back.simple[4] == -35, "and back finds the same faders");
        eqset_flat(&s);
        for (int i = 0; i < EQ_NS; i++) s.simple[i] = 100;
        double lo = 99, hi = -99;
        for (double hz = 20; hz < 20000; hz *= 1.05) {
            lo = fmin(lo, total(&s, hz));
            hi = fmax(hi, total(&s, hz));
        }
        printf("     all faders at +10: %.1f to %.1f dB\n", lo, hi);
        check(lo > 8 && hi < 13, "all faders up come out nearly level");
        for (int i = 0; i < EQ_NS; i++) {
            static const double AT[EQ_NS] = { 50, 260, 1000, 3600, 13000 };
            eqset_flat(&s);
            s.simple[i] = 100;
            printf("     fader %d at +10: %.1f %.1f %.1f %.1f %.1f\n", i + 1, total(&s, AT[0]), total(&s, AT[1]), total(&s, AT[2]), total(&s, AT[3]), total(&s, AT[4]));
        }
        eqstore_flush();
        check(!eqstore_take_error(), "saved");
    } else {
        g_db = 1;
        eqstore_init(0);
        check(eqstore_load() == 0, "loaded again");
        check(!eqstore_get(14, &s) && s.used, "from the file, not the old table");
        check(!eqstore_get(15, &s) && !s.peq && s.simple[0] == 40 && s.simple[4] == -35 && s.simple_own, "the new preset is back");
        check(!eqstore_get(16, &s) && s.nb == 10 && s.b[7].on == 0 && s.b[8].gain == -100 && s.b[9].hz == 20000, "with all its bands");
        memset(&s, 0, sizeof s);
        check(eqstore_put(14, &s) == 0 && eqstore_free_slot() == 14, "a cleared one is free again");
    }
#ifdef WITH_DISCFW
    for (int p = 1; p <= 20; p++) {
        char what[60];
        double d = against_discfw(p);
        snprintf(what, sizeof what, "discfw hears preset %d as drawn (%.4f dB)", p, d);
        check(d < 0.001, what);
    }
#endif
    return g_fail != 0;
}
