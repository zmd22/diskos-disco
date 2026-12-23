/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* zune_home.c: functions used by other modules. */
#ifndef ZUNE_HOME_H
#define ZUNE_HOME_H
#include "lvgl/lvgl.h"
#include <stdbool.h>

void zhome_set_clock(const char *t, const char *s);
void zhome_set_weather(const char *s);
void zhome_set_status(int batt, int charging, int wifi, int bt);
void zhome_set_now_playing(const char *title, const char *artist, bool playing);
void zhome_create(lv_obj_t *root);
void zhome_status_text(char *b, size_t n);
void zhome_status_parts(char *t, size_t n, int *pct, int *chg);
int zhome_battery_pct(void);

#endif
