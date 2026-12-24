/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* library.c: functions used by other modules. */
#ifndef LIBRARY_H
#define LIBRARY_H
#include "lvgl/lvgl.h"

void library_open_overview(void);
void library_open_playlists(void);
void library_category_nav(lv_obj_t *, int, lv_obj_t *);
void library_open_pivot(int);
void library_kit_done(lv_obj_t *root);
int library_wall_active(void);

#endif
