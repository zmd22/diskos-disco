/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Sendspin as the output: the switch, and the two volumes. The helper does the sending (ss_source.h), the small library in the
 * player copies the music for it and keeps the Disc's own output silent (discfw/soundtap), and all of Disco works as always.
 *
 * The volume keys then set how loud the speakers are, or the sent sound where they can't be set (src_volume in ss_source.h).
 * That has nothing to do with how loud somebody wants it in the headphones, so each has its own level, and the headphones' one
 * is back before a sound comes out of them.
 *
 * discsys keeps one level per output and saves the sent one under whatever is connected meanwhile. So g_owed remembers the
 * real level of every output that was in use while sending, and it is set as soon as that output plays for itself again. */
#include "ma.h"
#include "config.h"
#include "discfw.h"
#include "ipc.h"
#include "screens.h"
#include "sendsign.h"
#include "soundtap.h"
#include <fcntl.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PLAYED_OUT_MS 1500                                 /* what is on its way to the headphones when the switch is used */

static sendtap_t *g_tap;
static lv_timer_t *g_later;
typedef struct {
    char out[24];                                          /* "dac", "spdif", "usb", "bt.<address>" */
    int vol;
} owed_t;
static owed_t g_owed[8];                                   /* saved as ma_owed, "dac=40 usb=60" */
static int g_owed_n;
static _Atomic int g_owed_first;                           /* a bit for every first letter in g_owed, for the link's thread */
static char g_out[24];                                     /* the output the last tick saw */
static _Atomic int g_moved;                                /* another output: its own level is not meant for the speakers */
static uint32_t g_speaker;                                 /* the speakers' volume, as last taken over */
static int g_level = -1;                                   /* of the sent sound, as last seen */
static int g_test = -1;                                    /* host renders force a state */

static int tap_open(void) {
    if (g_tap) return 1;
    /* never cut short or removed: the player may have it mapped from before this program was restarted */
    int fd = open(SENDTAP_FILE, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    void *m = MAP_FAILED;
    if (fd >= 0 && ftruncate(fd, sizeof *g_tap) == 0) m = mmap(NULL, sizeof *g_tap, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fd >= 0) close(fd);
    if (m == MAP_FAILED) return 0;
    g_tap = m;
    g_tap->magic = SENDTAP_MAGIC;
    return 1;
}
int ma_send_supported(void) {
    static int have = -1;
    if (g_test >= 0) return 1;
    if (have < 0) have = ON_DISCFW && access(SOUNDTAP_LIB, R_OK) == 0;
    return have;
}
int ma_send_is_on(void) {
    return g_test >= 0 ? g_test > 0 : ON_DISCFW && cfg_get_int("ma_send", 0);
}
int ma_send_unlimited(void) {                              /* the player's thread asks: Max Volume is for the headphones */
    return g_tap && g_tap->on == 2;
}
static int owed_find(const char *out) {
    for (int i = 0; i < g_owed_n; i++)
        if (!strcmp(g_owed[i].out, out)) return i;
    return -1;
}
static void owed_changed(int save) {
    char t[sizeof g_owed / sizeof *g_owed * (sizeof g_owed[0].out + 5) + 1] = "";
    int n = 0, bits = 0;
    for (int i = 0; i < g_owed_n; i++) {
        n += snprintf(t + n, sizeof t - (size_t)n, "%s%s=%d", i ? " " : "", g_owed[i].out, g_owed[i].vol);
        bits |= 1 << (g_owed[i].out[0] - 'a');
    }
    atomic_store(&g_owed_first, bits);
    if (save) cfg_set_str("ma_owed", t);
}
static void owed_load(void) {
    char t[256];
    snprintf(t, sizeof t, "%s", cfg_get_str("ma_owed", ""));
    for (char *p = strtok(t, " "); p && g_owed_n < (int)(sizeof g_owed / sizeof *g_owed); p = strtok(NULL, " ")) {
        owed_t *o = &g_owed[g_owed_n];
        if (sscanf(p, "%23[a-zA-Z0-9.:]=%d", o->out, &o->vol) == 2 && o->out[0] >= 'a' && o->out[0] <= 'z') g_owed_n++;
    }
    owed_changed(0);
}
static void owed_add(const char *out, int vol) {           /* the first one counts: later it is the sent sound's level */
    if (!out[0] || owed_find(out) >= 0) return;
    if (g_owed_n == (int)(sizeof g_owed / sizeof *g_owed)) memmove(g_owed, g_owed + 1, (size_t)--g_owed_n * sizeof *g_owed);
    snprintf(g_owed[g_owed_n].out, sizeof g_owed[0].out, "%s", out);
    g_owed[g_owed_n++].vol = vol;
    owed_changed(1);
}
static void out_now(char *out, int cap) {                  /* "" while unknown, and in the modes that play something else */
    discfw_state_t d;
    discfw_bt_t b;
    discfw_get_state(&d);
    out[0] = 0;
    if (d.volume_pct < 0 || strcmp(d.mode, "player")) return;
    if (!strcmp(d.out, "bt")) {
        discfw_bt_get(&b);
        snprintf(out, (size_t)cap, "bt.%s", b.mac);
    } else snprintf(out, (size_t)cap, "%s", !strcmp(d.out, "dac") && cfg_get_int("spdif", 0) ? "spdif" : d.out);
}
static void later(void (*what)(lv_timer_t *)) {
    if (g_later) lv_timer_delete(g_later);
    g_later = lv_timer_create(what, PLAYED_OUT_MS, NULL);
}
static void later_done(void) {
    lv_timer_delete(g_later);
    g_later = NULL;
}
static void level_tell(int pct) {
    if (pct >= 0) g_tap->level = (uint32_t)pct + 1;
}
static void loud_cb(lv_timer_t *t) {                       /* the headphones are silent now: the level of the sent sound */
    (void)t;
    if (!g_out[0]) return;                                 /* just started: not before the output is known */
    later_done();
    track_state_t st;
    ipc_get_state(&st);
    owed_add(g_out, st.volume);
    g_tap->on = 2;
    if (!g_tap->speaker || g_level < 0) g_level = VOL_MAX;  /* the sound as it is, until the speakers' volume is known */
    ui_set_volume(g_level);
    level_tell((g_level * 100 + VOL_MAX / 2) / VOL_MAX);
    atomic_store(&g_moved, 0);
    cfg_set_int("ma_send_new", 0);
}
static void local_cb(lv_timer_t *t) {                      /* the output's own level is back: it may sound again */
    (void)t;
    later_done();
    int i = owed_find(g_out);
    if (i >= 0) {
        memmove(g_owed + i, g_owed + i + 1, (size_t)(--g_owed_n - i) * sizeof *g_owed);
        owed_changed(1);
    }
    g_tap->on = 0;
}
static void own_level(void) {                              /* silent, then the output's own level, then sound */
    int i = owed_find(g_out);
    if (i < 0 && !g_tap->on) return;
    g_tap->on = 1;
    if (i >= 0) ui_set_volume(g_owed[i].vol);
    later(local_cb);
}
void ma_send_volume_seen(void) {                           /* the link's thread: silent before a sent level reaches the headphones */
    static char last;
    discfw_state_t d;
    discfw_get_state(&d);
    char first = d.out[0];
    int bits = atomic_load(&g_owed_first);
    if (first != last && g_tap && !g_tap->on && first >= 'a' && first <= 'z' &&
        (bits & (1 << (first - 'a') | (first == 'd' ? 1 << ('s' - 'a') : 0)))) g_tap->on = 1;
    if (last && first != last) atomic_store(&g_moved, 1);
    if (g_tap && g_tap->on == 2 && !atomic_load(&g_moved)) level_tell(d.volume_pct);
    last = first;
}
void ma_send_tick(void) {
    if (!g_tap || g_test >= 0) return;
    char out[sizeof g_out];
    track_state_t st;
    ipc_get_state(&st);
    out_now(out, sizeof out);
    if (!out[0]) return;
    int moved = strcmp(out, g_out) != 0;
    if (moved) snprintf(g_out, sizeof g_out, "%s", out);
    if (ma_send_is_on()) {
        if (moved && (owed_find(out) < 0 || g_level >= 0)) {   /* not after a restart: the sent level is still set */
            later(loud_cb);
        } else if (!g_later) {
            atomic_store(&g_moved, 0);
            uint32_t v = g_tap->speaker;
            int pct = (int)(v & 255) - 1;
            if (v != g_speaker && pct >= 0 && pct <= 100) {        /* the Disc shows what they have */
                st.volume = (pct * VOL_MAX + 50) / 100;
                ui_set_volume(st.volume);
            }
            g_speaker = v;
            g_level = st.volume;
        }
    } else if (moved || (g_tap->on && !g_later)) own_level();
}
void ma_send_set_on(int on) {
    if (!on == !ma_send_is_on() || (on && !ma_send_supported())) return;
    track_state_t st;
    ipc_get_state(&st);
    if (on) {
        if (!tap_open()) {
            ui_toast("Couldn't switch");
            return;
        }
        if (ma_is_on()) ma_set_on(0);
        out_now(g_out, sizeof g_out);
        if (st.volume_seq) owed_add(g_out, st.volume);
        level_tell(100);
        g_level = -1;
        g_tap->speaker = g_speaker = 0;
        cfg_set_int("ma_send_new", 1);                     /* out of another working mode the Disc restarts before loud_cb */
        g_tap->on = 1;
        cfg_set_int("ma_send", 1);
        ma_helper(1);
        later(loud_cb);
        if (!wifi_radio_live()) ui_toast("Wi-Fi is off - turn it on for Sendspin");
    } else {
        g_level = -1;
        cfg_set_int("ma_send", 0);
        ma_helper(0);
        if (tap_open()) own_level();
    }
}
void ma_send_boot(void) {                                  /* before anything can play; the ticks do the rest once the output is known */
    if (!ON_DISCFW) return;
    owed_load();
    if (ma_send_is_on() && (!ma_send_supported() || !tap_open())) cfg_set_int("ma_send", 0);
    if (ma_send_is_on()) {
        g_tap->on = 2;
        if (cfg_get_int("ma_send_new", 0)) later(loud_cb);
    } else if ((g_owed_n || access(SENDTAP_FILE, F_OK) == 0) && tap_open() && g_owed_n) g_tap->on = 1;
}
int ma_send_state(char *who, int cap) {
    if (who && cap > 0) who[0] = 0;
    if (g_test >= 0) return g_test;
    return ma_send_is_on() ? ma_helper_state(who, cap) : 0;
}
void ma_test_send(int state) {
    g_test = state;
    send_sign_sync();
}
