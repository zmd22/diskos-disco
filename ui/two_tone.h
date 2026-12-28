/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Themes of two colours at a time: water is the canvas, air the ink, every other role a shade between them. The pair comes from
 * the cover or from a mix chosen in the theme's settings. A theme sets theme_module_t.two_tone and offers TWO_TONE_SETTING. */
#ifndef TWO_TONE_H
#define TWO_TONE_H
#include "theme.h"
#include <stdint.h>

typedef struct two_tone {
    const char *cfg;                    /* saves the mix: 0 = from the cover */
    int darker;                         /* the cover's pairs get a darker ground, for the cover to stand out */
    uint32_t pal[2][THEME_CLR_COUNT];
    int pair, cover;                    /* the one that shows; the one the cover asks for */
    uint32_t old[THEME_CLR_COUNT], old_air, old_water;      /* before the last change */
} two_tone_t;

#define TWO_TONE_PAIRS 14               /* for covers */
#define TWO_TONE_IDLE 0xFFC2B0          /* the first pair's air: also what shows with no song */
/* The fixed mixes, one line each: name, air, water. Change a colour here and nowhere else; keep the two at 4.5:1 contrast or better.
 * The order is what the settings save, so add new ones at the end. Black and white are one step off, so that two_tone_map can tell
 * them from the fixed black and white, which stay as they are. */
#define TWO_TONE_LIST(X) \
    X("Peach & Blue",      0xFFC2B0, 0x0B3F9E) \
    X("Sky & Red",         0xBFE4FF, 0xA3230F) \
    X("Orange & Plum",     0xFF9F45, 0x43164F) \
    X("Yellow & Black",    0xFFD52E, 0x1C1B18) \
    X("Lime & Violet",     0xD4F25A, 0x4C2390) \
    X("Mint & Magenta",    0xB8F5DC, 0x931650) \
    X("Pink & Forest",     0xFFB3CF, 0x0C4F3B) \
    X("Turquoise & Brown", 0x78E3D5, 0x5A2414) \
    X("Lilac & Petrol",    0xDCC8FF, 0x0A5264) \
    X("Coral & Midnight",  0xFF8370, 0x161A3D) \
    X("White & Black",     0xFEFEFE, 0x010101) \
    X("Black & White",     0x010101, 0xFEFEFE)
#define TWO_TONE_ONE(name, air, water) + 1
#define TWO_TONE_MIXES (0 TWO_TONE_LIST(TWO_TONE_ONE))          /* they are pairs TWO_TONE_PAIRS and up */
extern const char *two_tone_names[1 + TWO_TONE_MIXES];          /* for the setting; settings.c shows each with its colours */

void two_tone_palettes(two_tone_t *t);
void two_tone_pair(const two_tone_t *t, int i, uint32_t *air, uint32_t *water);
int two_tone_cover(two_tone_t *t, uint32_t rgb);                /* the cover's colour; 1 if the pair is another one than now */
uint32_t two_tone_map(const two_tone_t *t, uint32_t rgb);       /* a colour of the previous pair in the current one */
void two_tone_setting(int v);                                   /* for the setting: another mix was chosen */
#define TWO_TONE_SETTING(key, desc) { "Colours", ST_CHOICE, key, 0, 0, 0, two_tone_names, 1 + TWO_TONE_MIXES, NULL, two_tone_setting, 0, desc, NULL }
#endif
