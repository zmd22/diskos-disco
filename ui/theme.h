/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* theme.h - semantic colours for the whole UI. Every colour on screen is a ROLE; the active theme maps roles to RGB.
 * theme.c is the only file that turns RGB into colours (`make check-theme` fails the build on any other
 * lv_color_hex()). Roles that currently share a value are still separate roles: light and custom themes give them
 * different values. Runtime colours (album-art accent, a user-picked RGB) go through theme_color_from_rgb(). */
#ifndef THEME_H
#define THEME_H
#include <stdint.h>
#include "lvgl/lvgl.h"

#include "theme_roles.h"   /* theme_color_role_t (LVGL-free) */

/* Font roles: what a piece of text IS, so a theme can change typography without touching screens. By default
 * UI_n is Montserrat n with LVGL's symbol glyphs and USER_n the Montserrat -> international -> CJK chain for
 * track/artist/album text. */
typedef enum {
    THEME_FONT_UI_10, THEME_FONT_UI_12, THEME_FONT_UI_14, THEME_FONT_UI_16, THEME_FONT_UI_18, THEME_FONT_UI_20,
    THEME_FONT_UI_22, THEME_FONT_UI_24, THEME_FONT_UI_28, THEME_FONT_UI_32, THEME_FONT_UI_36, THEME_FONT_UI_40,
    THEME_FONT_USER_14, THEME_FONT_USER_16, THEME_FONT_USER_18, THEME_FONT_USER_20,
    THEME_FONT_HEADER,              /* screen header titles (user text: folder/album/playlist names) */
    THEME_FONT_CLOCK,               /* the Home clock */
    THEME_FONT_SAVER_CLOCK,         /* the screensaver clock */
    THEME_FONT_DATE,                /* the Home date under the clock */
    THEME_FONT_ICON_20, THEME_FONT_ICON_28,
    THEME_FONT_HEADER_SM,           /* optional: the header face one size down, a long title's first step to fit */
    THEME_FONT_UI_8, THEME_FONT_UI_26, THEME_FONT_UI_30, THEME_FONT_UI_34, THEME_FONT_UI_38, THEME_FONT_UI_42, THEME_FONT_UI_44, THEME_FONT_UI_46, THEME_FONT_UI_48,
    THEME_FONT_QS_BOLD_16, THEME_FONT_QS_BOLD_18, THEME_FONT_QS_BOLD_22,
    THEME_FONT_QS_ICON_28,
    THEME_FONT_LAUNCHER_ICON_80, THEME_FONT_QS_ICON_36,
    THEME_FONT_MUSIC_TITLE, THEME_FONT_MUSIC_ARTIST, THEME_FONT_MUSIC_ALBUM,
    THEME_FONT_COUNT
} theme_font_role_t;
const lv_font_t *theme_font(theme_font_role_t role);
const lv_font_t *theme_font_default(theme_font_role_t role);
int theme_font_size(void);   /* 0 Small, 1 Medium (default), 2 Large: cfg "font_size", read once */
#define TF(role) theme_font(THEME_FONT_##role)
/* text that starts with an icon (U+F000 to U+F8FF)? Full-width letters and half-width kana also start with 0xEF: names, not icons */
static inline int theme_text_icon(const char *t) {
    return t && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] < 0xA4;
}
/* the AirPlay mark (U+E800, font_airplay_glyph.c): every theme font carries it behind its own face */
#define DISKOS_SYMBOL_AIRPLAY "\xEE\xA0\x80"

void        theme_init(void);
int         theme_variant(void);                    /* 0 dark, 1 light (the active one) */
int         theme_outdoor(void);                    /* 1 = Outdoor mode (light variant + full backlight) this run */
/* Built-in presets keep their shipped configuration IDs. Retired slots are unavailable.
 * Each active preset has dark/light palettes; Appearance / Outdoor selects the variant. */
#define THEME_PRESET_COUNT 20 /* saved-ID capacity, including retired holes */
#define THEME_PRESET_DUNKEL 16   /* near-black, art-led; a Squash-family presentation (th_simple() is true) */
int th_dunkel(void);               /* Dunkel, or Tide, Blink, Peek or Ring, which are built on it */
#define THEME_PRESET_TIDE 17     /* two colours per cover, every amount is water: Dunkel's structure, its own look (tide.c) */
int th_tide(void);
uint32_t theme_tide_map(uint32_t rgb);            /* a colour of the previous pair in the current one */
void theme_tide_pair(int i, uint32_t *air, uint32_t *water);   /* pair i (0..THEME_TIDE_PAIRS-1) */
#define THEME_TIDE_PAIRS 14
/* Tide's fixed mixes, one line each: name, colour above the water, water. Change a colour here and nowhere else; keep the two
 * at 4.5:1 contrast or better. The order is what tide_colours and peek_colours save, so add new ones at the end. Black and white are one step
 * off, so that theme_tide_map can tell them from the fixed black and white, which stay as they are. */
#define TIDE_MIXES(X) \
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
#define TIDE_MIX_ONE(name, air, water) + 1
#define THEME_TIDE_MIXES (0 TIDE_MIXES(TIDE_MIX_ONE))   /* they are pairs THEME_TIDE_PAIRS and up */
int theme_tide_mix_changed(void);                /* tide_colours or peek_colours was set: 1 if the two colours are others now */
#define THEME_PRESET_BLINK 18    /* a face whose skin follows the cover: Dunkel's structure, its own look (blink.c) */
int th_blink(void);
void theme_blink_skin(uint32_t *skin, uint32_t *lid);
#define THEME_PRESET_PEEK 19     /* the cover through strips that move to the music: Dunkel's structure, Tide's pairs of colours (peek.c) */
int th_peek(void);
int th_pairs(void);               /* Tide or Peek: every colour is one of a pair, or between the two */
#define THEME_PRESET_CLASSIC 15   /* monochrome-LCD list theme in ChicagoFLF */
int th_classic(void);
int theme_classic_backlight(void);   /* cfg classic_backlight: 0 white, 1 grey, 2 amber (light variant) */
#define THEME_PRESET_BRAUN2 14   /* retired: became Braun (theme_init) */
#define THEME_PRESET_ZUNE 13   /* Zune HD / Metro-inspired round theme */
int th_zune(void);
#define THEME_PRESET_STONE 6
int theme_preset_available(int preset);
#define THEME_PRESET_SQUASH 12
#define THEME_PRESET_SIMPLE THEME_PRESET_SQUASH /* saved ID / internal compatibility */
int th_simple(void);        /* the Squash family: Squash or Dunkel */
int th_squash(void);        /* Squash itself */
/* Squash's accent (cfg squash_accent, set in the Accent colour picker): 0 = Squash orange, 1 = the shared Accent
 * Colour (picked, or from the album art) */
int theme_squash_follows_accent(void);
int theme_squash_reset_palette(uint32_t *old_acc, uint32_t *old_sel);   /* back to the orange palette; 1 if Squash */
uint32_t theme_squash_orange(void);                                      /* Squash's own orange on this variant */
/* repaint Squash's accent roles with the live accent; 1 if they changed (old: the previous accent and selection shade) */
int theme_squash_live_accent(lv_color_t c, uint32_t *old_acc, uint32_t *old_sel);
int th_disco_family(void);
#define THEME_PRESET_NULL 11
int th_null(void);
#define THEME_PRESET_RING 8       /* the cover is a planet and the song its day: Dunkel's structure, its own look (ring.c) */
int th_ring(void);
int theme_ring_light(void);
int theme_auto_supported(void);
#define THEME_PRESET_BRAUN 9
int th_braun(void);
#define THEME_PRESET_DISCO 10   /* Ring-family theme on the album cover (disco.c) */
int th_disco(void);        /* the Disco theme is active */
int th_ringlike(void);     /* Ring or Disco: the Ring interface (buttons, Now Playing ring, accent rules) */
extern const char *const theme_preset_names[THEME_PRESET_COUNT];
int         theme_preset(void);                     /* the active preset index (THEME_PRESET_CUSTOM = the saved one) */
#define THEME_PRESET_CUSTOM 100                     /* cfg theme_preset value: use /usr/data/diskos-custom-theme.json */
int         theme_custom_active(void);              /* 1 = this run uses the saved custom theme */
lv_color_t  theme_preset_color(int preset, theme_color_role_t role);   /* preview: a preset's colour, active variant */

/* Component traits: how a theme draws some things, beyond colour (screens ask; the default theme has none). */
typedef enum {
    THEME_TRAIT_DOT_GRID,       /* dot-grid screen backgrounds */
    THEME_TRAIT_DOT_TITLES,     /* screen titles in the dot-matrix face, upper case */
    THEME_TRAIT_MATRIX_CLOCK,   /* the Home clock as a block matrix with an accent colon */
    THEME_TRAIT_QS_RING,        /* Quick Settings: lit tiles are an accent ring + glow, labels upper case */
    THEME_TRAIT_FLAT_LISTS,     /* list rows without cards: text, hairline separators, accent chevrons */
    THEME_TRAIT_NP_BIG_PLAY,    /* Now Playing: dot-matrix title, play/pause as a filled accent circle */
    THEME_TRAIT_COUNT
} theme_trait_t;
int         theme_trait(theme_trait_t t);
/* A theme's own language beyond colour: its fonts, background texture, title case and component kit. Each unique
 * theme has one (theme_defs.c); Default and custom themes have none (Default's fonts and components). */
typedef enum { THEME_TEX_NONE, THEME_TEX_DOTS, THEME_TEX_GRID, THEME_TEX_SCANLINES, THEME_TEX_PAPER, THEME_TEX_BEZEL } theme_texture_t;
typedef enum { THEME_CASE_KEEP, THEME_CASE_UPPER, THEME_CASE_LOWER } theme_case_t;
/* screens a textured theme draws on plain canvas (its design says so); every other screen shows the texture */
enum { THEME_PLAIN_HOME = 1, THEME_PLAIN_LIBRARY = 2, THEME_PLAIN_NOWPLAYING = 4 };
struct theme_kit;
typedef struct theme_def {
    const char *name;                         /* the preset name (theme_presets.inc) */
    const lv_font_t *font[THEME_FONT_COUNT];  /* per font role; NULL = Default's font for that role */
    unsigned traits;                          /* 1 << theme_trait_t */
    theme_texture_t texture;
    theme_case_t title_case;                  /* screen titles */
    unsigned plain;                           /* THEME_PLAIN_*: screens without the texture */
    int fixed_accent;                         /* 1 = the theme's accent always (no album-art / user accent) */
    const struct theme_kit *kit;              /* NULL = Default's components */
} theme_def_t;
const theme_def_t *theme_def(void);
int         theme_screen_plain(unsigned which);   /* 1 = this screen is plain canvas in the active theme */
const lv_font_t *theme_font_substitute(const lv_font_t *f);   /* Default face -> the theme's (NULL = keep) */           /* the active theme's definition, NULL for Default / custom */
const theme_def_t *theme_def_find(const char *name);   /* theme_defs.c */
void        theme_list_row(lv_obj_t *row);         /* call after a list row is filled: flat style + accent chevrons */
char       *theme_lower(char *dst, int cap, const char *src);   /* as theme_upper, A-Z lower-cased */
void        theme_case_text(lv_obj_t *label, const char *text);   /* text in the theme's case (not a title form) */
const lv_font_t *theme_font_smaller(const lv_font_t *f);   /* the theme's next smaller text face, NULL = none */
const lv_font_t *theme_title_smaller(const lv_font_t *f);   /* a title's next smaller face (HEADER_SM first), NULL = none */
extern const char theme_title_tag;   /* user_data of a header title sized by title_fit (ui.c): a title to the kit */
/* set on a screen title that stepped down from the header face to fit: still a title to the theme kit */
#define THEME_TITLE_STEPPED LV_OBJ_FLAG_USER_3
void        theme_title_text(lv_obj_t *label, const char *text);   /* set a screen title (upper case if dot titles) */
/* copy src into dst (cap bytes incl. NUL) with ASCII a-z upper-cased; every other byte (UTF-8 accents, CJK) is kept,
 * and truncation never splits a multi-byte character. Returns dst. */
char       *theme_upper(char *dst, int cap, const char *src);
void        theme_screen_bg(lv_obj_t *root);       /* a screen root's background: canvas, plus the dot grid if any */
void        theme_screen_solid(lv_obj_t *root);    /* this screen is plain canvas even in a dot-grid theme */
const lv_font_t *theme_font_original(int px); /* stable symbol-bearing faces for the existing user-text chains */
const lv_font_t *theme_font_base(int px);          /* Montserrat 14/16/18/20: the symbol-carrying base of the
                                                    * international/CJK fallback chains (never themed) */
lv_color_t  theme_color(theme_color_role_t role);
lv_color_t theme_color_mix(lv_color_t foreground, lv_color_t background, uint8_t opacity);
lv_color_t  theme_color_from_rgb(uint32_t rgb);     /* runtime colours: album accent, user-picked RGB */
lv_color_t  theme_on_color(lv_color_t bg);          /* readable text on a fill of bg (ON_ACCENT, else black/white) */
lv_color_t  theme_accent_from_rgb(uint32_t rgb);    /* an album/user ACCENT made readable on this variant's surfaces */
lv_color_t  theme_accent_from_hsv(uint16_t h, uint8_t s, uint8_t v);   /* a generated accent (no-art fallback), same fit */
uint32_t    theme_rgb(theme_color_role_t role);     /* the role's 0xRRGGBB (for code that stores RGB ints) */
#define TC(role) theme_color(THEME_CLR_##role)

#include "fork_theme.h"
#endif
