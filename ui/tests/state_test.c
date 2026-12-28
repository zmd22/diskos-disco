/* SPDX-License-Identifier: GPL-3.0-or-later */
/* state.c with the real LVGL: who is told what, and when. Built and run by state_test.py. */
#include "state.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static int calls[2], seen_batt, seen_wifi;
static lv_obj_t *seen_widget;
static void show_a(lv_obj_t *w) {
    calls[0]++;
    seen_widget = w;
    seen_batt = state_status()->batt;
    seen_wifi = state_status()->wifi;
}
static void show_b(lv_obj_t *w) {
    (void)w;
    calls[1]++;
}
static void show_and_go(lv_obj_t *w) {              /* deletes itself on the first change */
    if (state_status()->batt == 20) lv_obj_delete(w);
}

int main(void) {
    lv_init();
    lv_display_create(360, 360);
    lv_obj_t *root = lv_screen_active(), *a = lv_obj_create(root), *page = lv_obj_create(root), *b = lv_obj_create(page);

    assert(state_status()->batt == -1);             /* nothing known yet */
    state_set_status((disc_status_t){ 50, 0, 1, 0 });               /* before anyone watches */
    state_watch_status(a, show_a);                  /* a screen built late gets what it missed */
    assert(calls[0] == 1 && seen_widget == a && seen_batt == 50 && seen_wifi == 1);
    state_watch_status(b, show_b);
    assert(calls[0] == 1 && calls[1] == 1);

    state_set_status((disc_status_t){ 50, 0, 1, 0 });               /* the same again: silence */
    state_set_status((disc_status_t){ 50, 0, 4096, 0 });            /* yes is yes */
    assert(calls[0] == 1 && calls[1] == 1);
    state_set_status((disc_status_t){ 49, 1, 0, 1 });               /* four values, one call, all new */
    assert(calls[0] == 2 && calls[1] == 2 && seen_batt == 49 && seen_wifi == 0);
    state_set_status((disc_status_t){ 130, 1, 0, 1 });
    assert(seen_batt == 100);
    state_set_status((disc_status_t){ -7, 0, 0, 1 });
    assert(seen_batt == -1 && calls[0] == 4 && calls[1] == 4);

    lv_obj_t *c = lv_obj_create(root);
    state_watch_status(c, show_and_go);
    lv_obj_delete(page);                            /* the page goes, and with it its watcher */
    state_set_status((disc_status_t){ 20, 0, 0, 1 });
    state_set_status((disc_status_t){ 21, 0, 0, 1 });
    assert(calls[1] == 4 && seen_batt == 21 && !lv_obj_is_valid(c));
    /* the clock and the weather line, each with its own watchers */
    assert(!strcmp(state_clock()->time, "--:--") && !state_clock()->date[0] && !state_weather()->line[0]);
    calls[1] = 0;
    b = lv_obj_create(root);
    state_watch_clock(b, show_b);
    assert(calls[1] == 1);
    state_set_clock("14:05", "Mon 28 Dec");
    state_set_clock("14:05", "Mon 28 Dec");
    assert(calls[1] == 2 && !strcmp(state_clock()->time, "14:05"));
    state_set_clock("14:05", "Tue 29 Dec");         /* the date alone is a change too */
    state_set_weather("*  14\xC2\xB0" "C  Partly cloudy");
    assert(calls[1] == 3);
    assert(!strcmp(state_weather()->temp, "*  14\xC2\xB0" "C") && !strcmp(state_weather()->brief, "* 14\xC2\xB0"));
    state_set_weather("*  -3\xC2\xB0" "F  Fog");
    assert(!strcmp(state_weather()->temp, "*  -3\xC2\xB0" "F") && !strcmp(state_weather()->brief, "* -3\xC2\xB0"));
    state_set_weather("");                          /* switched off */
    assert(!state_weather()->temp[0] && !state_weather()->brief[0]);

    /* the song: silence until the player was asked, then as the others */
    calls[1] = 0;
    b = lv_obj_create(root);
    state_watch_song(b, show_b);
    assert(calls[1] == 0);
    state_set_song(&(disc_song_t){ 0 });            /* "no song" is an answer too */
    assert(calls[1] == 1);
    disc_song_t song = { .have = 1, .title = "Title", .artist = "Artist", .path = "/a.flac" };
    state_set_song(&song);
    state_set_song(&song);
    assert(calls[1] == 2 && !strcmp(state_song()->title, "Title"));
    strcpy(song.path, "/b.flac");                   /* another file with the same tags */
    state_set_song(&song);
    assert(calls[1] == 3);
    state_watch_song(root, show_b);                 /* built late */
    assert(calls[1] == 4);

    /* playing or paused, and the button after a tap that came to nothing */
    calls[1] = 0;
    state_watch_play(b, show_b);
    state_set_play(0, 0);
    assert(calls[1] == 1);
    state_set_play(0, 1);
    assert(calls[1] == 2 && !state_play()->playing && state_play()->icon);
    state_set_play(0, 0);
    assert(calls[1] == 3 && !state_play()->icon);

    puts("ok");
    return 0;
}
