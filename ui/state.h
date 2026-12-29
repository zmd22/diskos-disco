/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* state.c: what the Disc is doing, in one place. Whoever finds something out puts it here, screens only show it.
 * How it is meant and how a screen moves over: docs/STATE.md. Only for the interface's own thread. */
#ifndef STATE_H
#define STATE_H
#include "ipc.h"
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
/* the song that plays or is paused. Its position isn't here: a screen that shows it asks once a second while it is seen. */
typedef struct {
    int have;                   /* 0 = no song, and the texts are "" */
    char title[200];
    char home_title[200];       /* for Home: "3. Title" where Track Number is on (Disco, Null) */
    char artist[160], album[160];
    char path[TRACK_PATH];
} disc_song_t;
const disc_song_t *state_song(void);
void state_set_song(const disc_song_t *s);
void state_watch_song(lv_obj_t *widget, void (*show)(lv_obj_t *widget));    /* not called before the player was asked once */

typedef struct {
    int playing;                /* as MPD says */
    int icon;                   /* what a play / pause button shows: after a tap the expected answer, until the real one is due */
} disc_play_t;
const disc_play_t *state_play(void);
void state_set_play(int playing, int icon);
void state_watch_play(lv_obj_t *widget, void (*show)(lv_obj_t *widget));

/* The cover and the accent colour stay with ui.c, which decodes the one and works out the other. Here is only the word
 * that they changed: the pictures from ui_current_thumb_src() to ui_current_backdrop_img(), and ui_current_accent().
 * A new cover often lies in the same buffer, so every report counts, also one that names the same picture. */
void state_cover_changed(void);
void state_watch_cover(lv_obj_t *widget, void (*show)(lv_obj_t *widget));
void state_accent_changed(void);
void state_watch_accent(lv_obj_t *widget, void (*show)(lv_obj_t *widget));
#endif
