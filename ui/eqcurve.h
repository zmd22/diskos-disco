/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* eqcurve.c: the equalizer's screens on discfw. eqpreset_* and eqcustom_* keep their names (screens.h). */
#ifndef DISKOS_EQCURVE_H
#define DISKOS_EQCURVE_H
#include "lvgl/lvgl.h"

void eqcurve_init(void);
void eqcurve_refresh(int scr);
void eqband_create(lv_obj_t *root);
void eqlist_create(lv_obj_t *root);
#endif
