/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* gif_saver.c: the user's own GIF over the theme's screensaver. */
#ifndef GIF_SAVER_H
#define GIF_SAVER_H
#include "lvgl/lvgl.h"

#define GIF_SAVER_MAX 32                             /* choices, "Off" included (a Zune dial holds no more) */
extern const char *gif_saver_names[GIF_SAVER_MAX];   /* what Settings offers: "Off", then the files in the folder */
void gif_saver_scan(void);                           /* read the folder again */
int  gif_saver_count(void);
int  gif_saver_get(void);                            /* the chosen one's place in gif_saver_names */
const char *gif_saver_set(int i);                    /* NULL, or why it can't be used (nothing changed then) */

int  gif_saver_chosen(void);                         /* a GIF is set in Settings */
void gif_saver_show(lv_obj_t *root);                 /* the screensaver opens on this screen */
void gif_saver_hide(void);                           /* it closed */
int  gif_saver_on(void);                             /* 1 while a GIF is showing */
int  gif_saver_broken(void);                          /* damaged further in: it is gone now, the theme's screensaver takes over */
#endif
