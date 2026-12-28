/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The way in for tests/robot.py: what is on the screen and where, over a socket. Only the test build has it (make robot): the linker
 * puts it around lv_timer_handler there, and nothing in the interface knows of it. So it can't be open on a Disc.
 *
 *   state        the screen, and whether anything still moves
 *   list         everything that can be touched, one object a line
 *   see ID       scrolls to that object
 *   show N       opens screen N, as the interface does itself
 *   home         back to the first screen
 *
 * Touching is not done here: robot.py uses the touch panel, like a finger. */
#include "lvgl/lvgl.h"
#include "lvgl/src/display/lv_display_private.h"
#include "../controls.h"
#include "../screens.h"
#include "../screenmgr.h"
#include "../theme.h"
#include "../theme_kit.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

uint32_t __real_lv_timer_handler(void);
int __wrap_ui_set_source_mode(int mode);
static int srv = -1, con = -1;
static char in[256];
static size_t in_n;
static char *out;
static size_t out_n, out_cap;
static long longest;                                       /* ms between two rounds of the main loop, since last asked */

static long now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static void say(const char *fmt, ...) {
    va_list a;
    char b[1024];
    va_start(a, fmt);
    int n = vsnprintf(b, sizeof b, fmt, a);
    va_end(a);
    if (n < 0) return;
    if (n >= (int)sizeof b) n = sizeof b - 1;
    if (out_n + (size_t)n + 1 > out_cap) {
        out_cap = (out_n + (size_t)n + 1) * 2;
        out = realloc(out, out_cap);
        if (!out) abort();
    }
    memcpy(out + out_n, b, (size_t)n);
    out_n += (size_t)n;
}
/* the words in an object, on one line */
static void words(lv_obj_t *o, char *b, size_t cap, int depth) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(o, &lv_label_class)) {
        size_t n = strlen(b);
        for (const char *s = lv_label_get_text(o); s && *s && n + 2 < cap; s++) b[n++] = (unsigned char)*s < ' ' ? ' ' : *s;
        if (n + 2 < cap) b[n++] = ' ';
        b[n] = 0;
    }
    if (depth < 6) for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) words(lv_obj_get_child(o, (int32_t)i), b, cap, depth + 1);
}
static int inside(int x, int y) {                          /* the glass is round */
    return (x - 180) * (x - 180) + (y - 180) * (y - 180) <= 174 * 174;
}
/* what a finger there would touch: the order LVGL asks in */
static lv_obj_t *under(int x, int y) {
    lv_point_t p = {x, y};
    lv_obj_t *o = lv_indev_search_obj(lv_layer_sys(), &p);
    if (!o) o = lv_indev_search_obj(lv_layer_top(), &p);
    return o ? o : lv_indev_search_obj(lv_screen_active(), &p);
}
/* a point where the object itself is hit, not something in it or over it */
static int spot(lv_obj_t *o, lv_point_t *p) {
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    static const int at[] = {50, 30, 70, 12, 88};
    for (int i = 0; i < 5; i++) for (int j = 0; j < 5; j++) {
        int x = a.x1 + lv_area_get_width(&a) * at[j] / 100, y = a.y1 + lv_area_get_height(&a) * at[i] / 100;
        if (inside(x, y) && under(x, y) == o) {
            p->x = x;
            p->y = y;
            return 1;
        }
    }
    return 0;
}
static int scrolls(lv_obj_t *o) {                          /* in something that can be scrolled, so it may be out of sight */
    for (lv_obj_t *p = lv_obj_get_parent(o); p; p = lv_obj_get_parent(p))
        if (lv_obj_has_flag(p, LV_OBJ_FLAG_SCROLLABLE) && (lv_obj_get_scroll_top(p) > 0 || lv_obj_get_scroll_bottom(p) > 0)) return 1;
    return 0;
}
static void list(lv_obj_t *o, const char *id) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE) && !lv_obj_has_state(o, LV_STATE_DISABLED)) {
        lv_point_t p = {-1, -1};
        int hit = spot(o, &p), more = scrolls(o);
        if (hit || more) {
            char text[160] = "";
            const char *action = ui_action_of(o);
            words(o, text, sizeof text, 0);
            say("%s\t%d\t%d\t%d\t%s\t%d\t%s\n", id, hit, p.x, p.y, action ? action : "", (int)lv_obj_get_event_count(o), text);
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        char sub[96];
        if (snprintf(sub, sizeof sub, "%s.%u", id, (unsigned)i) < (int)sizeof sub) list(lv_obj_get_child(o, (int32_t)i), sub);
    }
}
static lv_obj_t *by_id(const char *id) {
    lv_obj_t *o = *id == 't' ? lv_layer_top() : *id == 'y' ? lv_layer_sys() : lv_screen_active();
    for (id++; o && *id == '.'; ) o = lv_obj_get_child(o, (int32_t)strtol(id + 1, (char **)&id, 10));
    return o;
}
static void command(char *c) {
    if (!strcmp(c, "state")) {
        lv_obj_t *root = screen_get_root(screen_current());
        char text[400] = "", top[200] = "";
        if (root) words(root, text, sizeof text, 0);
        words(lv_layer_top(), top, sizeof top, 0);
        say("%d\t%d\t%d\t%ld\t%d\t%d\t%s\t%s\n", screen_current(), lv_anim_count_running(), theme_preset(), longest, SCR_COUNT, ctl_rot_deg(ctl_rot_get()), text, top);
        longest = 0;
    } else if (!strcmp(c, "list")) {
        list(lv_screen_active(), "s");
        list(lv_layer_top(), "t");
        list(lv_layer_sys(), "y");
    } else if (!strncmp(c, "see ", 4)) {
        lv_obj_t *o = by_id(c + 4);
        if (o) {
            lv_obj_scroll_to_view_recursive(o, LV_ANIM_OFF);
            lv_obj_update_layout(o);
            lv_point_t p = {-1, -1};
            int hit = spot(o, &p);
            say("%d\t%d\t%d\n", hit, p.x, p.y);
        } else say("0\t-1\t-1\n");
    } else if (!strncmp(c, "show ", 5)) {
        int n = atoi(c + 5);
        if (n >= 0 && n < SCR_COUNT) screen_show(n);
    } else if (!strcmp(c, "home")) screen_home();
    else say("what?\n");
    say(".\n");
}
static void serve(void) {
    if (srv < 0) {
        const char *path = getenv("DISCO_ROBOT");
        struct sockaddr_un a = {.sun_family = AF_UNIX};
        if (!path || strlen(path) >= sizeof a.sun_path) return;
        strcpy(a.sun_path, path);
        unlink(path);
        srv = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (srv < 0 || bind(srv, (struct sockaddr *)&a, sizeof a) || listen(srv, 1)) {
            perror("robot");
            exit(9);
        }
    }
    int c = accept4(srv, NULL, NULL, SOCK_CLOEXEC);
    if (c >= 0) {
        if (con >= 0) close(con);
        con = c;
        in_n = 0;
    }
    if (con < 0) return;
    ssize_t n = recv(con, in + in_n, sizeof in - 1 - in_n, MSG_DONTWAIT);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) {
        close(con);
        con = -1;
        return;
    }
    if (n < 0) return;
    in_n += (size_t)n;
    in[in_n] = 0;
    char *e = strchr(in, '\n');
    if (!e) {
        if (in_n == sizeof in - 1) in_n = 0;
        return;
    }
    *e = 0;
    in_n = 0;                                              /* one question at a time */
    out_n = 0;
    command(in);
    for (size_t done = 0; done < out_n; ) {
        ssize_t w = send(con, out + done, out_n - done, MSG_NOSIGNAL);
        if (w <= 0) break;
        done += (size_t)w;
    }
}
/* A working mode restarts the Disc into it, and here that restart never comes: "Restarting" would stay for good. */
int __wrap_ui_set_source_mode(int mode) {
    (void)mode;
    ui_toast("No working modes for the robot");
    return -1;
}
uint32_t __wrap_lv_timer_handler(void) {
    static long last;
    static int busy;
    if (busy) return __real_lv_timer_handler();
    busy = 1;
    long t = now_ms();
    if (last && t - last > longest) longest = t - last;
    last = t;
    serve();
    uint32_t wait = __real_lv_timer_handler();
    busy = 0;
    return wait > 10 ? 10 : wait;
}
