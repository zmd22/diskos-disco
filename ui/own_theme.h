/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Themes built on Dunkel that draw their own Music, Quick settings, volume and standby: Tide (tide.c), Blink (blink.c), Peek (peek.c),
 * Ring (ring.c).
 * own_theme() is the running one's functions, NULL in every other theme. */
#ifndef OWN_THEME_H
#define OWN_THEME_H
#include "lvgl/lvgl.h"

typedef struct {
    /* Music (disco_home.c forwards here) */
    void (*home_create)(lv_obj_t *root);
    void (*home_clock)(const char *t);
    void (*home_weather)(const char *s);            /* "<icon> 14°", already short */
    void (*home_status)(int batt, int charging);
    void (*home_track)(const char *title, const char *artist, int have, int idle, int playing);
    void (*home_art)(void);
    void (*home_apply)(void);                       /* a Music setting changed */
    int  (*home_owns)(int x, int y);                /* touches here are the screen's own drags, not swipes */
    void (*screen)(int scr);                        /* another screen is shown */
    void (*colours_changed)(void);                  /* a cover brought other colours: what is drawn by hand follows */
    /* lists (root: the screen the list is on) and sheets that start at y = top */
    void (*list)(lv_obj_t *root, int position, int total);   /* the list scrolled; NULL = Dunkel's own thumb */
    void (*sheet)(lv_obj_t *sheet, int top);
    int  (*sheet_edge)(int top);                    /* the first row a sheet draws on */
    /* Quick settings */
    void (*qs_create)(lv_obj_t *root);
    void (*qs_build)(void);
    void (*qs_refresh)(void);
    void (*qs_battery)(int pct, int charging);
    int  (*qs_owns)(int x, int y);
    /* volume: fills `sheet`; the returned object takes the drag and reports LV_EVENT_VALUE_CHANGED */
    lv_obj_t *(*volume_build)(lv_obj_t *sheet, void (*close)(void));
    int  (*volume_get)(void);
    void (*volume_set)(int v);
    /* standby */
    void (*saver_create)(lv_obj_t *root);
    void (*saver_clock)(const char *t, const char *date);
    void (*saver_battery)(int pct, int charging);
    void (*saver_track)(const char *title, const char *artist);
} own_theme_t;
extern const own_theme_t theme_own_tide, theme_own_blink, theme_own_peek, theme_own_ring;
const own_theme_t *own_theme(void);

/* ---- shared by them ---- */
void ot_settle(lv_obj_t *o, lv_layer_t *layer);     /* finish the draw tasks so far: the caller reads or writes their pixels */
lv_obj_t *ot_plain(lv_obj_t *p, int x, int y, int w, int h);
lv_obj_t *ot_text(lv_obj_t *p, const char *s, const lv_font_t *f);
void ot_put(lv_obj_t *l, const char *s);            /* a label's text, only when it is another */
void ot_show(lv_obj_t *o, int on);
const char *ot_batt_glyph(int pct, int charging);
void ot_time_text(char *b, size_t n, long ms);
int  ot_isqrt(int v);                              /* up to 32767 */
int  ot_isqrt32(uint32_t v);
int  ot_clamp256(int v);
/* the title in lines no wider than width; 0 if it needs more than `lines` at this size */
int  ot_has_wide(const char *s);                    /* any Japanese or Chinese in it? */
int  ot_break_lines(const char *s, const lv_font_t *f, int width, int lines, char *out, size_t cap, int *widest);
void ot_music_clock(lv_obj_t *l, const char *t, const char *weather, int batt, int charging);   /* the line at the top of Music */
#endif
