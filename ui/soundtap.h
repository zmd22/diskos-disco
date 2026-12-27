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

/* The music in full, for Sendspin as the output (ss_source.h). While `on`, the Disc's own output plays silence. `on` belongs to
 * the interface (ma.c), all else to the library; the file is made when sending is first turned on, and takes 0.5 to 2 MB. */
#define SENDTAP_FILE "/run/disco.send"
#define SENDTAP_MAGIC 0x444e4553u                   /* "SEND" */
#define SENDTAP_N 262144u                           /* at most; up to 48 kHz a quarter of it is used */
typedef struct {
    volatile uint32_t magic;
    volatile uint32_t on;
    volatile uint32_t head;                         /* frames written so far */
    volatile uint32_t rate;
    volatile uint32_t gen;                          /* counts up when the sound doesn't go on from before: a skip, a seek */
    volatile uint32_t from;                         /* ... and the frame it starts at */
    volatile uint32_t delay;                        /* a frame is played this many frames after it was written */
    volatile uint32_t mask;                         /* frame n is s[n & mask] */
    volatile uint32_t level;                        /* what Disco's volume shows, 1..101 for 0..100; 0 = not known. Not for the library */
    volatile uint32_t speaker;                      /* ... the speakers' own that it should show, 1..101, plus 256 for every time asked; 0 = none */
    uint32_t spare[6];
    int32_t s[SENDTAP_N][2];                        /* 32 bit, before the equalizer */
} sendtap_t;

#define SOUNDTAP_BANDS 16                           /* at most */
void soundtap_look(void);                           /* the levels are wanted: call it at least once a second */
int  soundtap_alive(void);                          /* 1 = sound arrived in the last second */
/* n levels (0..256), low notes first, of what is heard now; 0 = no sound to show */
int  soundtap_levels(int *out, int n);
void soundtap_bands(const int16_t *x, int *out, int n, int rate);   /* ... of SOUNDTAP_FFT samples (tests) */
#define SOUNDTAP_FFT 512
#endif
