/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* A theme that lives in a folder of its own (ui/themes/NAME/): this table is everything the rest of Disco knows about it. The
 * build finds the folders by itself (Makefile, THEMES), and without one Disco builds and runs just the same. No code outside the
 * folder may name the theme or call into it: it asks theme_module() for what it needs. docs/THEME_MODULES.md. */
#ifndef THEME_MODULE_H
#define THEME_MODULE_H
#include "theme.h"
#include "own_theme.h"
#include "settings.h"

typedef enum { THEME_EQ_PLAIN, THEME_EQ_EYES, THEME_EQ_WATER } theme_eq_t;      /* what the equalizer's curve is drawn with (eqcurve.c) */

typedef struct theme_module {
    /* who it is */
    int id;                                     /* what theme_preset saves: never changed, never given to another theme (theme.h) */
    int place;                                  /* where Settings > Theme lists it, the smallest first */
    int base;                                   /* THEME_PRESET_DUNKEL: a screen the theme doesn't draw is Dunkel's */
    theme_def_t def;                            /* name, fonts, component kit */
    const char *cfg, *cfg_app;                  /* its saved settings begin with these; also on the reset list (system.c) */

    /* colours */
    uint32_t (*pal)[THEME_CLR_COUNT];           /* dark, light; palettes() fills them once at the start */
    void (*palettes)(void);
    int (*cover_colour)(uint32_t rgb);          /* the cover's colour is another one: 1 if that changed something */
    struct two_tone *two_tone;                  /* the whole screen is two colours and the shades between them (two_tone.h), NULL = it isn't */
    int fixed_accent;                           /* the accent stays the palette's, whatever the cover is */
    uint32_t grey_accent;                       /* the accent for a cover without colour, 0 = the cover's own grey */
    int repaints;                               /* what follows the cover is drawn by the theme itself: nothing to recolour for it */
    theme_color_role_t dot;                     /* the second dot in Settings > Theme; 0 = SURFACE_RAISED */

    /* screens */
    const own_theme_t *own;                     /* Music, Quick Settings, volume, standby */
    void (*ground)(lv_obj_t *root);             /* paints a screen's background, NULL = the plain CANVAS */
    lv_obj_t *(*veil)(lv_obj_t *p, int y, int h, int down);     /* that background again over rows y..y+h-1, clear at its lower (down) or upper edge */
    int scrim;                                  /* how dark it gets behind a popup, 0 = 235 of 255 */
    struct {                                    /* the menu that comes up from the bottom; all 0 = Dunkel's */
        int top, head;                          /* where the sheet begins on the glass, where the rows begin on the sheet */
        int plain;                              /* no line with the time above the rows */
        int song_on_accent;                     /* the playing song's row is filled with the accent */
        lv_obj_t *(*row)(lv_obj_t *list, int k, const char *glyph, const lv_font_t *face, const char *name, const char *sub);   /* its own rows ... */
        lv_obj_t *(*beside)(lv_obj_t *list, int y);     /* ... or Dunkel's, with a picture under the glyph of the row at y */
        void (*done)(lv_obj_t *list, int rows); /* ... and what follows the last one; needs veil */
    } menu;
    int plain_sheets;                           /* sheets come up as in Dunkel, though it draws screens of its own */
    int overlay_last;                           /* its overlay on a sheet has to stay the last child, above what is added later */
    int outlined_switch;                        /* the track of a two-way switch is an outline */
    int no_grabber;                             /* sheets show in another way that they can be pulled */
    int rows_on_rim;                            /* rows and position mark of every list follow the glass; long names end in "..." instead of running */
    int round_covers;                           /* covers in lists are discs */
    int pill_keys;                              /* the two buttons above a list are round and raised */
    int song_row_opa;                           /* Next up: the playing song's row, 0 = full */
    int qs_places;                              /* how many Quick Settings there are, 0 = 8; the first set then leaves out Search and Shuffle */
    int qs_one_free;                            /* of those four, Wi-Fi, Bluetooth and Settings are fixed and one is chosen */
    const char *qs_cfg;                         /* its own choice of them, NULL = shared with Disco */
    int search_text_w, search_glass_y;          /* Search before the first letter: 0 = 220 wide, glass at 196 */
    int thumb_accent;                           /* a list's position mark has the accent's colour */
    int title_low, page_top;                    /* Listening stats: the lowest a title ends, the first free row (0 = as in Dunkel) */
    theme_eq_t eq;
    const lv_font_t *saver_clock;               /* the shared screensaver styles' time */
    const lv_font_t *const *names;              /* faces for names from tags at 28, 24, 22, 20, 18, 16 and 14 px */
    const uint8_t *names_room;                  /* that many more pixels a line for them: the marks on top of Japanese letters */

    /* settings and words */
    const setting_t *settings;                  /* its own rows, on its own page in this order */
    int nsettings;
    const char *const *hides;                   /* shared rows that do nothing here, by key, NULL at the end */
    const char *(*hint)(int id);                /* a first-use tip in the theme's own words, NULL = the shared one */
    int play_hint_first;                        /* how to pause can't be seen: that tip comes before every other */
    const char *no_light, *no_light_long;       /* why Light / dark does nothing here: in a toast, on its page */
    const char *howto_menu;                     /* Help > How to, the page about getting around */
} theme_module_t;

const theme_module_t *theme_module(void);       /* the running theme's, NULL when it has no folder yet */
const theme_module_t *themed(void);                 /* the same, but never NULL: every field of a theme without a folder is empty */
const theme_module_t *theme_module_id(int id);  /* any theme's */
extern const theme_module_t *const theme_modules[];             /* all of them, NULL at the end */
#endif
