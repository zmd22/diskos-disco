/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The touch driver (lvgl/src/drivers/evdev/lv_evdev.c) with a pipe for the panel: a tap that waited in the queue as a whole
 * still arrives, a swipe stays a swipe, and what was tapped while nobody could look is dropped.
 * cd ui && gcc -Wall -Wextra -fsanitize=address,undefined -DLV_CONF_INCLUDE_SIMPLE -I. -Ilvgl -o /tmp/touch_queue_test tests/touch_queue_test.c && /tmp/touch_queue_test */
#include "../lvgl/src/drivers/evdev/lv_evdev.c"
#include <stdio.h>
#include <stdlib.h>
static lv_evdev_t dev;
static uint32_t now = 5000;
static lv_indev_t *const IN = (lv_indev_t *)&dev;
uint32_t lv_tick_get(void) { return now; }
uint32_t lv_tick_elaps(uint32_t t) { return now - t; }
void *lv_indev_get_driver_data(const lv_indev_t *i) { (void)i; return &dev; }
void lv_indev_set_driver_data(lv_indev_t *i, void *d) { (void)i, (void)d; }
lv_indev_type_t lv_indev_get_type(const lv_indev_t *i) { (void)i; return LV_INDEV_TYPE_POINTER; }
lv_display_t *lv_indev_get_display(const lv_indev_t *i) { (void)i; return NULL; }
int32_t lv_display_get_offset_x(const lv_display_t *d) { (void)d; return 0; }
int32_t lv_display_get_offset_y(const lv_display_t *d) { (void)d; return 0; }
int32_t lv_display_get_horizontal_resolution(const lv_display_t *d) { (void)d; return 360; }
int32_t lv_display_get_vertical_resolution(const lv_display_t *d) { (void)d; return 360; }
lv_indev_t *lv_indev_create(void) { return NULL; }
void lv_indev_set_type(lv_indev_t *i, lv_indev_type_t t) { (void)i, (void)t; }
void lv_indev_set_read_cb(lv_indev_t *i, lv_indev_read_cb_t c) { (void)i, (void)c; }
void lv_indev_delete(lv_indev_t *i) { (void)i; }
void *lv_malloc_zeroed(size_t n) { return calloc(1, n); }
void lv_free(void *p) { free(p); }
void lv_memset(void *d, uint8_t v, size_t n) { memset(d, v, n); }

static int w, bad;
static void ev(int type, int code, int v) {
    struct input_event e = { .type = (unsigned short)type, .code = (unsigned short)code, .value = v };
    if (write(w, &e, sizeof e) != sizeof e) abort();
}
static void move(int x, int y) { ev(EV_ABS, ABS_MT_POSITION_X, x); ev(EV_ABS, ABS_MT_POSITION_Y, y); }
static void syn(void) { ev(EV_SYN, SYN_REPORT, 0); }
static void down(int x, int y) { ev(EV_ABS, ABS_MT_TRACKING_ID, 7); ev(EV_KEY, BTN_TOUCH, 1); move(x, y); syn(); }
static void drag(int x, int y) { move(x, y); syn(); }
static void up(void) { ev(EV_ABS, ABS_MT_TRACKING_ID, -1); ev(EV_KEY, BTN_TOUCH, 0); syn(); }
/* the next read gives this, "more" says whether another should follow at once */
static void want(const char *what, int state, int x, int y, int more) {
    lv_indev_data_t d = { 0 };
    now += 30;
    _evdev_read(IN, &d);
    int ok = d.state == (lv_indev_state_t)state && d.point.x == x && d.point.y == y && lv_evdev_has_more(IN) == more && !d.continue_reading;
    printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) printf("     state %d at %d,%d more %d\n", d.state, (int)d.point.x, (int)d.point.y, lv_evdev_has_more(IN));
    bad += !ok;
}
enum { UP = LV_INDEV_STATE_RELEASED, DOWN = LV_INDEV_STATE_PRESSED };
int main(void) {
    int p[2];
    if (pipe(p)) return 2;
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    dev = (lv_evdev_t){ .fd = p[0], .max_x = 359, .max_y = 359 };
    w = p[1];
    want("nothing yet", UP, 0, 0, 0);
    down(50, 60); up();
    want("a whole tap in the queue: first the press, where it was", DOWN, 50, 60, 1);
    want("then the lift", UP, 50, 60, 1);
    want("then nothing", UP, 50, 60, 0);
    down(10, 20); up(); down(200, 210); up();
    want("two taps: press", DOWN, 10, 20, 1);
    want("lift", UP, 10, 20, 1);
    want("second press", DOWN, 200, 210, 1);
    want("second lift", UP, 200, 210, 1);
    want("quiet", UP, 200, 210, 0);
    down(20, 180); drag(80, 180); drag(150, 180); drag(300, 182); up();
    want("a whole flick: press where it began", DOWN, 20, 180, 1);
    want("still down where it ended", DOWN, 300, 182, 1);
    want("lift", UP, 300, 182, 1);
    want("quiet", UP, 300, 182, 0);
    down(100, 100);
    want("a normal touch: press", DOWN, 100, 100, 1);
    drag(101, 100); drag(105, 100);
    want("moves in one go", DOWN, 105, 100, 0);
    up();
    want("lift", UP, 105, 100, 1);
    down(1, 1); up(); down(2, 2); up();
    now += 1500;
    want("taps from a long pause are dropped", UP, 2, 2, 0);
    down(3, 3); up();
    lv_evdev_forget(IN);
    want("a forgotten tap doesn't come back", UP, 3, 3, 0);
    down(4, 4);
    lv_evdev_forget(IN);
    want("a finger that stays down does", DOWN, 4, 4, 0);
    drag(90, 4); up();
    want("its move", DOWN, 90, 4, 1);
    lv_evdev_forget(IN);
    want("a lift that was owed when forgetting", UP, 90, 4, 0);
    printf(bad ? "%d failed\n" : "all passed\n", bad);
    return bad != 0;
}
