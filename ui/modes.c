/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screenmgr.h"
#include "simple_theme.h"
#include "screens.h"
#include "braun.h"

#include <string.h>
#include "orbit.h"
#include "classic.h"
#include "theme.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include "ipc.h"
#include "theme_kit.h"
#include "modes.h"
#include "config.h"
#include "discfw.h"
#include "ma.h"
#include "disco.h"
#include "anim.h"
#include <unistd.h>
#include <glob.h>
#include <math.h>
#include <ctype.h>
#include "zune_dial.h"

/* Working Mode (audio source) picker - mirrors stock's "Working mode" list. Tapping a mode replays
 * the captured V2.28 switch sequence via ui_set_source_mode() and marks it selected.
 * 0=Local 1=USB-DAC 2=BT-Receiving 3=USB-Storage. The fifth row, USB Audio (stock's "USB AUDIO"), is an OUTPUT
 * route of the Local source (the Disc feeds an external USB DAC), not a source mode: see the output section. */

typedef struct {
    const char *l1, *l2, *glyph;
    int mode;
} modeinfo_t;
/* 2x3 grid. `mode` is the index ui_set_source_mode() takes; grid order is presentation only.
 * Row 1: Local / USB DAC / BT DAC   Row 2: BT streaming / AirPlay / USB storage
 * BT streaming (4) and AirPlay (5) use the V2.40-verified 0657 values 07 and 0A. */
#define ROW_SENDSPIN 6     /* discfw only: Playback with Sendspin on (ma.c), not a mode the player knows; takes AirPlay's place */
#ifdef DISKOS_DISCFW
#define ROW_SENDOUT 7      /* discfw only: Playback, its sound sent to Music Assistant's speakers (ma_send_...) */
#define MODE4_NAME "Sendspin In"
#define MODE7_NAME , "Sendspin Out"
#define MODE7 { "Sendspin", "Out", LV_SYMBOL_VOLUME_MAX, ROW_SENDOUT },
#define MODE4 { "Sendspin", "In", LV_SYMBOL_WIFI, ROW_SENDSPIN }
#else
#define ROW_SENDOUT 7
#define MODE4_NAME "AirPlay"
#define MODE7_NAME
#define MODE7
#define MODE4 { MODE4_NAME, "", DISKOS_SYMBOL_AIRPLAY, 5 }
#endif
static const modeinfo_t MODES[] = {
    { "Playback", "",         LV_SYMBOL_SD_CARD,    0 },
    { "USB",     "DAC",       LV_SYMBOL_USB,        1 },
    { "BT",      "DAC",       LV_SYMBOL_BLUETOOTH,  2 },
    { "BT",      "streaming", LV_SYMBOL_VOLUME_MAX, 4 },
    MODE4,
    { "USB",     "storage",   LV_SYMBOL_DRIVE,      3 },
    { "USB-C",   "out",       LV_SYMBOL_AUDIO,      100 },   /* ROW_USB_AUDIO: Playback through an external USB DAC */
    MODE7
};
#define N_MODES ((int)(sizeof(MODES)/sizeof(MODES[0])))
/* the one icon per working mode, used by every theme's Working mode screen and the Quick Settings Mode toggle */
const char *modes_glyph(int mode) {
    for (int i = 0; i < N_MODES; i++) if (MODES[i].mode == mode) return MODES[i].glyph;
    return MODES[0].glyph;
}
/* Sendspin Out wears the sign that stands before the title while it is on (sendsign.c) */
static void sendout_icon(int slot, lv_obj_t *icon, int size) {
    if (ON_DISCFW && slot == 7) disco_vec_icon(icon, "@sendspin", size);
}
/* the working mode as this screen names it */
int modes_current(void) {
    int m = ui_get_source_mode();
    return !ON_DISCFW || m ? m : ma_is_on() ? ROW_SENDSPIN : ma_send_is_on() ? ROW_SENDOUT : 0;
}
#define ROW_USB_AUDIO 100 /* USB-C out (an output route of Playback, not a source mode); not 4 (= BT streaming's mode) */

/* OUTPUT-ROUTE-BEGIN */
/* Output route: Internal DAC / SPDIF / USB Audio (USB output is exposed by Zune; SPDIF remains test-only).
 * Stock V2.57 (mq_ui_257.dis):
 *   Settings SPDIF toggle (0x480510 -> 0x464f0c):  0666 <6|4>, 0657 8                       (no 0642, no sleep)
 *   Working Mode callback 0x46bbac (200 ms one-shot): internal/SPDIF (0x46bd28): 0666 <6|4>, usleep 65 ms, 0642 0, 0657 8
 *                                                    USB AUDIO (0x46bd90):       0666 3, 0642 5, 0657 8
 * 0666 payloads are the player's out modes (mq_player_257 set_out_device 0x47bf24): 6 local analog, 4 SPDIF_TX, 3
 * USB_HOST. The player's 0666 handler (0x4f1294) closes the player and re-inits the output; 0657 8 then sets
 * LOCALPLAYER again, so a 0666 not followed by 0657 8 leaves NO_WORK_MODE (dead player). Stock sends no pause;
 * diskOS does (0666 into a live stream killed mq_player, scratch/device-runs/sacd-hang-0929): a switch is pause ->
 * PCM proven quiet for OUT_QUIET_MS -> route -> work mode -> resume. Leaving USB audio always uses the full sequence
 * (0642 0 drops the host request). USB_HOST needs the USB DAC card (else the player uses a silent USB_HOST_NULL
 * sink, 0x47c040), so diskOS waits for enumeration, then rebinds the real sink before resuming.
 * If a send fails after the route moved, the internal sequence is retried until it fully lands on a live player
 * connection (recovery-pending: every play/route/source command is refused meanwhile). */
#ifndef OUT_PCM_GLOB
#define OUT_PCM_GLOB "/proc/asound/card*/pcm*p/sub*/status"
#endif
#ifndef OUT_USB_CARD
#define OUT_USB_CARD "/proc/asound/card1"   /* existing player USB_HOST routing expects card1; device validation is still required */
#endif
#define OUT_QUIET_MS 500
#define OUT_WAIT_MS  3000
#define OUT_WORKMODE "0657000C0008"
#define OUT_PAUSE    "0201000C0000"
typedef struct {
    const char *route, *gadget;
    unsigned settle_us;
} out_seq_t;
static const out_seq_t OUT_SEQ[3] = {
    { "0666000C0006", "0642000C0000", 65000 },   /* OUT_INTERNAL */
    { "0666000C0004", "0642000C0000", 65000 },   /* OUT_SPDIF */
    { "0666000C0003", "0642000C0005", 0 },       /* OUT_USB */
};
static void modes_ui_refresh(void);
static void osw_tick(lv_timer_t *t);
static void out_resume(int moved);
static int g_out_route = OUT_INTERNAL;
static unsigned g_out_gen = 0;
static struct {
    int target, was_playing, full, usb_wait;
    unsigned gen;
    char path[TRACK_PATH];
    long pos;
    uint32_t t0, quiet0;
    lv_timer_t *tm;
} g_osw;
static int g_rec = 0;
static unsigned g_rec_gen = 0;
static uint32_t g_rec_quiet0;
static lv_timer_t *g_rec_tm = NULL;

static void out_set_state(int r) {
    g_out_route = r;
    g_out_gen = ipc_generation();
    if (simple_cfg_get_int("spdif", 0) != (r == OUT_SPDIF)) simple_cfg_set_int("spdif", r == OUT_SPDIF);   /* the Settings toggle mirrors the real route, never a wish */
}
int modes_output_route(void) {
    if (!ON_DISCFW && g_out_route != OUT_INTERNAL && g_out_gen != ipc_generation()) {
        out_set_state(OUT_INTERNAL);
    }   /* a restarted player is back on the internal DAC */
    return g_out_route;
}
void modes_output_reset(void) {
    if (ON_DISCFW) return;                                 /* the setting is discfw's and outlives the player */
    out_set_state(OUT_INTERNAL);
}
int modes_output_busy(void) {
    return g_osw.tm != NULL || g_rec;
}
/* Route-aware local init. with_gadget (the boot timer): internal/SPDIF send 0642 0 first; USB always pairs 0666 3 with 0642 5. */
int modes_local_init(int with_gadget) {
    int r = modes_output_route();
    if (r != OUT_USB && with_gadget && ipc_send_cmd(OUT_SEQ[r].gadget) < 0) return -1;
    int rc = ipc_send_cmd(OUT_SEQ[r].route) < 0 ? -1 : 0;
    if (rc < 0 && with_gadget) return -1;   /* the boot timer retries the whole init next tick */
    /* the play preamble (with_gadget 0) is best effort like the old inline pair: 0657 8 is attempted whatever 0666 returned */
    if (r == OUT_USB && ipc_send_cmd(OUT_SEQ[r].gadget) < 0) rc = -1;
    if (ipc_send_cmd(OUT_WORKMODE) < 0) rc = -1;
    return rc;
}
/* 1 only when every playback PCM node is readable and none is RUNNING or DRAINING; unreadable / no nodes = not proven */
static int out_pcm_quiet(void) {
    glob_t g = {0};
    int quiet = 1;
    if (glob(OUT_PCM_GLOB, 0, NULL, &g) != 0) {
        globfree(&g);
        return 0;
    }
    for (size_t i = 0; i < g.gl_pathc && quiet; i++) {
        FILE *f = fopen(g.gl_pathv[i], "r");
        char l[96] = "";
        if (!f) {
            quiet = 0;
            break;
        }
        if (!fgets(l, sizeof l, f)) l[0] = 0;
        fclose(f);
        l[strcspn(l, "\r\n")] = 0;
        static const char *const safe[] = {"closed", "state: OPEN", "state: SETUP", "state: PREPARED", "state: XRUN", "state: PAUSED", "state: SUSPENDED", "state: DISCONNECTED"};
        int known = 0;
        for (unsigned k = 0; k < sizeof safe/sizeof *safe; k++) if (!strcmp(l, safe[k])) known = 1;
        if (!known) quiet = 0;
    }
    globfree(&g);
    return quiet;
}
/* Keep the existing card1 routing assumption; hardware validation must confirm it.
 * Require a USB identity AND a playback PCM there;
 * an input-only USB microphone, stale directory or another card is not proof this route can play. */
static int out_usb_card_ok(void) {
    char p[512], id[32];
    snprintf(p, sizeof p, "%s/usbid", OUT_USB_CARD);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    int read = fgets(id, sizeof id, f) != NULL;
    fclose(f);
    if (!read) return 0;
    id[strcspn(id, "\r\n")] = 0;
    if (strlen(id) != 9 || id[4] != ':') return 0;
    for (int i = 0; i < 9; i++) if (i != 4 && !isxdigit((unsigned char)id[i])) return 0;
    snprintf(p, sizeof p, "%s/pcm*p/sub*/status", OUT_USB_CARD);
    glob_t g = {0};
    int found = 0;
    if (glob(p, 0, NULL, &g) == 0) for (size_t i = 0; i < g.gl_pathc && !found; i++) {
        char status[96] = "";
        FILE *pcm = fopen(g.gl_pathv[i], "r");
        if (!pcm) continue;
        int read_status = fgets(status, sizeof status, pcm) != NULL;
        fclose(pcm);
        if (!read_status) continue;
        status[strcspn(status, "\r\n")] = 0;
        static const char *const ready[] = {"closed", "state: OPEN", "state: SETUP", "state: PREPARED", "state: RUNNING", "state: DRAINING", "state: XRUN", "state: PAUSED", "state: SUSPENDED"};
        for (unsigned k = 0; k < sizeof ready/sizeof *ready; k++) if (!strcmp(status, ready[k])) found = 1;
    }
    globfree(&g);
    return found;
}
/* 0 = whole sequence sent; -1 = the 0666 was refused (nothing changed); -2 = the route moved but the tail failed */
static int out_seq_send(int t, int full) {
    if (ipc_send_cmd(OUT_SEQ[t].route) < 0) return -1;
    if (full) {
        if (OUT_SEQ[t].settle_us) usleep(OUT_SEQ[t].settle_us);
        if (ipc_send_cmd(OUT_SEQ[t].gadget) < 0) return -2;
    }
    if (ipc_send_cmd(OUT_WORKMODE) < 0) return -2;
    return 0;
}
/* recovery-pending: retry the full internal sequence until it lands on the same live player connection */
static void out_rec_clear(void) {
    if (g_rec_tm) {
        lv_timer_del(g_rec_tm);
        g_rec_tm = NULL;
    }
    g_rec = 0;
    g_rec_quiet0 = 0;
}
static void out_recover_tick(lv_timer_t *t) {
    (void)t;
    if (ipc_generation() != g_rec_gen) {
        out_rec_clear();
        out_set_state(OUT_INTERNAL);
        modes_ui_refresh();
        return;
    }   /* a new player initialises itself */
    if (!ipc_is_ready() || ui_is_playing() || !out_pcm_quiet()) {
        g_rec_quiet0 = 0;
        return;
    }
    if (!g_rec_quiet0) {
        g_rec_quiet0 = lv_tick_get() ? lv_tick_get() : 1;
        return;
    }
    if (lv_tick_elaps(g_rec_quiet0) < OUT_QUIET_MS) return;
    g_rec_quiet0 = 0;
    if (out_seq_send(OUT_INTERNAL, 1) == 0) {
        out_rec_clear();
        out_set_state(OUT_INTERNAL);
        ui_toast("Internal DAC restored");
        out_resume(1);
        modes_ui_refresh();
    }
}
static void out_rec_enter(void) {
    /* Keep the last confirmed route; busy/recovery is explicit until the restore sequence succeeds. */
    if (g_rec) return;
    g_rec = 1;
    g_rec_gen = ipc_generation();
    g_rec_quiet0 = 0;
    g_rec_tm = lv_timer_create(out_recover_tick, 500, NULL);
}
/* resume only the same track, and only if the seek and the play toggle were accepted */
static void out_resume(int moved) {
    if (!g_osw.was_playing) return;
    track_state_t st;
    ipc_get_state(&st);
    if (ipc_generation() != g_osw.gen || !st.have_track || strcmp(st.path, g_osw.path) != 0) {
        ui_toast("Output switched - press play");
        return;
    }
    if (moved && g_osw.pos > 0 && ui_seek_to(g_osw.pos) < 0) {
        ui_toast("Couldn't resume - press play");
        return;
    }
    if (!ui_is_playing() && ipc_send_cmd(OUT_PAUSE) < 0) ui_toast("Couldn't resume - press play");   /* toggle: plays again */
}
static int out_run(void) {
    int target = g_osw.target;
    int rc = out_seq_send(target, g_osw.full);
    if (rc == -1) {
        out_set_state(modes_output_route());
        ui_toast("Couldn't switch output");
        out_resume(0);
        modes_ui_refresh();
        return -1;
    }
    if (rc == 0) {
        if (target == OUT_USB) {
            /* Host mode must be requested before the DAC can enumerate. Do not resume or
             * show USB active until its playback PCM has stayed present for 500 ms. */
            g_osw.usb_wait = 1;
            g_osw.t0 = lv_tick_get();
            g_osw.quiet0 = 0;
            g_osw.tm = lv_timer_create(osw_tick, 100, NULL);
            modes_ui_refresh();
            return 0;
        }
        out_set_state(target);
        out_resume(1);
        modes_ui_refresh();
        return 0;
    }
    /* the route moved but the tail failed: back to the internal DAC; never end without 0657 8 landing */
    if (out_seq_send(OUT_INTERNAL, 1) == 0) {
        out_set_state(OUT_INTERNAL);
        ui_toast("Output switch failed - internal DAC restored");
        out_resume(1);
        modes_ui_refresh();
        return -1;
    }
    out_rec_enter();
    ui_toast("Output state uncertain - recovering");
    modes_ui_refresh();
    return -1;
}
static void osw_stop(const char *why, int resume) {
    lv_timer_del(g_osw.tm);
    g_osw.tm = NULL;
    out_set_state(modes_output_route());
    ui_toast(why);
    if (resume) out_resume(0);
    modes_ui_refresh();
}
static void osw_tick(lv_timer_t *t) {
    (void)t;
    track_state_t st;
    ipc_get_state(&st);
    if (g_osw.usb_wait) {
        if (ipc_generation() != g_osw.gen) {
            osw_stop("Player restarted - try again", 0);
            return;
        }
        if (lv_tick_elaps(g_osw.t0) >= 8000) {
            lv_timer_del(g_osw.tm);
            g_osw.tm = NULL;
            /* A late/misbehaving device may have changed PCM state. Restoration
             * must prove silence again instead of reinitialising a live stream. */
            out_rec_enter();
            ui_toast("USB audio not ready - restoring headphones");
            modes_ui_refresh();
            return;
        }
        if (!out_usb_card_ok() || !out_pcm_quiet()) {
            g_osw.quiet0 = 0;
            return;
        }
        if (!g_osw.quiet0) {
            g_osw.quiet0 = lv_tick_get() ? lv_tick_get() : 1;
            return;
        }
        if (lv_tick_elaps(g_osw.quiet0) < OUT_QUIET_MS) return;
        lv_timer_del(g_osw.tm);
        g_osw.tm = NULL;
        /* The first 0666 may have selected USB_HOST_NULL before enumeration. Rebind
         * the proven PCM without re-requesting the host port, then resume. */
        if (out_seq_send(OUT_USB, 0) != 0) {
            if (out_seq_send(OUT_INTERNAL, 1) == 0) {
                out_set_state(OUT_INTERNAL);
                ui_toast("USB audio failed - headphones restored");
                out_resume(1);
            }
            else {
                out_rec_enter();
                ui_toast("USB audio failed - recovering output");
            }
            modes_ui_refresh();
            return;
        }
        out_set_state(OUT_USB);
        ui_toast("USB-C audio connected");
        out_resume(1);
        modes_ui_refresh();
        return;
    }
    if (ipc_generation() != g_osw.gen) {
        osw_stop("Player restarted - try again", 0);
        return;
    }
    if (strcmp(st.path, g_osw.path) != 0) {
        osw_stop("Track changed - try again", 0);
        return;
    }
    if (lv_tick_elaps(g_osw.t0) >= OUT_WAIT_MS) {
        osw_stop("Player is busy - try again", 0);
        return;
    }   /* deadline first: a late tick never routes, even with the hold complete */
    if (ui_is_playing() || !out_pcm_quiet()) g_osw.quiet0 = 0;
    else if (!g_osw.quiet0) g_osw.quiet0 = lv_tick_get() ? lv_tick_get() : 1;
    if (!g_osw.quiet0 || lv_tick_elaps(g_osw.quiet0) < OUT_QUIET_MS) {
        return;
    }
    const char *why = ui_output_blocked();
    if (why) {
        osw_stop(why, g_osw.was_playing);
        return;
    }
    /* USB enumeration is checked after requesting host mode, never as a precondition. */
    lv_timer_del(g_osw.tm);
    g_osw.tm = NULL;
    out_run();
}
static int out_switch(int target, int via_mode) {
    if (target < OUT_INTERNAL || target > OUT_USB) return -1;
    if (ON_DISCFW) {                                       /* discfw moves the sound by itself; only S/PDIF is a choice */
        if (target == OUT_USB) ui_toast("Plug in a USB-C DAC - the sound moves to it");
        else {
            discfw_set("audio.spdif", target == OUT_SPDIF);
            out_set_state(target);
        }
        return target == OUT_USB ? -1 : 0;
    }
    if (modes_output_busy()) {
        ui_toast("Switching...");
        return -1;
    }
    const char *why = ui_output_blocked();
    if (why) {
        out_set_state(modes_output_route());
        ui_toast(why);
        return -1;
    }
    int was_playing = ui_is_playing();
    if (!was_playing && !out_pcm_quiet()) {
        out_set_state(modes_output_route());
        ui_toast("Player is busy - try again");
        return -1;
    }   /* PCM live but not "playing": a pause toggle would START it */
    track_state_t st;
    ipc_get_state(&st);
    memset(&g_osw, 0, sizeof g_osw);
    g_osw.target = target;
    g_osw.was_playing = was_playing;
    g_osw.full = via_mode || target == OUT_USB || modes_output_route() == OUT_USB;   /* Settings toggle = stock's 2-frame form, except to/from USB */
    g_osw.gen = ipc_generation();
    g_osw.pos = st.have_track ? st.position_ms : 0;
    snprintf(g_osw.path, sizeof g_osw.path, "%s", st.have_track ? st.path : "");
    if (was_playing && ipc_send_cmd(OUT_PAUSE) < 0) {
        out_set_state(modes_output_route());
        ui_toast("Player is busy - try again");
        return -1;
    }
    g_osw.t0 = lv_tick_get();
    g_osw.tm = lv_timer_create(osw_tick, 100, NULL);
    modes_ui_refresh();
    return 0;
}
int modes_output_switch(int target) {
    return out_switch(target, 0);
}
int modes_output_mode_switch(int target) {
    return out_switch(target, 1);
}
/* Level-triggered: a missed disconnect during busy/blocked work is retried on a later poll.
 * Never rewrite the route cache or announce success when starting restoration failed. */
void modes_usb_poll(void) {
    if (modes_output_route() != OUT_USB || modes_output_busy() || out_usb_card_ok()) return;
    if (modes_output_mode_switch(OUT_INTERNAL) == 0) ui_toast("USB audio disconnected - restoring headphones");
}
/* OUTPUT-ROUTE-END */
static orbit_t g_orb;                /* six modes orbiting a hub; the hub's ring shows the state */
static int slot_of_mode(int m) {
    for (int i = 0; i < N_MODES; i++) if (MODES[i].mode == m) return i;
    return -1;
}

/* Disco: the modes as rows (the Settings look); BT streaming left out (it's ordinary Bluetooth playback) */
#ifdef DISKOS_DISCFW                                         /* USB-C sound switches by itself, no AirPlay */
static const int DISCO_ORD[] = { 0, 4, 7, 5, 2, 1 };         /* MODES[] slots: Playback, Sendspin In, Sendspin Out, USB storage, BT DAC, USB DAC */
#else
static const int DISCO_ORD[] = { 0, 5, 2, 1, 6, 4 };         /* MODES[] slots: Local, USB storage, BT DAC, USB DAC, USB-C out, AirPlay */
#endif
#define N_DISCO ((int)(sizeof DISCO_ORD / sizeof DISCO_ORD[0]))
/* The grid and orbit themes show every mode in MODES[] order; on discfw all themes show the same, in one order. */
static int list_count(void) {
    return ON_DISCFW && !ma_send_supported() ? N_DISCO - 1 : N_DISCO;
}
static int list_slot(int k) {
    return DISCO_ORD[ON_DISCFW && !ma_send_supported() && k > 1 ? k + 1 : k];
}
static int mode_count(void) {
    return ON_DISCFW ? list_count() : N_MODES;
}
static int mode_slot(int k) {
    return ON_DISCFW ? list_slot(k) : k;
}
static lv_obj_t *g_drow[N_MODES];
/* while a mode changes: the turning-arrows icon spins (instead of a "Switching..." text) */
static void icon_spin(lv_obj_t *l, int on) {
    if (!l) return;
    if (!on) {
        lv_anim_delete(l, anim_obj_rotation_exec);
        lv_obj_set_style_transform_rotation(l, 0, 0);
        return;
    }
    if (lv_anim_get(l, anim_obj_rotation_exec)) return;                       /* already turning */
    lv_obj_update_layout(l);
    lv_obj_set_style_transform_pivot_x(l, lv_obj_get_width(l) / 2, 0);
    lv_obj_set_style_transform_pivot_y(l, lv_obj_get_height(l) / 2, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, l);
    lv_anim_set_exec_cb(&a, anim_obj_rotation_exec);
    lv_anim_set_values(&a, 0, 3600);
    lv_anim_set_duration(&a, 1000);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}
static void disco_paint(int slot, int pending) {
    if (th_classic()) {   /* Graphite: a tick (turning arrows while it switches) right of the active mode */
        for (int i = 0; i < N_MODES; i++) {
            lv_obj_t *r = g_drow[i];
            if (!r) continue;
            lv_obj_t *v = lv_obj_get_child(r, 1);
            int on = i == slot;
            lv_label_set_text(v, on ? (pending ? LV_SYMBOL_REFRESH : LV_SYMBOL_OK) : "");
            icon_spin(v, on && pending);
        }
        return;
    }
    lv_color_t acc = ui_current_accent();
    for (int i = 0; i < N_MODES; i++) {
        lv_obj_t *r = g_drow[i];
        if (!r) continue;
        int on = (i == slot);
        lv_obj_set_style_border_width(r, on ? 2 : 0, 0);
        lv_obj_set_style_border_color(r, acc, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(r, 0), on ? acc : TC(TEXT_SECONDARY), 0);
        lv_obj_t *v = lv_obj_get_child(r, 2);
        lv_label_set_text(v, on ? (pending ? LV_SYMBOL_REFRESH : LV_SYMBOL_OK) : "");
        lv_obj_set_style_text_color(v, acc, 0);
        icon_spin(v, on && pending);                                    /* the arrows turn while it switches */
    }
}
static void zmodes_paint(int slot, int pending);
/* Braun: the modes as push keys with their names - a lamp on the active one, its icon turning while it switches. */
static lv_obj_t *g_b2key[N_MODES], *g_b2lamp[N_MODES], *g_b2ic[N_MODES];
static void b2modes_paint(int slot, int pending) {
    for (int i = 0; i < N_MODES; i++) {
        if (!g_b2key[i]) continue;
        int on = i == slot;
        br_key_on(g_b2key[i], g_b2ic[i], g_b2lamp[i], on);
        icon_spin(g_b2ic[i], on && pending);
        lv_obj_set_style_text_color(lv_obj_get_child(g_b2key[i], 2), on ? TC(CANVAS) : TC(TEXT_SECONDARY), 0);
    }
}
static void b2modes_tap(lv_event_t *e);
static void mark_selected(void);
static void b2modes_create(lv_obj_t *root) {
    static const char *NM[N_MODES] = { "Playback", "USB DAC", "BT DAC", "BT stream", MODE4_NAME, "USB storage", "USB-C out" MODE7_NAME };
    br_face(root);
    ui_header(root, "Working mode");
    for (int k = 0; k < mode_count(); k++) {
        int i = mode_slot(k);
        int col = k % 3, x = 180 + (col - 1) * 96 - 44, y = k < 3 ? 78 : k < 6 ? 162 : 246;   /* the seventh: centred below */
        if (k == 6) x = 180 - 44;
        int wide = mode_count() < 7, six = mode_count() == 6;
        if (wide) {                                                    /* pairs (a fifth stands alone), as wide as the names */
            x = k == 4 && !six ? 180 - 60 : 180 + (k % 2 ? 4 : -124);
            y = six ? 68 + k / 2 * 78 : 72 + k / 2 * 86;
        }
        lv_obj_t *b = g_b2key[i] = lv_button_create(root);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, wide ? 120 : 88, six ? 72 : 80);
        lv_obj_set_style_radius(b, 14, 0);
        br_key(b);
        g_b2ic[i] = br_label(b, MODES[i].glyph, TF(QS_ICON_28), BR_TXT);
        sendout_icon(i, g_b2ic[i], 28);
        lv_obj_align(g_b2ic[i], LV_ALIGN_CENTER, 0, -10);
        g_b2lamp[i] = br_disc(b, wide ? 106 : 74, 13, 3, BR_ACC);
        lv_obj_t *cap = br_label(b, ON_DISCFW && i == 2 ? "Bluetooth DAC" : NM[i], br_font(14, 0), BR_TXT2);
        lv_obj_align(cap, LV_ALIGN_BOTTOM_MID, 0, -8);
        ui_on(b, b2modes_tap, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
        br_keep_tree(b);
    }
    mark_selected();
}
static int orbit_index(int slot) {
    for (int k = 0; k < mode_count(); k++) if (mode_slot(k) == slot) return k;
    return -1;
}
static void paint(int slot, const char *glyph) {
    if (th_braun()) {
        b2modes_paint(slot, glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
        return;
    }
    if (th_zune()) {
        zmodes_paint(slot, glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
        return;
    }   /* slot = orbit index, or -1 for none */
    if ((th_disco_family() || th_null() || th_classic())) {
        disco_paint(slot, glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
        return;
    }
    int pending = (glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
    lv_color_t acc = TC(ACCENT_PRIMARY);
    if (pending) {                                  /* the tapped mode gets a ring; the hub's ring spins */
        orbit_set_pending(&g_orb, orbit_index(slot), acc);
        orbit_hub_set(&g_orb, LV_SYMBOL_REFRESH, acc, "");                /* turning arrows, no text */
        icon_spin(g_orb.hub_icon, 1);
        orbit_hub_ring(&g_orb, ORBIT_RING_SPIN, acc, 0);
        return;
    }
    orbit_set_pending(&g_orb, -1, acc);
    icon_spin(g_orb.hub_icon, 0);
    for (int k = 0; k < mode_count(); k++) orbit_set_on(&g_orb, k, mode_slot(k) == slot, acc);   /* the active mode: filled */
    if (slot >= 0) {
        lv_obj_set_user_data(g_orb.hub_icon, NULL);                       /* no sign, unless this is the mode that has it */
        lv_obj_set_size(g_orb.hub_icon, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        orbit_hub_set(&g_orb, MODES[slot].glyph, acc, "Back");
        sendout_icon(slot, g_orb.hub_icon, 32);
        orbit_hub_ring(&g_orb, ORBIT_RING_FULL, acc, 0);
    }
    else {
        orbit_hub_set(&g_orb, LV_SYMBOL_SD_CARD, TC(TEXT_PRIMARY), "Back");
        orbit_hub_ring(&g_orb, ORBIT_RING_GREY, acc, 0);
    }
}
static void mark_selected_mode(int cur) {
    if (ON_DISCFW && cur == 0) cur = modes_current();
    if (cur == 0 && modes_output_route() == OUT_USB) cur = ROW_USB_AUDIO;   /* Playback out of USB-C: that row is the active one */
    paint(slot_of_mode(cur), LV_SYMBOL_OK);
}
static void mark_selected(void) {
    mark_selected_mode(ui_get_source_mode());
}
static void modes_ui_refresh(void) {
    mark_selected();
}


static void hub_back_cb(lv_event_t *e) {
    (void)e;
    screen_back();
}
static int  cur_mode(void);
static void modeinfo_refresh_and_show(void);
static uint32_t g_last_switch = 0;   /* debounce: a switch takes a few seconds to apply in the player */

/* Pending state: the tapped row shows a "switching" glyph (not the confirmed checkmark) while the
 * gadget switch is in flight - there is no source-mode completion readback, so after the switch
 * window we settle to the selection best-effort (matches the "Switching..." toast). */
static void mark_pending(int m) {
    paint(slot_of_mode(m), LV_SYMBOL_REFRESH);
}

static lv_timer_t *g_settle = NULL;
static int g_pending_mode = -1;   /* the mode a switch is settling to (so reopening the screen keeps showing "switching") */
/* after the switch window, settle to the confirmed mode read from the real USB gadget state,
 * not a blind assumption. If the gadget shows the switch didn't take, reflect reality + say so. */
static void settle_cb(lv_timer_t *t) {
    (void)t;
    if (g_osw.tm) return;
    if (ui_source_switch_pending()) return;
    if (lv_tick_elaps(g_last_switch) < 3200) return;
    lv_timer_del(g_settle);
    g_settle = NULL;
    int intended = g_pending_mode;
    g_pending_mode = -1;
    if (ui_source_switch_failed()) {
        mark_selected_mode(-1);
        return;
    }
    /* Display the actual gadget state (read-only) instead of a blind timer assumption. Do not
     * mutate the intent mirror (g_source_mode) - it also guards coldplug, and a transient mid-transition
     * sample must not flip that guard. */
    int show = (intended >= 0) ? intended : ui_get_source_mode();
    if (intended == ROW_USB_AUDIO) {                                    /* the output route says whether it took */
        mark_selected();
        return;
    }
    if (intended == 0 || intended == 1 || intended == 3) {   /* USB gadget modes are readback-confirmable */
        int actual = ui_detect_source_mode();
        show = actual;
        if (actual != intended) ui_toast("Mode didn't switch");
    }
    /* intended == 2 (BT receiving) is gadget-invisible and needs a phone to connect - no reliable
     * readback here, so show the intent without asserting a false confirmation. */
    mark_selected_mode(show);
    if (show != 0 && screen_current() == SCR_WORKMODE) modeinfo_refresh_and_show();   /* the mode's own screen */
}

static void row_cb(int slot) {                 /* a tap inside a slice (the wheel does the hit-testing) */
    if (slot < 0 || slot >= N_MODES) return;
    int m = MODES[slot].mode;
    /* Serialise: ignore taps while the previous switch is still applying (the player's gadget
     * state-machine is asynchronous). NB we do not early-return on "same mode" - re-issuing must
     * always be allowed so Local works as a recover even if our cached mode is stale. */
    if (g_last_switch && lv_tick_elaps(g_last_switch) < 3000) return;   /* still switching: the arrows are turning */
    g_last_switch = lv_tick_get();
    if (ON_DISCFW && ui_get_source_mode() == 0 && (m == ROW_SENDSPIN || m == ROW_SENDOUT || (m == 0 && modes_current()))) {
        g_last_switch = 0;                                              /* no restart: Sendspin goes on or off right here */
        if (modes_current() != m) {
            if (m == ROW_SENDSPIN) ma_set_on(1);                        /* each ends the other */
            else if (m == ROW_SENDOUT) ma_send_set_on(1);
            else if (ma_is_on()) ma_set_on(0);
            else ma_send_set_on(0);
        }
        mark_selected();
        if (m) screen_show(SCR_MA);
        return;
    }
    if (m == ROW_SENDOUT) {
        ma_send_set_on(1);
        if (ui_set_source_mode(0) != 0) {
            ma_send_set_on(0);
            g_last_switch = 0;
        }
        return;
    }
    if (m == ROW_SENDSPIN) {                                            /* out of another mode: on once the Disc is back in Playback */
        cfg_set_int("ma_on", 1);
        if (ui_set_source_mode(0) != 0) {
            cfg_set_int("ma_on", 0);
            g_last_switch = 0;
        }
        return;
    }
    if (m == ROW_USB_AUDIO || (m == 0 && modes_output_route() == OUT_USB)) {   /* USB-C out: an output route of Playback */
        int to = m == ROW_USB_AUDIO ? OUT_USB : OUT_INTERNAL;
        if (to == OUT_USB && modes_output_route() == OUT_USB && !modes_output_busy()) {
            g_last_switch = 0;                                          /* already there */
            mark_selected();
            return;
        }
        if (modes_output_mode_switch(to) == 0) {
            g_pending_mode = m;
            mark_pending(m);
            if (g_settle) lv_timer_del(g_settle);
            g_settle = lv_timer_create(settle_cb, 500, NULL);
            ui_toast(to == OUT_USB ? "Connecting USB-C audio..." : "Switching to playback");
        } else g_last_switch = 0;
        return;
    }
    if (ui_set_source_mode(m) == 0) {
        g_pending_mode = m;
        mark_pending(m);      /* async switch in flight: show "switching", not a confirmed selection */
        if (g_settle) lv_timer_del(g_settle);
        g_settle = lv_timer_create(settle_cb, 500, NULL);   /* settle to the checkmark after the switch window */
        /* The frames are only queued: the switch completes a moment later. */
        static const char *msg[] = {
            "Switching to playback", "Switching to USB DAC",
            "Switching to Bluetooth receiving", "Switching to USB storage",
            "Bluetooth streaming on", "AirPlay on \xE2\x80\x93 pick the Disc on your device" };
        ui_toast(msg[m]);
    } else g_last_switch = 0;                                  /* refused (the reason was toasted, if any): tappable again */
}

void modes_open(void) {
    screen_need(SCR_WORKMODE);
    if (g_settle && g_pending_mode >= 0) mark_pending(g_pending_mode);  /* a switch is still settling - keep showing it */
    else {
        mark_selected();
        if (cur_mode() != 0) {
            modeinfo_refresh_and_show();
            return;
        }       /* a mode is active: its screen first */
    }
    screen_show(SCR_WORKMODE);
}

static void orbit_row_cb(int k) {
    if (k >= 0 && k < mode_count()) row_cb(mode_slot(k));
}
static void disco_row_cb(lv_event_t *e) {
    row_cb((int)(intptr_t)lv_event_get_user_data(e));
}
static void b2modes_tap(lv_event_t *e) {
    row_cb((int)(intptr_t)lv_event_get_user_data(e));
}
/* Match Shortcuts: five fixed pill rows, with a larger shared header. */
static void squash_modes_create(lv_obj_t *root) {
    disco_title(root, "Working mode");
    static const char *names[N_MODES] = {"Playback", "USB DAC", "Bluetooth DAC", "BT streaming", MODE4_NAME, "USB storage", "USB-C out" MODE7_NAME};
    memset(g_drow, 0, sizeof g_drow);
    for (int k = 0; k < list_count(); k++) {
        int i = list_slot(k);
        /* six rows: Dunkel (its straight column) and Null (its large face) scroll; Squash tightens to fit the panel */
        int roomy = th_dunkel() || th_null();
        int tight = list_count() > 5;
        int y = roomy ? 60 + k * 54 : tight ? 58 + k * 44 : 60 + k * 48, h = roomy ? 50 : tight ? 41 : 44;
        lv_obj_t *r = squash_menu_row_at(root, y, h, MODES[i].glyph, TF(UI_24), names[i], NULL, NULL);
        g_drow[i] = r;
        sendout_icon(i, lv_obj_get_child(r, 0), 24);
        ui_on(r, disco_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
    }
    if (th_dunkel() || th_null()) {                                     /* the last row scrolls up into view */
        lv_obj_add_flag(root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(root, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_pad_bottom(root, 40, 0);
    } else lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    mark_selected();
}
LV_FONT_DECLARE(font_zune_light_32) LV_FONT_DECLARE(font_zune_light_21) LV_FONT_DECLARE(font_zune_regular_14)
#ifdef DISKOS_DISCFW   /* the same five as the other themes: the USB-C output switches by itself, and there is no AirPlay */
#define ZM_N 6
#define ZM_USBC (-1)     /* the tile that is the USB-C output */
static const int ZM_SLOT[ZM_N] = {0, 4, 7, 5, 2, 1};
static const char *const ZM_NAME[ZM_N] = {"playback", "sendspin in", "sendspin out", "storage", "bt dac", "usb dac"};
static const char *const ZM_SUB[ZM_N] = {"local files", "from your server", "to other speakers", "SD card access", "phone audio", "computer audio"};
#else
#define ZM_N 6
#define ZM_USBC 5
static const int ZM_SLOT[ZM_N] = {0, 1, 5, 4, 2, -1};
static const char *const ZM_NAME[ZM_N] = {"playback", "usb dac", "storage", "airplay", "bt receiver", "usb-c out"};
static const char *const ZM_SUB[ZM_N] = {"local files", "computer audio", "SD card access", "wireless audio", "phone audio", "external DAC"};
#endif
static lv_obj_t *g_zm_mark[ZM_N], *g_zm_label[ZM_N], *g_zm_sub[ZM_N];
static void zmodes_paint(int slot, int pending) {
    for (int k = 0; k < ZM_N; k++) {
        if (!g_zm_label[k]) continue;
        int usb = modes_output_route() == OUT_USB;
        int target = g_rec ? OUT_INTERNAL : g_osw.target;
        int output_pending = modes_output_busy() && (usb || target == OUT_USB || g_rec);
        int active = output_pending ? (k == (target == OUT_USB ? ZM_USBC : 0)) : (k == ZM_USBC ? usb : (slot == ZM_SLOT[k] && !(k == 0 && usb)));
        if (output_pending) pending = 1;
        lv_color_t ink = active ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), mark = active ? TC(ACCENT_PRIMARY) : TC(CONTROL_TRACK);
        if (!lv_color_eq(lv_obj_get_style_text_color(g_zm_label[k], 0), ink)) lv_obj_set_style_text_color(g_zm_label[k], ink, 0);
        if (!lv_color_eq(lv_obj_get_style_bg_color(g_zm_mark[k], 0), mark)) lv_obj_set_style_bg_color(g_zm_mark[k], mark, 0);
        const char *sub = active ? (pending ? "switching..." : "active") : ZM_SUB[k];
        if (strcmp(lv_label_get_text(g_zm_sub[k]), sub)) lv_label_set_text(g_zm_sub[k], sub);
    }
}
static void zm_tap(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= ZM_N) return;
    if (k == ZM_USBC) {
        if (g_settle) {
            ui_toast("Working mode is switching");
            return;
        }
        if (modes_output_route() == OUT_USB && !modes_output_busy()) return;
        if (modes_output_mode_switch(OUT_USB) == 0) ui_toast("Connecting USB-C audio...");
        return;
    }
    if (k == 0 && modes_output_route() == OUT_USB) {
        modes_output_mode_switch(OUT_INTERNAL);
        return;
    }
    row_cb(ZM_SLOT[k]);
}
static void zmodes_create(lv_obj_t *root) {
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    zune_status(root, SCR_WORKMODE);
    lv_obj_t *title = lv_label_create(root);
    kit_keep(title);
    lv_label_set_text(title, "working modes");
    lv_obj_set_style_text_font(title, zune_font(&font_zune_light_32), 0);
    lv_obj_set_style_text_color(title, TC(TEXT_PRIMARY), 0);
    lv_obj_set_pos(title, 44, 49);
    lv_obj_set_size(title, 272, 57);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_t *line = lv_obj_create(root);
    lv_obj_remove_style_all(line);
    kit_keep(line);
    lv_obj_set_pos(line, 188, 116);
    lv_obj_set_size(line, 1, ZM_N > 4 ? 166 : 106);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(line, TC(CONTROL_TRACK), 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    int at = 0;
    for (int k = 0; k < ZM_N; k++) {
        if (ZM_SLOT[k] == 7 && !ma_send_supported()) continue;
        int x = at%2 ? 196 : 34, y = 113+at/2*60;
        at++;
        lv_obj_t *b = lv_obj_create(root);
        lv_obj_remove_style_all(b);
        kit_keep(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, 154, 56);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        ui_on(b, zm_tap, LV_EVENT_CLICKED, (void *)(intptr_t)k, "modes.zune", UI_CORE);
        lv_obj_t *m = lv_obj_create(b);
        lv_obj_remove_style_all(m);
        kit_keep(m);
        lv_obj_set_pos(m, 0, 7);
        lv_obj_set_size(m, 3, 42);
        lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
        lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        g_zm_mark[k] = m;
        for (int j = 0; j < 2; j++) {
            lv_obj_t *l = lv_label_create(b);
            kit_keep(l);
            lv_label_set_text(l, j ? ZM_SUB[k] : ZM_NAME[k]);
            lv_obj_set_style_text_font(l, zune_font(j ? &font_zune_regular_14 : &font_zune_light_21), 0);
            lv_obj_set_style_text_color(l, j ? TC(TEXT_MUTED) : TC(TEXT_PRIMARY), 0);
            lv_obj_set_pos(l, 11, j ? 31 : 0);
            if (!j) lv_obj_set_style_text_letter_space(l, -1, 0);          /* "sendspin out" fits */
            lv_obj_set_size(l, 143, lv_font_get_line_height(zune_font(j ? &font_zune_regular_14 : &font_zune_light_21)));
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            if (j) g_zm_sub[k] = l;
            else g_zm_label[k] = l;
        }
    }
    mark_selected();
}

void modes_create(lv_obj_t *root) {
    if (th_zune()) {
        zmodes_create(root);
        return;
    }
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    /* back button (kept out of the clipped top-left corner) */
    /* no header: the wheel fills the panel and its hub is the way back */

    if (th_braun()) {
        b2modes_create(root);
        return;
    }
    if (th_simple() || th_null()) {
        squash_modes_create(root);
        return;
    }
    if (th_classic()) {   /* Graphite: its header and menu list */
        static const char *NM[N_MODES] = { "Playback", "USB DAC", "Bluetooth DAC", "BT streaming", MODE4_NAME, "USB storage", "USB-C out" MODE7_NAME };
        ui_header(root, "Working mode");
        lv_obj_t *list = classic_list(root, CLASSIC_LIST_Y, CLASSIC_LIST_H);
        memset(g_drow, 0, sizeof g_drow);
        for (int k = 0; k < list_count(); k++) {
            int i = list_slot(k);
            lv_obj_t *r = g_drow[i] = classic_row(list, NM[i], 0);
            ui_on(r, disco_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
            lv_obj_t *v = lv_label_create(r);
            lv_label_set_text(v, "");
            lv_obj_set_style_text_font(v, TF(UI_16), 0);
            lv_obj_set_style_text_color(v, TC(TEXT_PRIMARY), 0);
            lv_obj_align(v, LV_ALIGN_RIGHT_MID, -10, 0);
        }
        mark_selected();
        return;
    }
    if ((th_disco_family() || th_null())) {
        disco_title(root, "Working mode");
        static const char *NM[N_MODES] = { "Playback", "USB DAC", "Bluetooth DAC", "BT streaming", MODE4_NAME, "USB storage", "USB-C out" MODE7_NAME };
        memset(g_drow, 0, sizeof g_drow);
        for (int k = 0; k < list_count(); k++) {
            int i = list_slot(k);
            int tight = list_count() > 5, y = 54 + k * (tight ? 44 : 48), h = tight ? 42 : 46;   /* six rows inside the round panel */
            g_drow[i] = disco_row(root, y, h, MODES[i].glyph,
                                 i == 1 ? TF(UI_20) : TF(UI_24), NM[i], disco_row_cb, (void *)(intptr_t)i);
            lv_obj_remove_event_cb(g_drow[i], disco_row_cb);
            ui_on(g_drow[i], disco_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
            lv_obj_set_style_bg_opa(g_drow[i], LV_OPA_COVER, LV_STATE_PRESSED);
            lv_obj_set_style_border_width(g_drow[i], 2, LV_STATE_PRESSED);
            lv_obj_set_style_border_color(g_drow[i], ui_current_accent(), LV_STATE_PRESSED);
            lv_obj_set_style_border_opa(g_drow[i], LV_OPA_COVER, LV_STATE_PRESSED);
            /* Rounded caps fit the rim more closely than a rectangular bounding box.
             * Keep the final row readable while using the panel down to y=342. */
            int dy = y + h / 2 - 180, radius = h / 2;
            int half = (int)sqrtf((176 - radius) * (176 - radius) - dy * dy) + radius;
            int right = 180 + half;
            if (k > 0 && k < 4) {
                int clear_right = disco_mirror() ? 360-disco_clear_left(y, y+h) : disco_clear_right(y, y+h);
                if (!clear_right) clear_right = 360;
                if (right > clear_right) right = clear_right; /* leave the section picker clear */
            }
            /* Shorter caps and a real hit-target gutter beyond Back's 64px zone.
             * Mirror the protected edge with Side; source switching is unchanged. */
            int left = 180-half+12;
            /* Match QS's free-edge bow while retaining rounded-cap clearance
             * and a 4px gutter beyond Back's 64px strip. */
            int curve = (int)lroundf(0.6f*(180.0f-sqrtf((float)(180*180-dy*dy))));
            int safe_left = 68+curve;
            if (left < safe_left) left = safe_left;
            right -= 12;
            int width = right-left;
            if (width > 222) width = 222; /* middle caps bow away from the nav flyout */
            lv_obj_set_x(g_drow[i], disco_mx(left, width));
            lv_obj_set_width(g_drow[i], width);
            lv_obj_set_style_text_font(lv_obj_get_child(g_drow[i], 0), TF(UI_20), 0);
            sendout_icon(i, lv_obj_get_child(g_drow[i], 0), 22);
            lv_obj_align(lv_obj_get_child(g_drow[i], 0), LV_ALIGN_LEFT_MID, 8, 0);
            lv_obj_t *label = lv_obj_get_child(g_drow[i], 1);
            lv_obj_set_width(label, width-66);
            lv_obj_align(label, LV_ALIGN_LEFT_MID, 38, 0);   /* clear of the widest glyph (USB storage, USB DAC) */
            lv_obj_set_style_text_font(label, TF(UI_22), 0);
            lv_obj_set_style_text_letter_space(label, -1, 0);
            lv_obj_align(lv_obj_get_child(g_drow[i], 2), LV_ALIGN_RIGHT_MID, -8, 0);
            lv_obj_set_style_text_font(lv_obj_get_child(g_drow[i], 2), TF(UI_20), 0);
        }
        mark_selected();
        return;
    }
    /* orbit: six modes, clockwise from the upper right; the top stays open for the title */
    orbit_title(root, "Working mode");
    static char caps[N_MODES][32];
    orbit_item_t it[N_MODES];
    for (int k = 0; k < mode_count(); k++) {
        int i = mode_slot(k);
        if (ON_DISCFW && i == 2) snprintf(caps[k], sizeof caps[k], "Bluetooth DAC");
        else snprintf(caps[k], sizeof caps[k], "%s%s%s", MODES[i].l1, MODES[i].l2[0] ? " " : "", MODES[i].l2);
        it[k].glyph = MODES[i].glyph;
        it[k].cap = caps[k];
    }
    orbit_create(&g_orb, root, it, mode_count(), mode_count() == 5 ? -54 : -60, orbit_row_cb);
    orbit_hub_create(&g_orb, root, hub_back_cb, LV_SYMBOL_SD_CARD, "Back");
    for (int k = 0; k < mode_count(); k++) sendout_icon(mode_slot(k), g_orb.icon[k], 28);
    mark_selected();
}


/* ================================================================== the active mode's screen (SCR_MODEINFO)
 * One screen for USB DAC / USB storage / BT DAC / BT streaming / AirPlay: a big icon in a status ring (Ring) or
 * on a large key with its lamp (Braun), the mode name, one status line and one detail line, and two buttons:
 * Modes (the picker) and Local (back to normal playback). Everything shown is read from the system in
 * cheap, non-blocking ways once a second while the screen is up. */
static lv_obj_t *g_mi_ring, *g_mi_glyph, *g_mi_knob, *g_mi_lamp, *g_mi_title, *g_mi_status, *g_mi_detail1, *g_mi_detail2;
static lv_timer_t *g_mi_timer;
static int g_mi_mode = -1, g_mi_wait = -2;

static int cur_mode(void) {                                   /* the intent mirror, or the real gadget after a UI restart */
    int m = ui_get_source_mode();
    if (m == 0 && !(g_last_switch && lv_tick_elaps(g_last_switch) < 8000)) {   /* not while a switch to Local is still tearing the gadget down */
        int d = ui_detect_source_mode();
        if (d) m = d;
    }
    return m;
}
static int udc_host_connected(void) {                         /* the USB device controller reports "configured" once a host enumerated us */
    DIR *d = opendir("/sys/class/udc");
    if (!d) return 0;
    int ok = 0;
    struct dirent *e;
    while (!ok && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[128], b[32] = {0};
        snprintf(p, sizeof p, "/sys/class/udc/%.60s/state", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fgets(b, sizeof b, f)) ok = !strncmp(b, "configured", 10);
        fclose(f);
    }
    closedir(d);
    return ok;
}
static long card_gb(void) {                                   /* SD capacity from the block device, readable while it is exported */
    FILE *f = fopen("/sys/block/mmcblk0/size", "r");
    if (!f) return 0;
    long long sec = 0;
    if (fscanf(f, "%lld", &sec) != 1) sec = 0;
    fclose(f);
    return (long)((sec * 512LL + 500000000LL) / 1000000000LL);
}
#ifndef UAC_HWP_GLOB
#define UAC_HWP_GLOB "/proc/asound/card*/pcm*c/sub*/hw_params"
#endif
/* The host's rate: the song JSON keeps the last local track's rate, but the player reopens the gadget's
 * capture stream at each rate the host picks (the Disc has no other capture device). 0 = not open. */
static int uac_rate(void) {
    glob_t g = {0};
    int hz = 0;
    if (glob(UAC_HWP_GLOB, 0, NULL, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc && hz <= 0; i++) {
            FILE *f = fopen(g.gl_pathv[i], "r");
            char l[64];
            if (!f) continue;
            while (fgets(l, sizeof l, f)) if (sscanf(l, "rate: %d", &hz) == 1) break;
            fclose(f);
        }
    globfree(&g);
    return hz > 0 ? hz : 0;
}
void modes_saver_lines(int m, char *l1, int c1, char *l2, int c2) {
    l2[0] = 0;
    if (m == 1) {
        snprintf(l1, c1, "USB DAC");
        int hz = udc_host_connected() ? uac_rate() : 0;
        if (hz > 0) snprintf(l2, c2, "%d.%d kHz", hz / 1000, (hz % 1000) / 100);
    } else if (m == 2) {                                       /* "BT AAC", then the phone's song */
        char nm[64], cd[16] = "";
        bt_track_t t;
        if (bt_peer_name(nm, sizeof nm)) bt_peer_codec(cd, sizeof cd);
        snprintf(l1, c1, "BT%s%s", cd[0] ? " " : " DAC", cd);
        if (bt_peer_song(&t)) snprintf(l2, c2, "%s%s%s", t.title, t.artist[0] ? " - " : "", t.artist);
    } else if (m == 5) {
        track_state_t ts;
        ipc_get_state(&ts);
        snprintf(l1, c1, "AirPlay");
        if (ts.have_track && ts.title[0]) snprintf(l2, c2, "%s%s%s", ts.title, ts.artist[0] ? " - " : "", ts.artist);
    } else snprintf(l1, c1, "USB storage");
}
static void mi_spin_exec(void *var, int32_t v) {
    lv_arc_set_rotation((lv_obj_t *)var, v % 360);
}
static void mi_set_wait(int wait) {                           /* Ring: a turning arc while waiting, a full ring when connected */
    if (wait == g_mi_wait) return;
    g_mi_wait = wait;
    if (g_mi_knob) {
        br_key_on(g_mi_knob, g_mi_glyph, g_mi_lamp, !wait);
        return;
    }
    if (!g_mi_ring) return;
    lv_anim_delete(g_mi_ring, mi_spin_exec);
    lv_obj_set_style_arc_color(g_mi_ring, ui_current_accent(), LV_PART_INDICATOR);
    if (wait) {
        lv_arc_set_value(g_mi_ring, 260);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_mi_ring);
        lv_anim_set_exec_cb(&a, mi_spin_exec);
        lv_anim_set_values(&a, 270, 270 + 360);
        lv_anim_set_duration(&a, 1400);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    } else {
        lv_arc_set_rotation(g_mi_ring, 270);
        lv_arc_set_value(g_mi_ring, 1000);
    }
}
static void mi_text(lv_obj_t *l, const char *t) {
    if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

static void modeinfo_fill(int m);
static void mi_back_async(void *u) {
    (void)u;
    if (screen_current() == SCR_MODEINFO) screen_back();
}
void modeinfo_refresh(void) {
    int m = cur_mode();
    if (m == 0) {
        lv_async_call(mi_back_async, NULL);
        return;
    }   /* nothing active: leave, after the screen change in progress */
    modeinfo_fill(m);
}
void modes_test_pending(int m) {
    mark_pending(m);
}           /* host renders */
void modes_test_info(int m) {
    modeinfo_fill(m);
}
static void modeinfo_fill(int m) {
    if (m < 0 || m > 5) m = 1;
    int slot = slot_of_mode(m);
    if (slot < 0) slot = 1;       /* the same table the orbit menu is built from: identical icon + name */
    if (m != g_mi_mode) {
        char nm[40];
        snprintf(nm, sizeof nm, "%s%s%s", MODES[slot].l1, MODES[slot].l2[0] ? " " : "", MODES[slot].l2);
        g_mi_mode = m;
        g_mi_wait = -2;
        mi_text(g_mi_glyph, MODES[slot].glyph);
        mi_text(g_mi_title, nm);
    }
    char st[64] = "", d1[200] = "", d2[200] = "";
    int wait = 1;
    track_state_t ts;
    ipc_get_state(&ts);
    switch (m) {
        case 1: {                                            /* USB DAC */
            int host = udc_host_connected();
            wait = !host;
            snprintf(st, sizeof st, host ? "Connected" : "Waiting for USB host");
            if (host) {
                snprintf(d1, sizeof d1, "Volume %d", ts.volume > 0 ? ts.volume : 0);
                int hz = uac_rate();
                if (hz > 0) snprintf(d2, sizeof d2, "%d.%d kHz", hz / 1000, (hz % 1000) / 100);
            } else snprintf(d1, sizeof d1, "Plug the Disc into a computer");
        }
            break;
        case 3: {                                            /* USB storage */
            int host = udc_host_connected();
            wait = !host;
            snprintf(st, sizeof st, host ? "Connected to computer" : "Waiting for USB host");
            long gb = card_gb();
            if (gb > 0) snprintf(d1, sizeof d1, "SD card %ld GB", gb);
            snprintf(d2, sizeof d2, "Eject on the computer first");
        }
            break;
        case 2: {                                            /* BT DAC: a phone / computer plays to the Disc */
            char nm[64];
            int c = bt_peer_name(nm, sizeof nm);
            wait = !c;
            snprintf(st, sizeof st, c ? "Connected" : "Waiting for a device");
            bt_track_t t;
            if (c && bt_peer_song(&t)) snprintf(d1, sizeof d1, "%s%s%s", t.title, t.artist[0] ? " - " : "", t.artist);
            else if (c) snprintf(d1, sizeof d1, "%s", nm);
            else snprintf(d1, sizeof d1, "Pair from the other device");
            char cd[16] = "";
            if (c) bt_peer_codec(cd, sizeof cd);
            snprintf(d2, sizeof d2, "%s%sVolume %d", cd, cd[0] ? " - " : "", ts.volume > 0 ? ts.volume : 0);
        }
            break;
        case 4: {                                            /* BT streaming: the Disc plays to a speaker */
            char nm[64];
            int c = bt_peer_name(nm, sizeof nm);
            wait = !c;
            snprintf(st, sizeof st, c ? "Streaming to" : "No speaker connected");
            if (c) snprintf(d1, sizeof d1, "%s", nm);
            else snprintf(d1, sizeof d1, "Pair one in Bluetooth settings");
        }
            break;
        case 5: {                                            /* AirPlay */
            int has = ts.have_track && ts.title[0];
            wait = !has;
            snprintf(st, sizeof st, has ? "Playing" : "Ready");
            if (has) {
                snprintf(d1, sizeof d1, "%s", ts.title);
                snprintf(d2, sizeof d2, "%s", ts.artist);
            }
            else snprintf(d1, sizeof d1, "Pick the Disc on your device");
        }
            break;
    }
    mi_set_wait(wait);
    mi_text(g_mi_status, st);
    mi_text(g_mi_detail1, d1);
    mi_text(g_mi_detail2, d2);
}
static void modeinfo_refresh_and_show(void) {
    screen_show(SCR_MODEINFO);
}
static void mi_tick(lv_timer_t *t) {
    (void)t;
    if (screen_current() == SCR_MODEINFO) modeinfo_refresh();
}
static void mi_modes_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) screen_show(SCR_WORKMODE);
}
static lv_obj_t *mi_pill(lv_obj_t *root, const char *txt, int x, int primary, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 104, 40);
    lv_obj_align(b, LV_ALIGN_CENTER, x, 128);
    lv_obj_set_ext_click_area(b, 4);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    uint32_t bg = primary ? TH_ACCENT : TH_SURF1;
    lv_obj_set_style_bg_color(b, theme_color_from_rgb(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, th_braun() ? br_font(14, 0) : TH_F_DETAIL, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
    return b;
}
static lv_obj_t *mi_label(lv_obj_t *root, const lv_font_t *font, uint32_t col, int y, int w) {
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, theme_color_from_rgb(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}
void modeinfo_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    int br = th_braun();
    if (br) br_face(root);
    if (br) {
        g_mi_knob = br_button(root, 180, 108, 56, LV_SYMBOL_USB, TF(UI_48), 0);
        lv_obj_remove_flag(g_mi_knob, LV_OBJ_FLAG_CLICKABLE);
        br_key(g_mi_knob);
        g_mi_glyph = lv_obj_get_child(g_mi_knob, 0);
        g_mi_lamp = br_lamp(g_mi_knob, 14);
        br_keep_tree(g_mi_knob);
    } else {
        g_mi_ring = lv_arc_create(root);
        lv_obj_remove_style(g_mi_ring, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(g_mi_ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(g_mi_ring, 132, 132);
        lv_obj_align(g_mi_ring, LV_ALIGN_CENTER, 0, -76);
        lv_arc_set_bg_angles(g_mi_ring, 0, 360);
        lv_arc_set_range(g_mi_ring, 0, 1000);
        lv_arc_set_rotation(g_mi_ring, 270);
        lv_obj_set_style_arc_width(g_mi_ring, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_mi_ring, TC(CONTROL_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_width(g_mi_ring, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(g_mi_ring, true, LV_PART_INDICATOR);
        g_mi_glyph = lv_label_create(root);
        lv_label_set_text(g_mi_glyph, LV_SYMBOL_USB);
        lv_obj_set_style_text_font(g_mi_glyph, TF(UI_48), 0);
        lv_obj_set_style_text_color(g_mi_glyph, TC(TEXT_PRIMARY), 0);
        lv_obj_align(g_mi_glyph, LV_ALIGN_CENTER, 0, -76);
    }
    g_mi_title   = mi_label(root, br ? br_font(22, 1) : TH_F_TITLE,  br ? BR_TXT  : TH_TXT1, 6,  260);
    g_mi_status  = mi_label(root, br ? br_font(16, 0) : TF(UI_16), br ? BR_ACC : TH_ACCENT, 36, 260);
    g_mi_detail1 = mi_label(root, br ? br_font(14, 0) : TH_F_DETAIL, br ? BR_TXT2 : TH_TXT2, 64, 250);
    g_mi_detail2 = mi_label(root, br ? br_font(14, 0) : TH_F_DETAIL, br ? BR_TXT3 : TH_TXT3, 86, 250);
    mi_pill(root, "Modes", 0, 0, mi_modes_cb);                       /* back to Playback: from the Modes list */
    g_mi_timer = lv_timer_create(mi_tick, 1000, NULL);
}

/* Native preview seam; discarded from device builds when unused. */
void modes_test_output_route(int route) {
    out_set_state(route);
    modes_ui_refresh();
}
