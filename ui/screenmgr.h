/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* screenmgr.c: functions used by other modules. */
#ifndef SCREENMGR_H
#define SCREENMGR_H

int screen_popping(void);
/* Most screens are built after startup (screenmgr.c). */
int screen_built(int which);      /* 0 = its widgets don't exist yet: a setter that touches them returns */
void screen_need(int which);      /* build it now if it isn't: before touching the widgets of a screen about to be shown */

#endif
