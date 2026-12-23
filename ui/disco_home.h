/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* disco_home.c: functions used by other modules. */
#ifndef DISCO_HOME_H
#define DISCO_HOME_H
#include "lvgl/lvgl.h"

void dhome_imm_leave(void (*done)(void));
void dhome_imm_return(void);
uint32_t dhome_art_sum(const lv_image_dsc_t *d);                       /* a cheap fingerprint of a picture */
int dhome_art_shrink(const lv_image_dsc_t *d, uint8_t *out, int sz);    /* into sz x sz XRGB8888; 0 = unknown format */
const lv_anim_t *disco_scroll5(void);
void disco_track_overlay_open(void);
void dhome_clockinfo_apply(void);
void disco_progress_apply(void);
void dhome_times_apply(void);
void dhome_controls_apply(void);
void dhome_title_apply(void);

#endif
