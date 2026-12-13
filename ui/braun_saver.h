/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* braun_saver.c: functions used by other modules. */
#ifndef BRAUN_SAVER_H
#define BRAUN_SAVER_H
#include "lvgl/lvgl.h"

void bsaver_create(lv_obj_t *root);
void bsaver_set_clock(const char *t);
void bsaver_set_weather(const char *s);
void bsaver_set_track(const char *title, const char *artist);

#endif
