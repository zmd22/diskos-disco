/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* braun_home.c: functions used by other modules. */
#ifndef BRAUN_HOME_H
#define BRAUN_HOME_H
#include "lvgl/lvgl.h"
#include <stdbool.h>

void bhome_create(lv_obj_t *root);
void bhome_set_clock(const char *t, const char *s);
void bhome_set_weather(const char *s);
void bhome_set_status(int batt, int charging, int wifi, int bt);
void bhome_set_now_playing(const char *title, const char *artist, bool playing);

#endif
