/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* state.c: what the Disc is doing, in one place. Whoever finds something out puts it here, screens only show it.
 * How it is meant and how a screen moves over: docs/STATE.md. Only for the interface's own thread. */
#ifndef STATE_H
#define STATE_H
#include "lvgl/lvgl.h"

/* the status icons: battery, Wi-Fi, Bluetooth */
typedef struct {
    int batt;       /* 0..100 %, -1 = not known */
    int charging;
    int wifi;       /* connected, with an address */
    int bt;         /* the radio is on */
} disc_status_t;

const disc_status_t *state_status(void);
void state_set_status(disc_status_t s);             /* tells the watchers, and only if something is different */
/* show(widget) runs now and after every change, until the widget is deleted. Call it once the widget is complete. */
void state_watch_status(lv_obj_t *widget, void (*show)(lv_obj_t *widget));
#endif
