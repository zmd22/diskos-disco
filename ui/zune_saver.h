/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* zune_saver.c: functions used by other modules. */
#ifndef ZUNE_SAVER_H
#define ZUNE_SAVER_H
#include "lvgl/lvgl.h"

void zsaver_create(lv_obj_t *root);
void zsaver_tick(void);              /* the time, and the lock screen's own settings if they changed */
void zsaver_set_track(const char *title, const char *artist);
void zsaver_progress_tick(void);

#endif
