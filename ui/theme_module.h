/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* A theme that lives in a folder of its own (ui/themes/NAME/): this table is everything the rest of Disco knows about it. The
 * build finds the folders by itself (Makefile, THEMES), and without one Disco builds and runs just the same. No code outside the
 * folder may name the theme or call into it: it asks theme_module() for what it needs. docs/THEME_MODULES.md. */
#ifndef THEME_MODULE_H
#define THEME_MODULE_H
#include "theme.h"
#include "ipc.h"
#include "own_theme.h"
#include "settings.h"
#include "theme_kit.h"

typedef enum { THEME_EQ_PLAIN, THEME_EQ_EYES, THEME_EQ_WATER, THEME_EQ_DITHER, THEME_EQ_BOLD } theme_eq_t;      /* what the equalizer's curve is drawn with (eqcurve.c) */

/* Its menus are one straight column of one-line rows, a value or a mark at their right end. Shared screens that find this lay
 * themselves out as such a column: Settings, Library, Queue, the song's menu, modes, Shortcuts, Quick Settings. */
typedef struct {
    int y, end, w, row_h;                       /* where a column begins and ends on the glass; whole rows fit in between */
    lv_obj_t *(*list)(lv_obj_t *root, int y, int h);
    lv_obj_t *(*row)(lv_obj_t *list, const char *label, int arrow);         /* child 0: the label */
    void (*row_style)(lv_obj_t *row);           /* a shared list's own row in this look; rows are reused, so it may run twice */
} theme_column_t;

/* Its screens are a body with a panel for what you read, and keys that stand out from it and light a lamp when they are on. Shared
 * screens that find this build themselves from these parts: lists on the panel, menus, modes and Shortcuts as keys. */
typedef struct {
    const lv_font_t *(*font)(int size, int bold);                           /* its type; up to 22 px it follows Font Size */
    void (*face)(lv_obj_t *root);                                           /* the body */
    lv_obj_t *(*segment)(lv_obj_t *root, int y);                            /* the panel from y down */
    lv_obj_t *(*disc)(lv_obj_t *parent, int cx, int cy, int r, uint32_t rgb);
    lv_obj_t *(*label)(lv_obj_t *parent, const char *text, const lv_font_t *f, uint32_t rgb);
    lv_obj_t *(*button)(lv_obj_t *parent, int cx, int cy, int r, const char *icon, const lv_font_t *f, int primary);    /* round, on the panel */
    void (*key)(lv_obj_t *b);                                               /* makes b a key, on the body */
    lv_obj_t *(*lamp)(lv_obj_t *key, int y);                                /* its lamp, dark until key_on() */
    void (*key_on)(lv_obj_t *b, lv_obj_t *icon, lv_obj_t *lamp, int on);
    void (*depth)(lv_obj_t *o);                                             /* a key's relief, from its colour */
    void (*emboss)(lv_obj_t *o, int raised);
    void (*row)(lv_obj_t *row);                                             /* a list's row: straight, a line under it, a dot on the current one */
    void (*watch)(lv_obj_t *list, int on);                                  /* keeps a list's visible rows like that as it fills */
    void (*keep_tree)(lv_obj_t *o);                                         /* the styling pass leaves o and everything in it alone */
} theme_plate_t;

/* Its screens are words on a plain ground, in lower case and nothing in boxes: a large title that runs off the glass (the pivot), lists
 * that follow the bezel, choices on a dial of words. Shared screens that find this lay themselves out that way. */
typedef enum {
    PIVOT_SEMIBOLD_11, PIVOT_SEMIBOLD_22, PIVOT_REGULAR_12, PIVOT_REGULAR_13, PIVOT_REGULAR_14, PIVOT_REGULAR_15, PIVOT_REGULAR_16, PIVOT_REGULAR_17, PIVOT_REGULAR_19,
    PIVOT_LIGHT_18, PIVOT_LIGHT_21, PIVOT_LIGHT_24, PIVOT_LIGHT_28, PIVOT_LIGHT_32, PIVOT_LIGHT_40, PIVOT_LIGHT_50, PIVOT_LIGHT_72, PIVOT_LIGHT_96, PIVOT_FACES
} pivot_face_t;
#define PIVOT_DIAL_MAX 32                       /* words on one dial */
typedef struct {
    const lv_font_t *const *face;               /* by pivot_face_t; ui_font_intl() puts the international fonts behind one */
    lv_obj_t *(*title)(lv_obj_t *root, const char *title, lv_event_cb_t back_cb);   /* back_cb NULL = screen_back() */
    lv_obj_t *(*status)(lv_obj_t *root, int scr);                           /* time and battery at the top, kept current while scr shows */
    void (*status_now)(void);
    void (*status_entering)(int scr);                                       /* before scr is drawn: hidden ones aren't kept current */
    lv_obj_t *(*rim)(lv_obj_t *parent, int scr, int knob);                  /* the song's progress round the glass */
    void (*empty)(lv_obj_t *parent, const char *msg, const char *help);     /* in an empty list's place */
    void (*confirm)(const char *title, const char *body, const char *no, const char *yes, void (*on_yes)(void));   /* on the whole glass */
    int (*confirm_open)(void);
    void (*scan)(void);                                                     /* the library scan's progress, on the whole glass */
    int (*back)(void);                                                      /* closes one of these two: 1 if one was open */
    void (*close)(void);
    void (*retype)(lv_obj_t *root);                                         /* a stock screen's labels in these faces */
    lv_obj_t *(*toast)(const char *icon, const char *msg);
    int (*inset)(int distance, int nearest);                                /* how far the glass's edge is in, that far from the middle line */
    struct {                                                                /* one at a time: building another replaces it */
        void (*build)(lv_obj_t *parent, const char *const *labels, int n, int focus, void (*pick)(int), int top, const char *action);
        void (*wraps)(void);                                                /* the next one built has no ends */
        void (*colour)(int i, lv_color_t c);
        void (*text)(int i, const char *t);
        void (*sub)(int i, const char *t);                                  /* a small line under it while it is in focus */
        void (*icon)(int i, const char *glyph, const char *badge);
        void (*bottom)(int y);                                              /* nothing shows below y */
    } dial;
    void (*tick)(void);                                                     /* now and then while the screen is on: the time */
    void (*home_start)(void);                                               /* Home begins with Now Playing in focus */
    void (*lock_shown)(int on);                                             /* the lock screen came or went, also with the light */
    int (*from_cover)(void);                                                /* Music takes the accent from the cover */
    const char *sleep_key;                                                  /* where its sleep dial keeps the minutes */
} theme_pivot_t;

/* Its screens are blocks: square corners, frames instead of filled shapes, headings in capitals in a wide pixel face, a straight line for the
 * place in a list, and a menu drawer that stays on the glass above every screen. Shared screens that find this lay themselves out that way. */
typedef struct {
    void (*init)(lv_obj_t *parent);                                         /* at the start, before any screen: the drawer */
    void (*home)(lv_obj_t *root);                                           /* Music */
    void (*entered)(int scr);                                               /* a screen came, or is about to go */
    void (*leaving)(void);
    int (*owns)(int x, int y);                                              /* a touch that begins there is the drawer's or the volume's */
    void (*drawer)(int open);
    void (*drawer_items)(void);                                             /* the user chose other menu items */
    void (*drawer_sync)(void);                                              /* Search went to or left its keyboard, where the handle would cover a key */
    void (*qs_slide)(int open);                                             /* Quick Settings slide over the screen below */
    void (*volume)(int value);                                              /* shows it, on a panel of its own */
    int (*volume_visible)(void);
    lv_obj_t *(*volume_root)(void);
    void (*clock_info)(void);                                               /* Clock and info changed: battery percentage, weather */
} theme_blocks_t;

/* Squash's screens (simple_theme.c) and Dunkel's (dunkel_theme.c, dunkel_sheets.c, disco_home.c) are shared code, because other themes stand on
 * them: Dunkel's on Squash's, and any theme on either. They work without the folder of the theme they are named after. */
typedef enum { THEME_BASE_NONE, THEME_BASE_SQUASH, THEME_BASE_DUNKEL } theme_base_t;

typedef struct theme_module {
    /* who it is */
    int id;                                     /* what theme_preset saves: never changed, never given to another theme (theme.h) */
    int place;                                  /* where Settings > Theme lists it, the smallest first */
    theme_base_t base;                          /* whose shared screens it uses where it draws none */
    theme_def_t def;                            /* name, fonts, component kit */
    const char *cfg, *cfg_app;                  /* its saved settings begin with these; also on the reset list (system.c) */

    /* colours */
    uint32_t (*pal)[THEME_CLR_COUNT];           /* dark, light; palettes(), if there, fills them once at the start */
    void (*palettes)(void);
    int (*cover_colour)(uint32_t rgb);          /* the cover's colour is another one: 1 if that changed something */
    struct two_tone *two_tone;                  /* the whole screen is two colours and the shades between them (two_tone.h), NULL = it isn't */
    int fixed_accent;                           /* the accent stays the palette's, whatever the cover is */
    uint32_t grey_accent;                       /* the accent for a cover without colour, 0 = the cover's own grey */
    int one_ink;                                /* text, marks and controls in one colour: neither the cover's nor a chosen accent */
    int repaints;                               /* what follows the cover is drawn by the theme itself: nothing to recolour for it */
    theme_color_role_t dot;                     /* the second dot in Settings > Theme; 0 = SURFACE_RAISED */

    /* screens */
    const own_theme_t *own;                     /* Music, Quick Settings, volume, standby */
    const theme_column_t *column;               /* its menus, see above */
    const theme_plate_t *plate;                 /* its panel and keys, see above */
    const theme_pivot_t *pivot;                 /* its words on a plain ground, see above */
    const theme_blocks_t *blocks;               /* its blocks and its drawer, see above */
    struct {
        lv_obj_t *(*layout)(const np_parts_t *p);       /* places Music's parts (theme_kit.h); returns the bar to seek on */
        void (*track)(const track_state_t *st, const char *format);     /* another song: its place in the list, "FLAC / 1411 kbps ..." */
        int menu;                               /* a tap on the title opens the song's menu (favourite, play mode, sleep are there), a hold Immersive */
        int up_home;                            /* Music isn't Home: a swipe up from the bottom goes there */
        void (*text)(const char *title, const char *artist, const char *album);     /* the words changed; NULL = as the labels have them */
        void (*seek)(int v);                    /* shows the place in the song, 0..1000, -1 = no song; a drag also shows the time large */
        void (*glyphs)(int book);               /* previous and next changed between skips and, in a book, -15 and +30 */
        int (*owns)(int x, int y);              /* a swipe that begins there is the theme's */
        int on_ring;                            /* its layout starts from the one with the ring around the cover */
        int song_menu;                          /* a tap on the title opens the song's popup, a hold does what Title hold says */
        int grab, wander;                       /* how far from the bar a seek may begin and stray, 0 = 18 and 30 px */
    } np;
    struct {                                    /* Quick Settings; button() is for tests */
        void (*create)(lv_obj_t *root);
        void (*build)(void);                    /* the user chose other ones */
        void (*paint)(void);
        void (*shown)(int on);                  /* opened or left, also with the light */
        lv_obj_t *(*button)(int slot);
    } qs;
    struct {                                    /* the page behind Accent colour, NULL = the shared ring of colours */
        void (*create)(lv_obj_t *root);
        void (*open)(void);                     /* again: from the saved one */
    } accent;
    lv_obj_t *(*volume_bar)(lv_obj_t *panel);   /* fills the volume popup; returns its slider */
    void (*volume_dress)(lv_obj_t *panel, lv_obj_t *arc, lv_obj_t *number);    /* the shared volume dial, in its own look */
    void (*volume_level)(int v, int max);
    struct {
        void (*create)(lv_obj_t *root);
        void (*tick)(void);                     /* what has no event of its own, NULL = nothing */
        void (*track)(const char *title, const char *artist);
    } saver;
    struct {                                    /* the start, over the empty CANVAS; t = 0..1, it fades out at the end by itself */
        void (*build)(lv_obj_t *root);
        void (*frame)(float t);
        int dark_cover;                         /* until its first frame the glass is dark, whatever CANVAS is */
    } splash;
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
    int on_cover;                               /* its screens lie on the song's cover, which shows through every page, with a round menu key at the rim: Music, Quick
                                                 * Settings, screensaver are the shared ones (disco.c, disco_home.c, disco_saver.c) in their own dress */
    int first;                                  /* a new Disc starts with it */
    int stands_in;                              /* it runs when the chosen theme is gone */
    int ringlike;                               /* what is on wears the accent and covers have a ring (th_ringlike()) */
    int framed;                                 /* buttons and keys are frames with small corners; what is on is filled with ink */
    int pixels;                                 /* its type is made of pixels: so are the drawn pictures */
    int bare_type;                              /* its type lacks the magnifier and the apps' symbols: the shared icon faces stand behind it */
    int inter_small;                            /* its small text is Inter: Immersive's too */
    int own_names;                              /* names from tags are set in the theme's own faces at every list size */
    const char *space_key;                      /* what the keyboard's space bar says, NULL = "space" */
    theme_font_role_t lyrics_font;              /* 0 = the shared 20 px face */
    int outlined_switch;                        /* the track of a two-way switch is an outline */
    int no_grabber;                             /* sheets show in another way that they can be pulled */
    int rows_on_rim;                            /* rows and position mark of every list follow the glass; long names end in "..." instead of running */
    int round_covers;                           /* covers in lists are discs */
    int pill_keys;                              /* the two buttons above a list are round and raised */
    int song_row_opa;                           /* Next up: the playing song's row, 0 = full */
    int qs_places;                              /* how many Quick Settings there are, 0 = 8; with fewer than 7 the first set leaves out Search and Shuffle */
    int qs_one_free;                            /* of those four, Wi-Fi, Bluetooth and Settings are fixed and one is chosen */
    const char *qs_cfg;                         /* its own choice of them, NULL = shared with Disco */
    int search_text_w, search_glass_y;          /* Search before the first letter: 0 = 220 wide, glass at 196 */
    int thumb_accent;                           /* a list's position mark has the accent's colour */
    int title_low, page_top;                    /* Listening stats: the lowest a title ends, the first free row (0 = as in Dunkel) */
    theme_eq_t eq;
    void (*type)(lv_font_t *out, int px, const lv_font_t *symbols);     /* one type at every size: the face that stands for px, with symbols behind it. NULL = def's */
    const lv_font_t *(*face)(int role, int px); /* another face for a role than def has, by a setting; px = its size. NULL = def's */
    const lv_font_t *saver_clock;               /* the shared screensaver styles' time */
    const lv_font_t *const *names;              /* faces for names from tags at 28, 24, 22, 20, 18, 16 and 14 px */
    const uint8_t *names_room;                  /* that many more pixels a line for them: the marks on top of Japanese letters */

    /* settings and words */
    const setting_t *settings;                  /* its own rows, on its own page in this order */
    int nsettings;
    const char *const *rows_beside;             /* row by row: the shared one (settings_display.h) after which it stands; NULL = its own page */
    const char *(*key)(const char *shared);     /* where it saves what others save under shared, see theme_key() */
    const char *const *hides;                   /* shared rows that do nothing here, by key, or by label if they have none; NULL at the end */
    const char *(*hint)(int id);                /* a first-use tip in the theme's own words, NULL = the shared one */
    int play_hint_first;                        /* how to pause can't be seen: that tip comes before every other */
    const char *no_accent;                      /* why no accent can be chosen */
    const char *no_light, *no_light_long;       /* why Light / dark does nothing here: in a toast, on its page */
    const char *howto_menu;                     /* Help > How to, the page about getting around */
} theme_module_t;

const theme_module_t *theme_module(void);       /* the running theme's, NULL with a custom one */
const theme_module_t *themed(void);                 /* the same, but never NULL: every field of a custom theme is empty */
static inline const theme_plate_t *plate(void) {        /* the panel and keys of the running theme, NULL = it has none */
    return themed()->plate;
}
static inline const theme_pivot_t *pivot(void) {        /* the running theme's words on a plain ground, NULL = it has none */
    return themed()->pivot;
}
static inline const theme_blocks_t *blocks(void) {      /* the running theme's blocks and drawer, NULL = it has none */
    return themed()->blocks;
}
static inline const char *theme_key(const char *shared) {       /* the running theme's own key for a shared setting, or shared itself */
    return themed()->key ? themed()->key(shared) : shared;
}
static inline const lv_font_t *pivot_face(pivot_face_t i) {
    return pivot() ? pivot()->face[i] : theme_font(THEME_FONT_UI_16);
}
const theme_module_t *theme_module_id(int id);  /* any theme's */
extern const theme_module_t *const theme_modules[];             /* all of them, NULL at the end */
#endif
