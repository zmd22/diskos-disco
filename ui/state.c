/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "state.h"
#include <stdio.h>
#include <string.h>

/* One LVGL subject for a group of values that belong together, so a screen that shows several is painted once. The
 * subject carries no value of its own: watchers read the struct. LVGL drops a watcher when its widget is deleted. */
static lv_subject_t *subject(lv_subject_t *s) {
    if (s->type == LV_SUBJECT_TYPE_INVALID) lv_subject_init_int(s, 0);
    return s;
}
static void watcher(lv_observer_t *o, lv_subject_t *s) {
    (void)s;
    ((void (*)(lv_obj_t *))lv_observer_get_user_data(o))(lv_observer_get_target(o));
}
static void watch(lv_subject_t *s, lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    lv_subject_add_observer_obj(subject(s), watcher, widget, (void *)show);
}

static disc_status_t g_status = { .batt = -1 };
static lv_subject_t g_status_subject;

const disc_status_t *state_status(void) {
    return &g_status;
}
void state_set_status(disc_status_t s) {
    s.batt = s.batt < 0 ? -1 : s.batt > 100 ? 100 : s.batt;
    s.charging = !!s.charging;
    s.wifi = !!s.wifi;
    s.bt = !!s.bt;
    if (!memcmp(&s, &g_status, sizeof s)) return;
    g_status = s;
    lv_subject_notify(subject(&g_status_subject));
}
void state_watch_status(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    watch(&g_status_subject, widget, show);
}

static disc_clock_t g_clock = { .time = "--:--" };
static lv_subject_t g_clock_subject;

const disc_clock_t *state_clock(void) {
    return &g_clock;
}
void state_set_clock(const char *time, const char *date) {
    if (!strcmp(time, g_clock.time) && !strcmp(date, g_clock.date)) return;
    snprintf(g_clock.time, sizeof g_clock.time, "%s", time);
    snprintf(g_clock.date, sizeof g_clock.date, "%s", date);
    lv_subject_notify(subject(&g_clock_subject));
}
void state_watch_clock(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    watch(&g_clock_subject, widget, show);
}

static disc_weather_t g_weather;
static lv_subject_t g_weather_subject;

const disc_weather_t *state_weather(void) {
    return &g_weather;
}
/* The parts of the line stand two spaces apart. */
static void weather_shorten(disc_weather_t *w) {
    const char *a = strstr(w->line, "  "), *b = a ? strstr(a + 2, "  ") : NULL;
    snprintf(w->temp, sizeof w->temp, "%.*s", b ? (int)(b - w->line) : (int)strlen(w->line), w->line);
    size_t n = 0;
    w->brief[0] = 0;
    for (const char *s = w->temp + strspn(w->temp, " "); *s && n < sizeof w->brief - 1; s++) {
        if (*s == ' ' && n && w->brief[n - 1] == ' ') continue;
        if ((*s == 'C' || *s == 'F') && n > 1 && (unsigned char)w->brief[n - 1] == 0xB0) continue;     /* after the degree sign */
        w->brief[n++] = *s;
        w->brief[n] = 0;
    }
}
void state_set_weather(const char *line) {
    if (!strcmp(line, g_weather.line)) return;
    snprintf(g_weather.line, sizeof g_weather.line, "%s", line);
    weather_shorten(&g_weather);
    lv_subject_notify(subject(&g_weather_subject));
}
void state_watch_weather(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    watch(&g_weather_subject, widget, show);
}

static disc_song_t g_song;
static int g_song_known;
static lv_subject_t g_song_subject;

const disc_song_t *state_song(void) {
    return &g_song;
}
void state_set_song(const disc_song_t *s) {
    if (g_song_known && s->have == g_song.have && !strcmp(s->title, g_song.title) && !strcmp(s->home_title, g_song.home_title) && !strcmp(s->artist, g_song.artist) &&
        !strcmp(s->album, g_song.album) && !strcmp(s->path, g_song.path)) return;
    g_song = *s;
    g_song_known = 1;
    lv_subject_notify(subject(&g_song_subject));
}
/* Before the first answer "no song" would be a guess: Home would build its idle page and then take it down again. */
static void song_watcher(lv_observer_t *o, lv_subject_t *s) {
    if (g_song_known) watcher(o, s);
}
void state_watch_song(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    lv_subject_add_observer_obj(subject(&g_song_subject), song_watcher, widget, (void *)show);
}

static disc_play_t g_play;
static lv_subject_t g_play_subject;

const disc_play_t *state_play(void) {
    return &g_play;
}
void state_set_play(int playing, int icon) {
    disc_play_t p = { !!playing, !!icon };
    if (p.playing == g_play.playing && p.icon == g_play.icon) return;
    g_play = p;
    lv_subject_notify(subject(&g_play_subject));
}
void state_watch_play(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    watch(&g_play_subject, widget, show);
}

static lv_subject_t g_cover_subject, g_accent_subject;

void state_cover_changed(void) {
    lv_subject_notify(subject(&g_cover_subject));
}
void state_watch_cover(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    watch(&g_cover_subject, widget, show);
}
void state_accent_changed(void) {
    lv_subject_notify(subject(&g_accent_subject));
}
void state_watch_accent(lv_obj_t *widget, void (*show)(lv_obj_t *widget)) {
    watch(&g_accent_subject, widget, show);
}
