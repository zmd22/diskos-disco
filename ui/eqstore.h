/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The equalizer's presets on discfw: 1..10 are built in, 11..20 are the user's own. Each one is either Simple (five
 * faders) or PEQ (up to ten bands with their own type, frequency, gain and width), and an own preset remembers both.
 * They live in memory and in one text file; nothing here touches LVGL, so the player link may use it too. */
#ifndef DISKOS_EQSTORE_H
#define DISKOS_EQSTORE_H
#include <stddef.h>

#define EQ_NB        10                    /* most PEQ bands in a preset */
#define EQ_NS        5                     /* the faders of Simple */
#define EQ_OWN       11                    /* the first own preset */
#define EQ_LAST_ID   20
#define EQ_GAIN_MAX  100                   /* tenths of a dB */
#define EQ_HZ_MIN    20
#define EQ_HZ_MAX    20000
#define EQ_Q_MIN     10                    /* hundredths */
#define EQ_Q_MAX     1000

enum { EQT_BELL, EQT_LOW_SHELF, EQT_HIGH_SHELF, EQT_LOW_CUT, EQT_HIGH_CUT, EQT_COUNT };

typedef struct {
    short type, on;
    int hz;
    short gain, q;                         /* tenths of a dB, hundredths */
} eqb_t;
typedef struct {
    char used;                             /* an empty own preset is 0 */
    char peq;                              /* the mode it plays in */
    char simple_own, peq_own;              /* set by hand: switching modes then keeps them */
    char has_pre;                          /* a level of its own (old presets), otherwise it is worked out */
    short pre;                             /* tenths of a dB */
    short simple[EQ_NS];                   /* tenths of a dB */
    short nb;
    eqb_t b[EQ_NB];
} eqset_t;

/* Before the first load, from the UI's thread: which old presets count as in use even when they are flat (bit p). */
void eqstore_init(unsigned keep);
int  eqstore_load(void);                   /* reads everything now (blocks); 0 = loaded, -1 = couldn't be read yet */
int  eqstore_ready(void);                  /* never blocks: 1 = loaded; otherwise a load is on its way */
int  eqstore_get(int p, eqset_t *out);     /* 0, or -1 if not loaded or no such preset */
int  eqstore_put(int p, const eqset_t *s); /* own presets only; saved a moment later */
int  eqstore_free_slot(void);              /* an empty own preset, or 0 */
void eqstore_flush(void);                  /* write what is waiting, now */
int  eqstore_take_error(void);             /* 1 once after a save failed */
int  eqstore_text(int p, char *out, size_t n);   /* the preset as discsys wants it (%-encoded); its length, or -1 */

void   eqset_flat(eqset_t *s);             /* a new preset: Simple, all faders in the middle */
int    eqset_level(const eqset_t *s);      /* 1 = the mode in use changes nothing: every gain at 0, no cut switched on */
void   eqset_reset(eqset_t *s);            /* makes it so; PEQ bands keep their place, the other mode keeps its values */
void   eqset_to_peq(eqset_t *s);           /* the mode switch; the sound stays the same */
void   eqset_to_simple(eqset_t *s);        /* the closest five faders, or the ones set by hand */
int    eqset_bands(const eqset_t *s, eqb_t *out);        /* what is played, whichever the mode; returns the count */
int    eqt_has_gain(int type);
double eqb_db(const eqb_t *b, double hz);  /* what one band does at a frequency */
void   eqb_curve(const eqb_t *b, const float *hz, float *db, int n);
#endif
