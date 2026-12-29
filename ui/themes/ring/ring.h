/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* What ring.c gives to theme.c, which fills in the table the rest of Disco asks (theme_module.h) */
#ifndef RING_H
#define RING_H
#include "own_theme.h"
extern const own_theme_t ring_own;
void ring_ground(lv_obj_t *root);                           /* a screen's background: the blurred cover with the sun on it */
lv_obj_t *ring_veil(lv_obj_t *p, int y, int h, int down);   /* that background again over rows y..y+h-1, clear at its lower (down) or upper edge */
/* the menu: a round button and a name; the rows follow the round edge and the one in the middle is the full moon */
lv_obj_t *ring_menu_row(lv_obj_t *list, int k, const char *glyph, const lv_font_t *face, const char *name, const char *sub);
void ring_menu_done(lv_obj_t *list, int rows);
#endif
