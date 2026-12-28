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

/* the time and date as the settings want them written; "--:--" and "" until the clock was read */
typedef struct {
    char time[12];      /* "14:05" or "2:05 PM" */
    char date[24];      /* "Mon 28 Dec" */
} disc_clock_t;
const disc_clock_t *state_clock(void);
void state_set_clock(const char *time, const char *date);
void state_watch_clock(lv_obj_t *widget, void (*show)(lv_obj_t *widget));

/* the weather line, in the three lengths the screens use; all "" without a reading or with the weather off */
typedef struct {
    char line[160];     /* "<icon>  14°C  Partly cloudy", as weather.c writes it */
    char temp[96];      /* "<icon>  14°C" */
    char brief[48];     /* "<icon> 14°" */
} disc_weather_t;
const disc_weather_t *state_weather(void);
void state_set_weather(const char *line);
void state_watch_weather(lv_obj_t *widget, void (*show)(lv_obj_t *widget));
#endif
