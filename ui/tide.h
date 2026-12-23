/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Tide (tide.c): its Music screen, the water in lists, Quick settings, the volume and standby */
#ifndef TIDE_H
#define TIDE_H
#include "lvgl/lvgl.h"

/* Music (disco_home.c forwards here) */
void tide_home_create(lv_obj_t *root);
void tide_home_clock(const char *t);
void tide_home_weather(const char *s);
void tide_home_status(int batt, int charging);
void tide_home_track(const char *title, const char *artist, int have, int idle, int playing);
void tide_home_art(void);
void tide_screen(int scr);                       /* another screen is shown */
void tide_home_apply(void);                       /* a Music setting changed */
int  tide_home_owns(int x, int y);                /* the cover: its own drags */
/* the pair changed: what is drawn by hand follows */
void tide_pair_changed(void);
/* lists: the water sinks as the list scrolls (root: the screen the list is on) */
void tide_list(lv_obj_t *root, int position, int total);
#define TIDE_CREST 14
void tide_crest(lv_obj_t *sheet, int top);        /* the waves on top of a sheet that starts at y = top */
/* Quick settings */
void tide_qs_create(lv_obj_t *root);
void tide_qs_build(void);
void tide_qs_refresh(void);
void tide_qs_battery(int pct, int charging);
int  tide_qs_owns(int x, int y);
/* volume: fills `sheet`; the returned object takes the drag and reports LV_EVENT_VALUE_CHANGED */
lv_obj_t *tide_volume_build(lv_obj_t *sheet, void (*close)(void));
int  tide_volume_get(void);
void tide_volume_set(int v);
/* standby */
void tide_saver_create(lv_obj_t *root);
void tide_saver_clock(const char *t, const char *date);
void tide_saver_battery(int pct, int charging);
void tide_saver_track(const char *title, const char *artist);
#endif
