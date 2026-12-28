/* SPDX-License-Identifier: GPL-3.0-or-later */
/* state.c with the real LVGL: who is told what, and when. Built and run by state_test.py. */
#include "state.h"
#include <assert.h>
#include <stdio.h>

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
    puts("ok");
    return 0;
}
