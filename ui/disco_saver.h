/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* disco_saver.c: functions used by other modules. */
#ifndef DISCO_SAVER_H
#define DISCO_SAVER_H
#include "lvgl/lvgl.h"

void dsaver_set_status(int, int, int, int);
void dsaver_create(lv_obj_t *root);
void dsaver_set_clock(const char *t);
void dsaver_set_weather(const char *s);
void dsaver_set_track(const char *title, const char *artist);

#endif
