/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "state.h"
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
    lv_subject_add_observer_obj(subject(&g_status_subject), watcher, widget, (void *)show);
}
