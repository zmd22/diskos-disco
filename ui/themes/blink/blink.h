/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef BLINK_H
#define BLINK_H
#include "own_theme.h"

extern const own_theme_t blink_own;                          /* its screens: blink.c */
void blink_skin(uint32_t *skin, uint32_t *lid);              /* the skin that shows, and the shade of a closed eye: theme.c */
#endif
