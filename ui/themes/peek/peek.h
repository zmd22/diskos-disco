/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* What peek.c gives to theme.c, which fills in the table the rest of Disco asks (theme_module.h) */
#ifndef PEEK_H
#define PEEK_H
#include "own_theme.h"
extern const own_theme_t peek_own;
lv_obj_t *peek_menu_strip(lv_obj_t *list, int y);           /* the menu: a strip of the cover beside the row at y */
#endif
