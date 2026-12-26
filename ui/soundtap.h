/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The music as a few levels, for a theme that moves to it. A small library in the player's process (discfw/soundtap) leaves a
 * low-rate copy of what it plays in SOUNDTAP_FILE; this side reads it and works out how loud each band is.
 * The library copies only while someone looks: soundtap_look() says so, and it sleeps two seconds after the last one. */
#ifndef SOUNDTAP_H
#define SOUNDTAP_H
#include <stdint.h>

#define SOUNDTAP_LIB "/usr/lib/libdisco-soundtap.so"
#define SOUNDTAP_FILE "/run/disco.tap"
#define SOUNDTAP_MAGIC 0x50415444u                  /* "DTAP": the file has its full size */
#define SOUNDTAP_N 16384                            /* 1.4 s at about 11 kHz, mono, 16 bit */
typedef struct {
    volatile uint32_t magic;
    volatile uint32_t wanted;                       /* counts up while the levels are looked at */
    volatile uint32_t head;                         /* samples written so far */
    volatile uint32_t rate;                         /* samples a second */
    volatile uint32_t delay;                        /* a sample is heard this many samples after it was written */
    uint32_t spare[3];
    int16_t s[SOUNDTAP_N];
} soundtap_t;

#define SOUNDTAP_BANDS 16                           /* at most */
void soundtap_look(void);                           /* the levels are wanted: call it at least once a second */
int  soundtap_alive(void);                          /* 1 = sound arrived in the last second */
/* n levels (0..256), low notes first, of what is heard now; 0 = no sound to show */
int  soundtap_levels(int *out, int n);
void soundtap_bands(const int16_t *x, int *out, int n, int rate);   /* ... of SOUNDTAP_FFT samples (tests) */
#define SOUNDTAP_FFT 512
#endif
