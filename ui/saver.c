/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The screensaver. What shows is, in this order: the GIF (gif_saver.c), the chosen style (saver_style.c), or the theme's
 * own standby. The first two lie over the theme's, which is built only once it is needed.
 * Any touch wakes (main.c). */
#include "gif_saver.h"
#include "saver_style.h"
#include "screenmgr.h"
#include "simple_theme.h"
#include "null_theme.h"
#include "screens.h"
#include "braun.h"
#include "own_theme.h"
#include "theme.h"
#include "classic.h"
#include "ipc.h"
#include "theme_kit.h"
#include "braun_saver.h"
#include "disco_saver.h"
#include "zune_saver.h"
#include <stdio.h>
#include <string.h>

static int g_theme_built;
static lv_obj_t *g_root;

static void theme_create(lv_obj_t *root) {
    g_theme_built = 1;
    if (th_null()) null_saver_create(root);
    else if (own_theme()) own_theme()->saver_create(root);
    else if (th_disco_family()) dsaver_create(root);     /* Disco: the Music screen at rest */
    else if (th_braun()) bsaver_create(root);
    else if (th_zune()) zsaver_create(root);
    else if (th_classic()) csaver_create(root);
}
void saver_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(SCRIM), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    if (!gif_saver_chosen() && saver_style_get() == SAVER_THEME) theme_create(root);
}
/* The screensaver has opened: what lies over the theme's own. */
void saver_entered(lv_obj_t *root) {
    g_root = root;
    gif_saver_show(root);
    if (!gif_saver_on()) saver_style_show(root);
    if (gif_saver_on() || saver_style_on() || g_theme_built) return;
    theme_create(root);                                  /* the setting changed, or the GIF can't be shown */
    ui_screen_built(SCR_SAVER);
    kit_pass(root);
}
void saver_left(void) {
    gif_saver_hide();
    saver_style_hide();
}
/* The GIF and the record are pictures to look at: they keep the user's brightness instead of the clocks' low one. The
 * screen still goes off after the screen-off delay. */
int saver_wants_bright(void) {
    if (gif_saver_on()) return 1;
    if (saver_style_on()) return saver_style_bright();
    return th_zune();                                    /* Zune's lock screen stays readable until Screen Off */
}
void saver_set_accent(lv_color_t c) {
    (void)c;
    saver_style_accent();
}
void saver_vinyl_spin(int want) {
    saver_style_spin(want);
}

int saver_mode_active(void) {
    int m = ui_get_source_mode();
    return m >= 1 && m <= 3;                             /* USB DAC, BT DAC, USB storage */
}
int saver_song(long *pos_ms, long *dur_ms, int *playing) {
    int m = ui_get_source_mode();
    if (m == 2) {
        bt_track_t t;
        if (!bt_peer_song(&t) || t.dur_ms <= 0) return 0;
        *pos_ms = t.pos_ms < 0 ? 0 : t.pos_ms;
        *dur_ms = t.dur_ms;
        *playing = t.playing;
        return 1;
    }
    if (m != 0 && m != 5) return 0;
    track_state_t st;
    ipc_get_state(&st);
    if (!st.have_track || (m == 5 && st.duration_ms <= 0)) return 0;
    *pos_ms = st.position_ms;
    *dur_ms = st.duration_ms;
    *playing = ui_is_playing();
    return 1;
}
/* Outside Playback the screensaver shows the mode on line 1 (with rate or codec) and the song, if known, on line 2.
 * Back in Playback it shows the current song again. */
static void saver_put(const char *title, const char *artist);
static void saver_mode_sync(void)
{
    static int was;
    static char last[240];
    int on = saver_mode_active();
    if (!on && !was) return;
    was = on;
    if (on) {
        char l1[32], l2[200], now[240];
        modes_saver_lines(ui_get_source_mode(), l1, sizeof l1, l2, sizeof l2);
        snprintf(now, sizeof now, "%s\n%s", l1, l2);
        if (strcmp(now, last)) {
            snprintf(last, sizeof last, "%s", now);
            saver_put(l1, l2);
        }
        return;
    }
    last[0] = 0;
    track_state_t st;
    ipc_get_state(&st);
    saver_put(st.have_track ? st.title : NULL, st.have_track ? st.artist : NULL);
}
void saver_show_sync(void) {
    if (screen_built(SCR_SAVER)) saver_mode_sync();
}

void saver_set_clock(const char *t, const char *date) {
    int gif = gif_saver_on();
    gif_saver_clock(t);
    saver_style_clock(t, date);
    if (!screen_built(SCR_SAVER)) return;
    if (gif && !gif_saver_on()) saver_entered(g_root);   /* it turned out to be damaged further in */
    if (screen_current() == SCR_SAVER) saver_mode_sync();   /* keep rate, codec and song up to date */
    if (!g_theme_built) return;
    if (th_null()) null_saver_clock(t, date);
    else if (own_theme()) own_theme()->saver_clock(t, date);
    else if (th_disco_family()) dsaver_set_clock(t);
    else if (th_braun()) bsaver_set_clock(t);
    else if (th_zune()) zsaver_set_clock(t);
    else if (th_classic()) csaver_set_clock(t, date);
}
void saver_set_weather(const char *text) {
    saver_style_weather(text);
    if (!g_theme_built) return;
    if (th_null()) null_saver_weather(text);
    else if (th_disco_family() && !own_theme()) dsaver_set_weather(text);
    else if (th_braun()) bsaver_set_weather(text);
}

/* Outside Playback, a song update redraws the mode lines instead of showing the local song. */
void saver_set_track(const char *title, const char *artist) {
    if (!screen_built(SCR_SAVER)) return;
    if (!saver_mode_active()) saver_put(title, artist);
    else if (screen_current() == SCR_SAVER) saver_mode_sync();
}
static void saver_put(const char *title, const char *artist) {
    saver_style_track(title, artist);
    if (!g_theme_built) return;
    if (th_null()) null_saver_track(title, artist);
    else if (own_theme()) own_theme()->saver_track(title, artist);
    else if (th_disco_family()) dsaver_set_track(title, artist);
    else if (th_braun()) bsaver_set_track(title, artist);
    else if (th_zune()) zsaver_set_track(title, artist);
    else if (th_classic()) csaver_set_track(title, artist);
}
