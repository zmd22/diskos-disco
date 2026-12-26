/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Peek's part of Dunkel's menu (dunkel_sheets.c): a strip of the cover beside each row */
#ifndef PEEK_H
#define PEEK_H
#include "lvgl/lvgl.h"
lv_obj_t *peek_strip(lv_obj_t *parent, int x, int y, int w, int h);
#endif
