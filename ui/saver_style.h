/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* saver_style.c: the screensavers every theme offers next to its own. */
#ifndef SAVER_STYLE_H
#define SAVER_STYLE_H
#include "lvgl/lvgl.h"

#define SAVER_STYLE_KEY "saver_look"
enum { SAVER_THEME, SAVER_COVER, SAVER_ANALOG, SAVER_MINIMAL, SAVER_DIGITAL, SAVER_VINYL, SAVER_RING, SAVER_STYLES };
extern const char *const saver_style_names[SAVER_STYLES];

int  saver_style_get(void);                          /* the chosen one; SAVER_THEME = the theme's own */
void saver_style_migrate(void);                      /* once: from the setting only Ring and Stone had */
void saver_style_show(lv_obj_t *root);               /* the screensaver opens on this screen */
void saver_style_hide(void);                         /* it closed */
int  saver_style_on(void);                           /* 1 while one is showing */
int  saver_style_bright(void);                       /* 1 = keep the user's brightness */
void saver_style_clock(const char *t, const char *date);   /* these four keep what they are told, shown or not */
void saver_style_weather(const char *text);
void saver_style_track(const char *title, const char *artist);
void saver_style_accent(void);                       /* the accent is another */
void saver_style_spin(int playing);
#endif
