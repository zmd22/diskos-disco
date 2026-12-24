/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* search.c: functions used by other modules. */
#ifndef SEARCH_H
#define SEARCH_H

void search_landing_reset(void);
int search_zune_enter(void);
int search_typing(void);                  /* 1 = the keyboard is what is on the Search screen */

#endif
