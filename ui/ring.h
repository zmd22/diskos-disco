/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Ring's part of the screens it shares with Dunkel (dunkel_theme.c, dunkel_sheets.c) */
#ifndef RING_H
#define RING_H
#include "lvgl/lvgl.h"
void ring_ground(lv_obj_t *root);                           /* a screen's background: the blurred cover with the sun on it */
lv_obj_t *ring_veil(lv_obj_t *p, int y, int h, int down);   /* that background again over rows y..y+h-1, clear at its lower (down) or upper edge */
/* the menu: a round button and a name; the rows follow the round edge and the one in the middle is the full moon */
lv_obj_t *ring_menu_row(lv_obj_t *list, int k, const char *glyph, const lv_font_t *face, const char *name, const char *sub);
void ring_menu_done(lv_obj_t *list, int rows);
#endif
