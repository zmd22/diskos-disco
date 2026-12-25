/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* disco.c: functions used by other modules. */
#ifndef DISCO_H
#define DISCO_H
#include "lvgl/lvgl.h"

void disco_vec_icon(lv_obj_t *label, const char *icon, int size);   /* the Boomshine / Stats vector icons */
int disco_catalog_load(void);
const char *disco_catalog_id(int);
const char *disco_catalog_name(int);
void disco_catalog_open(int);
int disco_editor_back(void);
void disco_nav_refresh(void);
void disco_sheen_apply(void);
const char *disco_catalog_icon(int);
void disco_art_changing(void);
void disco_backdrop_prepared(const uint8_t *, uint32_t, int);
void disco_button_shade(lv_obj_t *);

#endif
