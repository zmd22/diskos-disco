/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The Braun theme (Settings > Display > Theme), after Dieter Rams' hi-fi and clocks for Braun: a warm matte body, a white
 * panel for what you read, printed scales, honest keys. Orange means one thing: on, now, or the main key. It took over
 * from the first Braun and Braun (docs/themes/braun.md). Used only while th_braun(). */
#pragma once
#include "lvgl/lvgl.h"
#include "theme.h"
#include "theme_kit.h"
int  br_dark(void);                                         /* 1 in the dark variant */
#define BR_BG theme_rgb(THEME_CLR_CANVAS)
#define BR_PANEL theme_rgb(THEME_CLR_SURFACE_STRONG)
#define BR_SURF theme_rgb(THEME_CLR_SURFACE)
#define BR_DOT theme_rgb(THEME_CLR_DOT_GRID)
#define BR_RULE theme_rgb(THEME_CLR_BORDER)
#define BR_TXT theme_rgb(THEME_CLR_TEXT_PRIMARY)
#define BR_TXT2 theme_rgb(THEME_CLR_TEXT_SECONDARY)
#define BR_TXT3 theme_rgb(THEME_CLR_TEXT_DISABLED)
#define BR_ACC theme_rgb(THEME_CLR_ACCENT_PRIMARY)
int  th_braun(void);
const lv_font_t *br_font(int size, int bold);               /* Inter; up to 22 px it follows Font Size */
void br_face(lv_obj_t *root);                               /* the plain matte body */
void br_grille(lv_obj_t *root);                             /* the body with the speaker grille (behind objects, not text) */
lv_obj_t *br_segment(lv_obj_t *root, int y);                /* the white panel: straight seam at y, down to the rim */
lv_obj_t *br_disc(lv_obj_t *parent, int cx, int cy, int r, uint32_t col);
lv_obj_t *br_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t col);
lv_obj_t *br_button(lv_obj_t *parent, int cx, int cy, int r, const char *icon, const lv_font_t *font, int primary);  /* a flat round key on the panel */
void br_key(lv_obj_t *b);                                   /* a cap with relief, on the body */
lv_obj_t *br_lamp(lv_obj_t *key, int y);                    /* the key's lamp, hidden until br_key_on() */
void br_key_on(lv_obj_t *b, lv_obj_t *icon, lv_obj_t *lamp, int on);
void br_depth(lv_obj_t *o);
void br_emboss(lv_obj_t *o, int raised);
void br_style_switch(lv_obj_t *sw);
lv_obj_t *br_scale_line(lv_obj_t *parent, int x0, int x1, int y, int n, int major);          /* the tuning scale */
lv_obj_t *br_scale_rim(lv_obj_t *parent, float a0, float a1, int n, int major, int needle);  /* ticks along the rim */
void br_scale_set(lv_obj_t *scale, int value, int alert);   /* 0..1000, -1 = unknown; alert: the lit ticks in orange */
lv_obj_t *br_clock_face(lv_obj_t *parent, int cx, int cy, int rd, int numerals);
lv_obj_t *br_window(lv_obj_t *parent, int cx, int cy, int w, int h);   /* the date window (a label) */
void br_weather_text(lv_obj_t *label, const char *s);
const lv_font_t *br_weather_font(void);
void br_keep_tree(lv_obj_t *o);                             /* the styling pass leaves o and everything in it alone */
void br_style(lv_obj_t *o, kit_role_t role);
lv_obj_t *br_header(lv_obj_t *root, const char *text, lv_event_cb_t cb);
void kit_fork_np_braun(void);
