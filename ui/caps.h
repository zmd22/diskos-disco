/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* "Caps": the one look of the Wi-Fi and Bluetooth screens in every theme, in its colours and type. The round screen is
 * cut into bands as wide as the glass: a cap at the top (the on/off switch, in the accent while on), rows whose text
 * follows the rim, and a cap at the bottom (scan, or what the details screens do). */
#ifndef CAPS_H
#define CAPS_H
#include "lvgl/lvgl.h"

enum { CAPS_OFF, CAPS_TURNING, CAPS_ON };
typedef struct {
    lv_obj_t *root, *top, *icon, *title, *list, *foot[2], *foot_l[2], *off, *off_disc, *off_icon, *off_note, *line;
    int state, busy;
} caps_t;

/* the bands; a tap on the top cap (and on "Turn on", when power is 1) runs cb */
void caps_create(caps_t *c, lv_obj_t *root, const char *glyph, const char *title, int power, lv_event_cb_t cb, const char *action);
/* half: -1 the whole cap with an icon over the words, 0 / 1 its left / right half */
void caps_foot(caps_t *c, int half, const char *glyph, const char *label, lv_color_t ink, lv_event_cb_t cb, const char *action);
void caps_colours(caps_t *c);                              /* the accent may have changed */
void caps_state(caps_t *c, int state, const char *title, const char *note);   /* note: under "Turn on" */
void caps_busy(caps_t *c, int on);                         /* a line runs along the bottom cap */
void caps_message(caps_t *c, const char *text);            /* instead of rows */
/* One row: a name, with `sub` a second line (what is connected). bars 0..4 (-1 none), lock, note: at its right end. */
lv_obj_t *caps_row(caps_t *c, const char *glyph, const char *name, const char *sub, int on, int bars, int lock, const char *note);
void caps_pair(caps_t *c, const char *key, const char *value);   /* a row of a details screen */
void caps_clear(caps_t *c);                                /* before filling in rows ... */
void caps_place(caps_t *c);                                /* ... and after */
#endif
