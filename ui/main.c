/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "gif_saver.h"
#include "simple_theme.h"
#include "null_theme.h"
#include "onboarding.h"
#include "version.h"
#include "logrotate.h"
#include "azjump.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <math.h>
#include <sys/wait.h>
#include <signal.h>
#include <pthread.h>
#include <stdatomic.h>
#include <ucontext.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>   /* mmap /dev/mem: read the Vol-Up GPIO pin level directly at boot */
#include <stdint.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <poll.h>          /* main loop rest: sleep until a touch, player news or the next timer */
#include <sys/mount.h>     /* mount(): direct SD mount fallback when the player's uevent listener won't (V2.40) */
#include <sys/stat.h>
#include <dirent.h>      /* mkdir() for the SD mount point */
#include <linux/input.h>   /* EVIOCGKEY / KEY_MAX for the boot-time Vol-Up override */
#include <net/if.h>
#include "lvgl/lvgl.h"
#include "theme.h"
#include "fb_pan.h"
#include "controls.h"
#include "screens.h"
#include "npshade.h"
#include "quicksettings.h"
#include "ui.h"
#include "ma.h"
#include "modes.h"
#include "anim.h"
#include "ipc.h"
#include "crashlog.h"
#include "fwcaps.h"
#include "musicdb.h"
#include "lvgl/src/drivers/evdev/lv_evdev.h"
#include "config.h"
#include "discfw.h"
#include "lastfm.h"
#include "scanner.h"
#include "sonic.h"
#include "playstate.h"
#include "stats.h"
#include "eqstore.h"
#include "eqcurve.h"
#include "menu_apps.h"
#include "applist.h"
#include "sdio.h"
#include "art.h"
#include "command_spawn.h"
#include "ui_instance.h"
#include "power.h"
#include "discshelf.h"
#include "braun.h"
#include "bt.h"
#include "discshelf/shelf.h"
#include "folderbrowser.h"
#include "main.h"
#include "sendspin.h"
#include "system.h"
#include "zune_dial.h"
#include "zune_thumbs.h"
#include "dunkel.h"

static lv_indev_t *g_touch = NULL;
static _Atomic int g_net_up = 0;          /* Wi-Fi has a link/address (status poll, every 3 s) */
int ui_net_up(void) {
    return atomic_load(&g_net_up);
}
static int g_batt_pct = -1, g_batt_chg;   /* last status poll: battery level and charging (the shade's icon) */
int ui_battery(int *charging) {
    if (charging) *charging = g_batt_chg;
    return g_batt_pct;
}
static int         g_screen_off = 0;   /* mirrors (bl_state==2) each main-loop iteration; read by the
                                          slow polls (status/clock) so screen-off work can be skipped
                                          without exposing main()'s local bl_state. */
static int         g_touch_raw = -1;   /* a 2nd, RAW read-only fd on the touch evdev, used only to
                                          wake a screen-off panel: LVGL coalesces a quick tap into a
                                          final RELEASED (no press edge -> no wake), so we watch the
                                          raw stream where any event means "a finger touched". */

/* Manual "Sleep" (Quick Settings tile): a deliberate screen-off request. It must dim+power
 * the panel even when the auto-screensaver is Off, so it can't ride the saver_timeout>0 path.
 * g_manual_sleep is armed by ui_request_sleep(); the saver block below honours it and clears
 * it once the panel is woken (touch takes us off SCR_SAVER). */
static volatile int g_manual_sleep = 0;
static uint32_t g_manual_sleep_at = 0;
void ui_request_sleep(void) {
    g_manual_sleep = 1;
    g_manual_sleep_at = lv_tick_get();
}
static lv_obj_t   *g_dbgdot = NULL;
static int         g_dbg = 0;          /* show tap dot (only if /usr/data/touch_dbg) */

#define SWIPE_THRESH_DEFAULT 60
/* The back-swipe must START on the left side of the 360px screen (and travel
 * rightwards), so a horizontal swipe on the right side never goes back. */
#define BACK_START_MAX_X 64    /* back-swipe must START near the left edge (iOS-style) so it
                                * doesn't fight horizontal drift during a vertical list scroll */
/* On Now Playing the seek ring fills the screen, so a seek can start anywhere.
 * A navigation swipe (back / hub) is told apart from a seek by being a LONG,
 * STRAIGHT, horizontal slide - a seek drag follows the ring's curve, so it is
 * shorter and/or carries a vertical component. */
#define NP_NAV_DIST 95    /* min horizontal travel for a back/hub swipe on NP (eased from 110) */
#define NP_NAV_STRAIGHT 3 /* require |dx| > this * |dy| (nearly horizontal) */
static int g_swipe_thresh = SWIPE_THRESH_DEFAULT;   /* cached for the hot loop */
/* Disco > Side = Left mirrors the side gestures: back starts at the right edge and travels left; Home's swipe to
 * Shortcuts goes the other way too. BACK_EDGE(x): a press in the back-swipe strip; SIDE_DX(dx): dx as if on the right. */
#define BACK_EDGE(x) (disco_mirror() ? (x) > 360 - BACK_START_MAX_X : (x) < BACK_START_MAX_X)
#define SIDE_DX(dx)  (disco_mirror() ? -(dx) : (dx))

int ui_get_swipe_thresh(void) {
    return g_swipe_thresh;
}
/* How far the current / last touch travelled from where it went down (px, the larger axis). LVGL still reports a
 * CLICKED on release after a swipe that didn't scroll anything, so a tap target a swipe happens to start on (Home's
 * full-width weather line) fired alongside the swipe - Weather opened over the page swiped to. Tap handlers that sit
 * under swipe gestures check this and ignore a press that was really a swipe. */
static int g_press_sx, g_press_sy, g_press_lx, g_press_ly;
int ui_press_travel(void) {
    /* the release can arrive in the same read as the last movement, and CLICKED runs (inside lv_timer_handler) before
     * the main loop records it - so fold in the position LVGL itself is processing right now */
    lv_indev_t *in = lv_indev_active();
    if (in) {
        lv_point_t p;
        lv_indev_get_point(in, &p);
        if (p.x >= 0 && p.x < 360 && p.y >= 0 && p.y < 360) {
            g_press_lx = p.x;
            g_press_ly = p.y;
        }
    }
    int dx = g_press_lx - g_press_sx, dy = g_press_ly - g_press_sy;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    return dx > dy ? dx : dy;
}

/* idle mirror for the prewarm worker: 1 once the screen has dimmed/off (saver), i.e.
 * the user isn't actively looking. Updated each main-loop iteration from bl_state.
 * _Atomic: written here (main thread), read by the prewarm worker thread. */
static _Atomic int g_bl_idle = 0;
int ui_main_is_idle(void) {
    return g_bl_idle;
}
int ui_display_is_off(void) {
    return g_screen_off;
}
static volatile int g_wake_req;
void ui_request_wake(void) {
    g_wake_req = 1;
}   /* lights the screen (and leaves the saver) on the next loop */
void ui_apply_swipe_thresh(int px) {   /* live, no flash write */
    if (px < 20) px = 20;
    if (px > 200) px = 200;
    g_swipe_thresh = px;
}
void ui_set_swipe_thresh(int px) {     /* live + persist */
    ui_apply_swipe_thresh(px);
    simple_cfg_set_int("swipe_thresh", g_swipe_thresh);
}
static void swipe_thresh_load(void) {
    ui_apply_swipe_thresh(simple_cfg_get_int("swipe_thresh", SWIPE_THRESH_DEFAULT));   /* clamped: a bad value can't divide by 0 */
}

static void dbgdot_init(void) {
    g_dbgdot = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_dbgdot);
    lv_obj_set_size(g_dbgdot, 26, 26);
    lv_obj_set_style_radius(g_dbgdot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_dbgdot, TC(FIXED_DEBUG_TOUCH), 0);
    lv_obj_set_style_bg_opa(g_dbgdot, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(g_dbgdot, TC(OUTLINE_BRIGHT), 0);
    lv_obj_set_style_border_width(g_dbgdot, 2, 0);
    lv_obj_add_flag(g_dbgdot, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_dbgdot, LV_OBJ_FLAG_CLICKABLE);
}

static void go_settings(void) {
    screen_show(SCR_SETTINGS);
}

/* small sysfs int reader (backlight brightness/bl_power polling for the power-button rail fix). */
static int read_int_file(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    int v = -1;
    if (fscanf(f, "%d", &v) != 1) v = -1;
    fclose(f);
    return v;
}

/* Lock on Timeout: one power-button press written into the key device. The player is not its only reader and holds
 * no grab (checked on the Disc), so it takes the press as the real button and runs its own lock: brightness 0, touch
 * chip asleep, panel off, and its own lock state stays right, so the next real press unlocks. The key driver
 * alternates codes 265 and 259 between real presses and the player toggles on either: a press TOGGLES, so it is only
 * sent while the player is unlocked. Press and release go in one write, so the release can't be lost (a key left
 * down would start the player's shutdown hold). */
#define PLAYER_POWER_KEY 265
static int player_power_press(void) {
    if (ON_DISCFW) return discfw_send("screen toggle");    /* discsys has the button, and its toggle does the same */
    int fd = open("/dev/input/event0", O_WRONLY | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "lock: open event0: %s\n", strerror(errno));
        return -1;
    }
    struct input_event ev[4];
    memset(ev, 0, sizeof ev);
    ev[0].type = EV_KEY;
    ev[0].code = PLAYER_POWER_KEY;
    ev[0].value = 1;
    ev[1].type = EV_SYN;
    ev[1].code = SYN_REPORT;
    ev[2].type = EV_KEY;
    ev[2].code = PLAYER_POWER_KEY;
    ev[2].value = 0;
    ev[3].type = EV_SYN;
    ev[3].code = SYN_REPORT;
    ssize_t n = write(fd, ev, sizeof ev);
    if (n != (ssize_t)sizeof ev) fprintf(stderr, "lock: write event0: %s\n", n < 0 ? strerror(errno) : "short write");
    close(fd);
    return n == (ssize_t)sizeof ev ? 0 : -1;
}

static void clock_tick(lv_timer_t *t) {
    if (t && g_screen_off) return; /* Explicit refresh still works; wake refreshes immediately. */
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    char hm[12], date[24];
    int h24 = simple_cfg_get_int("time_24h", 1);
    if (h24) {
        strftime(hm, sizeof hm, "%H:%M", &lt);
    } else {
        strftime(hm, sizeof hm, "%I:%M %p", &lt);   /* 12-hour with AM/PM */
        if (hm[0] == '0') memmove(hm, hm+1, strlen(hm)); /* drop leading zero */
    }
    strftime(date, sizeof date, "%a %d %b", &lt);
    home_set_clock(hm, date);
    saver_set_clock(hm, date);
}
void ui_clock_refresh(void) {
    clock_tick(NULL);
}

/* Status indicators: poll battery (cw221X fuel gauge), wifi (wlan0 has an IP),
 * and bt (any active HCI connection) from sysfs/tools, push to the home row.
 * One short popen on a slow timer - battery/link state changes slowly. */
/* battery + wifi read directly (no shell spawn); only BT keeps a light call since the
 * device exposes no sysfs connection indicator and the HCI ioctl layout is fragile. */
static void status_poll_cb(lv_timer_t *t) {
    (void)t;
    modes_usb_poll();
    /* Runs on the fast (3s) timer so charging/battery/wifi track plug/unplug promptly. */
    int batt = -1, charging = 0, wifi = 0, bt;

    FILE *bf = fopen("/sys/class/power_supply/cw221X-bat/capacity", "r");
    if (bf) {
        if (fscanf(bf, "%d", &batt) != 1) batt = -1;
        fclose(bf);
    }
    /* This cw221X fuel gauge exposes NO `status` node - charging shows via `current_now`, which is a
     * crude boolean on this driver: 1 while charging (USB/charger present), 0 on battery. (Live-probed
     * 2026-08-11: plugged=1 @3.99V, unplugged=0 @3.72V.) */
    long cur = 0;
    FILE *cf = fopen("/sys/class/power_supply/cw221X-bat/current_now", "r");
    if (cf) {
        if (fscanf(cf, "%ld", &cur) != 1) cur = 0;
        fclose(cf);
    }
    charging = (cur > 0);
    if (ON_DISCFW) {                       /* there current_now stays 0: the charger chip itself says it, through discfw */
        discfw_battery_t b;
        if (discfw_battery(&b)) {
            batt = b.pct;
            charging = !strcmp(b.state, "charging");
        }
    }

    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s >= 0) {
        struct ifreq ifr;
        memset(&ifr, 0, sizeof ifr);
        strncpy(ifr.ifr_name, "wlan0", IFNAMSIZ-1);
        if (ioctl(s, SIOCGIFADDR, &ifr) == 0) wifi = 1;   /* has an IPv4 address */
        close(s);
    }
    /* "has an IP" alone is not enough: a DHCP lease lingers on wlan0 after the AP vanishes, so the
     * icon stayed lit while actually disconnected. Require the link to be ASSOCIATED. Measured on this
     * bcmdhd chip (2026-08-23): on disconnect `carrier` stays 1 (unreliable), but `operstate` goes
     * up->dormant and wpa_state->DISCONNECTED. So gate on operstate=="up". A failed/absent read
     * (iface down, no wlan0) falls through to disconnected - the correct/safe default. */
    if (wifi) {
        char op[16] = {0};
        FILE *of = fopen("/sys/class/net/wlan0/operstate", "r");
        if (of) {
            if (!fgets(op, sizeof op, of)) op[0] = 0;
            fclose(of);
        }
        wifi = (strncmp(op, "up", 2) == 0);
    }

    /* BT icon = the actual radio state via bt_radio_on() (a cheap rfkill /sys read, no process spawn).
     * Using the cfg "bt_on" intent alone went stale when the stock firmware brought BT up at boot out
     * from under us (icon/tile said off while BT was really on). rfkill reflects reality either way. */
    bt = bt_radio_on();

    atomic_store(&g_net_up, wifi);
    g_batt_pct = batt;
    g_batt_chg = charging;
    usage_note_battery(batt, charging);
    home_set_status(batt, charging, wifi, bt);
    quicksettings_set_battery(batt, charging);
}
void ui_status_refresh(void) {
    status_poll_cb(NULL);
}

/* Persistent clock: the device has a (backed) RTC but the boot init never loads
 * it, so the system clock starts at the 2020 kernel default. Like stock
 * mq_player, load the system clock FROM the RTC at startup (offline-safe) and
 * write it BACK periodically so the RTC stays current (ntpd corrects the system
 * clock when WiFi is up, and that corrected time then gets saved to the RTC). */
static int run_bounded(char *const argv[], int timeout_ms);   /* defined below (killable child + hard timeout) */
static void hwclock_save_tick(lv_timer_t *t);   /* defined below: starts the RTC save WITHOUT waiting for it */

/* ---- IPC command frames (decoded from mq_player's command table @0x7b7c90
 * and live-verified against the player log oracle) --------------------------
 * Frame = TAG(4) + LEN(4hex total strlen) + DATA.  DATA field classes:
 *   class1: <idx 4hex>          + string
 *   class2: <f1 4hex><f2 4hex>  + string
 * SEEK     : 0103 (class2) <ms hi16><ms lo16>   e.g. 0103001000001388 = 5000ms  [VERIFIED]
 * PLAY     : 0100 (class2) <startpos-1 4hex><list_type 4hex><name>             [VERIFIED]
 *            list_type 0001=all-songs 0002=artist 0003=album 0004=folder 0006=favourites
 *            000A=genre (0000=resume current, no rebuild); player rebuilds
 *            LIST_SONG_0 from SONG via its own SQL, then starts at the track.
 * WORKMODE : 0102 000C <4-hex mode>   (Roon loop/shuffle; no-op in LOCAL - verify by ear)
 * EQ       : 0689 000C <4-hex preset> (selector - verify)
 * RESCAN   : 0622000C0001 (NAS-family; unverified) */
int ui_seek_to(long ms) {
    if (ma_controls()) return ma_seek(ms);               /* MA Sendspin: Music Assistant owns the track */
    /* A seek drives the player's current (card-backed) track, so it is card access like any other: never
     * before this boot's launch verdict qualified the player, and never while SD access is held. */
    if (!ui_local_playback_allowed()) return -1;
    if (ms < 0) ms = 0;
    char f[32];
    snprintf(f, sizeof f, "01030010%08lX", (unsigned long)ms);
    int rc = ipc_send_cmd(f);   /* 0 = queued OK, -1 = send failed */
    fprintf(stderr, "seek %ldms -> %s (rc=%d)\n", ms, f, rc);
    fflush(stderr);
    return rc;
}
int ui_apply_eq(int preset) {
    /* 0..10 = built-in presets (off..retro, sibilance 1/2); 11..20 = user/custom PEQ slots
     * (User 1 = 11). Cap at 20 so the custom EQ can select its slot. Returns the send rc
     * (<0 = the 0689 select never reached the player) so the editor can report honestly. */
    if (preset < 0) preset = 0;
    if (preset > 20) preset = 20;
    char f[16];
    snprintf(f, sizeof f, "0689000C%04X", preset);
    int rc = ipc_send_cmd(f);
    fprintf(stderr, "eq %d -> %s\n", preset, f);
    fflush(stderr);
    return rc;
}
/* Central EQ selection used by the drawer, Settings, Tune and the editor so all four stay in sync.
 * Applies the preset, and only on a successful send persists eq_preset + remembers the last non-off
 * preset (eq_last) for the drawer's A/B toggle. Returns 0 on success, -1 if the send failed (nothing
 * persisted, so callers can keep their previous state). */
int ui_eq_select(int preset) {
    if (preset < 0) preset = 0;
    if (preset > 20) preset = 20;
    if (ui_apply_eq(preset) < 0) return -1;
    /* One atomic flash write keeps the selected and last-used presets together. */
    cfg_begin();
    if (preset > 0) simple_cfg_set_int_deferred("eq_last", preset);
    simple_cfg_set_int_deferred("eq_preset", preset);
    cfg_commit(); /* save errors remain visible through cfg_take_save_error() */
    return 0;
}

/* --- Audio/DAC cluster (commands reverse-engineered 2026-06-30, RE_CATALOGUE §5c) ---------
 * These apply LIVE only; the player persists to SYSCONFIG on shutdown, not on the command.
 * So diskOS owns persistence: settings.c stores the chosen value in diskos.conf and we
 * re-send the commands once the player is ready (ui_reapply_audio). A value of -1 in cfg =
 * "unmanaged / System default" -> we send nothing (don't change the user's sound). */
void ui_set_dre(int on) {
    if (on < 0) return;
    ipc_send_cmd(on   ? "0812000C0000" : "0812000C0001");
}  /* on=0000, off=0001 */
void ui_set_gain(int high) {
    if (high < 0) return;
    const char *tag = fw_gain_tag();
    if (!tag) {
        fprintf(stderr, "gain: unverified firmware (MAIN_OS_VER=%d) -> not sending\n", fw_os_ver());
        return;
    }
    char f[16];
    snprintf(f, sizeof f, "%s000C%04X", tag, high ? 1 : 0);
    ipc_send_cmd(f);
} /* Low=0, High=1; tag firmware-gated (V2.09=0645, V2.28=0649); fail closed on unknown fw */
void ui_set_output(int spdif) {
    if (spdif < 0) return;
    modes_output_switch(spdif ? OUT_SPDIF : OUT_INTERNAL);
} /* stop -> 0666 route -> 0657 -> resume, see modes.c */
void ui_set_dac_filter(int idx) {
    if (idx < 0 || idx > 5) return;
    char f[16];
    snprintf(f, sizeof f, "0653000C%04X", idx);
    ipc_send_cmd(f);
}
/* ReplayGain / volume-levelling: 0718 (RE-confirmed, on-device-safe 2026-08-24). 0=Off 1=Track 2=Album. */
void ui_set_replay_gain(int v) {
    if (v < 0 || v > 2) return;
    char f[16];
    snprintf(f, sizeof f, "0718000C%04X", (unsigned)v);
    ipc_send_cmd(f);
}
/* more settings decoded 2026-06-30 (RE_CATALOGUE §5d) - config/mixer commands, applied on
 * live user change only (never blind-sent at boot). */
void ui_set_gapless(int on) {
    if (on < 0) return;
    ipc_send_cmd(on ? "0647000C0001" : "0647000C0000");
}
/* Artist / Album Artist grouping (0648, the player's ARTIST_CLASS_TYPE): the player builds its artist queues with it,
 * so the Artists view switches with it. Returns 0 sent, -1 not sent (unknown firmware or the send failed). */
int ui_set_artist_class(int album_artist) {
    if (!fw_artist_class_settable()) {
        fprintf(stderr, "artist class: unverified firmware (MAIN_OS_VER=%d)\n", fw_os_ver());
        return -1;
    }
    if (ipc_send_cmd(album_artist ? "0648000C0001" : "0648000C0000") < 0) return -1;
    mdb_set_artist_mode(album_artist);
    library_artist_mode_changed();
    return 0;
}
/* Play Through Folders (0687): at the end of an artist/album/folder/genre queue the player continues with the next
 * one (folder_jump_server; list once / shuffle / list loop only). Returns 0 sent, -1 not (firmware or send). */
int ui_set_folder_jump(int on) {
    if (!fw_folder_jump_settable()) {
        fprintf(stderr, "folder jump: unverified firmware (MAIN_OS_VER=%d)\n", fw_os_ver());
        return -1;
    }
    return ipc_send_cmd(on ? "0687000C0001" : "0687000C0000") < 0 ? -1 : 0;
}
/* Track Numbers: diskOS draws them itself; 064d only keeps the player's saved TRACK_DISPLAY in step with it. */
void ui_set_track_display(int on) {
    if (fw_track_display_settable()) ipc_send_cmd(on ? "064d000C0001" : "064d000C0000");
}
void ui_set_memory(int mode) {
    if (mode < 0 || mode > 2) return;
    char f[16];
    snprintf(f, sizeof f, "0684000C%04X", mode);
    ipc_send_cmd(f);
}
void ui_set_maxvol(int v) {
    if (v < 0) v = 0;
    if (v > 120) v = 120;
    char f[16];
    snprintf(f, sizeof f, "0711000C%04X", v);
    ipc_send_cmd(f);
}
/* balance: v in -N..+N; 0=center, v>0 -> 0x00NN (one side), v<0 -> 0x01NN (other side). */
void ui_set_balance(int v) {
    if (v < -10 || v > 10) return;   /* enforce UI range; avoids -INT_MIN UB */
    int fv = (v > 0) ? (v & 0xFF) : (v < 0) ? (0x0100 | ((-v) & 0xFF)) : 0;
    char f[16];
    snprintf(f, sizeof f, "0713000C%04X", fv);
    ipc_send_cmd(f);
}

/* ---- Bluetooth audio output routing (live-captured from working stock mq_ui) --------------
 * Follow stock's pre-stop/mode/work/BT-init/route/work/codec/volume transition. The
 * out_dev=LOCAL(6) pre-stop normalizes player state before out_dev=BT(2), avoiding the
 * observed mq_player crash/reboot. Codec VALUE1=0 is SBC; keep the MAC payload so the
 * frame shape matches stock. Pause/seek/play resumes the current track after routing.
 * g_route_mac = the MAC we've routed to ("" = local/analog; kept for validation + dedup). */
static char g_route_mac[20] = "";
/* When the song position last moved (a new position, or a new song). The idle power-off asks for it: on this Disc the
 * sound chip reports "running" even while paused (it plays silence), so the chip cannot tell paused from playing,
 * but a position that has not moved for the whole idle period can. */
static uint32_t g_pos_moved_at;
static long g_pos_last = -1;
static unsigned g_pos_path;
uint32_t ui_position_still_ms(void) {
    return g_pos_moved_at ? lv_tick_elaps(g_pos_moved_at) : lv_tick_get();
}
static int g_playing = 0;   /* published each tick by the main loop's play/pause inference; the routing
                             * fns read this, not the raw st.state (which reports 0 while playing). */
/* After a player restart, the fresh player runs a ~7s late-init on its mode-control thread that can
 * overwrite an output route sent too early. The v2.40 local-init already waits this out (localplayer_workmode_cb
 * settles ~9s). BT routing must wait the same window: a speaker's bluealsa PCM is already present, so a
 * route sent within the window can be reverted to local by the player's late init - leaving g_route_mac +
 * g_bt_autorouted latched while the player is actually on analog (no recovery). An EXPLICIT armed flag (not
 * a bare deadline) avoids a false "settling" when lv_tick_get()'s absolute CLOCK_MONOTONIC ms sits in the
 * upper half of the 32-bit range; it disarms itself once the window passes. Set on each reconnect; the
 * guard lives in ui_route_bt so every routing path (poll, connect-completion, tap) defers uniformly. */
static int      g_settle_armed = 0;
static uint32_t g_settle_until = 0;
int ui_player_settling(void) {
    if (!g_settle_armed) return 0;
    if ((int32_t)(lv_tick_get() - g_settle_until) >= 0) {
        g_settle_armed = 0;
        return 0;
    }   /* window passed -> disarm */
    return 1;
}
static void route_uppercase(const char *in, char *out, int cap) {
    int j = 0;
    for (int i = 0; in[i] && j < cap-1; i++) {
        char c = in[i];
        if (c >= 'a' && c <= 'z') c -= 32;
        out[j++] = c;
    }
    out[j] = 0;
}
const char *ui_route_mac(void) {
    return g_route_mac;
}   /* device the player is routed to ('' = local) */
static void resume_guard_start(int reason, const char *mac, int force);
static uint32_t g_play_pending;                          /* defined with the play-initiation state below */
int ui_audio_running(void);                              /* sound really going out: 1 yes, 0 no, -1 can't tell */
/* Music held back while the codec switches (set by ui_route_bt, released by route_hold_tick or the user). */
static uint32_t g_hold_since, g_hold_settle;
static char g_hold_mac[20];
static char g_hold_path[TRACK_PATH];
static int g_hold_pos_id;
static unsigned g_hold_path_seq, g_hold_gen;
static void route_hold_start(const char *mac) {
    g_hold_since = lv_tick_get() | 1;
    g_hold_settle = 0;
    snprintf(g_hold_mac, sizeof g_hold_mac, "%s", mac);
    /* the hold belongs to this song in this player session; anything else playing by the end is not ours */
    track_state_t st;
    ipc_get_state(&st);
    snprintf(g_hold_path, sizeof g_hold_path, "%s", st.path);
    g_hold_pos_id = st.pos_id;
    g_hold_path_seq = st.path_seq;
    g_hold_gen = ipc_generation();
    fprintf(stderr, "route hold: waiting for the codec switch before playing\n");
    fflush(stderr);
}
void ui_route_hold_cancel(void) {
    g_hold_since = 0;
    g_hold_settle = 0;
}   /* the user pressed Play/Pause: their call */
/* Next/Previous during the hold: the hold follows the user to the song they land on instead of ending (ending it
 * left the music paused on the new song). For a few seconds after the skip, the song identity is re-taken each tick. */
static uint32_t g_hold_follow_until;
void ui_route_hold_follow(void) {
    if (g_hold_since) g_hold_follow_until = (lv_tick_get() + 3000) | 1;
}
/* When may bt.c send an AAC/LDAC switch? Switching rebuilds the Bluetooth link and FiiO's player stops playback while
 * it happens, so never under a playing song: 1 = now (nothing playing, or the music is already held for this
 * device), 0 = wait (a song is still starting). Music playing: pause it first and hold it, so it resumes on the new
 * codec once BlueALSA confirms it (route_hold_tick). */
int ui_codec_switch_gate(const char *mac) {
    if (g_hold_since && !strcmp(g_hold_mac, mac)) return 1;
    if (g_play_pending && lv_tick_elaps(g_play_pending) < 12000) return 0;
    if (g_playing || ui_audio_running() == 1) {                            /* playing (seen, or the audio system says so) */
        if (ipc_send_cmd("0201000C0000") < 0) return 0;                  /* pause first */
        route_hold_start(mac);
        fprintf(stderr, "route hold: paused to switch codec\n");
        fflush(stderr);
        return 1;
    }
    return 1;
}
static void route_hold_tick(void) {
    if (!g_hold_since) return;
    if (strcmp(g_hold_mac, g_route_mac)) {
        ui_route_hold_cancel();
        return;
    } /* routed elsewhere meanwhile */
    {
        track_state_t st;
        ipc_get_state(&st);                             /* another song or session: not ours */
        if (g_hold_follow_until && (int32_t)(lv_tick_get() - g_hold_follow_until) < 0 && g_hold_gen == ipc_generation()) {
            snprintf(g_hold_path, sizeof g_hold_path, "%s", st.path);     /* the user skipped: follow them */
            g_hold_pos_id = st.pos_id;
            g_hold_path_seq = st.path_seq;
        } else {
            g_hold_follow_until = 0;
            if (g_hold_gen != ipc_generation() || strcmp(g_hold_path, st.path) || g_hold_pos_id != st.pos_id
               || g_hold_path_seq != st.path_seq) {
                ui_route_hold_cancel();
                return;
            }
        }
    }
    int pending = bt_codec_upgrade_pending();
    if (pending) {
        if (lv_tick_elaps(g_hold_since) < 10000) return;
        ui_bt_codec_upgrade_cancel();                                     /* no confirmed switch in 10 s: SBC this time */
        fprintf(stderr, "route hold: no confirmed codec switch in 10 s, playing\n");
        fflush(stderr);
    } else {
        if (!g_hold_settle) {
            g_hold_settle = lv_tick_get() | 1;
            return;
        }  /* switch confirmed by BlueALSA: a short settle */
        if (lv_tick_elaps(g_hold_settle) < 500) return;
    }
    ui_route_hold_cancel();
    if (g_playing || ui_audio_running() == 1) {
        fprintf(stderr, "route hold: already playing, nothing to do\n");
        fflush(stderr);
        return;
    }   /* a toggle would PAUSE it */
    if (ipc_send_cmd("0201000C0000") == 0) {
        resume_guard_start(1, g_hold_mac, 1);
        fprintf(stderr, "route hold: playing\n");
        fflush(stderr);
    }
}
/* The route is no longer valid (the headphones' link is gone, or the source changed): forget it with everything that
 * hangs off it - the codec switch, the hold and the resume guard - so the next route to the same headphones is a
 * full one (B01/B02). */
void ui_route_forget(const char *why) {
    if (!g_route_mac[0]) return;
    fprintf(stderr, "route BT %s forgotten (%s)\n", g_route_mac, why ? why : "");
    fflush(stderr);
    g_route_mac[0] = 0;
    ui_bt_codec_upgrade_cancel();
    ui_route_hold_cancel();
    ui_resume_guard_cancel();
}
int ui_route_bt(const char *mac) {
    if (modes_output_route() == OUT_USB) return -1; /* leave USB through the guarded headphone transition first */
    if (modes_output_busy()) return -1;                  /* an output switch is in flight or recovering: the auto-route poll retries */
    if (!ui_local_playback_allowed()) return -1;
    if (ui_get_source_mode() != 0) return -1;            /* only while the source is Playback (not USB DAC, receiving...) */
    if (!mac) return -1;
    char norm[20];
    route_uppercase(mac, norm, sizeof norm);
    if ((int)strlen(norm) != 17) return -1;             /* must be AA:BB:CC:DD:EE:FF */
    for (int i = 0; i < 17; i++) {
        if ((i+1)%3 == 0) {
            if (norm[i] != ':') return -1;
        }
        else if (!((norm[i] >= '0' && norm[i] <= '9') || (norm[i] >= 'A' && norm[i] <= 'F'))) return -1;
    }
    if (!strcmp(norm, g_route_mac)) {
        if (!ON_DISCFW) ui_bt_codec_upgrade_arm(norm, 0);
        return 0;
    }   /* already routed to this device */
    /* a song still starting (a play request in flight, position not moving yet) looks "not playing", so routing
     * now would arm the AAC/LDAC switch with no hold and switch codec once the song runs. Wait instead: -2 means
     * "deferred, not refused"; the auto-route poll routes it a few seconds later, through the held path. Checked
     * after the address is validated, so it never reads a missing or malformed one. */
    if (ON_DISCFW) {                                       /* discfw has already moved the sound and picked the codec: note it */
        snprintf(g_route_mac, sizeof g_route_mac, "%s", norm);
        return 0;
    }
    if (g_play_pending && lv_tick_elaps(g_play_pending) < 12000) {
        fprintf(stderr, "route BT deferred: a song is still starting\n");
        fflush(stderr);
        return -2;
    }
    /* Defer during the player's post-restart settle window: a route sent now could be reverted by the
     * player's late init and leave the caches latched on a stale route. Return "not routed" so no caller
     * latches g_bt_autorouted; the auto-route poll (which keeps firing) routes on the first tick past the
     * window. Guarding here covers every path into routing (poll, connect-completion, and a device tap). */
    if (ui_player_settling()) return -1;
    track_state_t st;
    ipc_get_state(&st);
    int was_playing = g_playing;   /* real play state; raw st.state is unreliable (reports 0 while playing) so
                                    * the old `st.state==1` was false during playback -> pause was SKIPPED */
    if (!was_playing && ui_audio_running() == 1) {             /* sound is going out though position didn't show it yet: */
        was_playing = 1;                                    /* treat as playing, so the route pauses and resumes it */
        fprintf(stderr, "route BT: audio running though not seen playing - treating as playing\n");
        fflush(stderr);
    }
    if (was_playing && ipc_send_cmd("0201000C0000") < 0) return -1;   /* pause; abort route if it can't be sent (don't switch output unpaused) */
    /* N02 (Bluetooth findings, 21 Oct): every step is required. A rejected one ends the route: nothing is recorded as
     * routed (the auto-route poll tries again later), the log names the step, and if the music was paused for the
     * switch the user is told, since no blind play/pause toggle is sent to undo it. */
    char f[48];
    if (ui_bt_codec_frame(norm, f, sizeof f) < 0) return -1;   /* 06b3 with SBC (VALUE1 0) + MAC payload, as always */
    const char *const steps[] = {
        "0666000C0006",                                 /* stock pre-stop: normalize local output state */
        "0642000C0000",                                 /* reset network/output mode */
        "0657000C0008",                                 /* work-mode 8 (required orchestration, not our work_mode) */
        "06c1000C0000",                                 /* initialize the player's BT subsystem */
        "0666000C0002",                                 /* out_dev = BT source */
        "0657000C0008",
        f,                                              /* the route's SBC codec frame for this device */
    };
    for (unsigned i = 0; i < sizeof steps / sizeof *steps; i++) {
        if (ipc_send_cmd(steps[i]) < 0) {
            fprintf(stderr, "route BT %s incomplete: step %u (%.12s) rejected%s\n", norm, i + 1, steps[i],
                    was_playing ? "; music was paused for it" : "");
            fflush(stderr);
            if (was_playing) ui_toast("Bluetooth didn't start - press Play to resume");
            return -1;
        }
        if (i == 4) modes_output_reset();                /* no longer on SPDIF / USB audio */
    }
    if (st.volume_seq) {
        char v[16];
        snprintf(v, sizeof v, "0715000C%04X", st.volume);
        ipc_send_cmd(v);
    }
    /* Safe minimal resume; deterministic load/play remains a future improvement. */
    if (st.have_track && st.position_ms > 0) ui_seek_to(st.position_ms);  /* resume position, not restart */
    snprintf(g_route_mac, sizeof g_route_mac, "%s", norm);
    ui_bt_codec_upgrade_arm(norm, 1);                      /* AAC/LDAC chosen: switch once BlueALSA has the PCM (no-op for SBC) */
    if (was_playing) {
        /* AAC/LDAC: switching codec renegotiates the link, which stopped songs a few seconds in (#13). So the music
         * waits, paused, until the switch is done (route_hold_tick), and plays on the final codec. SBC: play now. */
        if (bt_codec_upgrade_pending()) route_hold_start(norm);
        else {
            ipc_send_cmd("0201000C0000");
            resume_guard_start(1, norm, 1);
        }   /* play; the pause/play was a guess */
    }
    fprintf(stderr, "route BT %s (playing=%d pos=%ldms)\n", norm, was_playing, st.position_ms);
    fflush(stderr);
    return 0;
}
int ui_route_analog(void) {
    if (modes_output_busy()) return -1;
    if (!ui_local_playback_allowed()) return -1;
    if (!g_route_mac[0]) return 0;                       /* already on local/analog */
    if (ON_DISCFW) {
        g_route_mac[0] = 0;
        return 0;
    }
    track_state_t st;
    ipc_get_state(&st);
    int was_playing = g_playing;   /* real play state (raw st.state reports 0 while playing) */
    if (was_playing && ipc_send_cmd("0201000C0000") < 0) return -1;   /* pause; abort route if it can't be sent (don't switch output unpaused) */
    /* the route commands must land; if either fails, keep g_route_mac set + return failure so a
     * retry re-runs - clearing it would falsely say "on analog" and leave the player stuck on BT. */
    if (ipc_send_cmd("0666000C0006") < 0) return -1;     /* out_dev = analog/local DAC */
    if (ipc_send_cmd("0657000C0008") < 0) return -1;
    if (st.have_track && st.position_ms > 0) ui_seek_to(st.position_ms);
    if (was_playing) ipc_send_cmd("0201000C0000");       /* play */
    g_route_mac[0] = 0;
    ui_bt_codec_upgrade_cancel();
    ui_route_hold_cancel();
    ui_resume_guard_cancel();   /* nothing of the BT route outlives it */
    fprintf(stderr, "route analog (playing=%d)\n", was_playing);
    fflush(stderr);
    return 0;
}

/* Working-mode (audio SOURCE) switch. Replays the stock V2.28 sequences captured + live-verified
 * 2026-08-23: each sets the gadget selector byte (0642) + audio route (0657); the
 * player's state-machine thread reads the 0642 byte edge-triggered and (re)builds the USB gadget.
 * 0=Local 1=USB-DAC 2=BT-Receiving 3=USB-Storage. Pause first so the path isn't reconfigured mid-
 * output; only Local resumes (the others hand audio to the host/BT, where local playback is moot). */
/* Best-effort mirror of the current source mode. diskOS boots the player forced to LOCALPLAYER, so
 * 0 is correct at startup; it is not authoritative after a bare mq_ui restart mid-mode, so it is used
 * only to show the picker checkmark, never to block a switch (Local must always be re-issuable). */
/* _Atomic: written on the UI thread (ui_set_source_mode) and READ on the coldplug worker thread
 * (coldplug_should_run / coldplug_thread). A plain int here is a C11 data race; the atomic makes the
 * load/store well-defined (seq_cst) without a mutex for this single word. */
static _Atomic int g_source_mode = 0;
int ui_get_source_mode(void) {
    return g_source_mode;
}

/* SD operations share an admission gate. It closes before an export is queued and
 * reopens only after that export was observed and its return mount is confirmed. */
static int sd_exported_to_host(void);
static int coldplug_mounted(void);
static int rmguard_dir_ok(const char *dir);
static _Atomic int g_sd_writable = 1;
static _Atomic int g_sd_writers = 0;
static _Atomic int g_sd_hold = 0;
/* Player-launch verdict as the UI sees it: -1 = still pending, 0 = launched unprotected/unconfirmed,
 * 1 = this player's launch was confirmed guarded AND locally owned. Atomic because worker threads read
 * it through storage_media_local(). Admission stays CLOSED for anything but 1, which is why this is
 * separate from g_sd_hold: a PENDING verdict must not poison g_sd_phase the way a real hold does. */
static _Atomic int g_launch_verdict = -1;
static pthread_mutex_t g_sd_mode_mu = PTHREAD_MUTEX_INITIALIZER;
#define SD_EXPORT_MARKER "/tmp/.diskos_sd_export_intent"
typedef enum { SD_LOCAL, SD_DRAIN, SD_WAIT_HOST, SD_HOST, SD_WAIT_LOCAL, SD_UNKNOWN } sd_phase_t;
static sd_phase_t g_sd_phase = SD_LOCAL;
static uint32_t g_sd_deadline;
static int g_sd_return_mode;
static int g_sd_reissue;
/* Main loop rest. When no finger is down the loop sleeps until the next LVGL timer (animation frames included), a
 * touch on the panel, or news from the player or a worker thread - instead of waking every 30 ms to look. Workers
 * that hand results to the loop body (not to a timer) call ui_loop_wake(). The write end is non-blocking: a full
 * pipe already means "wake up". */
static int g_wake_pipe[2] = { -1, -1 };
void ui_loop_wake(void) {
    if (g_wake_pipe[1] >= 0) {
        char c = 1;
        ssize_t r = write(g_wake_pipe[1], &c, 1);
        (void)r;
    }
}
static void storage_tick(lv_timer_t *t);
/* storage_tick runs every 100 ms while a card handoff is moving, and once a second when there is nothing to do (a
 * settled local card, USB storage handed over, or a held card). Each transition into a moving phase calls
 * storage_fast(), so the first step after it is as prompt as before. */
static lv_timer_t *g_t_storage;
static void storage_fast(void) {
    if (g_t_storage) lv_timer_set_period(g_t_storage, 100);
}
static int storage_media_local(void);
static int storage_host_confirmed(void);
int ui_local_playback_allowed(void) {
    return atomic_load(&g_launch_verdict) == 1 && g_sd_phase == SD_LOCAL && !g_sd_hold && sd_io_healthy();
}

/* SD quiesce for a device Restart: closes both admission paths (sd_io leases and sd_write_begin writers) and keeps
 * storage_tick from reopening them while set (it otherwise resumes a closed-but-local card within ~100 ms). The caller
 * polls ui_sd_quiesce_drained() and either reboots or ends the quiesce, which reopens only a still-local card. */
static _Atomic int g_sd_quiesce = 0;
void ui_sd_quiesce_begin(void) {
    discshelf_stop();
    atomic_store(&g_sd_quiesce, 1);
    sd_io_hold();
    atomic_store(&g_sd_writable, 0);
}
int ui_sd_quiesce_drained(void) {
    return sd_io_active() == 0 && atomic_load(&g_sd_writers) == 0;
}
void ui_sd_quiesce_end(void) {
    atomic_store(&g_sd_quiesce, 0);
    if (g_sd_phase == SD_LOCAL && !g_sd_hold) {
        atomic_store(&g_sd_writable, 1);
        sd_io_resume();
    }
}
int sd_write_begin(void) {
    atomic_fetch_add(&g_sd_writers, 1);
    if (!atomic_load(&g_sd_writable) || sd_exported_to_host()) {
        atomic_fetch_sub(&g_sd_writers, 1);
        return 0;
    }
    return 1;
}
void sd_write_end(void) {
    atomic_fetch_sub(&g_sd_writers, 1);
}
int ui_source_switch_failed(void) {
    return g_sd_phase == SD_UNKNOWN || g_sd_hold;
}
int ui_source_switch_pending(void) {
    return g_sd_phase == SD_DRAIN || g_sd_phase == SD_WAIT_HOST || g_sd_phase == SD_WAIT_LOCAL;
}
/* State is recorded before sending a request, so a UI restart cannot forget a
 * queued export. E/H/R distinguish an unobserved export from a confirmed one. */
static int storage_mark(char phase, int mode) {
    char tmp[] = SD_EXPORT_MARKER ".XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0) return 0;
    char b[8];
    int n = snprintf(b, sizeof b, "%c %d\n", phase, mode);
    int ok = write(fd, b, (size_t)n) == n && fsync(fd) == 0;
    if (close(fd) != 0) ok = 0;
    if (!ok || rename(tmp, SD_EXPORT_MARKER) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}
/* Verifying our own PATH is not enough: the already-running stock player can
 * have inherited an unprotected environment from an older boot image. */
static int storage_player_guarded(void) {
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *e;
    int found = 0, ok = 1;
    while (ok && (e = readdir(d))) {
        if (e->d_name[0] < '0' || e->d_name[0] > '9') continue;
        char p[320], comm[64];
        snprintf(p, sizeof p, "/proc/%s/comm", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        char *got = fgets(comm, sizeof comm, f);
        fclose(f);
        if (!got || strcmp(comm, "mq_player\n")) continue;
        found++;
        snprintf(p, sizeof p, "/proc/%s/environ", e->d_name);
        f = fopen(p, "r");
        if (!f) {
            ok = 0;
            break;
        }
        char env[8192];
        size_t n = fread(env, 1, sizeof env - 1, f);
        int err = ferror(f);
        fclose(f);
        env[n] = 0;
        if (err || n == sizeof env - 1) {
            ok = 0;
            break;
        }
        int guarded = 0;
        for (size_t i = 0; i < n; i += strlen(env + i) + 1) {
            if (strncmp(env + i, "PATH=", 5)) continue;
            char *path = env + i + 5, *sep = strchr(path, ':');
            if (sep) *sep = 0;
            guarded = path[0] == '/' && rmguard_dir_ok(path);
            break;
        }
        if (!guarded) ok = 0;
    }
    closedir(d);
    return found > 0 && ok;
}
static int source_send(int mode) {
    {
        ui_route_forget("source change");
        bt_autoroute_reset();
    }   /* the source owns the output now */
    if (ipc_send_cmd("0666000C0006") < 0) return -1;
    modes_output_reset();                                /* every source change starts from the internal DAC route */
    switch (mode) {
        case 0:
            if (ipc_send_cmd("0642000C0000") < 0) return -1;
            return ipc_send_cmd("0657000C0008");
        case 1:                                          /* USB DAC: the player's own USB DAC work mode (1). With 8 (local
                                                          * playback) the gadget binds and the host plays, but the player
                                                          * never reads the incoming audio: silent on the latest firmware. */
            if (ipc_send_cmd("0642000C0002") < 0) return -1;
            return ipc_send_cmd("0657000C0001");
        case 2:
            if (ipc_send_cmd("0818000C0000") < 0 || ipc_send_cmd("0642000C0000") < 0) return -1;
            return ipc_send_cmd("0657000C0006");
        case 3:
            if (ipc_send_cmd("0642000C0001") < 0) return -1;
            return ipc_send_cmd("0657000C0008");
            /* BT streaming and AirPlay: the 0657 values verified on the hardware before the 1.2.0 rebase (WORK_MODE 5 and a
             * listener on port 5000 for AirPlay). The rebase took upstream's switch, which has no such modes, so these two
             * rows silently did nothing since. */
        case 4:
            if (ipc_send_cmd("0642000C0000") < 0) return -1;
            return ipc_send_cmd("0657000C0007");
        case 5:
            if (ipc_send_cmd("0642000C0000") < 0) return -1;
            return ipc_send_cmd("0657000C000A");
    }
    return -1;
}
static void storage_unknown(const char *why) {
    sd_io_hold();
    atomic_store(&g_sd_writable, 0);
    sonic_stop();
    g_sd_phase = SD_UNKNOWN;
    fprintf(stderr, "storage: %s; SD access remains held\n", why);
    fflush(stderr);
    ui_toast("Storage state uncertain - reboot device");
}
/* On discfw a working mode is a boot mode: discsys restarts the Disc into it, and back. */
static int discfw_source_mode(int mode) {
    static const char *const NAME[] = { "player", "usbdac", "btrx", "storage" };
    if (mode < 0 || mode > 3) {
        ui_toast("Not available on this firmware");
        return -1;
    }
    if (mode == g_source_mode) return 0;
    stats_flush();
    eqstore_flush();
    usage_save();
    if (discfw_send("mode %s", NAME[mode]) != 0) {
        ui_toast("Couldn't switch mode");
        return -1;
    }
    if (mode != 0) ma_mode_leaving();                    /* one mode at a time: Sendspin needs Playback */
    ui_toast("Restarting...");
    return 0;
}
int ui_set_source_mode(int mode) {
    if (ON_DISCFW) return discfw_source_mode(mode);
    if (modes_output_busy()) {
        ui_toast("Switching output - try again");
        return -1;
    }
    if (mode < 0 || mode > 5) return -1;                 /* 0 Playback, 1 USB DAC, 2 BT DAC, 3 USB storage, 4 BT streaming, 5 AirPlay */
    if (modes_output_route() == OUT_USB) {
        if (mode == 0) return modes_output_mode_switch(OUT_INTERNAL);
        ui_toast("Return to playback before changing USB mode");
        return -1;
    }
    if (mode != 5) ma_mode_leaving();                    /* MA Sendspin rides on AirPlay: another mode turns it off */
    if (ui_source_switch_pending()) {
        ui_toast("Storage is switching");
        return -1;
    }
    if (g_sd_phase == SD_UNKNOWN || g_sd_hold || !sd_io_healthy()) {
        ui_toast("SD access is held this boot");
        return -1;
    }
    /* Every source change drives the player (and USB/card ownership with it), so none may happen before this
     * boot's launch verdict has qualified the player - a PENDING or negative verdict refuses it too. */
    if (atomic_load(&g_launch_verdict) != 1) {
        ui_toast("SD access is not ready yet");
        return -1;
    }
    if (mode == 3) {
        if (g_sd_phase == SD_HOST) return 0;
        if (!scanner_yield()) {
            ui_toast("Let the library scan finish first");
            return -1;
        }
        if (!storage_player_guarded()) {
            ui_toast("Storage protection is unavailable");
            return -1;
        }
        if (!storage_media_local()) {
            ui_toast("SD card is not ready");
            return -1;
        }
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_nsec += 200000000L;
        if (ts.tv_nsec >= 1000000000L) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000L;
        }
        if (pthread_mutex_timedlock(&g_sd_mode_mu, &ts) != 0) {
            ui_toast("SD card is busy - try again");
            return -1;
        }
        if (!storage_mark('D', 3)) {
            pthread_mutex_unlock(&g_sd_mode_mu);
            ui_toast("Couldn't prepare USB storage");
            return -1;
        }
        sd_io_hold();
        atomic_store(&g_sd_writable, 0);
        g_source_mode = 3;
        g_sd_phase = SD_DRAIN;
        sonic_stop();
        g_sd_deadline = lv_tick_get() + 20000;
        storage_fast();
        art_cancel();
        pthread_mutex_unlock(&g_sd_mode_mu);
        return 0;
    }
    if (g_sd_phase == SD_HOST) {
        if (!storage_mark('R', mode)) {
            ui_toast("Couldn't leave USB storage");
            return -1;
        }
        g_sd_return_mode = mode;
        g_sd_phase = SD_WAIT_LOCAL;
        g_sd_deadline = lv_tick_get() + 20000;
        storage_fast();
        if (source_send(mode) < 0) {
            storage_unknown("return request failed");
            return -1;
        }
        return 0;
    }
    int was_playing = g_playing;
    if (was_playing && ipc_send_cmd("0201000C0000") < 0) {
        ui_toast("Player is busy - try again");
        return -1;
    }
    if (source_send(mode) < 0) {
        ui_toast("Couldn't switch mode");
        return -1;
    }
    g_source_mode = mode;
    if (mode == 0 && was_playing) ipc_send_cmd("0201000C0000");
    return 0;
}
static void storage_resume_local(void) {
    if (unlink(SD_EXPORT_MARKER) != 0 && errno != ENOENT) {
        storage_unknown("cannot clear handoff state");
        return;
    }
    if (!sd_io_resume()) {
        storage_unknown("local mount changed during return");
        return;
    }
    atomic_store(&g_sd_writable, 1);
    g_sd_phase = SD_LOCAL;
    g_source_mode = g_sd_return_mode;
    g_sd_reissue = 0;
    albumwall_prewarm_seed();
    fprintf(stderr, "storage: local mount confirmed; SD readers and artwork cache resumed\n");
    fflush(stderr);
}
static void storage_tick(lv_timer_t *t) {
    if (t) {
        int moving = g_sd_phase == SD_DRAIN || g_sd_phase == SD_WAIT_HOST || g_sd_phase == SD_WAIT_LOCAL ||
                     (g_sd_phase == SD_LOCAL && !sd_io_allowed());
        lv_timer_set_period(t, moving ? 100 : 1000);
    }
    if (g_sd_hold || atomic_load(&g_sd_quiesce)) return;   /* a Restart is draining the card: never reopen it here */
    if (!sd_io_healthy()) {
        if (g_sd_phase != SD_UNKNOWN) storage_unknown("artwork decoder did not exit");
        return;
    }
    if (g_sd_phase == SD_LOCAL) {
        if (!sd_io_allowed() && storage_media_local()) {
            if (sd_io_resume() && mdb_library_empty() && !mdb_load_failed()) scanner_start();
        }
        return;
    }
    if (g_sd_phase == SD_DRAIN) {
        if (sd_io_active() == 0 && atomic_load(&g_sd_writers) == 0) {
            if (!storage_mark('E', 3)) {
                storage_unknown("cannot record export request");
                return;
            }
            g_sd_phase = SD_WAIT_HOST;
            g_sd_deadline = lv_tick_get() + 20000;
            if (g_playing && ipc_send_cmd("0201000C0000") < 0) {
                storage_unknown("pause request failed");
                return;
            }
            if (source_send(3) < 0) storage_unknown("export request failed");
            return;
        }
        if ((int32_t)(lv_tick_get() - g_sd_deadline) >= 0) {
            /* No export command was sent. Existing readers must finish before the
             * gate can reopen; never claim a transfer occurred. */
            storage_unknown("SD readers did not finish");
        }
    } else if (g_sd_phase == SD_WAIT_HOST) {
        if (storage_host_confirmed() && !coldplug_mounted()) {
            if (!storage_mark('H', 3)) {
                storage_unknown("cannot record completed export");
                return;
            }
            g_sd_phase = SD_HOST;
            g_sd_reissue = 0;
            fprintf(stderr, "storage: export confirmed with no local mount\n");
            fflush(stderr);
        } else if ((int32_t)(lv_tick_get() - g_sd_deadline) >= 0) storage_unknown("export not confirmed");
        /* A recovered E/R marker must not drive the player before this launch is qualified: the reissue
         * is a storage TRANSITION, so it belongs behind the same gate as every other card access. */
        else if (g_sd_reissue && atomic_load(&g_launch_verdict) == 1 && source_send(3) == 0) g_sd_reissue = 0;
    } else if (g_sd_phase == SD_WAIT_LOCAL) {
        if (storage_media_local()) {
            storage_resume_local();
            return;
        }
        if ((int32_t)(lv_tick_get() - g_sd_deadline) >= 0) storage_unknown("return mount not confirmed");
        /* same gate as the recovered export above: a recovered R marker must not drive the player before
         * this launch is qualified */
        else if (g_sd_reissue && atomic_load(&g_launch_verdict) == 1 && source_send(g_sd_return_mode) == 0)
            g_sd_reissue = 0;
    }
}
static void storage_init(void) {
    sd_io_init(storage_media_local);
    FILE *f = fopen(SD_EXPORT_MARKER, "r");
    if (f) {
        char phase = 0;
        int mode = 0;
        int n = fscanf(f, "%c %d", &phase, &mode);
        fclose(f);
        atomic_store(&g_sd_writable, 0);
        if (n == 2 && (phase == 'H' || phase == 'E') && storage_host_confirmed() && !coldplug_mounted()) {
            g_sd_phase = storage_mark('H', 3) ? SD_HOST : SD_UNKNOWN;
            g_source_mode = 3;
        } else if (n == 2 && phase == 'E' && mode == 3) {
            g_sd_phase = SD_WAIT_HOST;
            g_source_mode = 3;
            g_sd_reissue = 1;
            g_sd_deadline = lv_tick_get() + 20000;
        } else if (n == 2 && phase == 'R' && mode >= 0 && mode < 3) {
            g_sd_phase = SD_WAIT_LOCAL;
            g_sd_return_mode = mode;
            g_source_mode = 3;
            g_sd_reissue = 1;
            g_sd_deadline = lv_tick_get() + 20000;
        } else if (n == 2 && phase == 'D' && !sd_exported_to_host()) {
            /* D is always replaced by E before any export command is sent. */
            if (unlink(SD_EXPORT_MARKER) == 0) {
                g_sd_phase = SD_LOCAL;
                atomic_store(&g_sd_writable, 1);
            }
            else g_sd_phase = SD_UNKNOWN;
        } else g_sd_phase = SD_UNKNOWN;
    } else if (errno != ENOENT || sd_exported_to_host()) {
        g_sd_phase = SD_UNKNOWN;
        atomic_store(&g_sd_writable, 0);
    }
    if (g_sd_hold) {
        g_sd_phase = SD_UNKNOWN;
        atomic_store(&g_sd_writable, 0);
    }
    if (g_sd_phase == SD_LOCAL && !g_sd_hold) sd_io_resume();
}

static int book_session_active(void);   /* fwd: an audiobook is the active playback context (defined with the book statics) */

/* Re-send every MANAGED audio setting (cfg value >= 0). Called once the player is confirmed
 * ready and again on reconnect; unmanaged (-1) settings are left as the player has them. */
/* The play mode the player was last SENT successfully (0..4), -1 = unknown (player reconnect until the re-send, a
 * failed send), -2 = nothing sent yet by THIS UI process. cfg work_mode is the user's PREFERRED mode; this is the
 * applied one, which Up Next needs to pick the right order. Every 0102 send goes through send_play_mode. */
static int g_mode_applied = -2;
static int send_play_mode(int mode) {
    char m[16];
    snprintf(m, sizeof m, "0102000C%04X", mode & 0xFFFF);
    int rc = ipc_send_cmd(m);
    g_mode_applied = (rc == 0 && mode >= 0 && mode <= 4) ? mode : -1;
    return rc;
}
/* The mode the player is using now, -1 if unknown. A UI restart under a still-running player (crash respawn, deploy)
 * gets no reconnect and so no re-send: the player is then still on the mode the previous UI process sent, which it
 * stored in cfg before sending. If diskOS has never stored a mode it never sends one, so the player is on its own
 * saved PLAY_MODE. */
int ui_play_mode_now(void) {
    if (g_mode_applied >= 0) return g_mode_applied;
    if (book_session_active()) return -1;
    int wm = simple_cfg_get_int("work_mode", -1);
    if (wm < 0) return mdb_sysconfig_play_mode();
    if (g_mode_applied == -2 && wm <= 4) return wm;
    return -1;
}
static void reapply_audio_body(void);
static void reapply_sends(void);
static int g_reapply_tries;
static lv_timer_t *g_reapply_tmr;
static void reapply_retry_cb(lv_timer_t *t);
static void reapply_later(void) {
    g_reapply_tmr = lv_timer_create(reapply_retry_cb, 1500, NULL);
    if (g_reapply_tmr) lv_timer_set_repeat_count(g_reapply_tmr, 1);
}
static void reapply_send_all(void) {                      /* the sends, quietly; a failure schedules another try */
    ipc_quiet_begin();
    reapply_sends();
    int fails = ipc_quiet_end();
    if (fails && g_reapply_tries < 3) {
        g_reapply_tries++;
        reapply_later();
    }
    else g_reapply_tries = 0;
    if (fails) fprintf(stderr, "reapply: %d sends failed (try %d)\n", fails, g_reapply_tries);
}
/* Re-sync the managed settings after a player (re)start. Silent: the player is still waking and its queue can be full
 * for a moment; anything that didn't go through is sent again a little later (3 tries), never a "didn't respond" toast.
 * Only the first pass resets the cached player state (mode, output route); a retry just sends again, so a choice made
 * in between (an output switch) is never undone. */
void ui_reapply_audio(void) {
    if (g_reapply_tmr) {
        lv_timer_delete(g_reapply_tmr);
        g_reapply_tmr = NULL;
    }   /* a new (re)start supersedes old retries */
    g_reapply_tries = 0;
    reapply_audio_body();
    reapply_send_all();
}
static void reapply_retry_cb(lv_timer_t *t) {
    (void)t;
    g_reapply_tmr = NULL;                       /* one-shot: LVGL deletes it after this call */
    if (modes_output_busy()) {
        reapply_later();
        return;
    }  /* an output switch owns the player right now: try later */
    reapply_send_all();
}
static void reapply_audio_body(void) {
    /* NOTE: the v2.40 local-init (0666 route + 0657 LOCALPLAYER work-mode, which fixes the "g_fiio_local
     * is null" / NO_WORK_MODE start_local failure) is DELIBERATELY NOT sent here. This runs at boot-ready
     * and on reconnect, when a freshly-booted player is still idle-fresh - sending 0666 then either wedges
     * it or doesn't stick (device-verified: work-mode stayed NULL despite this running at cold boot). The
     * local-init is instead handled by the v2.40 work-mode handshake (localplayer_workmode_cb), which uses the
     * player's a607 mode oracle to set + confirm LOCALPLAYER once the player is ready - see there. */
    /* defaults match the device's observed current state (DRE on, Gain low, analog out,
     * Slow-LL filter) so a boot re-apply doesn't change the sound until the user does. */
    g_mode_applied = -1;   /* a fresh or reconnected player: unknown until the mode below is re-sent */
    modes_output_reset();  /* a fresh or reconnected player is on the internal DAC: the SPDIF setting mirrors that */
}
static void reapply_sends(void) {
    ui_set_dre(simple_cfg_get_int("audio_dre",    1));
    ui_set_gain(simple_cfg_get_int("audio_gain",  0));
    /* Output route (raw 0666) is deliberately not reapplied here: this also runs on player
     * RECONNECT, and sending 0666 to a freshly-booted player can wedge it (see the reconnect
     * warning below). Analog is the boot default; SPDIF / USB audio are chosen per player run
     * (modes.c, never persisted), so there is no output route to restore here. */
    ui_set_dac_filter(simple_cfg_get_int("audio_filter", 1));
    ui_set_replay_gain(simple_cfg_get_int("replay_gain", 0));
    /* The rest of the managed settings, reapplied so a player restart/reconnect can't leave the
     * player out of sync with what Settings shows. Each is sent only when
     * a real value is stored - the setters have inconsistent unmanaged handling, so guard here
     * rather than trust their internal clamps (e.g. ui_set_maxvol(-1) would send volume 0). */
    {
        int wm = simple_cfg_get_int("work_mode", -1);
        if (book_session_active()) send_play_mode(4);                      /* an active book must stay in Single mode across a reconnect, not be reset to the music mode */
        else if (wm >= 0 && wm <= 4) ui_set_workmode(wm);                  /* stored play mode; don't let a garbage cfg get rewritten to 0 */
        int mp = simple_cfg_get_int("memory_play", -1);
        if (mp >= 0)             ui_set_memory(mp);    /* Resume Playback */
        int gp = simple_cfg_get_int("gapless", -1);
        if (gp >= 0)             ui_set_gapless(gp);
        int mv = simple_cfg_get_int("max_vol", -1);
        if (mv >= 10)            ui_set_maxvol(mv);    /* <10 or unset = skip */
        int bl = simple_cfg_get_int("balance", -100);
        if (bl >= -10 && bl <= 10) ui_set_balance(bl);   /* -1 is a VALID balance */
    }
}
/* When a play triggers a full list rebuild (seconds), we show "Starting..." and
 * confirm via the next a2 track update (the verified oracle); g_play_pending holds
 * the start tick (0 = nothing pending). Cleared on track update or a 6s timeout. */
static uint32_t g_play_pending = 0;
/* ---- Resume guard (issue #13: songs stopping ~6 s into a playlist on Bluetooth) --------------------------------
 * A Bluetooth re-route (the player restarts its audio when a new list is built and the auto-route sends it back to
 * the headphones) pauses and resumes with one toggle chosen by a guess at the play state, which can leave the song
 * stopped. Position-based play state can't tell that apart from a pause on the headphones or a song's end, so the
 * guard is narrow:
 *  - it watches only while the same headphones, player session and track are current, and stops at a song's end or
 *    when the user presses Play/Pause on screen (ui_resume_guard_cancel), or after 10 s;
 *  - after a re-route (reason 1), if position stops moving for 3.5 s it presses play once; if music still doesn't move,
 *    it shows a hint instead of acting again;
 *  - after an AAC/LDAC switch (reason 2) it only shows the hint: it never presses play, never changes the codec and
 *    never remembers a "failed" codec from a stop alone. */
static uint32_t g_rg_until, g_rg_still;
static unsigned g_rg_generation, g_rg_path_seq;
static int g_rg_pos_id, g_rg_reason, g_rg_resumed;
static char g_rg_mac[20], g_rg_path[TRACK_PATH];
void ui_resume_guard_cancel(void) {
    g_rg_until = 0;
}
static void resume_guard_start(int reason, const char *mac, int force) {
    ui_resume_guard_cancel();
    if (!force && !g_playing && !g_play_pending) return;  /* nothing was playing: nothing to protect */
    track_state_t st;
    ipc_get_state(&st);
    if (!mac || !mac[0] || strcmp(mac, ui_route_mac()) || !st.have_track) return;
    snprintf(g_rg_mac, sizeof g_rg_mac, "%s", mac);
    snprintf(g_rg_path, sizeof g_rg_path, "%s", st.path);
    g_rg_path_seq = st.path_seq;
    g_rg_pos_id = st.pos_id;
    g_rg_generation = ipc_generation();
    g_rg_reason = reason;
    g_rg_resumed = 0;
    g_rg_still = 0;
    g_rg_until = (lv_tick_get() + 10000) | 1;
}
void ui_resume_guard_arm(int reason, const char *mac) {
    resume_guard_start(reason, mac, 0);
}
static void resume_guard_tick(int playing) {
    if (!g_rg_until) return;
    uint32_t now = lv_tick_get();
    track_state_t st;
    ipc_get_state(&st);
    if ((int32_t)(now - g_rg_until) > 0 || g_rg_generation != ipc_generation()
       || strcmp(g_rg_mac, ui_route_mac()) || !st.have_track
       || strcmp(g_rg_path, st.path) || g_rg_pos_id != st.pos_id || g_rg_path_seq != st.path_seq
       || (st.duration_ms > 0 && st.position_ms >= st.duration_ms - 1500)) {
        ui_resume_guard_cancel();
        return;                 /* something else changed, or the song is ending: not ours */
    }
    if (playing) {
        g_rg_still = 0;
        return;
    }
    if (!g_rg_still) {
        g_rg_still = now | 1;
        return;
    }
    if (lv_tick_elaps(g_rg_still) < 3500) return;
    g_rg_still = 0;
    /* "Not playing" here only means the position stopped moving, which can also be
     * late position reports while the music plays. The only command we have is a play/pause TOGGLE, which would then
     * PAUSE working audio (seen as a song pausing ~5-6 s in). So the guard never sends one: it only offers the hint. */
    ui_resume_guard_cancel();
    fprintf(stderr, "resume guard: position not advancing for 3.5 s after a %s; hint shown, no command sent\n",
            g_rg_reason == 2 ? "codec switch" : "route");
    fflush(stderr);
    ui_toast("Playback paused - press Play to resume");
}
static char g_play_initpath[TRACK_PATH] = "";   /* track path at play-initiation (for the pending-clear) */
static char g_play_inittitle[160] = "";  /* title at play-init: tracks of one CUE/ISO share a path, so a title change also confirms */
static int g_play_initposid = 0;         /* a2 pos_id (LIST_SONG_0.ID) at play-init: a change is a row change even inside one shared file */
static long g_play_initpos = 0;          /* position at play-init: a backward jump = restart (same-track replay) */
/* V2.40 LOCALPLAYER work-mode one-shot. Mechanism (RE'd from mq_player_v240):
 *  - v2.40's player needs 0666(local route)+0657(LOCALPLAYER work-mode) set at runtime or local
 *    start_local fails ("work mode NULL"/NO_WORK_MODE -> g_fiio_local null). Protocol 0657=8 maps to
 *    internal work-mode 1 (LOCALPLAYER); 0 = NO_WORK_MODE.
 *  - WHY an early 0657 doesn't stick: an async mode-control thread (player 0x4dca64) keeps running after
 *    the /player command server goes live. It runs ~50x100ms polls + up to ~2s of 1s sleeps (~7s worst
 *    case), calling close_player() (resets work-mode to 0) and re-initing per late hardware state - which
 *    clobbers any 0657 sent inside that window. So we wait past it (~8s guard; we use 9s) before sending.
 *  - why there is no a607 oracle on /ui: the 0607 query handler writes its a607 reply to a SEPARATE
 *    fd-based transport (mask 0, raw write to fd 0x83e5f4), never the /ui mqueue - so we can never see it.
 *    There is NO deterministic /ui frame meaning "late init finished". a1=needs playback, a2=server
 *    liveness only, a714=volume. The best anchor is: solicit a2 with 02020008, then a fixed settle delay.
 *  - IDLE PLAYER IS SILENT: a fresh cold-boot player emits nothing unsolicited, so ipc_rx_frames() stays
 *    0 forever unless we poke it. We therefore actively send 02020008 every tick until it answers (a2),
 *    anchor the settle timer on that first response, then send 0666+0657 EXACTLY ONCE per player
 *    generation. Gated Local source + analog output (g_route_mac empty) so it never stomps a BT A2DP
 *    route, never while a play is pending. The play-timeout handler re-asserts once as a safety net. */
static unsigned g_play_sent_gen = 0xFFFFFFFFu;   /* ipc generation in which a play command was last sent: that generation's one-shot is moot */
void ui_note_transport_sent(void) {
    g_play_sent_gen = ipc_generation();
}
static void localplayer_workmode_cb(lv_timer_t *t) {
    /* These commands drive the player and its USB/card ownership, so they need the same admission as any
     * other card access: a qualified launch verdict, SD not held, no decoder fault. A pending verdict waits
     * (the timer retries), it is never a reason to go ahead. */
    if (!ui_local_playback_allowed()) return;
    static unsigned done_gen = 0xFFFFFFFFu;   /* generation whose one-shot we've already sent */
    static unsigned wait_gen = 0xFFFFFFFFu;   /* generation whose settle timer is running */
    static uint32_t wait_start = 0;
    static unsigned rx_gen  = 0xFFFFFFFFu;    /* generation the rx_base snapshot belongs to */
    static unsigned rx_base = 0;              /* cumulative rx_frames at the start of this generation */
    if (!fw_needs_localplayer_init()) {
        lv_timer_del(t);
        return;
    }
    if (ui_get_source_mode() != 0 || g_route_mac[0]) return;   /* only while Local source + analog output */
    if (modes_output_busy()) return;                            /* an output switch owns 0666/0642/0657 right now */
    if (g_play_pending) return;                                 /* never inject 0666 into a starting play */
    if (book_session_active()) return;                          /* never re-init the route under an active book: 0666 interrupts the stream (books clear g_play_pending, so this is the remaining guard) */
    unsigned gen = ipc_generation();
    unsigned rx  = ipc_rx_frames();           /* CUMULATIVE across generations -> anchor per-generation via rx_base */
    if (rx_gen != gen) {
        rx_gen = gen;
        rx_base = rx;
    }           /* new generation -> snapshot the count */
    if (rx == rx_base) {
        ipc_send_probe("02020008");
        return;
    }   /* SOLICIT: THIS generation's player hasn't answered yet (idle player is silent) */
    if (gen == done_gen) return;                                /* already sent this generation */
    if (g_play_sent_gen == gen) {                                /* a play was started this generation (the play path sends its own preamble while stopped): g_playing is only inferred, so never risk 0666 mid-stream */
        done_gen = gen;
        fprintf(stderr, "v2.40 workmode: local-init skipped, play already sent (gen %u)\n", gen);
        fflush(stderr);
        return;
    }
    uint32_t now = lv_tick_get();
    if (wait_gen != gen) {
        wait_gen = gen;
        wait_start = now;
        return;
    }   /* first response this gen -> start settle */
    if (now - wait_start < 9000) return;                        /* settle past the ~7s mode-control-thread window */
    /* Already PLAYING locally (the user started a song inside the settle window): the player has a working local
     * route and work-mode and the card isn't exported - exactly the state this one-shot exists to establish - and
     * 0666 would close the stream mid-song (seen live on V2.57). Count this generation as initialised. */
    if (g_playing) {
        done_gen = gen;
        fprintf(stderr, "v2.40 workmode: local-init skipped, already playing (gen %u)\n", gen);
        fflush(stderr);
        return;
    }
    /* USB gadget selector -> Local/no-export: tears down any mass-storage the stock player
     * auto-bound from a persisted WORK_MODE=4 (recovers hand-deploys + belt-and-suspenders for
     * the flashed boot gate). Sent past the settle window so the async mode-control thread can't
     * clobber it. If the send fails, don't mark this generation done - retry next tick rather than
     * leave the card exported. */
    if (modes_local_init(1) < 0) return;   /* 0642 gadget (0 = none, 5 = USB host), 0666 local route (6 internal, 4 SPDIF, 3 USB audio: (re)inits the local device, creates g_fiio_local), 0657 8 LOCALPLAYER work-mode (fixes NO_WORK_MODE) */
    done_gen = gen;   /* only mark this generation initialised once all three commands were actually sent */
    fprintf(stderr, "v2.40 workmode: local-init sent once (gen %u)\n", gen);
    fflush(stderr);
}
void ui_rescan_library(void) {
    if (scanner_active()) {
        if (scanner_cancel()) ui_toast("Cancelling scan...");
        return;
    }   /* refused once it is committing: completion reports */   /* the row reads "Stop" while a scan runs */
    if (!ui_local_playback_allowed()) {
        ui_toast("Return to local playback to scan");
        return;
    }
    if (!sd_io_allowed()) {
        ui_toast("SD card is not ready");
        return;
    }
    if (scanner_start() != 0) {
        ui_toast("Couldn't start library scan");
        return;
    }
    if (th_zune()) {
        zune_scan_show();
        return;
    }
    ui_toast("Scanning library...");
}
/* Poll for scan completion: reload the library from the rebuilt DB, refresh the view, toast. */
/* 1 once every .m4b has been moved out of SONG into BOOKS. Until then a music play (which the stock player
 * builds server-side from the unfiltered SONG table) could queue a book, so the play path gates on this. */
static int g_books_migrated = 0;
static int books_ensure_migrated(void) {
    if (g_books_migrated) return 1;
    if (mdb_books_none() || mdb_migrate_books()) {
        g_books_migrated = 1;
        return 1;
    }   /* idempotent: a no-op when SONG has no .m4b */
    return 0;
}
/* Retry book migration off the main loop until it succeeds, then stop. mdb_migrate_books can fail on a
 * transient reader lock at startup; without a retry a .m4b left in SONG would keep leaking into the stock
 * player's music queue for the whole session. Idempotent, so re-running once the lock clears is safe. */
static void migrate_books_retry_cb(lv_timer_t *t) {
    if (mdb_load_busy()) return;                    /* its reader looks for books on the way (mdb_books_none) */
    lv_timer_set_period(t, 3000);
    if (books_ensure_migrated()) lv_timer_del(t);   /* 1 = clean or committed -> done */
}
/* Port playlists on upgrade (e.g. a pre-1.2.0 diskOS library on V2.57): stock's player creates its own playlist index
 * (placeholder names "custom list <id>", missing later diskOS playlists) when it first starts, possibly after the UI. So
 * reconcile from boot, retrying until the index exists and agrees - never waiting for the user to open Playlists.
 * Bounded: 5 s apart for 5 minutes; every playlist listing syncs again anyway. */
static void playlist_port_cb(lv_timer_t *t) {
    static int tries;
    if (mdb_playlist_sync_registry() == 2 || ++tries >= 60) lv_timer_del(t);
}
/* Smart Playlists: the sound scan may run while the Disc plays its own music from its own card */
static void sonic_poll(lv_timer_t *t) {
    (void)t;
    if (!sonic_enabled()) {
        sonic_tick(0, 0, 0);
        return;
    }
    static int was_plugged;
    int plugged = usage_plugged_in() == 1;
    if (was_plugged && !plugged && cfg_get_int("smart_charging", 1)) {
        sonic_status_t s;
        sonic_status(&s);
        if (s.state == SONIC_RUNNING) ui_toast("Charging off\nSmart Playlists scan paused");
    }
    was_plugged = plugged;
    sonic_tick(sd_io_allowed() && storage_media_local(), plugged, modes_current() != 0);
}
/* Settings > Library > Rescan When Charging: one quiet scan each time the Disc is plugged in, or is found plugged in at the
 * start (back from USB storage, or a card filled elsewhere). Only after a minute on power, so a brief contact starts
 * nothing, and it stops with the power; the next one goes on from there. The sound scan follows it as it follows every scan. */
#define CHARGE_SETTLE_MS 60000
static void scan_when_charging(void) {
    static uint32_t since;
    static int plugged_before, done;
    int plugged = usage_plugged_in() == 1, on = cfg_get_int("rescan_charging", 0);
    if (plugged != plugged_before) {
        plugged_before = plugged;
        since = lv_tick_get();
        done = 0;
    }
    if (!plugged || !on) {
        if (scanner_active() && scanner_quiet()) scanner_abort();
        return;
    }
    if (done || lv_tick_elaps(since) < CHARGE_SETTLE_MS) return;
    if (scanner_active() || mdb_load_busy() || !ui_local_playback_allowed() || !sd_io_allowed() || !storage_media_local() || modes_current() != 0) return;
    if (scanner_start_quiet() == 0) done = 1;
}
static int g_reread_tries;     /* > 0: the last reread found the database locked and is due again */
static uint32_t g_reread_at;
static void library_reread(void) {
    mdb_load();               /* reload the in-memory library (also invalidates the group caches) */
    g_reread_tries = mdb_load_failed() && g_reread_tries < 10 ? g_reread_tries + 1 : 0;
    g_reread_at = lv_tick_get();
    library_ensure_capacity(); /* grow row buffers if a clean first-boot 1-song alloc just gained thousands */
    library_refresh();        /* rebuild whatever Library view is showing */
    albumwall_prewarm_seed(); /* queue covers for any newly-scanned albums (no Album-view visit required) */
}
static void scanner_poll(lv_timer_t *t) {
    (void)t;
    static int quiet_new = -1;         /* songs a quiet scan brought that the screen doesn't know yet, -1 = nothing to show */
    scan_when_charging();
    ui_scan_orbit(scanner_active() && !scanner_quiet());   /* the dot runs around the rim while a scan runs (lost in the 1.2.0 merge) */
    int finished = scanner_take_finished();
    if (finished && scanner_quiet()) {
        int added, changes = scanner_changes(&added);
        if (changes) quiet_new = (quiet_new > 0 ? quiet_new : 0) + added;
    }
    if (quiet_new >= 0 && !scanner_active() && lv_display_get_inactive_time(NULL) > 5000) {   /* reading the library again takes a moment: not under a finger */
        library_reread();
        if (quiet_new > 0) {
            char b[48];
            snprintf(b, sizeof b, "%d new song%s", quiet_new, quiet_new == 1 ? "" : "s");
            ui_toast(b);
        }
        quiet_new = -1;
    }
    if (g_reread_tries && !scanner_active() && lv_tick_elaps(g_reread_at) > 3000) {
        library_reread();
        if (!mdb_load_failed()) ui_toast("Library updated");
    }
    if (finished && !scanner_quiet()) {
        quiet_new = -1;
        library_reread();
        int done = 0, total = 0;
        scanner_progress(&done, &total);
        int skipped = scanner_skipped();
        int unsup = scanner_unsupported();   /* AAC/M4A/OGG/... present but not indexable yet */
        char b[80];
        int oc = scanner_outcome();
        if (mdb_load_failed()) snprintf(b, sizeof b, "Library busy, trying again");  /* the shown list is the old one: don't claim the scan's count */
        else if (oc == SCAN_OUT_CANCELLED) snprintf(b, sizeof b, "Scan cancelled");   /* rolled back: the library is exactly as it was */
        else if (oc == SCAN_OUT_NO_SD)  snprintf(b, sizeof b, "Insert an SD card to scan");    /* SD not mounted; library kept */
        else if (oc == SCAN_OUT_FAILED) snprintf(b, sizeof b, "Scan failed - library kept");   /* before any count branch: a failure with 0 files counted is not "No music found" */
        else if (total > 0 && skipped > 0) snprintf(b, sizeof b, "Scanned %d song%s; %d files skipped", total, total == 1 ? "" : "s", skipped);
        else if (total > 0 && unsup > 0)
            snprintf(b, sizeof b, "Scanned %d song%s (%d unsupported)", total, total == 1 ? "" : "s", unsup);
        else if (total > 0)     snprintf(b, sizeof b, "Scanned %d song%s", total, total == 1 ? "" : "s");
        else if (done > 0)      snprintf(b, sizeof b, "Scan failed - library kept");   /* rolled back */
        else if (skipped > 0)   snprintf(b, sizeof b, "Couldn't read %d files - library kept", skipped);
        else if (unsup > 0)     snprintf(b, sizeof b, "No music found (%d unsupported file%s)", unsup, unsup == 1 ? "" : "s");
        else                 snprintf(b, sizeof b, "No music found");
        ui_toast(b);
    }
}
static unsigned g_play_last_gen = 0xFFFFFFFFu;
static uint32_t g_play_last_tick = 0;   /* generation + tick of the last play command we sent */
/* Is a previous play still starting? g_playing lags the stream by seconds and 0666 under it releases the local output. */
static int play_recent(void) {
    return g_play_pending || (g_play_last_gen == ipc_generation() && lv_tick_elaps(g_play_last_tick) < 10000);
}
static void play_note_sent(void) {
    g_play_last_gen = ipc_generation();
    g_play_last_tick = lv_tick_get();
}
/* Authoritative play state (the main loop normalizes the unreliable raw st.state into g_playing:
 * 1=playing while position advances, else 0). Exposed so lastfm/route logic share one source of
 * truth instead of re-deriving play/pause from position deltas. */
int ui_is_playing(void) {
    return g_playing;
}
/* Admission for an output-route switch (modes.c): NULL = go, else the toast reason. 0666 re-inits the output, so never
 * during a start-up, a book, another source, a BT route or the post-restart settle. */
const char *ui_output_blocked(void) {
    if (!ui_local_playback_allowed()) return "SD card is not ready";
    if (ui_get_source_mode() != 0) return "Return to local playback first";
    if (g_route_mac[0]) return "Bluetooth output is active";
    if (ui_player_settling()) return "Player is starting - try again";
    if (play_recent()) return "Player is busy - try again";
    if (book_session_active()) return "Stop the audiobook first";
    return NULL;
}

/* Optimistic play/pause icon hint. Play state is INFERRED from position advance with a grace period,
 * so the transport glyph lags ~1s when PAUSING (the position stops but the inference waits before it
 * flips to paused); resuming is instant because the position advances immediately. On a play/pause tap
 * we predict the new state and show it at once; the real inference reconciles a beat later. Main-thread
 * only (taps + the glyph refresh both run on the LVGL loop), so no locking. */
static int      g_pp_hint = -1;          /* -1 none; 0 predict paused; 1 predict playing */
static uint32_t g_pp_hint_until = 0;
void ui_pp_tap_hint(void) {               /* a toggle tap -> predict the opposite of the current state */
    g_pp_hint = ui_pp_icon_playing(g_playing) ? 0 : 1;
    g_pp_hint_until = lv_tick_get() + 2200; /* exceeds the 1600ms position-inference grace */
}
int ui_pp_icon_playing(int real_playing) {
    if (g_pp_hint >= 0) {
        if ((int32_t)(lv_tick_get() - g_pp_hint_until) >= 0) {
            g_pp_hint = -1;
        }        /* window lapsed -> trust real */
        else return g_pp_hint;                                        /* still lagging -> show prediction */
    }
    return real_playing;
}
/* set absolute volume 0..120 via the decoded 0715 command (class-2:
 * 0715 + LEN(000C) + <level 4hex>).  The player maps this through the same
 * cs43131 gain path as the hardware vol keys. */
int ui_set_volume(int vol) {
    if (vol < 0) vol = 0;
    if (vol > VOL_MAX) vol = VOL_MAX;
    char f[16];
    snprintf(f, sizeof f, "0715000C%04X", vol);
    int rc = ipc_send_cmd(f);
    /* Successful drags can send many frames; retain failures and opt-in detail. */
    if (rc || g_dbg) {
        fprintf(stderr, "set volume %d -> %s (rc=%d)\n", vol, f, rc);
        fflush(stderr);
    }
    return rc;   /* 0 = queued OK, -1 = send failed (caller can retry) */
}
/* Play a library list. The player builds the list itself (drop LIST_SONG_0 then
 * INSERT...SELECT FROM SONG WHERE <type filter>) then starts at the given
 * 1-based track. Every play sends the build frame (measured 0.1-1.0 s on the Disc): the old type-0 "play position
 * in current list" shortcut is gone because the player can replace its queue on its own (Play Through Folders)
 * and diskOS cannot prove which list is loaded. */
void ui_disarm_book_eoc(void);   /* fwd: defined with the sleep statics below (also in screens.h) */
static int g_book_single_mode = 0;  /* 1 while a book has forced Single play-mode; the next music play restores the user's configured mode */
static uint32_t g_book_noadopt_until = 0;  /* after an explicit play, don't let book_tick adopt the (possibly still-reported) old book during the transition */
/* build_idx: the 0100 start index sent when the list is (re)built; -1 = the 0-based position (pos1-1). A jump
 * inside the already-loaded list always uses pos1. */
/* Returns 1 if the play frame was sent, 0 if it was refused or the send failed. */
static int g_ctx_type = -1, g_q_internal;
static char g_ctx_name[380];
static long g_ctx_pid, g_active_pid;
static lv_obj_t *g_sd_ov;
void ui_invalidate_play_scope(void) { /* v1.2 always rebuilds; no scope cache to invalidate */
}
/* ---- Is sound actually going out? -----------------------------------------------------------------------
 * Disco's "playing" is a guess from the song position moving; it can miss real playback (position reports late).
 * Before any action that would stop or interrupt music because it "isn't playing" - powering off, resetting the
 * output for a route, a play/pause toggle - ask the audio system as well: the kernel's playback state for the
 * Disc's own output, and BlueALSA's stream state for Bluetooth. 1 = sound is going out, 0 = not, -1 = can't tell. */
#ifndef ASOUND_DIR
#define ASOUND_DIR "/proc/asound"
#endif
int ui_alsa_running(void) {
    DIR *d = opendir(ASOUND_DIR);
    if (!d) return -1;
    struct dirent *c;
    int seen = 0, run = 0;
    while (!run && (c = readdir(d))) {
        if (strncmp(c->d_name, "card", 4) || !(c->d_name[4] >= '0' && c->d_name[4] <= '9')) continue;
        char cp[512];
        snprintf(cp, sizeof cp, ASOUND_DIR "/%s", c->d_name);
        DIR *cd = opendir(cp);
        if (!cd) continue;
        struct dirent *p;
        while (!run && (p = readdir(cd))) {
            size_t l = strlen(p->d_name);
            if (strncmp(p->d_name, "pcm", 3) || !l || p->d_name[l-1] != 'p') continue;   /* playback devices only */
            for (int sub = 0; sub < 8 && !run; sub++) {
                char sp[1024], line[96];
                snprintf(sp, sizeof sp, "%s/%s/sub%d/status", cp, p->d_name, sub);
                FILE *f = fopen(sp, "r");
                if (!f) break;
                seen = 1;
                while (fgets(line, sizeof line, f)) if (!strncmp(line, "state:", 6) && strstr(line, "RUNNING")) {
                    run = 1;
                    break;
                }
                fclose(f);
            }
        }
        closedir(cd);
    }
    closedir(d);
    return run ? 1 : seen ? 0 : -1;
}
int ui_audio_running(void) {
    if (ui_alsa_running() == 1) return 1;
    if (g_route_mac[0]) return bt_audio_running() == 1 ? 1 : (ui_alsa_running() == 0 ? 0 : -1);
    return ui_alsa_running();
}
/* ---- Start on the right codec ----------------------------------------------------------------------------
 * Right after headphones connect, the AAC/LDAC switch is still to come; switching rebuilds the Bluetooth link, which
 * stops a playing song. So a play request made in that moment waits: the switch goes ahead with nothing playing,
 * and the music starts once BlueALSA confirms the codec (or after 10 s, or if the route goes away). A second Play
 * press starts it at once. Covers every list play (songs, albums, playlists, queue) and Play on a paused song. */
static struct {
    int active, running, kind, list_type, pos1, build_idx, q_internal;
    char name[384];
    uint32_t since;
} g_dp;
static int play_waits_for_codec(void) {
    return !g_dp.running && g_route_mac[0] && !g_playing && !g_hold_since && bt_codec_upgrade_pending()
        && ui_audio_running() != 1;                              /* music already going out: don't hold anything back */
}
static void play_defer_note(void) {
    if (!g_dp.active) {
        g_dp.since = lv_tick_get() | 1;
        ui_toast("Getting Bluetooth ready...");
        fprintf(stderr, "play: waiting for the codec switch before starting\n");
        fflush(stderr);
    }
    g_dp.active = 1;
}
static int ui_play_list_ex(int list_type, const char *name, int pos1, int build_idx);
static void play_defer_tick(void) {
    if (!g_dp.active) return;
    if (g_route_mac[0] && bt_codec_upgrade_pending() && lv_tick_elaps(g_dp.since) < 10000) return;
    g_dp.active = 0;
    g_dp.running = 1;
    fprintf(stderr, "play: starting now (%s)\n", bt_codec_upgrade_pending() ? "codec switch still pending" : "codec ready");
    fflush(stderr);
    if (g_dp.kind == 1) {
        int was = g_q_internal;
        g_q_internal = g_dp.q_internal;
        ui_play_list_ex(g_dp.list_type, g_dp.name, g_dp.pos1, g_dp.build_idx);
        g_q_internal = was;
    }
    else ipc_send_cmd("0201000C0000");                         /* Play on a paused song */
    g_dp.running = 0;
}
/* transport: Play pressed while a play waits -> start now; Play on a paused song before the switch -> wait */
int ui_play_defer_transport(int is_toggle) {
    if (!is_toggle) return 0;
    if (g_dp.active) {
        g_dp.since = lv_tick_get() - 10001;
        play_defer_tick();
        return 1;
    }   /* impatient: go now */
    if (play_waits_for_codec()) {
        g_dp.kind = 2;
        play_defer_note();
        return 1;
    }
    return 0;
}
static int ui_play_list_ex(int list_type, const char *name, int pos1, int build_idx) {
    if (modes_output_busy()) {
        ui_toast("Switching output - try again");
        return 0;
    }   /* an output switch (0666 re-init) is in flight or recovering */
    if (!ui_local_playback_allowed()) {
        ui_toast("Return to local playback first");
        return 0;
    }
    if (play_waits_for_codec()) {                                /* headphones just connected: switch first, then play */
        g_dp.kind = 1;
        g_dp.list_type = list_type;
        g_dp.pos1 = pos1;
        g_dp.build_idx = build_idx;
        g_dp.q_internal = g_q_internal;
        snprintf(g_dp.name, sizeof g_dp.name, "%s", name ? name : "");
        play_defer_note();
        return 1;
    }
    /* A music list play (not a custom playlist, type 5) makes the stock player build its queue from the
     * UNFILTERED SONG table. If a .m4b hasn't migrated out yet, it would leak into that queue - so ensure
     * migration first, and refuse the play (rather than queue a book) if it still can't complete. */
    if (list_type != 5 && !books_ensure_migrated()) {
        ui_toast("Library is finishing setup - try again");
        return 0;
    }
    ui_cancel_book_resume();   /* a new list play supersedes any pending audiobook resume seek */
    ui_disarm_book_eoc();      /* explicit navigation disarms any end-of-chapter sleep (so a later path change can only be an auto-rollover) */
    g_book_noadopt_until = lv_tick_get() + 4000;   /* the player may still report the old book while this play loads -> don't adopt it */
    if (list_type != 5 && g_book_single_mode) {   /* leaving book playback for music -> restore the user's play-mode (a book forced Single) */
        send_play_mode(simple_cfg_get_int("work_mode", 0));
        g_book_single_mode = 0;
    }
    if (pos1 < 1) pos1 = 1;
    if (!name) name = "";
    if (strlen(name) >= 380) {
        ui_toast("Couldn't play that list");
        return 0;
    }   /* the frame must hold the whole name (a type-7 artist+album name is up to ~2x160 chars) */
    char f[420];
    int sent = 0;
    g_play_sent_gen = ipc_generation();
    /* V2.40 local-play preamble (live-confirmed on device 2026-09-01). The player's mode-control
     * thread drifts the output route to BT (out_dev=2) and resets the work-mode to NULL when idle,
     * so a play from stopped fails: it hangs ~15s trying to open a BT PCM ("Failed to get BT device
     * MAC"), or reports "work mode NULL". Re-assert the stock local-play preamble TIGHT before the
     * play command - local output route, then LOCALPLAYER work-mode - exactly as stock mq_ui does on
     * a local-play transition (the player processes /player frames serially, so 0666's close_player
     * runs, 0657 re-sets the mode, then 0100 plays with output=local + mode=LOCALPLAYER). Gated:
     * v2.40 only (V2.09/V2.28 don't drift, and 0666's close_player could disturb their working path);
     * Local source + analog output only (never a BT A2DP route); and only while STOPPED (an active
     * track-jump already has the route+mode correct, and 0666 would gap the audio). */
    /* Not while a previous play is still starting (g_playing lags the stream by seconds): 0666 releases the local
     * output under it (seen live). Only the idle / long-gap case needs the preamble. */
    int recent_play = play_recent();
    if (fw_needs_localplayer_init() && ui_get_source_mode() == 0 && !g_route_mac[0] && !g_playing && !recent_play) {
        modes_local_init(0);   /* 0666 local route (6 internal, 4 SPDIF, 3 + 0642 5 USB audio), then 0657 8 LOCALPLAYER work-mode */
    }
    {   /* always rebuild: the player's queue can change under us (Play Through Folders), so no type-0 shortcut */
        int datalen = 8 + (int)strlen(name);          /* f1(4)+f2(4)+name */
        snprintf(f, sizeof f, "0100%04X%04X%04X%s",
                 8 + datalen, (build_idx >= 0 ? build_idx : pos1-1) & 0xFFFF, list_type & 0xFFFF, name);
        track_state_t cur;
        ipc_get_state(&cur);   /* snapshot before the send: the player's reply may already update the state */
        if (ipc_send_cmd(f) == 0) {
            sent = 1;
            play_note_sent();
            fprintf(stderr, "play(build) type=%d pos=%d name='%s' -> %s\n", list_type, pos1, name, f);
            /* rebuild can take seconds - acknowledge + arm completion/timeout.
             * Capture the current track path so we clear only on a real track change
             * (a1 position frames from the old track must not falsely clear it). */
            snprintf(g_play_initpath, sizeof g_play_initpath, "%s", cur.path);
            snprintf(g_play_inittitle, sizeof g_play_inittitle, "%s", cur.title);
            g_play_initpos = cur.position_ms;
            g_play_initposid = cur.pos_id;
            ui_toast("Starting...");
            g_play_pending = lv_tick_get();
            if (!g_play_pending) g_play_pending = 1;
        } else {
            ui_toast("Couldn't start playback");
        }
    }
    if (sent && !g_q_internal) {
        g_ctx_type = list_type;
        snprintf(g_ctx_name, sizeof g_ctx_name, "%s", name);
        g_ctx_pid = g_active_pid;
        queue_note_external_play();
    }
    fflush(stderr);
    return sent;
}
int ui_play_list(int list_type, const char *name, int pos1) {
    mdb_plan_t plan;
    if (list_type == 3 && mdb_album_shown_plan(name, &plan)) {   /* an album that hides duplicates: pos1 counts what it shows */
        int ok = ui_play_plan(&plan, plan.ids[pos1 >= 1 && pos1 <= plan.count ? pos1 - 1 : 0]);
        mdb_plan_free(&plan);
        return ok;
    }
    return ui_play_list_ex(list_type, name, pos1, -1);
}
int ui_play_context(int *type, char *name, int cap, long *pid) {
    if (type) *type = g_ctx_type;
    if (name && cap > 0) snprintf(name, (size_t)cap, "%s", g_ctx_name);
    if (pid) *pid = g_ctx_pid;
    return g_ctx_type;
}
int ui_play_restore(int type, const char *name, long pid, int pos) {
    if (modes_output_busy() || !ui_local_playback_allowed()) return 0;
    int was = g_q_internal, sent = 0;
    g_q_internal = 1;
    char mode[16];
    snprintf(mode, sizeof mode, "0102000C%04X", simple_cfg_get_int("work_mode", 0)&0xFFFF);
    if (type == 5 && pid > 0) sent = ui_play_playlist(pid, pos);
    else if (ipc_send_cmd(mode) >= 0) {
        if (type >= 0 && type != 5) {
            ui_invalidate_play_scope();
            sent = ui_play_list(type, name, pos);
        }
        else sent = 1;
    }
    g_q_internal = was;
    return sent;
}
int ui_play_slot(int pos) {
    if (modes_output_busy() || !ui_local_playback_allowed()) return 0;
    int was = g_q_internal;
    g_q_internal = 1;
    if (ipc_send_cmd("0102000C0000") < 0) {
        g_q_internal = was;
        return 0;
    } /* Sequential while queued songs play */
    ui_invalidate_play_scope();
    g_active_pid = 0;
    int sent = ui_play_list(5, "", pos);
    g_q_internal = was;
    return sent;
}
void ui_shutdown_screen(void) {
    if (g_sd_ov) {
        lv_obj_move_foreground(g_sd_ov);
        return;
    }
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    g_sd_ov = o;
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, 360, 360);
    lv_obj_set_style_bg_color(o, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);                  /* taps do nothing now */
    lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    if (th_braun()) {
        br_face(o);
        lv_obj_t *k = br_button(o, 180, 140, 52, LV_SYMBOL_POWER, TF(UI_38), 0);
        br_key(k);
        br_key_on(k, lv_obj_get_child(k, 0), br_lamp(k, 14), 1);
        br_keep_tree(k);
        lv_obj_t *t = br_label(o, "Shutting down", br_font(22, 1), BR_TXT);
        lv_obj_align(t, LV_ALIGN_CENTER, 0, 58);
        lv_obj_t *s = br_label(o, "Saving...", br_font(14, 0), BR_TXT2);
        lv_obj_align(s, LV_ALIGN_CENTER, 0, 88);
    } else {
        lv_obj_t *ring = lv_arc_create(o);
        lv_obj_remove_style(ring, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(ring, 124, 124);
        lv_obj_align(ring, LV_ALIGN_CENTER, 0, -34);
        lv_arc_set_bg_angles(ring, 0, 360);
        lv_obj_set_style_arc_width(ring, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_color(ring, ui_current_accent(), LV_PART_MAIN);
        lv_obj_set_style_arc_width(ring, 0, LV_PART_INDICATOR);
        lv_obj_t *ic = lv_label_create(o);
        lv_label_set_text(ic, LV_SYMBOL_POWER);
        lv_obj_set_style_text_font(ic, TF(UI_38), 0);
        lv_obj_set_style_text_color(ic, TC(TEXT_PRIMARY), 0);
        lv_obj_align(ic, LV_ALIGN_CENTER, 0, -34);
        lv_obj_t *t = lv_label_create(o);
        lv_label_set_text(t, "Shutting down");
        lv_obj_set_style_text_font(t, TH_F_TITLE, 0);
        lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
        lv_obj_align(t, LV_ALIGN_CENTER, 0, 58);
        lv_obj_t *s = lv_label_create(o);
        lv_label_set_text(s, "Saving...");
        lv_obj_set_style_text_font(s, TH_F_DETAIL, 0);
        lv_obj_set_style_text_color(s, TC(TEXT_SECONDARY), 0);
        lv_obj_align(s, LV_ALIGN_CENTER, 0, 88);
    }
    lv_refr_now(NULL);                                          /* on the panel before anything slow runs */
}
void ui_shutdown_hide(void) {
    if (g_sd_ov) {
        lv_obj_delete(g_sd_ov);
        g_sd_ov = NULL;
    }
}
/* The battery is empty: discfw switches off in `left` seconds unless a cable comes. 0 = not (any more) */
#define LOWBAT_S 30
static void lowbat_show(int left) {
    static lv_obj_t *ov, *arc, *num, *txt;
    static int shown;
    if (left == shown) return;
    shown = left;
    if (left <= 0) {
        lv_obj_delete(ov);
        ov = NULL;
        return;
    }
    if (!ov) {
        int br = th_braun();
        ov = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(ov);
        kit_keep(ov);                                      /* solid, not the see-through of a sheet */
        lv_obj_set_size(ov, 360, 360);
        lv_obj_set_style_bg_color(ov, TC(CANVAS), 0);
        lv_obj_set_style_bg_opa(ov, LV_OPA_COVER, 0);
        lv_obj_add_flag(ov, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(ov, LV_OBJ_FLAG_SCROLLABLE);
        if (br) br_face(ov);
        arc = lv_arc_create(ov);
        lv_obj_remove_style(arc, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(arc, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(arc, 124, 124);
        lv_obj_align(arc, LV_ALIGN_CENTER, 0, -46);
        lv_arc_set_rotation(arc, 270);
        lv_arc_set_bg_angles(arc, 0, 360);
        lv_arc_set_range(arc, 0, LOWBAT_S);
        lv_obj_set_style_arc_width(arc, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_width(arc, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(arc, TC(CONTROL_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_color(arc, br ? TC(ACCENT_PRIMARY) : TC(STATUS_DANGER), LV_PART_INDICATOR);
        num = lv_label_create(ov);
        lv_obj_set_style_text_font(num, TF(UI_38), 0);
        lv_obj_set_style_text_color(num, TC(TEXT_PRIMARY), 0);
        lv_obj_align(num, LV_ALIGN_CENTER, 0, -46);
        lv_obj_t *t = lv_label_create(ov);
        lv_label_set_text(t, "Battery empty");
        lv_obj_set_style_text_font(t, br ? br_font(22, 1) : TH_F_TITLE, 0);
        lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
        lv_obj_align(t, LV_ALIGN_CENTER, 0, 46);
        txt = lv_label_create(ov);
        lv_label_set_text(txt, "Switching off soon.\nPlug in to go on.");
        lv_obj_set_style_text_align(txt, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(txt, br ? br_font(14, 0) : TH_F_DETAIL, 0);
        lv_obj_set_style_text_color(txt, TC(TEXT_SECONDARY), 0);
        lv_obj_align(txt, LV_ALIGN_CENTER, 0, 86);
        if (br) br_keep_tree(ov);
    }
    lv_arc_set_value(arc, left);
    lv_label_set_text_fmt(num, "%d", left);
    lv_obj_move_foreground(ov);
    ui_request_wake();                                     /* lit until it's over */
}
long ui_playing_playlist(void) {
    return g_active_pid;
}
void ui_restart(void) {
    ui_theme_reload("fork");
}
void ui_power_off(void) {
    power_shutdown_request();
}

/* V2.57 favourites: play stock's type-6 queue from the favourite at 1-based row pos1 of the stock-ordered list
 * (mdb_favorites stock_order), whose MY_LOVE.ID is love_id. The build starts at that ID (the player's contract);
 * a jump inside the loaded favourites queue uses the row. */
int ui_play_favorite(int love_id, int pos1) {
    if (love_id <= 0 || pos1 < 1) {
        ui_toast("Couldn't find that song");
        return 0;
    }
    /* prove this exact track starts before caching scope; a row gone since the list filled would only be refused */
    char lpath[TRACK_PATH];
    if (!mdb_love_path(love_id, lpath, sizeof lpath)) {
        ui_toast("Couldn't find that song");
        return 0;
    }
    return ui_play_list_ex(6, "", pos1, love_id);
}
/* Play a custom playlist (list_type 5) by its id, from 1-based track pos. */
int ui_play_playlist(long pid, int pos) {
    /* diskOS's type-5 play always resolves to seq 0, so passing the playlist id as the name never
     * targeted that playlist (and, once the book slot exists, it played the BOOK). Instead copy the
     * playlist into the reserved slot and play seq 0 - isolated, and it finally plays the right list.
     * The caller (playlistview) has already set the music play-mode via ui_set_workmode, so this is
     * not Single. */
    int n = mdb_reserved_slot_set_playlist(pid);
    if (n <= 0) {
        ui_toast("Playlist is empty");
        return 0;
    }
    g_book_single_mode = 0;                                 /* not a book */
    send_play_mode(simple_cfg_get_int("work_mode", 0));  /* set the music play-mode explicitly - a song-row tap in a playlist does not, and a prior book left Single */
    if (ui_get_source_mode() == 0 && !g_route_mac[0]) ipc_send_cmd("0657000C0008");  /* local work-mode: a type-5 play from an idle player needs it (same as a book) */
    if (pos < 1) pos = 1;
    int ppos = mdb_reserved_slot_player_pos(pid, pos);      /* the tapped row in the player's read of the slot */
    if (ppos < 1) {
        ui_toast("Couldn't find that song");
        return 0;
    }   /* never start a guessed, possibly different song */
    pos = ppos;
    g_active_pid = pid;
    return ui_play_list(5, "", pos);                        /* seq 0 = reserved slot, now the playlist */
}
/* Up Next: play the song at 1-based position ord1 of the CURRENT queue (LIST_SONG_0 ID order - the same index in
 * shuffle, device-verified). A type-0 jump: no rebuild, so the loaded scope stays valid. Refused while a rebuild is
 * pending (the list being jumped in may not be the one on screen). Same local-play preamble rule as ui_play_list. */
int ui_queue_jump(int ord1) {
    if (modes_output_busy()) {
        ui_toast("Switching output - try again");
        return -1;
    }
    if (!ui_local_playback_allowed()) {
        ui_toast("Return to local playback first");
        return -1;
    }
    if (g_play_pending) {
        ui_toast("Queue is updating - try again");
        return -1;
    }
    if (ord1 < 1 || ord1 > 0xFFFF) return -1;
    ui_cancel_book_resume();
    ui_disarm_book_eoc();
    if (fw_needs_localplayer_init() && ui_get_source_mode() == 0 && !g_route_mac[0] && !g_playing && !play_recent()) {
        modes_local_init(0);   /* 0666 local route (6 internal, 4 SPDIF, 3 + 0642 5 USB audio), then 0657 8 LOCALPLAYER work-mode */
    }
    g_play_sent_gen = ipc_generation();
    char f[24];
    snprintf(f, sizeof f, "0100%04X%04X0000", 16, (ord1 - 1) & 0xFFFF);
    int rc = ipc_send_cmd(f);
    if (rc == 0) play_note_sent();
    fprintf(stderr, "queue jump pos=%d -> %s (rc=%d)\n", ord1, f, rc);
    fflush(stderr);
    return rc;
}
/* Play `song_id` through a play plan (musicdb mdb_album_plan): a stock queue (type 3/7) when the plan found one that
 * holds exactly the visible songs, else the exact reserved-slot queue (type 5), whose real order is adopted before
 * the position is taken. Returns 1 if a play was sent (0 when ui_play_list_ex refused it or the send failed). Never sends a position computed against a different list. */
int ui_play_plan(mdb_plan_t *plan, int song_id) {
    /* every failure path toasts once (here or in ui_play_list_ex), so callers only return */
    if (!plan || !plan->ids || plan->count <= 0) {
        ui_toast("Couldn't play that list");
        return 0;
    }
    if (plan->list_type == 5) {
        if (!mdb_plan_materialize(plan)) {
            ui_toast("Couldn't play that list");
            return 0;
        }
        int pos = mdb_plan_pos(plan, song_id);
        if (pos < 1) {
            ui_toast("Couldn't find that song");
            return 0;
        }
        g_book_single_mode = 0;
        send_play_mode(simple_cfg_get_int("work_mode", 0));
        if (ui_get_source_mode() == 0 && !g_route_mac[0]) ipc_send_cmd("0657000C0008");
        return ui_play_list_ex(5, "", pos, -1);
    }
    if (plan->list_type != 2 && plan->list_type != 3 && plan->list_type != 7) {
        ui_toast("Couldn't play that list");
        return 0;
    }
    int pos = mdb_plan_pos(plan, song_id);
    if (pos < 1) {
        ui_toast("Couldn't find that song");
        return 0;
    }
    return ui_play_list_ex(plan->list_type, plan->name, pos, -1);
}
int ui_follow_plan(mdb_plan_t *plan, int song_id) {
#ifdef DISKOS_DISCFW
    if (modes_output_busy()) {
        ui_toast("Switching output - try again");
        return 0;
    }
    if (!ui_local_playback_allowed()) {
        ui_toast("Return to local playback first");
        return 0;
    }
    if (g_play_pending) {
        ui_toast("Queue is updating - try again");
        return 0;
    }
    int pos = plan && mdb_plan_materialize(plan) ? mdb_plan_pos(plan, song_id) : 0;
    if (pos < 1) {
        ui_toast("Couldn't play that list");
        return 0;
    }
    ui_cancel_book_resume();
    ui_disarm_book_eoc();
    if (g_book_single_mode) send_play_mode(simple_cfg_get_int("work_mode", 0));   /* a book had forced Single */
    g_book_single_mode = 0;
    int playing = g_playing;
    if (ipc_list_follow(pos - 1) != 0) {
        ui_toast("Couldn't start playback");
        return 0;
    }
    g_active_pid = g_ctx_pid = 0;
    g_ctx_type = 5;
    g_ctx_name[0] = 0;
    if (!playing) ui_transport_command("0201000C0000");
    return 1;
#else
    return ui_play_plan(plan, song_id);                     /* FiiO's player can't change its list behind a song */
#endif
}
/* Favourite/unfavourite the CURRENT song (0104: 1=love -> MY_LOVE, 0=unlove). */
void ui_set_favorite(int on) {
    ipc_send_cmd(on ? "0104000C0001" : "0104000C0000");
}
/* Song tap -> play the exact track.  Inside an album/artist/genre drill we use
 * that list as the context; from a flat list we fall back to the song's album
 * (else all-songs).  The 1-based position is computed with the player's own
 * ORDER BY so playback lands on the tapped song. */
static int on_song_play(int id) {
    int lt = 0;
    char name[256] = "";
    /* Inside an album/artist/genre drill, play that list (so the playing
     * context - and shuffle/next - stays within what the user opened).  From a
     * flat list (Songs/Search/Favourites) play the whole library so shuffle and
     * next/prev span the entire collection, not a single album.
     * NB: in the 0100 jump table, list_type 1 = all songs (rebuilds the full
     * LIST_SONG_0); type 0 is "resume current list" and does not rebuild. */
    if (!library_drill_context(&lt, name, sizeof name)) {
        lt = 1;
        name[0] = 0;                       /* all songs (full library) */
    }
    if (lt == 2) {                                   /* an artist (either grouping): the player's queue only if it matches */
        mdb_plan_t plan;
        int ok = 0;
        if (mdb_artist_plan(name, &plan)) {
            ok = ui_play_plan(&plan, id);
            mdb_plan_free(&plan);
        }   /* ui_play_plan toasts its own failures */
        else ui_toast("Couldn't play that song");   /* never another scope: next/prev must stay in the group */
        return ok;
    }
    mdb_plan_t shown;
    if (lt == 3 && mdb_album_shown_plan(name, &shown)) {   /* an album that hides duplicates: exactly the songs it shows */
        int ok = ui_play_plan(&shown, id);
        mdb_plan_free(&shown);
        return ok;
    }
    int pos = mdb_play_pos(id, lt, name);
    if (pos < 1 && lt != 1) {
        /* the player's exact list (e.g. ARTIST='X') doesn't contain this song - happens
         * for a multi-artist track "A, X" shown under split artist X (the player can't
         * tokenise). Fall back to the all-songs list so the tap still plays it. */
        lt = 1;
        name[0] = 0;
        pos = mdb_play_pos(id, 1, "");
    }
    if (pos < 1) {
        ui_toast("Couldn't find that song");
        return 0;
    }  /* don't fall back to track 1 */
    return ui_play_list(lt, name, pos);
}
/* Folder browser -> play a track by absolute path (L24). Resolves the path to its library row and
 * plays it in the all-songs scope, so it starts on this track. 1 on success. */
int ui_play_song_by_path(const char *path) {
    if (!path || !*path) return 0;
    int id = mdb_song_id_by_path(path);
    if (id <= 0) {
        ui_toast("Not in library");
        return 0;
    }
    int pos = mdb_play_pos(id, 1, "");
    if (pos < 1) {
        ui_toast("Couldn't find that song");
        return 0;
    }
    return ui_play_list(1, "", pos);
}

/* Folder browser -> play a file and stay in its folder: Next, Previous, Repeat and Shuffle go through the files the folder
 * shows (issue b0hemia/diskOS#48). FiiO's player sorts a folder in an order of its own, so there it is still all songs. */
int ui_play_folder_song(const char *path) {
#ifdef DISKOS_DISCFW
    char dir[380];                                         /* the longest name a play command can carry */
    const char *sl = path ? strrchr(path, '/') : NULL;
    if (sl && sl > path && (size_t)(sl - path) < sizeof dir) {
        snprintf(dir, sizeof dir, "%.*s", (int)(sl - path), path);
        int id = mdb_song_id_by_path(path);
        int pos = id > 0 ? mdb_play_pos(id, 4, dir) : 0;
        if (pos > 0) return ui_play_list(4, dir, pos);
    }
#endif
    return ui_play_song_by_path(path);
}

/* ---- Audiobook playback session ---------------------------------------------------------------------
 * A "book session" is a DELIBERATE book play started from the Books screen via ui_play_book. Resume and
 * progress-checkpointing are gated on an active session, so a book incidentally pulled into a music
 * queue (Songs -> Play All builds its queue from the whole SONG table, which we can't filter) never has
 * its bookmark overwritten. A single ~400ms tick drives the state machine: it waits for the player to
 * actually load this book (not a blind delay), applies the resume seek once, then checkpoints at a ~10s
 * cadence and detects the end. Ending the session on any explicit track change keeps the last save. */
static lv_timer_t *g_t_book;              /* book_tick: 400 ms during a book session, 1 s otherwise */
static char     g_book_sess[TRACK_PATH];        /* the book of the active session ("" = none) */
static long     g_book_resume_ms = -1;   /* resume position owed, or <=0 = none */
static int      g_book_resume_done;      /* 1 once resume is applied (or not needed) -> checkpoint may run */
static int      g_book_confirmed;        /* 1 once the player reports this book as the current track */
static uint32_t g_book_deadline;         /* give up waiting for the book to load by this tick */
static uint32_t g_book_last_save;        /* last checkpoint tick (throttles SD writes) */
static int      g_book_was_playing;      /* previous play state, to catch a pause->resume for smart rewind */
static uint32_t g_book_pause_tick;       /* when the book was paused (0 = not paused) */
static long     g_book_last_pos = -1;    /* last fresh position, to spot a loop/restart (big backward jump) */
static long     g_book_resume_target = 0; /* the position the resume seek aimed at (0 = none) */
static int      g_book_ckpt_ok = 0;      /* 1 once checkpointing is safe: resume seek confirmed applied (a position at/after the target was observed), or no resume was owed, or the user took manual control. Gates the checkpoint so a sent-but-ignored resume seek can't save ~0 over a deep bookmark. */
static int book_session_active(void) {
    return g_book_sess[0] != 0;
}   /* an audiobook is the active playback context */
int ui_book_active(void) {
    return g_book_sess[0] != 0;
}   /* public: a book is the active context (Tune/Settings suppress the Play Mode change so it can't drop the book's Single mode) */
static uint32_t g_sleep_seek_guard;      /* hold the sleep pause off until this tick after a manual seek (play-state read can be transiently wrong) */

/* End the current book session (if any). Called on every explicit playback change (new list play, next,
 * prev) so a queued resume can't seek a track the user switched away from, and checkpointing stops the
 * moment the book is no longer the deliberate context. Keeps whatever was last saved. */
void ui_cancel_book_resume(void) {
    /* Final checkpoint before dropping the session: switching book/track/menu otherwise loses up to a
     * full ~10s throttle window of progress. Only when the position is confirmed and belongs to this
     * book (the player may already be loading the next track when this runs). */
    if (g_book_sess[0] && g_book_ckpt_ok) {
        track_state_t s;
        ipc_get_state(&s);
        if (s.have_track && strcmp(s.path, g_book_sess) == 0 && s.position_ms > 0
           && (int32_t)(s.pos_seq - s.path_seq) > 0)
            mdb_book_save(g_book_sess, g_book_sess, s.position_ms, 0);
    }
    g_book_sess[0] = 0;
    g_book_resume_ms = -1;
    g_book_resume_done = 0;
    g_book_confirmed = 0;
    g_book_was_playing = 0;
    g_book_pause_tick = 0;
    g_book_last_pos = -1;
    g_book_resume_target = 0;
    g_book_ckpt_ok = 0;
}

/* The user dragged the seek ring: they now own the position, so drop the pending resume but keep the
 * session (we still checkpoint their new position). No-op when no book session is active. */
/* Hold the sleep pause off briefly. Called on an on-screen transport tap so a manual play/pause can't
 * race the sleep check: the toggle we'd send could land on an already-flipped state and restart audio. */
void ui_defer_sleep(void) {
    g_sleep_seek_guard = lv_tick_get() + 2500;
}   /* > the ~1600ms play-state inference grace + margin */

void ui_book_user_seeked(long target_ms) {
    g_sleep_seek_guard = lv_tick_get() + 2500;   /* a seek can transiently look like "playing" for longer than the old 2000ms -> a sleep/EOC toggle in that window would START a paused book; match ui_defer_sleep's 2500ms (device-measure the real echo window to tune) */
    /* Gate on g_book_confirmed: only attribute a seek to the session book once the player CONFIRMS it is the
     * current track. During a book SWITCH, Now Playing can still report the old book for a beat; treating a
     * +30/-15 or ring seek in that window as the new book's would write the old position over the new book's
     * bookmark AND cancel its pending resume (blocker). Unconfirmed -> leave the pending resume intact. */
    if (g_book_sess[0] && g_book_confirmed) {
        g_book_resume_ms = -1;
        g_book_resume_done = 1;
        g_book_pause_tick = 0;  /* a deliberate seek cancels any pending pause-rewind and puts the user in control */
        /* Persist the seek target to BOOK_PROGRESS IMMEDIATELY. A deliberate seek is the strongest bookmark
         * intent, and making it durable at once means a restart (player or UI) before the next ~10s
         * checkpoint resumes at exactly where the user seeked - not the pre-seek bookmark, and not undone by
         * the resume-aware adoption (which reads this saved value). target_ms is the clamped target the
         * caller actually sent, so it never depends on a post-seek position read. */
        if (target_ms >= 0) {
            g_book_last_pos = target_ms;                        /* keep the loop/restart backward-jump baseline consistent with the new position */
            g_book_resume_target = target_ms;                   /* re-arm the confirmation gate: keep checkpoint/cancel-flush DISABLED until a real post-seek position reaches this target, so a stale pre-seek frame can't overwrite this seek's bookmark (the immediate save below already makes the target durable) */
            g_book_ckpt_ok = 0;
            mdb_book_save(g_book_sess, g_book_sess, target_ms, 0);
        } else {
            g_book_ckpt_ok = 1;                                 /* no concrete target to confirm -> allow checkpointing */
        }
    }
}

/* Play an audiobook (v1: single-file .m4b) and resume at resume_ms (0 = start). */
int ui_play_book(const char *path, long resume_ms) {
    if (modes_output_busy()) {
        ui_toast("Switching output - try again");
        return 0;
    }
    if (!ui_local_playback_allowed()) {
        ui_toast("Return to local playback first");
        return 0;
    }
    if (!path || !*path) return 0;
    /* The path must round-trip the player's 256-byte track path AND survive the a2 frame's JSON
     * re-escape (the decoder reserves 4 bytes), or st.path won't match and resume/checkpoint would
     * silently no-op. Reject early with feedback rather than start a book we can't track. */
    if (strlen(path) >= sizeof g_book_sess - 4) {
        ui_toast("Path too long");
        return 0;
    }
    /* ISOLATED playback: a book plays from a RESERVED custom-playlist slot (list_type 5, seq 0), never
     * the all-songs scope, so it can never share the music queue. Device-verified 2026-09-18: the player
     * reads the reserved slot's membership AND registry fresh on each play (no mq_player restart), a
     * member with no SONG row still decodes, and Single play-mode stops cleanly at the book's end without
     * rolling into the stale alternate buffer. Set the slot to this book, force Single mode (transient -
     * the next music play restores the user's mode via play_list_mode), then play seq 0. */
    if (!mdb_reserved_slot_set(path)) {
        ui_toast("Couldn't start book");
        return 0;
    }
    /* A type-5 play from an idle player can leave the work-mode NULL (player logs NO_WORK_MODE and never
     * starts). Re-assert the local-play route + work-mode first - device-verified this is what a book
     * play needs; ui_play_list's own preamble is gated to V2.40, but a book must start on V2.09/V2.28 too.
     * Local analog route only (never a BT A2DP path). */
    if (ui_get_source_mode() == 0 && !g_route_mac[0]) {
        ipc_send_cmd("0657000C0008");                      /* LOCALPLAYER work-mode (fixes NO_WORK_MODE). NOT 0666:
                                                            * we're already on the local route (gated above), and a
                                                            * redundant out_dev re-init pauses the stream ~1.5s in. */
    }
    if (send_play_mode(4) != 0) {
        ui_toast("Couldn't start book");
        return 0;
    }   /* Single play-mode is REQUIRED for clean EOF isolation; if it can't be set, don't start the book unguarded */
    g_book_single_mode = 1;                                 /* remember to restore the music mode on the next music play */
    if (!ui_play_list(5, "", 1)) return 0;                   /* frame 0100001000000005 -> reserved slot (seq 0): an isolated 1-item queue; not sent -> no session */
    g_play_pending = 0;                                     /* a book owns its own load-confirmation via the book session (book_tick's deadline), not the music-scope 12 s "Couldn't start playback" timeout - which false-fires when re-tapping the already-current book (path unchanged) */
    /* Arm the session after the play call: ui_play_list clears the session, so setting it here makes
     * this book the active context. */
    snprintf(g_book_sess, sizeof g_book_sess, "%s", path);
    if (g_t_book) lv_timer_set_period(g_t_book, 400);
    g_book_resume_ms   = (resume_ms > 1000) ? resume_ms : 0;
    g_book_resume_done = (g_book_resume_ms > 0) ? 0 : 1;
    g_book_resume_target = g_book_resume_ms;                 /* checkpointing waits until a position confirms the seek reached here */
    g_book_ckpt_ok     = (g_book_resume_ms > 0) ? 0 : 1;     /* no resume owed -> checkpoint immediately */
    g_book_confirmed   = 0;
    g_book_deadline    = lv_tick_get() + 15000;             /* never loads in 15s -> give up (nothing was checkpointed) */
    g_book_last_save   = lv_tick_get();
    return 1;
}

/* ~400ms: confirm the book loaded, apply resume once, then checkpoint + detect finish. */
static void book_tick(lv_timer_t *t) {
    if (t) lv_timer_set_period(t, g_book_sess[0] ? 400 : 1000);   /* close follow-up only while a book session runs */
    if (!ui_local_playback_allowed()) return;
    if (!g_book_sess[0]) {
        /* Adopt an orphaned book: after a UI-only restart the player still plays the book but our
         * session was lost, so checkpointing stops. If a book is the current track, re-establish the
         * session (no resume - it's already positioned; checkpoint immediately) and re-assert Single. */
        if (DISKOS_AUDIOBOOKS && lv_tick_get() >= g_book_noadopt_until) {
            track_state_t s;
            ipc_get_state(&s);
            if (s.have_track && mdb_is_book_path(s.path) && ui_is_playing()) {   /* only a genuinely-PLAYING book (post-restart), not a transition or an ended/stopped book */
                long cur = (s.position_ms < 0) ? 0 : s.position_ms;
                long saved = 0;
                int have_bm = mdb_book_progress(s.path, NULL, 0, &saved, NULL, NULL);   /* 1=bookmark, 0=none, -1=read error */
                if (have_bm < 0) return;   /* a DB read error (BUSY/IOERR): don't adopt yet - adopting now could enable checkpointing a shallow position over an unread deep bookmark. Retry next tick. */
                snprintf(g_book_sess, sizeof g_book_sess, "%s", s.path);
                g_book_confirmed = 1;
                g_book_single_mode = 1;
                g_book_was_playing = 1;
                g_book_pause_tick = 0;
                g_book_last_save = lv_tick_get();
                /* RESUME-AWARE adoption: if a saved bookmark is much DEEPER than where playback currently is
                 * (a restarted/reattached player can be replaying from ~0, or a resume seek may never have
                 * taken), the shallow current position is not authoritative - set up a resume to the bookmark
                 * and gate checkpointing, so book_tick re-seeks there instead of saving the shallow position
                 * over the deep bookmark. (35s margin matches the loop/restart backward-jump guard.) When the
                 * saved bookmark is at/behind the current position, adopt normally and checkpoint from here. */
                if (have_bm == 1 && saved > cur + 35000) {
                    g_book_resume_ms = saved;
                    g_book_resume_done = 0;
                    g_book_resume_target = saved;
                    g_book_ckpt_ok = 0;
                    g_book_last_pos = -1;
                } else {
                    g_book_resume_ms = 0;
                    g_book_resume_done = 1;
                    g_book_resume_target = 0;
                    g_book_ckpt_ok = 1;
                    g_book_last_pos = cur;
                }
                send_play_mode(4);              /* an adopted book must be in Single mode too */
            }
        }
        return;                                            /* nothing to do this tick (adopted next tick) */
    }
    track_state_t st;
    ipc_get_state(&st);
    uint32_t now = lv_tick_get();
    int past_deadline = (int32_t)(now - g_book_deadline) >= 0;
    int is_ours = (st.path[0] && strcmp(st.path, g_book_sess) == 0);
    if (!is_ours) {
        if (g_book_confirmed) {
            ui_cancel_book_resume();
            return;
        }   /* was playing the book, now a different track -> session over */
        if (past_deadline) ui_cancel_book_resume();                 /* never loaded -> give up (no corruption: checkpoint was gated) */
        return;                                             /* still waiting for the player to load it */
    }
    if (!g_book_confirmed) {
        g_book_confirmed = 1;
        return;
    }  /* one grace tick before acting on the freshly-matched track */
    if (!g_book_resume_done) {
        if (g_book_resume_ms > 0) {
            if (st.duration_ms <= 0 && !past_deadline) return;   /* wait for metadata (ready to seek); after the deadline try anyway */
            long rt = g_book_resume_ms;
            if (st.duration_ms > 0 && rt > st.duration_ms - 2000) {
                rt = st.duration_ms - 2000;
                if (rt < 0) rt = 0;
            }  /* clamp: a replaced/shorter book must not get an out-of-range seek */
            g_book_resume_target = rt;                          /* checkpointing waits until a position confirms the (clamped) target */
            if (ui_seek_to(rt) != 0) return;                     /* send failed -> retry next tick, stay PENDING (never mark done without a successful seek, or checkpoint could save ~0 over the bookmark) */
        }
        g_book_resume_done = 1;
        g_book_last_save = now;                             /* first checkpoint ~10s from now, after the seek settles */
        g_book_was_playing = ui_is_playing();
        return;
    }
    /* Smart rewind across an in-session pause: when the book resumes, back up by how long it was paused
     * so the narrator re-finishes the half-heard sentence. Uses the reported position directly (valid
     * whether or not the freshness gate below passes). */
    {
        int np = ui_is_playing();
        if (g_book_was_playing && !np) {
            g_book_pause_tick = now;
        }                 /* just paused */
        else if (!g_book_was_playing && np && g_book_pause_tick) {                  /* just resumed */
            long rw = ui_smart_rewind_ms((long)(lv_tick_elaps(g_book_pause_tick) / 1000u));  /* unsigned divide: no negative on a very long pause */
            if (rw > 0) {
                long t = st.position_ms - rw;
                if (t < 0) t = 0;
                ui_seek_to(t);
            }
            g_book_pause_tick = 0;
        }
        g_book_was_playing = np;
    }
    /* (No auto "mark finished" at EOF: ui_is_playing() can't distinguish a natural end from a user pause
     * near the end, so any heuristic false-marks a paused book complete. The book stops cleanly at EOF
     * (Single mode); a re-tap simply resumes near the end. An explicit Restart/Mark-finished control is
     * the correct way to reset a completed book - future work.) */
    /* Only trust a position reported after this track's path change: a stale position frame from the
     * previous track must never be saved under this book (blocker #2). Wrap-safe signed compare so a
     * counter rollover can't flip the freshness test. */
    if ((int32_t)(st.pos_seq - st.path_seq) <= 0) return;   /* not a position reported for this track yet -> wait */
    /* Loop/restart guard: in an isolated 1-item scope the book repeats itself at the end under some play
     * modes, and a physical next restarts it - either way the position jumps back toward 0. Saving that
     * over the near-end bookmark would corrupt it. A big backward jump that is not a user seek means the
     * instance restarted, so end the session and let the last in-range checkpoint stand. (35s > the max
     * smart-rewind of 30s, so a rewind never trips it.) A legitimate seek to chapter 0 is a user seek, so
     * it's guarded; the baseline must still track fresh zero positions or the next real position would
     * falsely look like a huge backward jump. */
    int seek_guarded = lv_tick_get() < g_sleep_seek_guard;
    if (!seek_guarded && g_book_last_pos >= 0 && st.position_ms < g_book_last_pos - 35000) {
        g_book_ckpt_ok = 0;   /* this is a bookmark-PROTECTION cancel (loop/restart) - do not let the cancel-flush save the bad position */
        ui_cancel_book_resume();
        return;
    }
    g_book_last_pos = st.position_ms;   /* fresh position (0 included) -> keep the baseline current, even while seek-guarded */
    if (st.position_ms <= 0) return;     /* don't checkpoint a zero position (start of book) */
    /* A book's own position can never exceed its duration. If it does, the book ended and playback has
     * bled into the NEXT queue item (v1 plays a book in the all-songs scope) while the path frame for
     * that item hasn't landed yet - saving that overflowing position under this book would corrupt the
     * bookmark. End the session; the last in-range checkpoint stands. (The real cure is an isolated
     * single-book scope so a book never auto-advances into music.) */
    if (st.duration_ms > 0 && st.position_ms > st.duration_ms + 2000) {
        g_book_ckpt_ok = 0;
        ui_cancel_book_resume();
        return;
    }   /* overflow into the next item -> protect the bookmark; don't flush the bad position */
    /* Resume/seek-confirmation gate: don't checkpoint until a fresh position NEAR the target is seen -
     * within a window from EITHER side, so a stale PRE-seek position can't falsely confirm. A forward
     * target's stale position sits below it; a BACKWARD seek's stale position sits above it (a >=target
     * test would wrongly confirm that one and let the cancel-flush overwrite the just-saved bookmark). A
     * deep bookmark whose seek was sent-but-ignored keeps the position far from the target, so it never
     * confirms and the bookmark is preserved; once a real post-seek position lands in the window it latches. */
    if (!g_book_ckpt_ok) {
        if (labs(st.position_ms - g_book_resume_target) <= 3000) g_book_ckpt_ok = 1;
        else return;
    }
    if (!ui_is_playing()) return;                            /* paused (not EOF - that's handled before the freshness gate): don't refresh the bookmark timestamp, keeps idle time accurate for the reopen rewind */
    if ((int32_t)(now - g_book_last_save) < 10000) return;   /* throttle SD writes to ~10s */
    /* v1 does not auto-mark completion: its ~3s window races the track-advance that ends the session
     * and a UI stall can skip it, so a book simply resumes where it stopped (the user can seek back).
     * The COMPLETED column stays for a future explicit "mark finished" control - books.c already treats
     * completed as start-from-zero. */
    if (mdb_book_save(g_book_sess, g_book_sess, st.position_ms, 0) == 0) return;   /* write failed -> retry next tick, don't advance the throttle (else the bookmark is silently dropped for ~10s) */
    g_book_last_save = now;
}

/* Search result tap: always play in the all-songs scope. Search spans the whole
 * library and must not inherit a stale Library album/artist/genre drill context. */
static int on_search_play(int id) {
    int pos = mdb_play_pos(id, 1, "");          /* lt=1 = full library */
    if (pos < 1) {
        ui_toast("Couldn't find that song");
        return 0;
    }
    return ui_play_list(1, "", pos);
}
void ui_set_workmode(int mode) {
    /* LOCAL play-mode setter = command 0102 (class 1): 0102 000C <mode 4hex>.
     * GROUND TRUTH captured 2026-06-25 by strace'ing the stock UI's mq_timedsend
     * while tapping its play-mode control (see COMMAND_MAP.md). Stock cycles 5
     * modes 0..4: 0=Sequential, 1=Shuffle, 2=Repeat One, 3=Repeat All, 4=Single.
     * (This replaces the wrong 0657, which is the audio SOURCE switch and could
     * wedge the device.) */
    if (mode < 0 || mode > 4) mode = 0;
    /* Persist here so cfg is the single source of truth: every play path that sets the
     * mode (Playlist Play/Shuffle, Library long-press, NP toggle, Settings, Tune) goes
     * through here, so the NP icon / Settings / Tune (all read cfg) can't drift from the
     * mode the player is actually using. Redundant simple_cfg_set_int() at other call sites are
     * harmless. */
    simple_cfg_set_int("work_mode", mode);
    int rc = send_play_mode(mode);
    fprintf(stderr, "workmode %d -> 0102000C%04X (rc=%d)\n", mode, mode, rc);
    fflush(stderr);
}

/* sleep timer: when armed, pause playback once the interval elapses (duration mode) or once the
 * current chapter ends (end-of-chapter mode, for audiobooks). The two modes are mutually exclusive. */
static uint32_t g_sleep_start = 0, g_sleep_ms = 0;
static long     g_sleep_eoc = -1;        /* >=0 = pause when the book position reaches this ms */
static char     g_sleep_eoc_path[TRACK_PATH];   /* the book the EOC target belongs to (disarm if the track changes) */
static long     g_sleep_eoc_lastpos = -1; /* last position seen on the EOC book: if the track rolls over while this was near the target, the chapter completed -> fulfil the sleep instead of just disarming */
static int      g_sleep_eoc_atend = 0;    /* 1 iff the EOC target is the book's FILE END (last / chapterless chapter). Only then can a track rollover fulfil the sleep; a mid-book chapter target is always reached on-path, so a path change there is the user navigating away, never a rollover. */
/* Disarm any armed end-of-chapter sleep. Called on every EXPLICIT navigation (ui_play_list, and the
 * quick-settings next/prev) so that a still-armed EOC seen at a later path change can only be an
 * AUTOMATIC rollover, never user navigation. */
void ui_disarm_book_eoc(void) {
    g_sleep_eoc = -1;
    g_sleep_eoc_lastpos = -1;
    g_sleep_eoc_atend = 0;
}
/* g_sleep_seek_guard is declared up near the book-session statics (used by ui_book_user_seeked). */
void ui_set_sleep_timer(int minutes) {
    ui_disarm_book_eoc();
    if (minutes > 0) {
        g_sleep_start = lv_tick_get();
        g_sleep_ms = (uint32_t)minutes*60000u;
    }
    else g_sleep_ms = 0;
}
/* Smart-rewind: how far to back up when resuming a book, by how long it sat idle. The longer since you
 * last listened, the more context you've lost, so the narrator re-finishes the sentence you half-heard. */
long ui_smart_rewind_ms(long idle_seconds) {
    if (idle_seconds < 30)    return 0;       /* momentary -> exact spot */
    if (idle_seconds < 1800)  return 8000;    /* under 30 min -> a sentence */
    if (idle_seconds < 28800) return 18000;   /* under 8 h -> a little more */
    return 30000;                            /* overnight+ -> a cold-start recap */
}

/* Arm end-of-chapter sleep for a specific book: pause when that book's position reaches target_ms. */
void ui_set_sleep_eoc(long target_ms, const char *path, int at_book_end) {
    g_sleep_ms = 0;
    g_sleep_eoc_lastpos = -1;
    if (target_ms > 0 && path && path[0]) {
        g_sleep_eoc = target_ms;
        g_sleep_eoc_atend = at_book_end ? 1 : 0;
        snprintf(g_sleep_eoc_path, sizeof g_sleep_eoc_path, "%s", path);
    }
    else {
        g_sleep_eoc = -1;
        g_sleep_eoc_atend = 0;
    }
}
/* Sleep state for the UI: 0 = off, 1 = duration (fills *secs_left), 2 = end-of-chapter. */
int ui_sleep_state(int *secs_left) {
    if (g_sleep_ms) {
        if (secs_left) {
            long r = (long)g_sleep_ms - (long)lv_tick_elaps(g_sleep_start);
            *secs_left = (int)((r > 0 ? r : 0)/1000);
        }
        return 1;
    }
    return g_sleep_eoc >= 0 ? 2 : 0;
}

/* apps: tapping an app row sets a pending exec; the main loop runs it between
 * frames so LVGL isn't mid-render. While the app runs we block in waitpid (so
 * diskOS draws nothing and the app owns fb0 + touch); on exit we force a full
 * redraw. mq_player keeps playing throughout. */
static char g_app_exec[256];
static int  g_app_pending = 0;
void app_launch_direct(const char *exec) {
    snprintf(g_app_exec, sizeof g_app_exec, "%s", exec);
    g_app_pending = 1;
}
void app_launch(const char *exec) {
    if (!strcmp(exec, "/usr/data/apps/album-roulette/app")) exec = APP_BUILTIN_ROULETTE;   /* built in since 2.2.0 */
    if (app_builtin_land(exec)) return;
    if (!menu_apps_count()) menu_apps_scan();        /* an installed app: its landing page, wherever it's opened from */
    for (int i = 0; i < menu_apps_count(); i++) {
        const menu_app_t *a = menu_apps_get(i);
        if (a && !strcmp(a->exec, exec)) {
            applanding_show(a->name, a->tagline, a->about, a->button, a->exec, a->glyph);
            return;
        }
    }
    app_launch_direct(exec);
}
/* Live Vol-Up pin level; 1 = held. Same register map as the boot override (x2000 pinctrl, GPB PxPIN,
 * bit 13, active low) - the input layer is unusable here because the stock player grabs event0. */
/* Mapped once and kept: re-opening and re-mapping /dev/mem five times a second is pure waste. NULL if
 * the mapping is unavailable, in which case the escape below is simply unavailable too (and says so). */
static volatile uint32_t *gpio_gpb_pin(void) {
    static volatile uint32_t *pin = NULL;
    static int tried = 0;
    if (!tried) {
        tried = 1;
        int mem = open("/dev/mem", O_RDONLY | O_SYNC);
        if (mem >= 0) {
            void *map = mmap(NULL, 4096, PROT_READ, MAP_SHARED, mem, 0x10010000);
            if (map != MAP_FAILED) pin = (volatile uint32_t *)((char *)map + 0x100);
            close(mem);
        }
    }
    return pin;
}
static int volup_held(void) {
    volatile uint32_t *pin = gpio_gpb_pin();
    return pin ? (((*pin >> 13) & 1u) ? 0 : 1) : 0;
}
/* ---- add-on app API ----
 * Before an installed app starts, /tmp/diskos-app-env gets the look it should use (the theme's own colours, dark or
 * light, the text size and the screen rotation), so an app matches the theme without carrying the theme engine.
 * When it exits it may leave /tmp/diskos-app-request to have the music played or kept as a playlist:
 *   diskos-app-request-v1 / action=play|save|playsave / shuffle=0|1 / name=<playlist name> / id=<SONG.ID> (one per line)
 * Unknown lines are ignored; IDs not in the library are dropped; nothing happens on a malformed file. */
#define APP_ENV_PATH "/tmp/diskos-app-env"
#define APP_REQ_PATH "/tmp/diskos-app-request"
static void app_env_write(void) {
    FILE *f = fopen(APP_ENV_PATH ".tmp", "w");
    if (!f) return;
    static const struct {
        const char *k;
        theme_color_role_t r;
    } C[] = {
        { "canvas", THEME_CLR_CANVAS }, { "surface", THEME_CLR_SURFACE }, { "surface_raised", THEME_CLR_SURFACE_RAISED },
        { "surface_pressed", THEME_CLR_SURFACE_PRESSED }, { "border", THEME_CLR_BORDER }, { "text", THEME_CLR_TEXT_PRIMARY },
        { "text_secondary", THEME_CLR_TEXT_SECONDARY }, { "text_muted", THEME_CLR_TEXT_MUTED }, { "accent", THEME_CLR_ACCENT_PRIMARY },
        { "on_accent", THEME_CLR_ON_ACCENT } };
    fprintf(f, "diskos-app-env-v1\nvariant=%d\nfont_size=%d\nrotation=%d\n", theme_variant(), theme_font_size(), ctl_rot_get());
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++) fprintf(f, "%s=%06X\n", C[i].k, (unsigned)(lv_color_to_u32(theme_color(C[i].r)) & 0xFFFFFF));
    fclose(f);
    rename(APP_ENV_PATH ".tmp", APP_ENV_PATH);
}
static void app_request_take(void) {
    FILE *f = fopen(APP_REQ_PATH, "r");
    if (!f) return;
    char line[256], name[96] = "", action[16] = "";
    int shuffle = 1, n = 0, cap = 0, ok = 0, *ids = NULL;
    if (fgets(line, sizeof line, f) && !strncmp(line, "diskos-app-request-v1", 21)) ok = 1;
    while (ok && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "action=", 7)) snprintf(action, sizeof action, "%.15s", line + 7);
        else if (!strncmp(line, "shuffle=", 8)) shuffle = atoi(line + 8) != 0;
        else if (!strncmp(line, "name=", 5)) snprintf(name, sizeof name, "%.95s", line + 5);
        else if (!strncmp(line, "id=", 3) && n < 2000) {
            int id = atoi(line + 3);
            if (id <= 0) continue;
            if (n == cap) {
                int nc = cap ? cap * 2 : 64;
                int *ni = realloc(ids, (size_t)nc * sizeof *ids);
                if (!ni) break;
                ids = ni;
                cap = nc;
            }
            ids[n++] = id;
        }
    }
    fclose(f);
    unlink(APP_REQ_PATH);
    if (!ok) {
        free(ids);
        return;
    }
    ui_app_play_ids(ids, n, shuffle, name, !strcmp(action, "play") || !strcmp(action, "playsave"), !strcmp(action, "save") || !strcmp(action, "playsave"));
}
/* play and/or keep a list of SONG ids (an app's request, or SongSphere built in); takes ownership of ids (malloc'd) */
void ui_app_play_ids(int *ids, int n, int shuffle, const char *name, int play, int save) {
    if (n > 0) n = mdb_keep_song_ids(ids, n);
    if (n <= 0) {
        free(ids);
        ui_toast("Nothing to play");
        return;
    }
    if (save && name && name[0]) {
        long pid = mdb_playlist_create(name);
        int added = pid > 0 ? mdb_playlist_add_ids(pid, ids, n) : -1;
        ui_toast(added > 0 ? "Playlist saved" : "Couldn't save the playlist");
    }
    if (play) {
        mdb_plan_t plan;
        memset(&plan, 0, sizeof plan);
        plan.list_type = 5;
        plan.ids = ids;
        plan.count = n;
        ids = NULL;            /* the plan owns them now */
        if (shuffle) {
            simple_cfg_set_int("work_mode", 1);
            ui_set_workmode(1);
        }         /* start in Shuffle, as asked */
        int start = plan.ids[shuffle ? rand() % plan.count : 0];
        if (ui_play_plan(&plan, start)) screen_show(SCR_NOWPLAYING);   /* it toasts its own failures */
        mdb_plan_free(&plan);
    }
    free(ids);
}

static void app_run(const char *exec) {
    /* a game built into mq_ui ("builtin:boomshine") runs as this same program with its own flag */
    int builtin = !strcmp(exec, APP_BUILTIN_BOOMSHINE);
    /* preflight: a missing/non-executable app shouldn't blank the screen for nothing */
    if (!builtin && access(exec, X_OK) != 0) {
        lv_obj_invalidate(lv_screen_active());
        lv_refr_now(NULL);
        ui_toast("Can't launch app");
        return;
    }
    if (!gpio_gpb_pin()) ui_toast("Note: hold-to-close is unavailable");   /* no silent loss of the escape */
    unlink(APP_REQ_PATH);                            /* only what this run asks for */
    app_env_write();
    int failed = 0, killed = 0;
    pid_t pid = -1;
    char *argv[] = { (char *)exec, NULL, NULL };
    if (builtin) {
        argv[0] = "/proc/self/exe";
        argv[1] = "--boomshine";
    }   /* the running image, never a path that can change */
    if (command_spawn(&pid, argv) != 0) pid = -1;   /* posix_spawn in its own group (a fork() of the UI can fail for memory) */
    if (pid > 0) {
        int status = 0;
        int grouped = 1;                            /* POSIX_SPAWN_SETPGROUP: the group exists before exec */
        /* The app owns the screen until it exits, so a HUNG app used to own it forever - taking Settings,
         * and with it the user's route back to the stock firmware, for the rest of the session. Wait
         * without a deadline (a long-running app is legitimate) but keep an escape: hold Vol-Up for ~3s
         * to force-close it. Measured as elapsed MONOTONIC time, not a count of loop iterations. */
        struct timespec t0 = {0, 0};
        int holding = 0;
        crashlog_idle();
        for (;;) {
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) break;
            if (w < 0 && errno != EINTR) {
                failed = 1;
                break;
            }
            {   /* the music plays on while the main loop waits here: its songs count too */
                static playstate_t ps = { -1, 0 };
                track_state_t st;
                ipc_get_state(&st);
                stats_tick(&st, playstate_playing(&ps, st.have_track, st.position_ms, lv_tick_get(), 1600, 0));
            }
            if (volup_held()) {
                struct timespec now;
                clock_gettime(CLOCK_MONOTONIC, &now);
                if (!holding) {
                    holding = 1;
                    t0 = now;
                }
                else if (now.tv_sec - t0.tv_sec >= 3) {
                    if (grouped) kill(-pid, SIGKILL);   /* the app and anything it spawned */
                    kill(pid, SIGKILL);                /* and the app itself, in case grouping failed
                                                        * or it moved itself to another group */
                    for (int k = 0; k < 20; k++) {       /* bounded reap: never block on a D-state child */
                        if (waitpid(pid, &status, WNOHANG) == pid) break;
                        usleep(100000);
                    }
                    killed = 1;
                    break;
                }
            } else holding = 0;
            usleep(200000);
        }
        crashlog_idle();
        if (!failed && !killed && WIFEXITED(status) && WEXITSTATUS(status) == 127) failed = 1;  /* exec failed */
    } else {
        failed = 1;  /* fork failed */
    }
    /* reclaim the screen: invalidate everything and force an immediate redraw */
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(NULL);
    if (killed)      ui_toast("App force-closed");
    else if (failed) ui_toast("Launch failed");
    else app_request_take();                         /* play / keep what the app picked */
}

/* one-shot: re-request the player's current-track metadata shortly after launch,
 * in case the player wasn't ready when we sent the first 0202 at startup. */
static void state_sync_retry_cb(lv_timer_t *t) {
    (void)t;
    ipc_send_probe("02020008");   /* silent: a miss during the connect race must not toast */
}

static int run_bounded(char *const argv[], int timeout_ms);   /* fork+exec with a hard timeout (defined below) */

/* Background ipc connect: at cold boot the player creates its /ui queue well
 * after we start (slower than launched-standalone), so a one-shot retry isn't
 * enough. Keep trying until /ui exists, then sync state and stop. */
static void ipc_connect_retry_cb(lv_timer_t *t) {
    if (ipc_start() == 0) {
        fprintf(stderr, "ipc connected (deferred)\n");
        fflush(stderr);
        /* NB: we no longer force SYSCONFIG.WORK_MODE here. A player restart bumps the IPC
         * generation, so localplayer_workmode_cb re-asserts Local per generation (0642=no-export +
         * 0666 route + 0657 LOCALPLAYER audio) once the new player settles. Forcing WORK_MODE
         * on every reconnect would clobber a deliberate per-session USB-Storage/USB-DAC pick;
         * the persisted default is set once at boot + by the flashed pre-launch gate. */
        ipc_send_probe("02020008");   /* request live track once connected (silent) */
        /* audio re-apply is handled by the main-loop seq gate (covers this deferred connect
         * AND a later player restart via seq-reset detection) - no premature send here. */
        lv_timer_del(t);
    }
}

/* Periodic IPC health check: re-establish the /ui receive queue if it was ever
 * lost. Does not poll the player (a periodic 02020008 would bump seq every tick
 * and needlessly re-push the Now-Playing/backdrop surfaces). A player restart is
 * self-healed on the next real send instead (ipc_send_internal reopens /player). */
static void ipc_health_cb(lv_timer_t *t) {
    (void)t;
    if (!ipc_is_ready()) ipc_start();   /* cold-start retry if the rx thread never came up (idempotent) */
    else ipc_health_check();           /* detect + request recovery from a player queue restart */
}

/* async-signal-safe: log the fatal signal number to the boot log so a hard crash
 * is visible after the watchdog respawns. Runs on a dedicated alt stack. */
static void crash_hex(char *b, int *i, const char *tag, unsigned long v) {
    while (*tag) b[(*i)++] = *tag++;
    for (int k = (int)sizeof(v) * 2 - 1; k >= 0; k--) {
        int d = (int)((v >> (k * 4)) & 15);
        b[(*i)++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    }
}
/* async-signal-safe: the signal, the code address (pc), the caller (ra) and the faulting address, plus the last
 * screens visited, go to the boot log; pc/ra are looked up against the unstripped twin of the same build */
volatile int g_crumb[8];
volatile int g_crumb_n;
void crash_crumb(int screen) {
    g_crumb[g_crumb_n & 7] = screen;
    g_crumb_n++;
}
static void crash_log(int sig, siginfo_t *si, void *ucv) {
    int fd = open("/usr/data/diskos_boot.log", O_WRONLY|O_APPEND);
    if (fd >= 0) {
        char b[256];
        int i = 0;
        const char *m = "=== diskos CAUGHT FATAL SIGNAL ";
        while (*m) b[i++] = *m++;
        if (sig >= 10) b[i++] = (char)('0' + sig / 10);
        b[i++] = (char)('0' + sig % 10);
        crash_hex(b, &i, " addr=", (unsigned long)(si ? si->si_addr : 0));
#ifdef __mips__
        if (ucv) {
            ucontext_t *uc = ucv;
            crash_hex(b, &i, " pc=", (unsigned long)uc->uc_mcontext.pc);
            crash_hex(b, &i, " ra=", (unsigned long)uc->uc_mcontext.gregs[31]);
        }
#else
        (void)ucv;
#endif
        const char *c = " screens:";
        while (*c) b[i++] = *c++;
        int n = g_crumb_n;
        for (int k = n > 8 ? n - 8 : 0; k < n; k++) {
            int v = g_crumb[k & 7];
            b[i++] = ' ';
            if (v >= 10) b[i++] = (char)('0' + v / 10);
            b[i++] = (char)('0' + v % 10);
        }
        b[i++] = '\n';
        (void)write(fd, b, (size_t)i);
        close(fd);
    }
    /* The flash sometimes reads back wrong (discfw's docs/STOCK_KERNEL.md) and the bad copy stays in the page cache, so
     * every restart crashes again until discfw's guard notices, up to 10 s later. Have the next start read it afresh. */
    fd = ON_DISCFW ? open("/proc/sys/vm/drop_caches", O_WRONLY) : -1;
    if (fd >= 0) {
        (void)write(fd, "3", 1);
        close(fd);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

/* Boot-hang protection ------------------------------------------------------
 * Two independent guards keep the device from ever sitting in a black-screen
 * hang at boot (fiio_init's watchdog only respawns a DEAD mq_ui via `pgrep -x`,
 * never one that's alive-but-stuck in init - so an init hang is invisible to it):
 *
 *  1) run_bounded(): the blocking boot `system()` calls (sqlite WORK_MODE fix,
 *     hwclock -s) run as a killable child in its own process group with a hard
 *     timeout, so a locked DB or a busy RTC/I2C can't wedge init forever.
 *  2) an alarm(BOOT_DEADLINE_S) armed before risky init and disarmed once the
 *     first frame paints: if we never reach the main loop, SIGALRM _exit()s us
 *     (only our own process - never mq_player) so fiio_init respawns a fresh
 *     mq_ui instead of leaving a permanent black screen. */
/* PGID of the in-flight run_bounded child (0 = none), so the boot watchdog can
 * KILL it before exiting instead of abandoning a stuck child. A child stuck
 * before exec is still named "mq_ui" and would satisfy fiio_init's `pgrep -x mq_ui`
 * -> suppress our respawn; killing its group closes that hole. */
static volatile sig_atomic_t g_bounded_pgid = 0;
/* ...and its PID. The group only exists if setpgid worked; the PID always identifies the child, so every
 * kill path signals both. Registered and cleared with SIGALRM blocked (see run_bounded). */
static volatile sig_atomic_t g_bounded_pid = 0;

static void boot_alarm_handler(int sig) {
    (void)sig;
    if (g_bounded_pgid > 0) kill(-(pid_t)g_bounded_pgid, SIGKILL);  /* never abandon a stuck child */
    if (g_bounded_pid > 0) kill((pid_t)g_bounded_pid, SIGKILL);     /* ...even if it never got its group */
    /* The diagnostic must never be able to PREVENT the exit. stderr points at the boot log on NAND, and
     * a write to the same storage that wedged us can block indefinitely - so re-arm first with the
     * DEFAULT disposition: if the write does block, SIGALRM then terminates us anyway and the firmware
     * watchdog still gets its respawn. All async-signal-safe. */
    signal(SIGALRM, SIG_DFL);
    {
        sigset_t s;
        sigemptyset(&s);
        sigaddset(&s, SIGALRM);
        sigprocmask(SIG_UNBLOCK, &s, NULL);
    }
    alarm(5);
    static const char m[] = "=== diskos BOOT WATCHDOG timeout -> exit for respawn ===\n";
    (void)write(2, m, sizeof m - 1);
    _exit(124);   /* async-signal-safe; fiio_init's `pgrep -x mq_ui` misses -> respawn */
}

/* Deferred reaper: a child SIGKILLed on timeout may sit in uninterruptible I/O past our ~1s bounded reap;
 * when it finally exits it becomes a zombie (we're still its parent). Without collection, repeated timeouts
 * (e.g. RTC saves on a flaky bus) accumulate zombies and can exhaust the process table. Retain the PID and
 * sweep it with a non-blocking waitpid on later run_bounded calls until it's collected. */
#define DEFER_REAP_MAX 16
static pid_t g_defer_reap[DEFER_REAP_MAX];
static void defer_reap_sweep(void) {
    for (int i = 0; i < DEFER_REAP_MAX; i++) {
        if (g_defer_reap[i] > 0) {
            pid_t w = waitpid(g_defer_reap[i], NULL, WNOHANG);
            if (w == g_defer_reap[i] || (w < 0 && errno == ECHILD)) g_defer_reap[i] = 0;  /* collected or already gone */
        }
    }
}
static int defer_reap_has_slot(void) {
    for (int i = 0; i < DEFER_REAP_MAX; i++) if (g_defer_reap[i] == 0) return 1;
    return 0;
}
static void defer_reap_add(pid_t p) {
    for (int i = 0; i < DEFER_REAP_MAX; i++) if (g_defer_reap[i] == 0) {
        g_defer_reap[i] = p;
        return;
    }
    /* unreachable: run_bounded refuses to fork unless a slot is free, so a slot always exists here */
}

/* Run argv[] as a child in its own process group; wait up to timeout_ms.
 * On timeout, SIGKILL the group and reap with a bound. Returns 0 on clean exit,
 * -1 otherwise. Registers the child in g_bounded_pgid so the boot watchdog can
 * kill it on timeout rather than leaving an "mq_ui"-named process alive. */
static int run_bounded(char *const argv[], int timeout_ms) {
    defer_reap_sweep();   /* opportunistically collect any previously-abandoned timed-out child */
    if (!defer_reap_has_slot()) return -1;   /* no reaping capacity (16 children stuck) -> refuse to fork rather
                                             * than spawn a child we couldn't track/reap -> bounds the leak at 16 */
    /* Block the deadline signal across fork + grouping + registration. A SIGALRM landing inside that
     * window used to exec the stock player while this child was not yet in g_bounded_pgid, leaving it
     * running - and, in the launcher, still able to mutate the settings database after stock started. */
    sigset_t alrm, prev;
    sigemptyset(&alrm);
    sigaddset(&alrm, SIGALRM);
    sigprocmask(SIG_BLOCK, &alrm, &prev);
    pid_t pid;
    int spawn_rc = command_spawn(&pid, argv);
    if (spawn_rc) {
        sigprocmask(SIG_SETMASK, &prev, NULL);
        fprintf(stderr, "command spawn failed: %s (%s)\n", argv[0], strerror(spawn_rc));
        return -1;
    }
    int grouped = 1; /* POSIX_SPAWN_SETPGROUP succeeded before returning */
    g_bounded_pid = pid;                  /* always: the direct child is killable even without a group */
    g_bounded_pgid = grouped ? pid : 0;   /* only claim group-kill when the group really exists */
    sigprocmask(SIG_SETMASK, &prev, NULL);
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int rc = -1;
    for (;;) {
        int status = 0;
        /* Reap and unregister with the deadline BLOCKED: once waitpid collects the child its PID is free
         * for reuse, so a deadline firing between the reap and the unregister would signal a stranger. */
        sigprocmask(SIG_BLOCK, &alrm, NULL);
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) {
            g_bounded_pid = 0;
            g_bounded_pgid = 0;
            sigprocmask(SIG_SETMASK, &prev, NULL);
            rc = (WIFEXITED(status) && WEXITSTATUS(status) == 0) ? 0 : -1;
            break;
        }
        sigprocmask(SIG_SETMASK, &prev, NULL);
        if (w < 0 && errno != EINTR && errno != ECHILD) {
            rc = -1;
            break;
        }
        struct timespec now;
        clock_gettime(CLOCK_MONOTONIC, &now);
        long ms = (now.tv_sec - t0.tv_sec)*1000 + (now.tv_nsec - t0.tv_nsec)/1000000;
        if (ms >= timeout_ms) {
            if (grouped) kill(-pid, SIGKILL);   /* the group, when we know one was established */
            kill(pid, SIGKILL);                /* and the child itself, always */
            /* bounded reap: try up to ~1s, then hand the PID to the deferred reaper (a D-state child that
             * outlives this window would otherwise zombie on its eventual exit) - never block indefinitely. */
            int reaped = 0;
            sigprocmask(SIG_BLOCK, &alrm, NULL);        /* same reap/unregister rule as above */
            for (int k = 0; k < 100; k++) {
                if (waitpid(pid, &status, WNOHANG) == pid) {
                    reaped = 1;
                    break;
                }
                usleep(10000);
            }
            if (!reaped) defer_reap_add(pid);
            g_bounded_pid = 0;
            g_bounded_pgid = 0;
            sigprocmask(SIG_SETMASK, &prev, NULL);
            rc = -1;
            break;
        }
        usleep(10000);                 /* 10ms poll granularity */
    }
    sigprocmask(SIG_BLOCK, &alrm, NULL);
    g_bounded_pid = 0;
    g_bounded_pgid = 0;
    sigprocmask(SIG_SETMASK, &prev, NULL);
    return rc;
}

/* the frequent polls (album-art 120ms, lyrics 500ms, weather 1s); paused while the
 * screen is fully off so the main loop can deep-idle instead of waking ~8x/s. */
static lv_timer_t *g_t_art, *g_t_lyr, *g_t_wx, *g_t_status;
static void polls_set_paused(int paused) {
    if (!g_t_art) return;
    /* IMPORTANT: g_t_status (battery/wifi/BT, 3s) is DELIBERATELY left running at screen-off. Its
     * periodic fuel-gauge I2C read + timer wake is a keep-alive that prevents a device-level idle
     * FREEZE: with nothing polling at full screen-off, the stock player's idle DAC power-down leaves
     * the CS43131 (I2C bus 3) half-powered and a later transaction NOACKs, wedging the Ingenic I2C
     * controller and the whole SoC (device-verified 2026-08-26: stock never sleeps the screen and
     * never freezes; pausing this poll at screen-off is what introduced the freeze). Only the visual
     * polls (art/lyrics/weather) pause - they wake nothing useful behind a dark screen. */
    if (paused) {
        lv_timer_pause(g_t_art);
        lv_timer_pause(g_t_lyr);
        lv_timer_pause(g_t_wx);
    }
    else      {
        lv_timer_resume(g_t_art);
        lv_timer_resume(g_t_lyr);
        lv_timer_resume(g_t_wx);
    }
}

/* Periodic RTC save WITHOUT blocking the UI thread. It used to run `hwclock -w` through run_bounded, which
 * waits on the UI thread: normally a few ms, but with a busy RTC/I2C bus up to its 3 s deadline plus ~1 s of
 * reaping, every 5 minutes. Now the tick only STARTS the child (own process group, same child setup as
 * run_bounded) and a short poll timer, alive only while a save is in flight, collects it; the first poll after the
 * deadline kills the group and hands the PID to the deferred reaper. The poll runs on the UI loop, so while that loop
 * is busy elsewhere (e.g. an app owns the screen) a stuck save lives until the loop resumes - it only ever costs a
 * process, never UI time. At most one save is in flight. */
#define RTC_SAVE_TIMEOUT_MS 3000
static pid_t g_rtc_pid;              /* in-flight `hwclock -w` child, 0 = none */
static int g_rtc_grouped;            /* its process group was verified to exist */
static uint32_t g_rtc_t0;            /* lv_tick when it started */
static void rtc_save_poll(lv_timer_t *t) {
    int status = 0;
    pid_t w = waitpid(g_rtc_pid, &status, WNOHANG);
    if (w == g_rtc_pid || (w < 0 && errno == ECHILD)) {
        g_rtc_pid = 0;
        lv_timer_del(t);
        return;
    }   /* done */
    if (lv_tick_elaps(g_rtc_t0) < RTC_SAVE_TIMEOUT_MS) return;                                     /* still running */
    if (g_rtc_grouped) kill(-g_rtc_pid, SIGKILL);
    kill(g_rtc_pid, SIGKILL);
    if (waitpid(g_rtc_pid, &status, WNOHANG) != g_rtc_pid) defer_reap_add(g_rtc_pid);   /* collected later */
    fprintf(stderr, "rtc save: timed out after %d ms, killed\n", RTC_SAVE_TIMEOUT_MS);
    g_rtc_pid = 0;
    lv_timer_del(t);
}
static void hwclock_save_tick(lv_timer_t *t) {
    (void)t;
    if (ON_DISCFW) return;                    /* discfw keeps the RTC in UTC and saves it itself */
    if (g_rtc_pid) return;                    /* the previous save is still in flight: its poll times it out */
    defer_reap_sweep();
    if (!defer_reap_has_slot()) return;       /* same leak bound as run_bounded: never a child we couldn't reap */
    pid_t pid = 0;                           /* posix_spawn, not fork(): a fork of the big UI can fail for memory */
    char *a[] = { "hwclock", "-w", NULL };
    if (command_spawn(&pid, a) != 0 || pid <= 0) return;
    g_rtc_grouped = (setpgid(pid, pid) == 0 || (errno == EACCES && getpgid(pid) == pid));
    g_rtc_pid = pid;
    g_rtc_t0 = lv_tick_get();
    if (!lv_timer_create(rtc_save_poll, 100, NULL)) {     /* no poll timer: fall back to a bounded kill now */
        if (g_rtc_grouped) kill(-pid, SIGKILL);
        kill(pid, SIGKILL);
        if (waitpid(pid, NULL, WNOHANG) != pid) defer_reap_add(pid);
        g_rtc_pid = 0;
    }
}

void ui_rtc_save_now(void) {
    hwclock_save_tick(NULL);
}   /* Date & Time: persist a hand-set clock right away */

/* Bounded external command, exposed so saver.c can decode the vinyl cover without an unbounded popen. */
int ui_run_bounded(char *const argv[], int timeout_ms) {
    return run_bounded(argv, timeout_ms);
}

/* ---- rim (circumference) scroll -------------------------------------------
 * Drag a finger around the screen EDGE to fly through long lists, like a crown.
 * State machine IDLE->CANDIDATE->OWNED:
 *  - press inside the rim band arms a CANDIDATE but does not consume (taps/normal
 *    centre scroll keep working; LVGL still owns the touch).
 *  - on move, commit to OWNED only when travel is mostly TANGENTIAL (around the
 *    rim) and exceeds a threshold -> this is what distinguishes a rim drag from
 *    the radial back-swipe / pull-down. On commit, lv_indev_wait_release() makes
 *    LVGL drop its own list-scroll so we don't double-scroll; we drive
 *    lv_obj_scroll_by() ourselves from the angular delta.
 *  - release consumes the gesture (skips nav) only if it actually committed. */
#define RIM_R_MIN       146
#define RIM_R_MAX       182
#define RIM_REL_R_MIN   122      /* hysteresis: keep owning until finger drifts well inside */
#define RIM_COMMIT_TANG 22.0f    /* tangential travel (px) to commit */
#define RIM_PX_PER_RAD  180.0f   /* ~quarter-turn = one screen on the ~268px list */
#define RIM_ALB_PER_RAD 1.5f     /* cover flow: albums advanced per radian of rim travel */
#define RIM_MAX_OVER    34       /* max elastic overscroll (px) past either end before it springs back */
enum { RIM_IDLE, RIM_CAND, RIM_OWN };
static int       rim_state = RIM_IDLE;
static float     rim_last_ang = 0;
static int       rim_sx = 0, rim_sy = 0;
static float     rim_accum = 0;          /* fractional scroll carry, so slow drags don't quantise to 0 */
static uint32_t  rim_last_ms = 0;
static lv_obj_t *rim_scroller = NULL;
static int       rim_cover = 0;          /* rim gesture is driving the cover flow (no list scroller) */

static lv_obj_t *ui_active_scroller(void) {
    switch (screen_current()) {
        case SCR_LIBRARY:
            return library_scroller();
        case SCR_PLVIEW:
            return playlistview_scroller();
        case SCR_SEARCH:
            return search_scroller();
        case SCR_APPS:
            return apps_scroller();
        default:
            return NULL;
    }
}
static float rim_ang(int x, int y) {
    return atan2f((float)(y-180), (float)(x-180));
}
static float rim_wrap(float d) {
    if (d > (float)M_PI) d -= 2.0f*(float)M_PI;
    else if (d < -(float)M_PI) d += 2.0f*(float)M_PI;
    return d;
}

static void rim_press(int x, int y) {
    rim_state = RIM_IDLE;
    rim_scroller = NULL;
    rim_cover = 0;
    int dx = x-180, dy = y-180;
    float r = sqrtf((float)(dx*dx+dy*dy));
    if (r < RIM_R_MIN || r > RIM_R_MAX) return;        /* not on the rim band */
    if (screen_current() == SCR_ALBUMWALL) {              /* cover flow: rim drives the flow, not a list */
        rim_cover = 1;
        rim_sx = x;
        rim_sy = y;
        rim_last_ang = rim_ang(x, y);
        rim_accum = 0;
        rim_last_ms = lv_tick_get();
        rim_state = RIM_CAND;
        return;
    }
    lv_obj_t *sc = ui_active_scroller();
    if (!sc) return;                                   /* screen has no long list */
    lv_anim_delete(sc, NULL);                         /* cancel any in-flight spring-back so it won't fight the new drag */
    rim_scroller = sc;
    rim_sx = x;
    rim_sy = y;
    rim_last_ang = rim_ang(x, y);
    rim_accum = 0;
    rim_last_ms = lv_tick_get();
    rim_state = RIM_CAND;
}
/* returns 1 once OWNED so the caller skips other gestures */
static uint32_t rim_own_ms;   /* when the rim drag was taken over (a hold opens the letter picker) */
static int rim_move(int x, int y) {
    if (rim_state == RIM_IDLE) return 0;
    int rdx = x-180, rdy = y-180;
    float r = sqrtf((float)(rdx*rdx+rdy*rdy));
    if (r < 1) r = 1;
    if (rim_state == RIM_CAND) {
        int dx = x-rim_sx, dy = y-rim_sy;
        float radial = (dx*rdx + dy*rdy)/r;           /* + = outward/inward along radius */
        float tang   = fabsf((float)dx*rdy - (float)dy*rdx)/r;  /* perpendicular (around-rim) travel */
        if (tang < RIM_COMMIT_TANG || tang < fabsf(radial)) return 0;  /* not a rim drag (yet) */
        if (r < RIM_REL_R_MIN) {
            rim_state = RIM_IDLE;
            rim_scroller = NULL;
            return 0;
        }  /* wandered off the rim before committing -> let normal handling have it */
        lv_indev_wait_release(g_touch);               /* LVGL: drop this touch, we own it now */
        if (rim_scroller) lv_obj_scroll_to_y(rim_scroller, lv_obj_get_scroll_y(rim_scroller), LV_ANIM_OFF); /* stop any momentum */
        rim_state = RIM_OWN;
        rim_last_ang = rim_ang(x, y);
        rim_last_ms = lv_tick_get();
        rim_accum = 0;
        rim_own_ms = lv_tick_get();
        return 1;
    }
    /* OWNED */
    if (rim_cover) {                                      /* cover flow: angular travel -> continuous album scroll */
        if (screen_current() != SCR_ALBUMWALL) return 1;   /* screen changed under us: hold, don't scroll */
        if (r < RIM_REL_R_MIN) return 1;                 /* drifted inward: hold, no scroll this frame */
        float ang = rim_ang(x, y);
        float dAng = rim_wrap(ang-rim_last_ang);
        rim_last_ang = ang;
        rim_last_ms = lv_tick_get();
        if (dAng > 1.2f || dAng < -1.2f) return 1;       /* clamp coalesced jumps */
        albumwall_scroll_rel(dAng * RIM_ALB_PER_RAD);   /* clockwise (dAng>0) = next album */
        return 1;
    }
    if (rim_scroller != ui_active_scroller()) return 1;  /* screen changed under us: hold gesture, don't scroll a stale list */
    if (r < RIM_REL_R_MIN) return 1;                   /* drifted inward: hold gesture, no scroll this frame */
    {   /* a hold on the Library's rim scrollbar (still for 0.6 s) opens the letter picker instead of a lone letter */
        static uint32_t still_since;
        static float still_ang;
        static int still_done;
        float a0 = rim_ang(x, y);
        if (rim_accum == 0 && lv_tick_elaps(rim_own_ms) < 40) {
            still_since = lv_tick_get();
            still_ang = a0;
            still_done = 0;
        }
        if (fabsf(rim_wrap(a0-still_ang)) > 0.06f) {
            still_since = lv_tick_get();
            still_ang = a0;
        }
        if (!still_done && rim_scroller == library_scroller() && lv_tick_elaps(still_since) > 600) {
            still_done = 1;
            rim_state = RIM_IDLE;
            rim_scroller = NULL;
            library_open_letter_picker();
            return 1;
        }
    }
    float ang = rim_ang(x, y);
    float dAng = rim_wrap(ang-rim_last_ang);
    rim_last_ang = ang;
    uint32_t now = lv_tick_get();
    uint32_t dt = now-rim_last_ms;
    rim_last_ms = now;
    if (dAng > 1.2f || dAng < -1.2f) return 1;         /* clamp coalesced jumps (>~70deg/frame = noise) */
    float omega = dt > 0 ? fabsf(dAng)/((float)dt/1000.0f) : 0.0f;
    float gain  = 1.0f + omega/4.0f;
    if (gain > 6.0f) gain = 6.0f;   /* mild acceleration for the 3000-item list */
    rim_accum += dAng * RIM_PX_PER_RAD * gain;        /* clockwise (dAng>0) = scroll down */
    int step = (int)rim_accum;
    rim_accum -= (float)step;
    if (step) {
        int dy  = -step;
        int top = lv_obj_get_scroll_top(rim_scroller);     /* room to scroll up (neg = already past top) */
        int bot = lv_obj_get_scroll_bottom(rim_scroller);  /* room to scroll down (neg = past bottom) */
        int roomUp = top > 0 ? top : 0, roomDn = bot > 0 ? bot : 0;
        int inb = dy;                                      /* in-bounds portion of this step */
        if (dy > 0 && inb >  roomUp) inb =  roomUp;
        if (dy < 0 && inb < -roomDn) inb = -roomDn;
        if (inb) lv_obj_scroll_by(rim_scroller, 0, inb, LV_ANIM_OFF);
        int excess = dy - inb;                             /* travel past an edge (same sign as dy) */
        if (excess) {                                        /* elastic rubber-band, damped + capped */
            int over = excess > 0 ? (top < 0 ? -top : 0) : (bot < 0 ? -bot : 0);  /* overscroll depth this side (>=0) */
            int remain = RIM_MAX_OVER - over;              /* rubber-band px still available */
            if (remain > 0) {
                float damp = 1.0f - (float)over/(float)RIM_MAX_OVER;
                int add = (int)((float)excess * 0.40f * damp);
                if (add == 0) add = excess > 0 ? 1 : -1;
                if (add >  remain) add =  remain;           /* never let one big step blow past the cap */
                if (add < -remain) add = -remain;
                lv_obj_scroll_by(rim_scroller, 0, add, LV_ANIM_OFF);
            }
        }
    }
    if (rim_scroller == library_scroller()) library_scroll_letter_tick();  /* show A-Z position */
    return 1;
}
/* Animate an overscrolled list back to its bound (the "bounce") - the rim path bypasses
 * LVGL's indev release-snap, so we snap it ourselves with an ease-out scroll animation. */
static void rim_spring_back(lv_obj_t *sc) {
    if (!sc || !lv_obj_is_valid(sc)) return;
    int top = lv_obj_get_scroll_top(sc);
    int bot = lv_obj_get_scroll_bottom(sc);
    int dy = 0;
    if (top < 0)      dy = top;    /* past the top -> scroll down to remove it */
    else if (bot < 0) dy = -bot;   /* past the bottom -> scroll up */
    if (dy) lv_obj_scroll_by(sc, 0, dy, LV_ANIM_ON);
}
static int rim_release(void) {
    int owned = (rim_state == RIM_OWN);
    if (owned && rim_cover)          albumwall_settle();        /* cover flow: snap to the nearest album */
    else if (owned && rim_scroller)  rim_spring_back(rim_scroller);
    rim_state = RIM_IDLE;
    rim_scroller = NULL;
    rim_cover = 0;
    return owned;
}

/* Last.fm: every 1s, feed the current play-state to the watcher (now-playing + scrobble
 * eligibility) and pump the network worker / offline queue. All on the LVGL thread. */
static void lastfm_tick(lv_timer_t *t) {
    (void)t;
    track_state_t st;
    ipc_get_state(&st);
    lastfm_watch(&st);
    lastfm_poll();
}

static int launch_status_get(void);   /* player-launcher verdict; defined with the launch gate below */
/* ---- microSD coldplug worker (native thread) -------------------------------
 * mq_player mounts the card by listening for the DISK 'add' uevent on
 * /sys/block/mmcblk0 (device-verified: re-emitting the PARTITION uevent does
 * nothing). Its Netlink listener isn't bound until ~100s into boot, so it MISSES
 * the already-inserted card's boot-time add event and the library comes up empty
 * until a physical reinsert. This worker re-emits the disk 'add' every few
 * seconds until the card mounts (bounded), then exits - same effect as a reinsert.
 * A native thread (not a shell subprocess) can't be orphaned/reaped ambiguously,
 * runs on every UI generation, and logs observably. */
static int coldplug_mounted(void) {
    FILE *m = fopen("/proc/mounts", "r");
    if (!m) return 0;
    char line[512], dev[128], target[128];
    int ok = 0;
    while (fgets(line, sizeof line, m)) {
        if (sscanf(line, "%127s %127s", dev, target) != 2) continue;
        if (!strcmp(target, "/tmp/sdcard") &&
           (!strcmp(dev, "/dev/mmcblk0p1") || !strcmp(dev, "/dev/mmcblk0"))) {
            ok = 1;
            break;
        }
    }
    fclose(m);
    return ok;
}
static void *log_maintenance(void *unused) {
    (void)unused;
    for (;;) {
        sleep(30);
        /* Both streams share one append descriptor. Lock in a fixed order. */
        flockfile(stdout);
        flockfile(stderr);
        fflush(stdout);
        fflush(stderr);
        diskos_log_rotate("/usr/data/diskos_boot.log", 256*1024);
        funlockfile(stderr);
        funlockfile(stdout);
        diskos_log_rotate("/usr/data/coldplug.log", 64*1024);
        diskos_log_rotate("/usr/data/volup_boot.log", 64*1024);
        diskos_log_rotate("/usr/data/diskos_rmguard.log", 64*1024);
    }
    return NULL;
}
static void log_maintenance_start(void) {
    pthread_attr_t attr;
    pthread_t thread;
    if (pthread_attr_init(&attr)) return;
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, 64*1024);
    (void)pthread_create(&thread, &attr, log_maintenance, NULL);
    pthread_attr_destroy(&attr);
}
static void coldplug_log(const char *msg) {
    FILE *f = fopen("/usr/data/coldplug.log", "a");
    if (f) {
        fprintf(f, "%ld %s\n", (long)time(NULL), msg);
        fclose(f);
    }
}
/* Is the mass-storage gadget exporting the card to a USB host (so the host owns /dev/mmcblk0 and a
 * device-side mount would dual-access-corrupt exFAT)? Reads the real gadget state, not our g_source_mode
 * mirror - the player can enter a USB mode without going through ui_set_source_mode(). storage_demo is
 * not configured at boot (S99usbserial only builds the serial gadget); it appears only when a storage
 * session starts. The stock storage_config.sh sets the LUN backing file before binding the UDC and blanks
 * the UDC BEFORE clearing the LUN, so a blank UDC alone does not prove the card is free - we also check
 * the LUN. Fail-CLOSED: node present but UDC unreadable -> assume exported. */
static int sd_exported_to_host(void) {
    const char *udcp = "/sys/kernel/config/usb_gadget/storage_demo/UDC";
    const char *fndir = "/sys/kernel/config/usb_gadget/storage_demo/functions";
    struct stat sb;
    /* FULLY fail-closed: only a confirmed ENOENT counts as "node absent"; any other stat/read failure is
     * ambiguous gadget state -> assume exported. */
    errno = 0;
    int have_udc = (stat(udcp, &sb) == 0);
    int udc_err = (!have_udc && errno != ENOENT);
    if (udc_err) return 1;                                       /* ambiguous -> exported */
    if (have_udc) {
        FILE *f = fopen(udcp, "r");
        if (!f) return 1;                                        /* present but unreadable -> exported */
        char b[64] = {0};
        size_t n = fread(b, 1, sizeof b - 1, f);
        int rerr = ferror(f);
        fclose(f);
        if (rerr) return 1;                                      /* read error -> exported */
        for (size_t i = 0; i < n; i++) if (b[i] > ' ') return 1;  /* UDC bound -> exported */
    }
    /* UDC blank/absent: the LUN backing file is authoritative during the blank-UDC transition windows.
     * The mass-storage function name is path-dependent (RE'd player builder: mass_storage.0; stock
     * storage_config.sh: mass_storage.msg) -> check every mass_storage.* function. A function directory
     * whose LUN file is missing/unreadable is a gadget mid-construction -> ambiguous -> exported. */
    errno = 0;
    DIR *d = opendir(fndir);
    if (!d) return (errno == ENOENT) ? 0 : 1;                    /* functions dir genuinely absent -> not exported */
    int exported = 0;
    struct dirent *e;
    while (!exported && (e = readdir(d))) {
        if (strncmp(e->d_name, "mass_storage.", 13) != 0) continue;
        char lunp[512];
        snprintf(lunp, sizeof lunp, "%s/%s/lun.0/file", fndir, e->d_name);
        FILE *g = fopen(lunp, "r");
        if (!g) {
            exported = 1;
            break;
        }                           /* function present, LUN unreadable -> exported */
        char l[300] = {0};
        size_t m = fread(l, 1, sizeof l - 1, g);
        int rerr = ferror(g);
        fclose(g);
        if (rerr || (m && strstr(l, "mmcblk0"))) exported = 1;   /* read error, or LUN backs /dev/mmcblk0 -> exported */
    }
    closedir(d);
    return exported;
}
static int storage_media_local(void) {
    /* The launch verdict gates every admission path (sd_io_init's callback, sd_io_resume, storage_tick,
     * the play path) - not just the three startup calls. Until the current player's launch is confirmed
     * we must not read the card at all, because we cannot yet know the delete guard is in effect. */
    if (atomic_load(&g_launch_verdict) != 1) return 0;
    /* discfw: in its USB storage mode the card is never mounted here, so the mount alone says it */
    return !g_sd_hold && !sd_exported_to_host() && coldplug_mounted();
}
/* A conservative "possibly exported" result cannot acknowledge our request.
 * Require both a bound controller and the actual card backing file. */
static int storage_host_confirmed(void) {
    const char *base = "/sys/kernel/config/usb_gadget/storage_demo";
    char p[512], b[320];
    snprintf(p, sizeof p, "%s/UDC", base);
    FILE *f = fopen(p, "r");
    if (!f) return 0;
    size_t n = fread(b, 1, sizeof b - 1, f);
    int err = ferror(f);
    fclose(f);
    b[n] = 0;
    int bound = 0;
    for (size_t i = 0; i < n; i++) if (b[i] > ' ') bound = 1;
    if (err || !bound) return 0;
    snprintf(p, sizeof p, "%s/functions", base);
    DIR *d = opendir(p);
    if (!d) return 0;
    struct dirent *e;
    int backed = 0;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "mass_storage.", 13)) continue;
        snprintf(p, sizeof p, "%s/functions/%s/lun.0/file", base, e->d_name);
        f = fopen(p, "r");
        if (!f) continue;
        n = fread(b, 1, sizeof b - 1, f);
        err = ferror(f);
        fclose(f);
        b[n] = 0;
        while (n && (b[n-1] == '\n' || b[n-1] == '\r')) b[--n] = 0;
        if (!err && (!strcmp(b, "/dev/mmcblk0") || !strcmp(b, "/dev/mmcblk0p1"))) backed = 1;
    }
    closedir(d);
    return backed;
}
/* Is the USB-DAC (uac_demo) gadget bound? Mirror of sd_exported_to_host for the audio gadget. Not a
 * corruption path (no SD block access), so a read failure is treated as "not bound" (fail-open). */
static int uac_bound(void) {
    const char *udc = "/sys/kernel/config/usb_gadget/uac_demo/UDC";
    FILE *f = fopen(udc, "r");
    if (!f) return 0;                                            /* absent/unreadable -> not bound */
    char b[64] = {0};
    size_t n = fread(b, 1, sizeof b - 1, f);
    int rerr = ferror(f);
    fclose(f);
    if (rerr) return 0;
    for (size_t i = 0; i < n; i++) if (b[i] > ' ') return 1;      /* non-blank UDC -> bound */
    return 0;
}
/* detect the source mode from the REAL USB gadget state, not our intent mirror: Storage =
 * storage_demo exported, USB-DAC = uac_demo bound, else no USB gadget (Local; BT sink is
 * gadget-invisible so it reads as Local here). */
int ui_detect_source_mode(void) {
    if (sd_exported_to_host()) return 3;
    if (uac_bound())           return 1;
    return 0;
}
/* May the V2.40 worker direct-mount the card RIGHT NOW? Checked (under g_sd_mode_mu) immediately before
 * each mount attempt: absolute cold-boot window (fail-closed on unreadable uptime) AND the card is not
 * exported to a host. Re-evaluated per attempt so a slow first mount can't let a second begin outside the
 * window / after a host grabbed the card. The window matches coldplug_should_run()'s 150s worker-start
 * gate (a 45s cliff here starved first-boot mounts when the S97 install delay pushed mq_ui start past
 * 45s: worker ran but every mount hit "window elapsed" -> SD never mounted). The authoritative host-safety
 * guard is sd_exported_to_host() (fail-closed UDC+LUN); the uptime bound is a belt-and-suspenders proxy. */
static int sd_cold_mount_allowed(void) {
    double up = -1.0;
    FILE *pu = fopen("/proc/uptime", "r");
    if (pu) {
        if (fscanf(pu, "%lf", &up) != 1) up = -1.0;
        fclose(pu);
    }
    /* g_sd_writable==0 means a Storage export is intended/pending (quiesced) - exclude that window even
     * if the gadget has not bound YET, so a mount can't race a queued-but-unexecuted export (M19). */
    return (up >= 0.0 && up <= 150.0 && !sd_exported_to_host() && atomic_load(&g_sd_writable));
}
static void *coldplug_thread(void *arg) {
    (void)arg;
    const int direct_sd_mount = fw_needs_direct_sd_mount();
    /* Mount the already-inserted microSD at /tmp/sdcard at COLD boot. V2.09/V2.28: the player's uevent
     * listener mounts it once bound (~100s in); we re-emit the disk 'add' to trigger it. V2.40: the
     * player no longer mounts on that nudge, so we mount the card DIRECTLY. Either way this is ONE-SHOT:
     * we exit as soon as it's mounted and never re-mount (an indefinite writable remounter is unsafe -
     * it could mount during an async Storage->Local transition before the gadget detaches). Non-tethered
     * users - the shipping case - keep the card mounted after this; the tethered "player releases it"
     * case is dev-only. Every mount is under g_sd_mode_mu AND gated on Local mirror + real gadget state
     * (sd_exported_to_host) so we never touch the block device while a USB host owns it. */
    if (coldplug_mounted()) return NULL;            /* already mounted (player did it / warm restart) */
    coldplug_log("coldplug worker start");
    /* Do nothing to the card until the player launcher has published its verdict. We start before the
     * player (fiio_init runs mq_ui, sleeps 2s, then the player), so acting on our own checks alone could
     * mount and read the card before the launcher has established whether the delete guard is actually in
     * effect. A failure verdict aborts the worker outright - including the synthetic insert event, which
     * is itself what invokes the stock player's destructive cleanup. No verdict within the window is
     * treated as a failure. This is a background thread, so waiting here never delays the UI. */
    for (int w = 0; ; w++) {
        int v = launch_status_get();
        if (v == 1) break;
        if (v == 0) {
            coldplug_log("launcher reported unprotected/unconfirmed - SD left untouched this boot");
            return NULL;
        }
        if (w >= 40) {
            coldplug_log("no launcher verdict within 20s - SD left untouched this boot");
            return NULL;
        }
        struct timespec hs = { 0, 500L*1000*1000 };
        nanosleep(&hs, NULL);
    }
    /* SD-WIPE SAFETY (2026-09-21): the synthetic disk 'add' makes the stock player run its SD-mount routine,
     * which does "umount /tmp/sdcard; rm -rf /tmp/sdcard" WITHOUT checking the umount - if the card is
     * mounted and busy (our scan/prewarm/playback) that empties the card. The rootfs rm guard defuses the
     * delete; independently we must never create the ordering "event queued -> we direct-mount and read ->
     * event handled". So on direct-mount firmware the worker has two ONE-WAY phases: direct-mount attempts
     * first (no event); only if those fail does it fall back to the event, and once an event has been
     * emitted it never direct-mounts again (a still-queued event could arrive after a later mount). */
    int nudged = 0;
    for (int i = 0; i < 120; i++) {                  /* ~6 min cap (120 x 3s) covers the ~100s listener */
        if (coldplug_mounted()) {
            coldplug_log("SD mounted - done");
            return NULL;
        }
        pthread_mutex_lock(&g_sd_mode_mu);
        if (ui_get_source_mode() == 0 && !sd_exported_to_host() && !coldplug_mounted() && atomic_load(&g_sd_writable)) {
            if (!direct_sd_mount || nudged || i >= 10) {
                /* V2.09/V2.28: the player's uevent listener mounts the card (bound ~100s in) - bounded retries,
                 * each only while genuinely unmounted (checked above). V2.40/V2.57: fallback only, after ~30s
                 * of failed direct mounts, and one-way. */
                if (direct_sd_mount && !nudged) coldplug_log("direct mount failed -> falling back to the player's uevent listener (one-way: no more direct mounts)");
                nudged = 1;
                int fd = open("/sys/block/mmcblk0/uevent", O_WRONLY | O_CLOEXEC);
                if (fd >= 0) {
                    ssize_t w = write(fd, "add\n", 4);
                    (void)w;
                    close(fd);
                }
            }
            else {                                 /* V2.40/V2.57: direct-mount phase (no event) */
                /* Guard each mount attempt with sd_cold_mount_allowed() (absolute cold-boot window + not
                 * exported), re-evaluated per attempt so a slow exfat mount can't let the vfat fallback
                 * begin outside the window or after a host grabbed the card. The window keeps the safety
                 * argument on "early boot, no storage session yet" rather than the check-then-act race
                 * (the stock Storage transition doesn't take g_sd_mode_mu). */
                mkdir("/tmp/sdcard", 0755);
                /* the stock player owns the USB gadget cross-process - g_sd_mode_mu cannot exclude
                 * it, so a mount can still race an export begun in the window after sd_exported_to_host().
                 * Re-check the real gadget state after a successful mount: if the card became host-exported,
                 * unmount immediately (fail-closed) rather than dual-access; the one-shot then gives up. */
                if (sd_cold_mount_allowed() && mount("/dev/mmcblk0p1", "/tmp/sdcard", "exfat", 0, NULL) == 0) {
                    if (sd_exported_to_host()) {
                        if (umount("/tmp/sdcard") != 0 && umount2("/tmp/sdcard", MNT_DETACH) != 0)
                            coldplug_log("WARNING: post-mount export + unmount BOTH failed (card busy) - possible transient dual-access");
                        else
                            coldplug_log("post-mount export detected -> unmounted, host owns card (one-shot gives up)");
                        pthread_mutex_unlock(&g_sd_mode_mu);
                        return NULL;    /* explicit: don't fight the host */
                    }
                    coldplug_log("SD direct-mounted (V2.40 exfat)");
                    pthread_mutex_unlock(&g_sd_mode_mu);
                    return NULL;
                }
                else if (sd_cold_mount_allowed() && mount("/dev/mmcblk0p1", "/tmp/sdcard", "vfat", 0, NULL) == 0) {
                    if (sd_exported_to_host()) {
                        if (umount("/tmp/sdcard") != 0 && umount2("/tmp/sdcard", MNT_DETACH) != 0)
                            coldplug_log("WARNING: post-mount export + unmount BOTH failed (card busy) - possible transient dual-access");
                        else
                            coldplug_log("post-mount export detected -> unmounted, host owns card (one-shot gives up)");
                        pthread_mutex_unlock(&g_sd_mode_mu);
                        return NULL;
                    }
                    coldplug_log("SD direct-mounted (V2.40 vfat)");
                    pthread_mutex_unlock(&g_sd_mode_mu);
                    return NULL;
                }
                if (!sd_cold_mount_allowed()) {      /* window elapsed / card exported -> give up (one-shot) */
                    pthread_mutex_unlock(&g_sd_mode_mu);
                    coldplug_log("V2.40 SD one-shot: window elapsed or card exported (SD not mounted)");
                    return NULL;
                }
                {
                    char b[96];
                    snprintf(b, sizeof b, "SD direct-mount failed errno=%d(%s)", errno, strerror(errno));
                    coldplug_log(b);
                }
            }
        }
        pthread_mutex_unlock(&g_sd_mode_mu);
        struct timespec ts = { 3, 0 };
        nanosleep(&ts, NULL);
    }
    coldplug_log("coldplug TIMEOUT - SD never mounted");
    return NULL;
}
/* Only nudge on a genuine COLD boot, while the player's SD listener is not yet bound (~first 100s).
 * On a late/bare mq_ui RESTART the listener is long up (a normal insert auto-mounts) AND the device
 * may be in Storage/USB-DAC mode with the card EXPORTED to a USB host - re-emitting the disk 'add'
 * then risks concurrent host/device access + SD corruption. Gate on system uptime (a restart-proof
 * proxy for "cold boot") plus the Local-mode mirror. */
static int coldplug_should_run(void) {
    double up = -1.0;
    FILE *u = fopen("/proc/uptime", "r");
    if (u) {
        if (fscanf(u, "%lf", &up) != 1) up = -1.0;
        fclose(u);
    }
    /* fail-closed: an unreadable/malformed uptime is not treated as a cold boot (0 would be fail-open,
     * enabling the SD mount on a late restart where the card may be exported to a host). */
    if (up < 0.0 || up > 150.0) {
        coldplug_log("skip: uptime unreadable or late (not a verified cold boot)");
        return 0;
    }
    if (ui_get_source_mode() != 0) {
        coldplug_log("skip: not in Local mode (card may be exported to a host)");
        return 0;
    }
    return 1;
}
static void coldplug_start(void) {
    if (!coldplug_should_run()) return;
    pthread_t th;
    if (pthread_create(&th, NULL, coldplug_thread, NULL) == 0) pthread_detach(th);
}

/* ---- stock-player launcher prep + SD guard ---------------------------------
 * The stock mount routine ignores failed unmounts before recursive cleanup.
 * Rebuilt images guard /bin/rm itself, plus the first PATH entry, including stock
 * fallback/watchdog launches. Hand-deploys can establish a verified NAND fallback.
 * The launcher verifies protection and resets/reads back persisted local mode
 * itself before exec. Failure holds the launcher instead of starting the player.
 */
#define RMGUARD_ROOTFS     "/opt/diskos/bin"
#define RMGUARD_SYSTEM     "/bin"
#define RMGUARD_FALLBACK   "/usr/data/diskos/bin"
static const char RMGUARD_SCRIPT[] =
    "#!/bin/sh\n"
    "# diskOS SD guard - installed read-only at /opt/diskos/bin/rm and put FIRST in PATH by the boot hook.\n"
    "#\n"
    "# The stock player prepares the card with \"umount /tmp/sdcard\" followed by \"rm -rf /tmp/sdcard\" and never\n"
    "# checks whether the umount succeeded. When the card is busy (still mounted) the delete runs on the\n"
    "# mounted card and empties it. This wrapper refuses any rm whose operand is the card mountpoint or\n"
    "# anything under it; the exact mountpoint gets the stock's legitimate \"remove a stale empty dir\" via a\n"
    "# NON-recursive rmdir (EBUSY while mounted, fine when empty and unmounted). Everything else is passed to\n"
    "# the real rm unchanged. The decision is made before any logging; logging is best-effort and can never\n"
    "# fall through to the real rm. Canonical paths also cover relative paths, repeated slashes,\n"
    "# dot components and symlink aliases. This is a guard for rm, not a block-device write filter.\n"
    "# Logging is evidence, not a prerequisite: it writes to NAND, and the caller here is the stock player\n"
    "# performing its mount cleanup, so a stalled write would stall THAT. Detached and size-capped, it can\n"
    "# never delay the decision above, which has already been made by the time this runs.\n"
    "log_bg() {\n"
    "    { [ -f /usr/data/diskos_rmguard.log ] && [ \"$(/bin/busybox wc -c < /usr/data/diskos_rmguard.log 2>/dev/null)\" -gt 65536 ]; } \\\n"
    "        || echo \"$(/bin/busybox date '+%F %T' 2>/dev/null) $1\" >> /usr/data/diskos_rmguard.log 2>/dev/null\n"
    "}\n"
    "\n"
    "options=1\n"
    "for a in \"$@\"; do\n"
    "    if [ \"$options\" = 1 ]; then\n"
    "        case \"$a\" in --) options=0; continue ;; -*) continue ;; esac\n"
    "    fi\n"
    "    resolved=$(/bin/busybox readlink -f -- \"$a\" 2>/dev/null)\n"
    "    for operand in \"$a\" \"$resolved\"; do\n"
    "    case \"$operand\" in\n"
    "        /tmp/sdcard|/tmp/sdcard/)\n"
    "            /bin/busybox rmdir /tmp/sdcard 2>/dev/null\n"
    "            log_bg \"rmdir-only: rm $*\" &\n"
    "            exit 0 ;;\n"
    "        /|/tmp|/tmp/|/tmp/sdcard/*)\n"
    "            log_bg \"blocked: rm $*\" &\n"
    "            exit 0 ;;\n"
    "    esac\n"
    "    done\n"
    "done\n"
    "exec /bin/busybox rm \"$@\"\n"
    "";
static int rmguard_dir_ok(const char *dir) {
    char p[256];
    int n = snprintf(p, sizeof p, "%s/rm", dir);
    if (n < 0 || n >= (int)sizeof p) return 0;
    /* An executable called rm may be the real destructive command. Verify the complete
     * wrapper, including existing fallback copies; a header alone is not sufficient. */
    int fd = open(p, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return 0;
    struct stat sb;
    const size_t len = sizeof RMGUARD_SCRIPT - 1;
    int ok = fstat(fd, &sb) == 0 && S_ISREG(sb.st_mode) &&
             sb.st_size == (off_t)len && access(p, X_OK) == 0;
    size_t pos = 0;
    char buf[512];
    while (ok && pos < len) {
        size_t want = len - pos;
        if (want > sizeof buf) want = sizeof buf;
        ssize_t got = read(fd, buf, want);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0 || memcmp(buf, RMGUARD_SCRIPT + pos, (size_t)got) != 0) {
            ok = 0;
            break;
        }
        pos += (size_t)got;
    }
    close(fd);
    return ok && pos == len;
}
/* Publish the fallback guard on /usr/data (tmp + fsync + rename) and VERIFY it (exact content + exec bit). */
static int rmguard_write_fallback(void) {
    mkdir("/usr/data/diskos", 0755);
    mkdir(RMGUARD_FALLBACK, 0755);
    const size_t len = sizeof RMGUARD_SCRIPT - 1;
    char tmp[256], dst[256];
    int nt = snprintf(tmp, sizeof tmp, "%s/.rm.XXXXXX", RMGUARD_FALLBACK);
    int nd = snprintf(dst, sizeof dst, "%s/rm", RMGUARD_FALLBACK);
    if (nt < 0 || nt >= (int)sizeof tmp || nd < 0 || nd >= (int)sizeof dst) return 0;
    /* UI startup and the player launcher may publish concurrently. Each owns its
     * temporary file, then atomically replaces the same verified destination. */
    int fd = mkstemp(tmp);
    if (fd < 0) return 0;
    int ok = fcntl(fd, F_SETFD, FD_CLOEXEC) == 0;
    size_t pos = 0;
    while (ok && pos < len) {
        ssize_t w = write(fd, RMGUARD_SCRIPT + pos, len - pos);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) {
            ok = 0;
            break;
        }
        pos += (size_t)w;
    }
    if (ok) ok = fchmod(fd, 0755) == 0 && fsync(fd) == 0;
    if (close(fd) != 0) ok = 0;
    if (!ok || rename(tmp, dst) != 0) {
        unlink(tmp);
        return 0;
    }
    int dfd = open(RMGUARD_FALLBACK, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd < 0) return 0;
    ok = fsync(dfd) == 0;
    close(dfd);
    return ok && rmguard_dir_ok(RMGUARD_FALLBACK);
}
/* Ensure an executable guard exists and PATH starts with its directory. Returns 1 if guarded, 0 if NO
 * guard could be established (caller decides the fail policy). Idempotent; safe to call from the UI and
 * from the launcher. Only mutates PATH of this process (and, for the launcher, the exec'd player). */
static int rmguard_ensure(void) {
    if (ON_DISCFW) return 1;                              /* FiiO's player isn't there to delete anything */
    const char *cur = getenv("PATH");
    if (!cur || !*cur) cur = "/bin:/sbin:/usr/bin:/usr/sbin";
    const char *gdir = NULL;
    if (rmguard_dir_ok(RMGUARD_ROOTFS)) gdir = RMGUARD_ROOTFS;
    else if (rmguard_dir_ok(RMGUARD_SYSTEM)) gdir = RMGUARD_SYSTEM;
    else if (rmguard_dir_ok(RMGUARD_FALLBACK) || rmguard_write_fallback()) gdir = RMGUARD_FALLBACK;
    if (!gdir) return 0;
    size_t glen = strlen(gdir);
    if (strncmp(cur, gdir, glen) == 0 && (cur[glen] == ':' || cur[glen] == '\0')) return 1;
    char np[1024];
    int n = snprintf(np, sizeof np, "%s:%s", gdir, cur);
    if (n <= 0 || n >= (int)sizeof np) return 0;
    return setenv("PATH", np, 1) == 0;
}
static int player_config_absent_without_card(void) {
    struct stat sb;
    if (stat("/usr/data/fiio/db/sysconfig.db", &sb) == 0 || errno != ENOENT) return 0;
    /* Let stock create its full default schema only with the card removed.
     * A corrupt/unreadable existing database never takes this first-run path. */
    return stat("/sys/class/block/mmcblk0", &sb) != 0 && errno == ENOENT;
}
/* ---- launch outcome, published by the player launcher for the UI ------------------------------
 * On tmpfs, so its lifetime is exactly one boot and it can never carry a stale success into the next.
 * The UI treats "absent" and "unreadable" as not safe, so a launcher that never got to publish (crash,
 * deadline, read-only /tmp) keeps diskOS's own SD features off without ever delaying the player. */
#ifndef LAUNCH_STATUS_PATH
#define LAUNCH_STATUS_PATH "/tmp/.diskos_launch_status"
#endif
#ifndef PLAYER_COMM_NAME
#define PLAYER_COMM_NAME "mq_player"   /* what the launcher becomes after exec; overridden by tests */
#endif
#ifndef BOOT_LOG_PATH
#define BOOT_LOG_PATH "/usr/data/diskos_boot.log"
#endif
#ifndef LAUNCH_DEADLINE_S
#define LAUNCH_DEADLINE_S  20      /* hard cap on the whole preparation path before we exec stock */
#endif

/* Invalidate any record from an EARLIER player before we start preparing. Without this, player A's
 * success stays readable while player B is still deciding - and a crash, a deadline or a failed publish
 * would leave A's success standing in for B. */
static void launch_status_invalidate(void) {
    unlink(LAUNCH_STATUS_PATH);
}

static void launch_status_publish(int guard, int local) {
    char buf[96];
    int n = snprintf(buf, sizeof buf, "guard=%d local=%d pid=%ld\n", guard, local, (long)getpid());
    if (n <= 0 || n >= (int)sizeof buf) return;
    char tmp[sizeof LAUNCH_STATUS_PATH + 16];
    if (snprintf(tmp, sizeof tmp, "%s.XXXXXX", LAUNCH_STATUS_PATH) >= (int)sizeof tmp) return;
    int fd = mkstemp(tmp);              /* unique: a shared name is unsafe with overlapping writers */
    if (fd < 0) return;
    size_t len = (size_t)n, pos = 0;
    while (pos < len) {
        ssize_t w = write(fd, buf+pos, len-pos);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) break;
        pos += (size_t)w;
    }
    int ok = (pos == len) && (fchmod(fd, 0644) == 0);
    close(fd);
    if (!ok || rename(tmp, LAUNCH_STATUS_PATH) != 0) unlink(tmp);
}
/* 1 = this player's launch was confirmed; 0 = it was reported unprotected/unconfirmed; -1 = not published
 * yet, or published by a player that is no longer the one running.
 *
 * tmpfs gives the record a BOOT lifetime, which is not the same as a PLAYER-GENERATION lifetime: the
 * firmware watchdog can respawn the stock player directly, bypassing our launcher entirely, and that
 * player inherits no verdict. So the recorded pid is verified to still be the live mq_player. Parsing is
 * strict - a substring match would accept "guard=10". */
static int launch_status_get(void) {
    if (ON_DISCFW) return 1;
    int fd = open(LAUNCH_STATUS_PATH, O_RDONLY|O_CLOEXEC);
    if (fd < 0) return -1;
    char buf[96];
    ssize_t got = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (got <= 0) return -1;
    buf[got] = 0;
    int guard = -1, local = -1, used = -1;
    long pid = -1;
    /* %n gives the consumed length, so trailing junk ("pid=123junk") is rejected rather than ignored. */
    if (sscanf(buf, "guard=%d local=%d pid=%ld%n", &guard, &local, &pid, &used) != 3) return -1;
    if (used < 0 || guard < 0 || guard > 1 || local < 0 || local > 1 || pid <= 0) return -1;
    for (const char *t = buf + used; *t; t++) if (*t != '\n' && *t != ' ' && *t != '\t') return -1;
    /* identity: the launcher execs INTO the stock player, so the recorded pid is the player's pid */
    char cp[64];
    snprintf(cp, sizeof cp, "/proc/%ld/comm", pid);
    int cfd = open(cp, O_RDONLY|O_CLOEXEC);
    if (cfd < 0) return -1;                       /* that player is gone -> no verdict applies */
    char cn[32];
    ssize_t cg = read(cfd, cn, sizeof cn - 1);
    close(cfd);
    if (cg <= 0) return -1;
    cn[cg] = 0;
    char *nl = strchr(cn, '\n');
    if (nl) *nl = 0;
    if (strcmp(cn, PLAYER_COMM_NAME) != 0) return -1;  /* pid reused by something else */
    /* A zombie keeps its name, so it would otherwise pass as a live player. */
    {
        char sp[64];
        snprintf(sp, sizeof sp, "/proc/%ld/stat", pid);
        int sfd = open(sp, O_RDONLY|O_CLOEXEC);
        if (sfd < 0) return -1;
        char sb[256];
        ssize_t sg = read(sfd, sb, sizeof sb - 1);
        close(sfd);
        if (sg <= 0) return -1;
        sb[sg] = 0;
        const char *rp = strrchr(sb, ')');                 /* comm can contain spaces; state follows ") " */
        if (!rp || !rp[1] || !rp[2]) return -1;
        if (rp[2] == 'Z' || rp[2] == 'X') return -1;        /* zombie/dead is not a running player */
    }
    /* PIN the generation: once a verdict has been accepted, a DIFFERENT player may not inherit it.
     * (A replacement writes its own record, or none at all if the firmware watchdog respawned stock
     * directly - either way this rejects it and the gate timer revokes.) */
    {
        static long pinned = 0;
        if (pinned == 0) pinned = pid;
        else if (pinned != pid) return -1;
    }
    return (guard == 1 && local == 1) ? 1 : 0;
}
/* Bounded, best-effort APPEND to the boot log. Usable before stderr is redirected (the launcher runs
 * long before that) and it never truncates, so a launcher note survives the UI opening the same file. */
static void boot_note(const char *msg) {
    int fd = open(BOOT_LOG_PATH, O_WRONLY|O_CREAT|O_APPEND|O_CLOEXEC, 0644);
    if (fd < 0) return;
    (void)write(fd, msg, strlen(msg));
    (void)write(fd, "\n", 1);
    close(fd);
}
/* Local ownership confirmed? Deliberately SEPARATE from the guard check: the two failures are
 * independent, mean different things, and are reported independently (a single boolean lost that). */
static int player_local_mode_confirmed(void) {
    /* Check actual host ownership; a saved database mode is not a detach acknowledgement. */
    if (sd_exported_to_host()) return 0;
    if (player_config_absent_without_card()) return 1;
    /* Fresh, bounded reset and read-back in the launcher itself. An old marker from
     * another UI instance cannot authorize this launch, and elapsed time is not success. */
    char *a[] = { "sh", "-c",
        "[ -f /usr/data/fiio/db/sysconfig.db ] && "
        "sqlite3 -cmd '.timeout 3000' /usr/data/fiio/db/sysconfig.db 'UPDATE SYSCONFIG SET WORK_MODE=0 WHERE ID=1 AND WORK_MODE IS NOT 0' && "
        "[ \"$(sqlite3 -cmd '.timeout 3000' /usr/data/fiio/db/sysconfig.db 'SELECT WORK_MODE FROM SYSCONFIG WHERE ID=1')\" = \"0\" ]", NULL };
    if (run_bounded(a, 8000) != 0) return 0;
    return !sd_exported_to_host();
}
/* Normalise signal state before any exec. Three separate problems, all of which outlive the exec:
 *  - a pending alarm is INHERITED, so our watchdog could fire inside the program we hand off to;
 *  - alarm(0) does not discard a signal that has already been generated, so we set SIG_IGN and unblock,
 *    which discards it, before restoring the default;
 *  - SIG_IGN itself is inherited across exec, so the disposition must end at SIG_DFL, and the blocked
 *    mask must be cleared (a handler runs with its own signal blocked, so exec'ing from inside one
 *    would otherwise hand the stock binary a blocked SIGALRM).
 * Every call here is async-signal-safe, so this is valid from a handler as well as the normal path. */
static void handoff_signal_reset(void) {
    alarm(0);
    signal(SIGALRM, SIG_IGN);
    sigset_t s;
    sigemptyset(&s);
    sigaddset(&s, SIGALRM);
    sigprocmask(SIG_UNBLOCK, &s, NULL);   /* discards an already-generated SIGALRM */
    signal(SIGALRM, SIG_DFL);             /* SIG_IGN would survive the exec */
}
/* The one place that hands off to the stock player. Kills any preparation child first: a shell or
 * sqlite left running would otherwise keep mutating state after stock has started. */
static void exec_stock_player(void) {
    if (g_bounded_pgid > 0) kill(-(pid_t)g_bounded_pgid, SIGKILL);
    if (g_bounded_pid > 0) kill((pid_t)g_bounded_pid, SIGKILL);   /* the child itself, grouped or not */
    handoff_signal_reset();
    char *pa[2];
    pa[0] = (char *)"mq_player";
    pa[1] = NULL;
    execv("/usr/bin/mq_player", pa);
    _exit(127);                            /* exec failed: let the watchdog respawn stock */
}
/* Deadline handler. Deliberately does NO I/O: a write to the boot log or to stderr can itself block on
 * the very storage that wedged preparation, which would defeat the whole point of having a deadline. */
static void launch_deadline_exec(int sig) {
    (void)sig;
    exec_stock_player();
}
/* Hard rule: this must never prevent the stock player from running.
 * diskOS may switch off its own features; it may not take away the user's player or their route back
 * to stock firmware. The earlier version ended in for(;;)pause() while keeping the name mq_player, so
 * the watchdog saw a live player and never respawned stock - a transient database lock could therefore
 * deny the device a player until it was reflashed, and it also broke the "Default UI = Stock" and
 * hold-Vol-Up recovery paths, which only redirect the UI and still route the PLAYER through us.
 *
 * Now: bounded attempts under an overall deadline, publish the outcome for the UI, always fall through
 * to the stock exec. An unprotected launch is not claimed to be safe - it is unprotected recovery, and
 * the UI says so - but it is strictly the user's device to run. */
static void player_launch_prepare(void) {
    launch_status_invalidate();            /* no earlier player's verdict may stand in for this one */
    {
        struct sigaction sa;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = launch_deadline_exec;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = 0;                     /* no SA_RESTART: blocking syscalls return EINTR */
        sigaction(SIGALRM, &sa, NULL);
        alarm(LAUNCH_DEADLINE_S);
    }

    int guard = 0, local = 0;
    for (int attempt = 0; attempt < 2; attempt++) {
        if (attempt) usleep(250000);        /* one retry for a transient db lock / startup overlap */
        if (!guard) guard = rmguard_ensure();
        if (!local) local = player_local_mode_confirmed();
        if (guard && local) break;
    }
    /* The diagnostics stay INSIDE the deadline. They touch NAND, so a stalled write here would
     * otherwise recreate exactly the failure this deadline exists to prevent: a live launcher that
     * never reaches the stock player. If the alarm fires during them, the handler execs stock and the
     * missing note is the acceptable loss. alarm(0) happens in exec_stock_player(), not here. */
    launch_status_publish(guard, local);
    if (!guard)      boot_note("launcher: SD guard unavailable - stock player launched UNPROTECTED; diskOS SD features held");
    else if (!local) boot_note("launcher: local ownership unconfirmed - stock player launched; diskOS SD features held");
}

/* Start the SD-backed features (first-run scan, cover prewarm) only once the player launcher has
 * confirmed both the delete guard and local ownership. We run before the player, so our own checks
 * passing is not sufficient evidence that the launch was protected. A failure verdict, or no verdict
 * inside the window, holds diskOS's SD features for the boot; it never affects the player. */
static void sd_degraded_notice_cb(lv_timer_t *t) {
    (void)t;
    if (g_sd_hold) ui_toast("SD protection unavailable - library and artwork are off");
}
static void sd_features_gate_cb(lv_timer_t *t) {
    static int waited = 0, started = 0;
    int v = launch_status_get();
    if (v < 0 && !started) {
        if (++waited < 60) return;                    /* ~30s for a launcher that starts 2s after us */
        v = 0;                                       /* no NAND diagnostic on the UI thread (see below) */
    }
    if (v == 1) {
        if (!started) {
            started = 1;
            atomic_store(&g_launch_verdict, 1);      /* this OPENS admission: storage_tick resumes leases
                                                      * and runs the first-run scan through its own gate */
            if (!ON_DISCFW) coldplug_start();        /* auto-mount the already-inserted card */
            ui_art_retry();                          /* a cover asked for before this point failed: ask again */
            ui_start_art_prewarm();
            albumwall_prewarm_seed();
            lv_timer_set_period(t, 5000);            /* keep re-validating, just less often */
        }
        return;
    }
    /* Negative, OR the player that earned the verdict is gone. The firmware watchdog can respawn the
     * stock player directly, which never runs our launcher and so inherits no verdict - we cannot prove
     * what that replacement did, so this is a ONE-WAY revocation for the rest of the boot. Revoking means
     * closing admission AND stopping work already in flight, not just setting a flag. */
    atomic_store(&g_launch_verdict, 0);
    g_sd_hold = 1;
    atomic_store(&g_sd_writable, 0);
    sd_io_hold();                                    /* no new leases */
    /* Closing admission does not stop work already running: a scan holds one lease for its whole walk,
     * and prewarm/fallback decoders are deliberately non-cancellable. Both have to be stopped explicitly
     * or they keep reading the card after we have declared it unsafe. */
    scanner_abort();
    sonic_stop();
    art_kill_all();
    g_sd_phase = SD_UNKNOWN;
    g_play_pending = 0;                              /* the pending-playback repair would re-drive the player */
    /* No NAND diagnostic here: this runs on the UI thread with no deadline, and the earlier version forked
     * an unsupervised child for it that kept the UI's identity. The on-screen notice is the report. */
    ui_toast("SD protection unavailable - library and artwork are off");
    lv_timer_create(sd_degraded_notice_cb, 300000, NULL);   /* recurring, not a single toast */
    lv_timer_del(t);
}

/* ---- boot select record (tests slice between these markers - keep them) ----
 * S96diskos_select writes exactly "diskos\n" or "stock\n". Returns 1 only for a regular, non-symlink file
 * holding exactly those 7 bytes "diskos\n" - the same rule as payload/diskos-selected, the shell reader
 * used by S97 and the boot hook, so the three consumers cannot disagree about one record. (The shell side
 * needs the exact-size rule because BusyBox ash `read` drops NUL bytes.) Missing, unreadable, FIFO/device,
 * wrong size, NUL-containing or any other content is 0 = stock. Non-blocking open so a FIFO planted at the
 * path cannot stall us. */
static int boot_select_is_diskos(const char *path) {
    char rec[8] = {0};
    ssize_t n = -1;
    int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size == 7)
        n = read(fd, rec, sizeof rec);
    close(fd);
    return n == 7 && memcmp(rec, "diskos\n", 7) == 0;
}

/* Enforce the record. Anything but a positive diskOS record hands this process to the stock UI, and that
 * is TERMINAL: if the stock exec fails we exit rather than run diskOS against the boot's decision.
 * fiio_init's watchdog then sees no mq_ui and respawns the stock UI by its bare name. */
static void boot_select_enforce(const char *path) {
    if (boot_select_is_diskos(path)) return;
    handoff_signal_reset();                  /* exec keeps a pending timer AND a blocked mask -
                                              * neither may cross into the stock UI */
    char *sa[2];
    sa[0] = "mq_ui";
    sa[1] = NULL;
    execv("/usr/bin/mq_ui", sa);
    _exit(127);                              /* never fall through into diskOS */
}
/* ---- end boot select record ---- */

/* Apply a theme change: re-launch the UI (same PID, same argv[0]="mq_ui", so the boot watchdog never sees a gap), at
 * `screen` (a deep-link name). The player is a separate process and keeps playing. Refused while a library scan is
 * running (its transaction must finish or roll back first). If the exec fails nothing is lost: every fd was only
 * marked close-on-exec, so this process keeps running and the change applies at the next start. */
int ui_theme_reload(const char *screen) {
    if (discshelf_downloading()) {                           /* the restart would cut it off */
        ui_toast("Disc Shelf is downloading - try again when it finishes");
        return -1;
    }
    if (!scanner_yield()) {
        ui_toast("Library scan running - try again when it finishes");
        return -1;
    }
    art_kill_all();
    if (g_bounded_pgid > 0) kill(-(pid_t)g_bounded_pgid, SIGKILL);
    if (g_bounded_pid > 0) kill((pid_t)g_bounded_pid, SIGKILL);
    for (int fd = 3; fd < 1024; fd++) {
        int fl = fcntl(fd, F_GETFD);
        if (fl >= 0) fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
    }
    fflush(stderr);
    handoff_signal_reset();
    setenv("DISKOS_THEME_RELOAD", "1", 1);
    char *ua[3];
    ua[0] = ON_DISCFW ? "discui" : "mq_ui";              /* the name discfw's updater looks for */
    ua[1] = (char *)(screen ? screen : "home");
    ua[2] = NULL;
    /* Re-exec the image that is RUNNING (the launcher's verified private copy, or whichever build fell back), never the
     * mutable /usr/data/mq_ui pathname: that could swap a running fallback for the unverified/trial file. /proc/self/exe
     * still works when the running file was unlinked. The boot markers (/tmp/.diskos_run, .diskos_launched) describe this
     * same build, so they are neither rewritten nor re-checked here. A failed exec keeps us running (no path fallback). */
    execv("/proc/self/exe", ua);
    unsetenv("DISKOS_THEME_RELOAD");
    alarm(0);
    ui_toast("Couldn't apply the theme now - it applies next start");
    return -1;
}
/* Publish completed artwork only on track/decode events, never on position ticks. */
void ui_publish_art_surfaces(const track_state_t *st, int playing) {
    home_set_art_src(ui_current_thumb_src());
    home_set_backdrop(ui_current_backdrop_img());
    if (th_null()) null_art_changed();
    if (th_disco_family()) disco_art_changed();   /* Disco's sharp cover + tinted backdrops */
    quicksettings_set_art(ui_current_cover_dsc(), ui_current_backdrop_img());
    quicksettings_set_now_playing(st->have_track ? st->title : NULL, st->have_track ? st->artist : NULL, playing);
    saver_set_track(st->have_track ? st->title : NULL, st->have_track ? st->artist : NULL);
    npmenu_set(st->have_track ? st : NULL, playing, ui_current_thumb_src());
}
/* A screen built after startup (screenmgr.c) starts with the state it missed. */
void ui_screen_built(int which) {
    track_state_t st;
    ipc_get_state(&st);
    const char *title = st.have_track ? st.title : NULL, *artist = st.have_track ? st.artist : NULL;
    if (which == SCR_QUICK) {
        quicksettings_set_art(ui_current_cover_dsc(), ui_current_backdrop_img());
        quicksettings_set_now_playing(title, artist, g_playing);
        quicksettings_set_battery(g_batt_pct, g_batt_chg);
        quicksettings_refresh(g_playing);
    }
    else if (which == SCR_SAVER) {
        ui_clock_refresh();
        saver_set_track(title, artist);
        saver_set_accent(ui_current_accent());
        weather_republish();
    }
    else if (which == SCR_NPMENU) npmenu_set(st.have_track ? &st : NULL, g_playing, ui_current_thumb_src());
    else if (which == SCR_SONGINFO && st.have_track) songinfo_set(&st);
    if (th_null() && (which == SCR_QUICK || which == SCR_SAVER)) null_art_changed();
}
/* Art poll cadence: 30 ms while a decode runs, 120 ms while a song's cover is settling, once a second otherwise
 * (only an online-art download, which takes seconds anyway, can land then). ui_art_wake() is called the moment a
 * cover starts settling, so a track change is picked up as quickly as before. */
static uint32_t g_art_period = 120;
static void art_period(uint32_t period, int reset) {
    if (!g_t_art || g_art_period == period) return;
    g_art_period = period;
    lv_timer_set_period(g_t_art, period);
    if (reset) lv_timer_reset(g_t_art);
}
void ui_art_set_pending(int pending) {
    if (pending) art_period(30, 1);
    else art_period(ui_art_settling() ? 120 : 1000, 0);
}
void ui_art_wake(void) {
    if (g_art_period > 120) art_period(120, 0);
}

/* feedback for the back swipe. A dark bubble with a back chevron slides in from the left edge under the finger,
 * following it; once the swipe has gone far enough to count it fills with the accent. Hidden on release. */
static lv_obj_t *g_bh, *g_bh_lbl;
static int g_hint_late;                                      /* the swipe has taken too long to count (700 ms) */
static void back_hint_at(int y, int dx, int mirrored, int late) {
    int thresh = g_swipe_thresh;
    if (dx <= 6) {
        if (g_bh) lv_obj_add_flag(g_bh, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!g_bh) {
        g_bh = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(g_bh);
        lv_obj_set_size(g_bh, 64, 64);
        lv_obj_set_style_radius(g_bh, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(g_bh, 200, 0);
        lv_obj_clear_flag(g_bh, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        g_bh_lbl = lv_label_create(g_bh);
        lv_label_set_text(g_bh_lbl, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_font(g_bh_lbl, TF(UI_20), 0);
        lv_obj_align(g_bh_lbl, mirrored ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, mirrored ? 12 : -12, 0);
    }
    lv_obj_align(g_bh_lbl, mirrored ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID, mirrored ? 12 : -12, 0);
    int armed = dx >= thresh && !late;
    int reach = dx > thresh * 3 / 2 ? thresh * 3 / 2 : dx;              /* slides in with the finger, then stops */
    if (y < 70) y = 70;
    if (y > 290) y = 290;
    int bx = -64 + 8 + reach * 40 / (thresh * 3 / 2);
    lv_obj_set_pos(g_bh, (mirrored ? 360-bx-64 : bx), y - 32);                     /* Disco Left: in from the right edge */
    {   /* always frontmost while showing: overlays on the same layer (the track popup) can rise above it */
        lv_obj_t *par = lv_obj_get_parent(g_bh);
        if (par && lv_obj_get_index(g_bh) != (int32_t)lv_obj_get_child_count(par) - 1) lv_obj_move_foreground(g_bh);
    }
    static int was = -1;                                     /* restyle only when it arms / disarms, not per touch sample */
    if (lv_obj_has_flag(g_bh, LV_OBJ_FLAG_HIDDEN)) {
        was = -1;
        lv_obj_remove_flag(g_bh, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_bh);
    }
    if (armed != was) {
        was = armed;
        lv_obj_set_style_bg_color(g_bh, armed ? ui_current_accent() : TC(SCRIM), 0);
        lv_obj_set_style_text_color(g_bh_lbl, armed ? theme_on_color(ui_current_accent()) : TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_transform_scale(g_bh, armed ? 272 : 256, 0);
    }
}
void ui_back_hint(int y, int dx) {
    back_hint_at(y, dx, disco_mirror(), g_hint_late);
}
void ui_back_hint_left(int y, int dx) {
    back_hint_at(y, dx, 0, 0);
}
/* Shortcuts uses the Back feedback from the opposite edge, with its own glyph. */
static lv_obj_t *g_sh, *g_sh_lbl;
void ui_shortcuts_hint(int y, int dx) {
    int thresh = g_swipe_thresh;
    if (dx <= 6) {
        if (g_sh) lv_obj_add_flag(g_sh, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!g_sh) {
        g_sh = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(g_sh);
        lv_obj_set_size(g_sh, 64, 64);
        lv_obj_set_style_radius(g_sh, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(g_sh, 200, 0);
        lv_obj_clear_flag(g_sh, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        g_sh_lbl = lv_label_create(g_sh);
        lv_label_set_text(g_sh_lbl, LV_SYMBOL_BARS);
        lv_obj_set_style_text_font(g_sh_lbl, TF(UI_20), 0);
        lv_obj_align(g_sh_lbl, disco_mirror() ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, disco_mirror() ? -12 : 12, 0);
    }
    int armed = dx >= thresh && !g_hint_late;
    int reach = dx > thresh * 3 / 2 ? thresh * 3 / 2 : dx;              /* slides in with the finger, then stops */
    if (y < 70) y = 70;
    if (y > 290) y = 290;
    int bx = -64 + 8 + reach * 40 / (thresh * 3 / 2);
    lv_obj_set_pos(g_sh, disco_mx(360 - bx - 64, 64), y - 32);                     /* Disco Left: in from the right edge */
    static int was = -1;                                     /* restyle only when it arms / disarms, not per touch sample */
    if (lv_obj_has_flag(g_sh, LV_OBJ_FLAG_HIDDEN)) {
        was = -1;
        lv_obj_remove_flag(g_sh, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_sh);
    }
    if (armed != was) {
        was = armed;
        lv_obj_set_style_bg_color(g_sh, armed ? ui_current_accent() : TC(SCRIM), 0);
        lv_obj_set_style_text_color(g_sh_lbl, armed ? theme_on_color(ui_current_accent()) : TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_transform_scale(g_sh, armed ? 272 : 256, 0);
    }
}
/* the same feedback for the swipe up from the bottom edge (Home): a bubble with a home glyph rises with the finger
 * and fills with the accent once the swipe counts (twice the normal travel, as the gesture needs). */
static lv_obj_t *g_hh, *g_hh_lbl;
void ui_home_hint(int x, int dy) {
    int thresh = g_swipe_thresh * 2;
    if (dy <= 6) {
        if (g_hh) lv_obj_add_flag(g_hh, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    if (!g_hh) {
        g_hh = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(g_hh);
        lv_obj_set_size(g_hh, 64, 64);
        lv_obj_set_style_radius(g_hh, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_opa(g_hh, 200, 0);
        lv_obj_clear_flag(g_hh, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        g_hh_lbl = lv_label_create(g_hh);
        lv_label_set_text(g_hh_lbl, LV_SYMBOL_HOME);
        lv_obj_set_style_text_font(g_hh_lbl, TF(UI_20), 0);
        lv_obj_align(g_hh_lbl, LV_ALIGN_TOP_MID, 0, 12);
    }
    int armed = dy >= thresh && !g_hint_late;
    int reach = dy > thresh * 3 / 2 ? thresh * 3 / 2 : dy;
    if (x < 110) x = 110;
    if (x > 250) x = 250;
    lv_obj_set_pos(g_hh, x - 32, 360 - 8 - reach * 40 / (thresh * 3 / 2));
    static int was = -1;                                     /* restyle only when it arms / disarms, not per touch sample */
    if (lv_obj_has_flag(g_hh, LV_OBJ_FLAG_HIDDEN)) {
        was = -1;
        lv_obj_remove_flag(g_hh, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(g_hh);
    }
    if (armed != was) {
        was = armed;
        lv_obj_set_style_bg_color(g_hh, armed ? ui_current_accent() : TC(SCRIM), 0);
        lv_obj_set_style_text_color(g_hh_lbl, armed ? theme_on_color(ui_current_accent()) : TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_transform_scale(g_hh, armed ? 272 : 256, 0);
    }
}
/* Shared predicate for the raw bottom-edge Home gesture and native regression checks. */
int ui_zune_home_swipe(int from, int sx, int sy, int x, int y, uint32_t dt) {
    return th_zune() && from != SCR_SAVER && sy > 320 && sy-y >= g_swipe_thresh*2 && sy-y > 2*abs(x-sx) && dt < 700;
}
/* One rest of the main loop (screen on, no finger down). LVGL's touch-read timer is paused for the rest, so the
 * next due timer decides how long to sleep; a second lv_timer_handler() pass draws anything the loop body changed
 * and returns that time. The raw touch fd and the wake pipe cut the sleep short. Capped at 200 ms, so
 * every per-loop check still runs at least five times a second. */
#define LOOP_REST_MAX_MS 200
/* Screen off: nothing is drawn, so one look a second is enough (it must stay under crashlog.c's FREEZE_MS). A touch or
 * the wake pipe (buttons, the player, workers) ends the rest at once. The 200 ms rhythm stays for a while after a button
 * or the screen going dark, where the backlight and the player follow a moment later, and while something is under way. */
#define DARK_REST_MS 1000
#define DARK_BRISK_MS 5000
static uint32_t g_dark_brisk_at;     /* lv_tick of the last reason to keep the 200 ms rhythm */
static void wake_pipe_drain(void) {
    char buf[64];
    if (g_wake_pipe[0] < 0) return;
    while (read(g_wake_pipe[0], buf, sizeof buf) > 0) {
    }
}
static void dark_rest(void) {
    int brisk = lv_tick_elaps(g_dark_brisk_at) < DARK_BRISK_MS || !ON_DISCFW || g_play_pending || g_hold_since || g_rg_until ||
                g_dp.active || g_sd_phase != SD_LOCAL || !sd_io_allowed() || ipc_tx_waiting() || modes_output_busy() ||
                discshelf_busy() || ma_controls();
    struct pollfd pf[2] = { { .fd = g_touch_raw, .events = POLLIN }, { .fd = g_wake_pipe[0], .events = POLLIN } };
    (void)poll(pf, 2, brisk ? LOOP_REST_MAX_MS : DARK_REST_MS);   /* a descriptor of -1 is skipped */
    wake_pipe_drain();
}
static void loop_rest(void) {
    lv_timer_t *rt = lv_indev_get_read_timer(g_touch);
    if (rt) lv_timer_pause(rt);
    uint32_t wait = lv_timer_handler();
    if (wait > LOOP_REST_MAX_MS) wait = LOOP_REST_MAX_MS;
    if (wait > 0) {
        struct pollfd pf[2];
        nfds_t n = 0;
        pf[n].fd = g_touch_raw;
        pf[n].events = POLLIN;
        pf[n].revents = 0;
        n++;
        if (g_wake_pipe[0] >= 0) {
            pf[n].fd = g_wake_pipe[0];
            pf[n].events = POLLIN;
            pf[n].revents = 0;
            n++;
        }
        (void)poll(pf, n, (int)wait);
    }
    wake_pipe_drain();
    if (rt) lv_timer_resume(rt);   /* overdue now, so the next pass reads the panel straight away */
}

/* fiio_init starts us with stdin/stdout closed. Fill 0..2 with /dev/null first, so no descriptor opened later
 * can land there and be overwritten when a helper child dup2()s its stdio (that broke every SD-card update). */
static void stdio_fill_standard_fds(void) {
    for (int fd = 0; fd < 3; fd++) if (fcntl(fd, F_GETFD) < 0) {
        int n = open("/dev/null", O_RDWR);
        if (n > 2) close(n);
    }
}

/* Arm the boot watchdog: SIGALRM after `secs` runs boot_alarm_handler, which _exit()s so fiio_init respawns us. */
static void boot_watchdog_arm(unsigned secs) {
    struct sigaction al;
    memset(&al, 0, sizeof al);
    al.sa_handler = boot_alarm_handler;
    sigemptyset(&al.sa_mask);
    al.sa_flags = 0;
    sigaction(SIGALRM, &al, NULL);
    alarm(secs);
}

/* argv[0] dispatch for the read-only fiio_init watchdog.
 * busybox `pgrep -x NAME` matches the FULL cmdline (argv[0]), not comm, and
 * the watchdog greps bare "mq_ui"/"mq_player". fiio_init launches the override
 * with FULL paths (/usr/data/mq_ui, /usr/data/mq_player) -> pgrep -x never
 * matches -> it kills us and respawns stock. So normalise argv[0] to the bare
 * name the watchdog expects:
 *   - invoked as .../mq_player (the player symlink -> this binary): exec the
 *     real stock player with argv[0]="mq_player".
 *   - invoked as anything other than exactly "mq_ui": re-exec self with
 *     argv[0]="mq_ui" so `pgrep -x mq_ui` matches. */
static void argv0_normalize(int argc, char **argv) {
    const char *a0 = (argv[0] && argv[0][0]) ? argv[0] : "mq_ui";
    const char *slash = strrchr(a0, '/');
    const char *base = slash ? slash+1 : a0;
    if (strcmp(base, "mq_player") == 0) {
        if (strcmp(a0, "mq_player") != 0) {
            /* argv strings are writable. Normalize before any safe hold,
             * without re-opening a NAND pathname that could disappear. */
            size_t old_len = strlen(argv[0]);
            memmove(argv[0], "mq_player", sizeof "mq_player");
            memset(argv[0] + sizeof "mq_player", 0, old_len + 1 - sizeof "mq_player");
        }
        player_launch_prepare();   /* verified guard + fresh local-mode confirmation */
        exec_stock_player();       /* single handoff: child cleanup + signal normalisation + exec */
    }
    if (strcmp(a0, "mq_ui") != 0) {
        char *ua[3];
        ua[0] = "mq_ui";
        ua[1] = (argc > 1 ? argv[1] : NULL);
        ua[2] = NULL;
        handoff_signal_reset();         /* the pending 45s timer must not cross into the new image */
        execv("/proc/self/exe", ua);    /* the running image (same bytes), not a mutable path; fall through and run if exec fails */
        alarm(45);                      /* exec failed: we keep running, so re-arm */
    }
}

/* Boot-default UI + Vol-Up override: CONSUME the boot's one decision, never re-sample it.
 * S96diskos_select read /usr/data/boot_default_stock and the Vol-Up pin once, before any diskOS code
 * ran, and wrote exactly "diskos" or "stock" to /tmp/.diskos_boot_select (tmpfs: this boot only).
 * We used to sample the pin again here, which could disagree with S96: default Stock + Vol-Up held
 * selected diskOS at S96, the user let go while S97 ran, and we switched back to Stock.
 * FAILURE POLICY matches S96/S97/the boot hook: only a positive "diskos" record runs diskOS; missing,
 * unreadable, non-regular or malformed means stock. The read is non-blocking and tmpfs-only, and the
 * 45s boot watchdog above is already armed if anything here stalls. */
static void boot_select_consume(void) {
    /* Diagnostic, gated behind /usr/data/volup_dbg so a release image logs nothing by default. */
    FILE *bl = (access("/usr/data/volup_dbg", F_OK) == 0) ? fopen("/usr/data/volup_boot.log", "a") : NULL;
    if (bl) {
        fprintf(bl, "boot select record run_diskos=%d\n", boot_select_is_diskos("/tmp/.diskos_boot_select"));
        fclose(bl);
    }
    boot_select_enforce("/tmp/.diskos_boot_select");
}

/* stdout and stderr go to the boot log. Preserve recent evidence across boots; keep open append descriptors valid. */
static void boot_log_open(void) {
    diskos_log_rotate("/usr/data/diskos_boot.log", 256*1024);
    freopen("/usr/data/diskos_boot.log", "a", stderr);
    dup2(fileno(stderr), fileno(stdout));
    setvbuf(stdout, NULL, _IOLBF, 0);
    setvbuf(stderr, NULL, _IOLBF, 0);
}

/* crash_log reports fatal signals on its own stack (so a stack overflow can still report).
 * MIPS: a division by zero traps (SIGTRAP/SIGFPE). */
static void crash_handlers_install(void) {
    static char altstk[32768];   /* run the handler on its own stack so a stack-overflow crash can still report */
    stack_t ss;
    ss.ss_sp = altstk;
    ss.ss_size = sizeof altstk;
    ss.ss_flags = 0;
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = crash_log;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGTRAP, &sa, NULL);
}

/* seed rand() (the shuffle start position) from /dev/urandom, else the clock */
static void rng_seed(void) {
    unsigned seed = 0;
    FILE *r = fopen("/dev/urandom", "rb");
    if (r) {
        if (fread(&seed, 1, sizeof seed, r) != sizeof seed) seed = (unsigned)time(NULL);
        fclose(r);
    } else seed = (unsigned)time(NULL);
    srand(seed);
}

/* /dev/fb0 may not be ready the instant fiio_init launches us at boot: retry for 5 s. 1 = open. */
static int framebuffer_open(void) {
    for (int i = 0; i < 20; i++) {
        if (fbpan_create("/dev/fb0")) return 1;
        fprintf(stderr, "fbpan try %d failed, retry\n", i);
        fflush(stderr);
        usleep(250000);
    }
    return 0;
}

/* Touch is default-ON: the whole UI is dead without it, and a fresh install carries no
 * /usr/data/touch_on marker, so opt-in gating meant a stock image booted untouchable.
 * /usr/data/touch_off is the recovery override (e.g. a wedged panel). */
static void touch_init(void) {
    if (access("/usr/data/touch_off", 0) != 0) {
        g_touch = lv_evdev_create(LV_INDEV_TYPE_POINTER, discfw_touch_dev());
        /* 2nd RAW fd on the same evdev (evdev fans events out to every open fd) - drained each loop
         * purely to detect any touch for the screen-off wake, immune to LVGL's tap-coalescing. */
        g_touch_raw = open(discfw_touch_dev(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (g_touch) {
            /* panel mounted 180deg, fb does reverse-copy -> invert both axes (or the stored Screen rotation's inverse) */
            fbpan_bind_touch(g_touch);
            /* Match Disc Shelf's LVGL drag threshold on every scrollable screen.
             * Keep the existing momentum/throw defaults and gesture routing. */
            lv_indev_set_scroll_limit(g_touch, 10);
            g_dbg = (access("/usr/data/touch_dbg", 0) == 0);
            if (g_dbg) dbgdot_init();
            fprintf(stderr, "touch ENABLED indev=%p dbg=%d thresh=%d\n", (void *)g_touch, g_dbg, g_swipe_thresh);
        } else fprintf(stderr, "touch create FAILED\n");
    } else fprintf(stderr, "touch OFF (/usr/data/touch_off present)\n");
    fflush(stderr);
}

/* the first screen: argv[1] names one (a deep link); no argument = Home (the boot supervisor passes none) */
static int start_screen(int argc, char **argv) {
    int start = SCR_HOME;
    if (argc > 1) {
        if (!strcmp(argv[1], "home"))    start = SCR_HOME;
        else if (!strcmp(argv[1], "library")) start = SCR_LIBRARY;
        else if (!strcmp(argv[1], "nowplaying")) start = SCR_NOWPLAYING;
        else if (!strcmp(argv[1], "settings")) start = SCR_SETTINGS;
        else if (!strcmp(argv[1], "workmode")) start = SCR_WORKMODE;
        else if (!strcmp(argv[1], "search")) start = SCR_SEARCH;
        else if (!strcmp(argv[1], "quick")) start = SCR_QUICK;
        else if (!strcmp(argv[1], "songinfo")) start = SCR_SONGINFO;
        else if (!strcmp(argv[1], "tune")) start = SCR_TUNE;
        else if (!strcmp(argv[1], "ctx")) start = SCR_NPMENU;
        else if (!strcmp(argv[1], "eq")) start = SCR_EQ;
        else if (!strcmp(argv[1], "apps")) start = SCR_APPS;
        else if (!strcmp(argv[1], "weather")) start = SCR_WEATHER;
        else if (!strcmp(argv[1], "lyrics")) start = SCR_LYRICS;
        else if (!strcmp(argv[1], "saver")) start = SCR_SAVER;
        else if (!strcmp(argv[1], "hub")) start = SCR_NPHUB;
        else if (!strcmp(argv[1], "upnext")) start = SCR_UPNEXT;
        else if (!strcmp(argv[1], "datetime")) start = SCR_DATETIME;
        else if (!strcmp(argv[1], "battery")) start = SCR_USAGE;
        else if (!strcmp(argv[1], "roulette")) start = SCR_ROULETTE;
    }
    return start;
}

/* What startup spends its time on: each step of 30 ms and more, with the processor time it took itself. Much more time
 * than processor time means it waited for the storage or for other programs that were starting. */
void boot_step(const char *name) {
    static long wall, cpu;
    struct timespec t, c, up;
    clock_gettime(CLOCK_MONOTONIC, &t);
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &c);
    clock_gettime(CLOCK_BOOTTIME, &up);
    long w = t.tv_sec * 1000 + t.tv_nsec / 1000000, k = c.tv_sec * 1000 + c.tv_nsec / 1000000;
    if (name && (w - wall >= 30 || !strcmp(name, "the name")))    /* always: from then on something shows */
        fprintf(stderr, "boot: %s %ld ms (own processor time %ld), up %ld.%02ld s\n", name, w - wall, k - cpu, (long)up.tv_sec, up.tv_nsec / 10000000);
    wall = w;
    cpu = k;
}
/* Reads our own program and the music database into memory on the other core, so that startup doesn't wait for the
 * flash page by page. */
static void *boot_warm(void *arg) {
    (void)arg;
    static const char *const f[] = { "/proc/self/exe", "/usr/data/fiio/db/song.db" };
    static char buf[128 * 1024];
    for (int i = 0; i < 2; i++) {
        int fd = open(f[i], O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        for (size_t left = 32u << 20; left > sizeof buf && read(fd, buf, sizeof buf) > 0; left -= sizeof buf) { }
        close(fd);
    }
    return NULL;
}
static void boot_warm_start(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, boot_warm, NULL) == 0) pthread_detach(t);
}

/* The first frame is painted: log it, then disarm the boot watchdog with SIGALRM masked, so a timer already
 * pending cannot fire after the disarm. */
static void boot_watchdog_disarm(void) {
    static const char okm[] = "=== diskos reached main loop (first frame painted; boot watchdog disarmed) ===\n";
    (void)write(2, okm, sizeof okm - 1);
    sigset_t as;
    sigemptyset(&as);
    sigaddset(&as, SIGALRM);
    sigprocmask(SIG_BLOCK, &as, NULL);
    alarm(0);
    signal(SIGALRM, SIG_IGN);
    sigprocmask(SIG_UNBLOCK, &as, NULL);
}
/* Boot: the stock player starts in Local mode (no USB gadget); if that cannot be confirmed, hold our SD activity. */
static void boot_workmode_reset(void) {
    if (ON_DISCFW) return;
    /* Default the persisted work-mode to 0 (Local) at boot. The stock player's startup jump
     * table (RE 2026-09-05) maps SYSCONFIG.WORK_MODE -> USB gadget: 4=mass-storage EXPORT of the
     * SD, 1=USB-DAC, 0/3/5=Local/no gadget. diskOS previously forced 4 believing it was
     * "LOCALPLAYER", which silently exported the card whenever a cable was attached at boot.
     * Runtime local AUDIO is asserted separately via 0666+0657 (localplayer_workmode_cb), so 0 here does
     * not affect playback. The player launcher independently resets this before stock exec; this
     * is the belt-and-suspenders for hand-deploys. USB-DAC/Storage stay opt-in per session. */
    {
        char *a[] = { "sh", "-c",
                    "[ -f /usr/data/fiio/db/sysconfig.db ] && sqlite3 -cmd '.timeout 3000' /usr/data/fiio/db/sysconfig.db 'UPDATE SYSCONFIG SET WORK_MODE=0 WHERE ID=1 AND WORK_MODE IS NOT 0'", NULL };
        run_bounded(a, 8000);   /* bounded: a locked/corrupt sysconfig.db can't wedge boot */
    }
    /* Confirm the row rather than trusting an UPDATE that may have matched no row.
     * Unconfirmed -> hold this UI's SD activity for the boot. The player launcher
     * performs its own fresh reset/read-back instead of trusting a shared marker. */
    {
        char *v[] = { "sh", "-c",
                    "[ -f /usr/data/fiio/db/sysconfig.db ] && [ \"$(sqlite3 -cmd '.timeout 3000' /usr/data/fiio/db/sysconfig.db 'SELECT WORK_MODE FROM SYSCONFIG WHERE ID=1')\" = \"0\" ]", NULL };
        if (run_bounded(v, 5000) != 0) {
            g_sd_hold = 1;
            fprintf(stderr, "WORK_MODE reset UNCONFIRMED -> diskOS SD activity held this boot\n");
            fflush(stderr);
        }
    }
}

/* The click callbacks and the periodic services: clock, status, Bluetooth, weather, lyrics, Last.fm, scanner,
 * books, playlists, SD features, album art and the player work mode. */
static void services_start(void) {
    ma_boot();   /* MA Sendspin comes back if it was on */
    home_set_settings_click_cb(go_settings);
    library_set_song_click_cb(on_song_play);   /* tap a song -> play it */
    search_set_song_click_cb(on_search_play);   /* search result -> play in all-songs scope (no stale drill ctx) */
    lv_timer_create(hwclock_save_tick, 300000, NULL); /* write system time back to the RTC every 5 min */
    lv_timer_create(clock_tick, 10000, NULL);   /* refresh wall clock every 10s */
    g_t_book = lv_timer_create(book_tick, 400, NULL);   /* drive the audiobook session: confirm load, resume, checkpoint */
    clock_tick(NULL);                           /* set immediately */
    g_t_status = lv_timer_create(status_poll_cb, 3000, NULL); /* battery/status hardware keep-alive: deliberately continues at screen-off */
    status_poll_cb(NULL);                        /* populate immediately */
    bt_boot_restore();                           /* re-enable BT + arm auto-route if it was on (persist like WiFi) */
    g_t_wx  = lv_timer_create(weather_poll, 1000, NULL);  /* apply weather + retry/refresh */
    if (simple_cfg_get_int("weather_on", 1)) weather_fetch_async();   /* first fetch - only with Weather on (Settings off = no network use) */
    g_t_lyr = lv_timer_create(lyrics_poll, 500, NULL);    /* apply finished lyrics fetch */
    lastfm_init();                                        /* load Last.fm config + offline queue */
    lv_timer_create(lastfm_tick, 1000, NULL);            /* watch play-state + drive scrobbles */
    lv_timer_create(sonic_poll, 1000, NULL);
    lv_timer_create(scanner_poll, 500, NULL);            /* apply a finished library rescan */
    /* move any .m4b left in SONG out to BOOKS (upgrade / no-rescan devices) so books never sit in the music queue. Not
     * here: with a large library the search alone holds up the start. Playing a list checks it first (queue_play). */
    lv_timer_create(migrate_books_retry_cb, 300, NULL);
    lv_timer_create(playlist_port_cb, 5000, NULL);       /* bring pre-1.2.0 / stock-migrated playlists into agreement (see playlist_port_cb) */
    lv_timer_create(sd_features_gate_cb, 500, NULL);     /* start SD-backed features only on a positive launcher verdict */
    g_t_art = lv_timer_create(ui_art_poll, 120, NULL);    /* apply finished album-art decode (worker thread) */
    lv_timer_create(localplayer_workmode_cb, 500, NULL);  /* V2.40: solicit a2, settle past the mode-control thread, then set LOCALPLAYER work-mode once */
}

/* Connect to the player and ask for its current state; both retry in the background at a cold boot. */
static void player_link_start(void) {
    /* Try to connect now; if the player's /ui queue isn't up yet (cold boot),
     * keep retrying in the background so the UI still comes up immediately. */
    if (pipe2(g_wake_pipe, O_NONBLOCK | O_CLOEXEC) != 0) {
        g_wake_pipe[0] = g_wake_pipe[1] = -1;
    }
    ipc_set_rx_notify(ui_loop_wake);   /* a player frame wakes a resting loop at once */
    if (ipc_start() != 0) {
        fprintf(stderr, "ipc not ready, retrying in background\n");
        fflush(stderr);
        lv_timer_create(ipc_connect_retry_cb, 1000, NULL);
    }
    /* Startup state-sync: ask the player to re-emit its a2 metadata for the LIVE
     * track so Now Playing is populated on launch (instead of "No Track").
     * 0202 (frame "02020008") is the decoded "request current state" command -
     * verified: player responds with an a202 full-metadata frame.
     * (MEMORY_PLAY was tried before and reverted: that row is the resume
     * BOOKMARK, not the live track, so it showed the wrong song/art/time.)
     * Sent once now (player already running in our launch) plus a one-shot retry
     * to cover the boot case where the player comes up slightly after the UI. */
    ipc_send_probe("02020008");   /* silent: pre-connect miss must not toast "Player didn't respond" */
    /* Retry a few times: at cold boot the player's /player queue appears a few
     * seconds after we start, so a single retry can miss it. */
    lv_timer_t *sync_t = lv_timer_create(state_sync_retry_cb, 2000, NULL);
    lv_timer_set_repeat_count(sync_t, 5);   /* 2,4,6,8,10s then auto-deletes */
    lv_timer_create(ipc_health_cb, 30000, NULL);   /* keep IPC warm + self-heal a player restart */
}
/* discfw writes the zone as a POSIX rule to /etc/TZ, which this static binary doesn't read by itself */
static void discfw_tz_load(void) {
    char tz[96] = "";
    FILE *f = fopen("/etc/TZ", "r");
    if (!f) return;
    if (fgets(tz, sizeof tz, f)) {
        tz[strcspn(tz, "\r\n")] = 0;
        if (tz[0]) setenv("TZ", tz, 1);
        tzset();
    }
    fclose(f);
}
/* An update is kept only if the new version proves it runs: discfw's updater waits for the first picture and then checks
 * that this file stays fresh (discfw/overlay/usr/libexec/discfw/ota). */
static void discfw_alive(void) {
    static uint32_t last;
    static int first = 1;
    if (!first && lv_tick_elaps(last) < 2000) return;
    last = lv_tick_get();
    char up[32] = "0";
    FILE *f = fopen("/proc/uptime", "r");
    if (f) {
        if (!fgets(up, sizeof up, f)) up[0] = 0;
        fclose(f);
    }
    up[strcspn(up, ". \n")] = 0;
    if ((f = fopen("/run/disco.alive.new", "w"))) {
        int ok = fprintf(f, "%s\n", up) > 0;
        if (fclose(f) == 0 && ok) rename("/run/disco.alive.new", "/run/disco.alive");
    }
    if (first && (f = fopen("/run/boot.log", "a"))) {
        struct timespec b;
        clock_gettime(CLOCK_BOOTTIME, &b);
        fprintf(f, "discui first-frame %ld.%02ld\n", (long)b.tv_sec, b.tv_nsec / 10000000);
        fclose(f);
    }
    first = 0;
}
/* What discsys has to say: its messages, its working mode, and that the Disc is going down. */
static void lowbat_show(int left);
static void discfw_tick(void) {
    static char shown[16] = "player";
    static int down;
    char toast[160];
    discfw_state_t d;
    discfw_get_state(&d);
    static unsigned button_seq;
    if (d.button_seq != button_seq) {                        /* a button, or discsys lit the screen: the backlight follows */
        button_seq = d.button_seq;
        g_dark_brisk_at = lv_tick_get();
    }
    discfw_alive();
    if (discfw_take_toast(toast, sizeof toast)) ui_toast(toast);
    settings_charge_tick();
    lowbat_show(d.shutting_down ? 0 : d.lowbat_s);
    ma_send_tick();
    for (int k; (k = discfw_take_key());)
        ui_transport_command(k == DISCFW_KEY_PLAY ? "0201000C0000" : k == DISCFW_KEY_NEXT ? "0201000C0001" : "0201000C0002");
#ifdef DISKOS_DISCFW
    static int installing;
    if (!installing && !strcmp(d.ota.st, "installing")) {    /* this start is the trial of a new version: say what is going on */
        installing = 1;
        system_discfw_update_show();
    }
#endif
    if (strcmp(shown, d.mode)) {
        snprintf(shown, sizeof shown, "%s", d.mode);
        g_source_mode = !strcmp(d.mode, "usbdac") ? 1 : !strcmp(d.mode, "btrx") ? 2 : !strcmp(d.mode, "storage") ? 3 :
                        !strcmp(d.mode, "airplay") ? 5 : !strcmp(d.mode, "rtp") ? 4 : 0;
        if (g_source_mode) screen_show(SCR_WORKMODE);        /* nothing else works in it: show where to go back */
    }
    if (d.shutting_down && !down) {
        down = 1;
        stats_flush();
        eqstore_flush();
        usage_save();
        ui_shutdown_screen();
    }
}
int main(int argc, char **argv) {
    {
        int f = ds_fetch_entry(argc, argv);
        if (f >= 0) return f;
    }
    stdio_fill_standard_fds();
    /* MA Sendspin: this same binary runs the Music Assistant player as a child (ma.c starts it as
     * "ma-sendspin --sendspin ...": a different argv[0], so fiio_init's `pgrep -x mq_ui` never mistakes it for the UI) */
    if (argc > 1 && !strcmp(argv[1], "--sendspin")) {
        return sendspin_main(argc - 1, argv + 1);
    }
    crashlog_install();          /* /usr/data/diskos_crash.log: a line per start, player restart and crash */
    if (argc > 1 && !strcmp(argv[1], "--boomshine")) {        /* the built-in game (Disco menu > Boomshine); log as the app did */
        int boomshine_main(int, char **);
        if (!freopen("/tmp/boomshine.log", "w", stdout)) { /* keep going without a log */
        }
        dup2(fileno(stdout), fileno(stderr));
        return boomshine_main(argc - 1, argv + 1);
    }
    /* Arm the boot watchdog before anything else - in particular before the argv dispatch and the
     * stock-UI selection below. Those read /usr/data and /dev/mem, so they can block; until now they
     * ran with no deadline at all, and a hang there took away the user's route to the stock firmware
     * with no recovery but a reflash. On timeout the handler _exit()s, fiio_init's `pgrep -x mq_ui`
     * misses us, and its watchdog relaunches the bare name - which resolves to the STOCK UI. So a wedge
     * here now ends up in stock rather than nowhere. Re-armed again below for the init phase proper. */
    boot_watchdog_arm(45);
    discfw_log_open();
    if (ON_DISCFW) boot_warm_start();
#ifdef DISKOS_DIAG_FBMARK
    /* DIAGNOSTIC: paint the framebuffer magenta the instant our main() runs, so a hung boot can be
     * told apart by eye: WHITE (rcS done) but no magenta => our binary never reached main(); magenta
     * but no real UI => we reached main() and died during init. Never ship. */
    system("/bin/sh /etc/diag_fb.sh magenta");
#endif
    if (ON_DISCFW) setenv("PATH", "/opt/diskos/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);   /* our wget comes before BusyBox's */
    if (!ON_DISCFW) {                         /* there inittab starts us, by any name, and there is no stock interface */
        argv0_normalize(argc, argv);
        boot_select_consume();
    }
    else {
        discfw_tz_load();
        discfw_databases();
#ifdef DISKOS_DISCFW
        eqcurve_init();
#endif
    }
    if (!ui_instance_acquire()) {
        static const char msg[] = "diskos: another test UI owns the display, or instance lock unavailable\n";
        (void)write(2, msg, sizeof msg-1);
        return 75;
    }
    boot_log_open();
    crash_handlers_install();
    /* Boot-hang backstop: if we don't reach the main loop + first paint within
     * BOOT_DEADLINE_S, SIGALRM _exit()s us so fiio_init respawns a fresh mq_ui
     * (an alive-but-hung mq_ui is invisible to its `pgrep -x` watchdog). The
     * ceiling is generous so a slow-but-progressing boot never trips it; it's
     * disarmed (alarm(0)) the instant the first frame is on screen. */
    #define BOOT_DEADLINE_S 45
    boot_watchdog_arm(BOOT_DEADLINE_S);
    fprintf(stderr, "=== diskOS Disco %s main start argc=%d ===\n", DISCO_VERSION, argc);
    fflush(stderr);
    /* WiFi bring-up + keep-alive is handled by wifi_supervise() in the main loop (which
     * also restarts the supplicant if it dies, so a known net returning in range auto-
     * joins). Intent is seeded from SYSCONFIG.WIFI_STATUS after cfg_load, below. */
    boot_workmode_reset();
    /* SD guard: establish it now (before the player is launched 2s after us) so the launcher finds it. If no
     * guard can exist on this system, hold our SD activity: nothing of ours may keep the card busy. */
    if (!rmguard_ensure()) {
        g_sd_hold = 1;
        fprintf(stderr, "SD guard could NOT be established -> diskOS SD activity held this boot\n");
        fflush(stderr);
    }
    /* Start the SSH server at boot (if installed) so a wedged USB serial can never
     * strand dev access again: dropbear listens once wlan0 gets an address. Harmless
     * if /usr/data/sshd isn't present; start-ssh.sh no-ops if already running. Not on discfw: it has its own SSH,
     * which Debug Mode turns on, so nothing may open another way in. */
    if (!ON_DISCFW) system("[ -x /usr/data/sshd/start-ssh.sh ] && /usr/data/sshd/start-ssh.sh >/dev/null 2>&1 &");
    (void)fw_os_ver();  /* populate fwcaps' static cache on this (main) thread before coldplug_start()
                         * creates the worker - pthread_create is a memory barrier, so the worker reads
                         * the already-initialised cache (no first-init data race between the threads). */
    storage_init();
    /* coldplug_start() runs from sd_features_gate_cb, after the launcher publishes its verdict */
    rng_seed();
    boot_step(NULL);
    lv_init();
    if (ON_DISCFW && !getenv("DISKOS_THEME_RELOAD")) fbpan_keep_picture();   /* its boot picture, until splash_early / splash_cover */
    if (!framebuffer_open()) {
        fprintf(stderr, "fbpan failed (gave up)\n");
        return 1;
    }
    cfg_load();
    discfw_mpd_net(cfg_get_int(DISCFW_CFG_MPD_NET, 0));    /* before the link to discsys starts */
    if (!ON_DISCFW) {
        char *a[] = { "hwclock", "-s", NULL };
        run_bounded(a, 6000);
    }                    /* load system clock from RTC (kept in local time) before Auto picks day / night */
    theme_init();   /* the palette for this run: before any screen is built */
    swipe_thresh_load();
    settings_apply_startup();   /* restore saved brightness */
    boot_step("settings");
    if (!getenv("DISKOS_THEME_RELOAD")) splash_early();   /* the slow part comes now: the name is up meanwhile */
    boot_step("the name");
    wifi_init_intent();         /* seed wifi_on intent from stock WIFI_STATUS (first run only) */
    fprintf(stderr, "step:screens_init\n");
    fflush(stderr);
    screens_init();
    boot_step("other screens");
    services_start();
    boot_step("services");
    /* Auto-scan and the cover/accent prewarm start from sd_features_gate_cb, once the launcher verdict is known
     * (the prewarm worker then gates itself on the "Album art caching" setting and the battery temperature). */
    player_link_start();

    touch_init();

    int start = start_screen(argc, argv);
    screen_show(start);
    onboarding_start();
    boot_step("player, touch, first screen");
    if (!getenv("DISKOS_THEME_RELOAD")) splash_cover();   /* the boot splash comes later: until then Home stays hidden */
    /* Force one full-screen repaint at startup. The framebuffer may still hold the stock
     * boot splash (switching stock->diskOS, or our own relaunch); the partial-render engine
     * only copies widget-dirty areas, so background regions would show stale splash pixels
     * until the next full transition. Invalidating the whole active screen marks the entire
     * 360x360 dirty -> fb_pan copies the full frame -> clean screen from the first frame. */
    lv_obj_invalidate(lv_screen_active());
    if (!splash_loading()) lv_refr_now(NULL);
    if (argc > 1 && !strcmp(argv[1], "wifi")) wifi_open();   /* deep-link: open Wi-Fi + scan */
    if (argc > 1 && !strcmp(argv[1], "bt"))   bt_open();     /* deep-link: open Bluetooth + scan */
    if (argc > 1 && !strcmp(argv[1], "lyrics")) lyrics_open(); /* deep-link: load + show lyrics */
    if (argc > 1 && !strcmp(argv[1], "stats"))  stats_open();  /* deep-link: Listening Stats */
    if (argc > 1 && !strcmp(argv[1], "songsphere")) sphere_ui_open();   /* deep-link: SongSphere */
    if (argc > 1 && !strcmp(argv[1], "smart")) library_open_smart();   /* deep-link: Smart Playlists */
    if (argc > 1 && !strcmp(argv[1], "smartset")) {        /* deep-link: their settings */
        settings_open_group("Smart Playlists");
        screen_show(SCR_SETLIST);
    }
    printf("diskOS up (screen %d)\n", start);
    fflush(stdout);

    track_state_t st;
    unsigned last = ~0u;
    lv_indev_state_t prev_ts = LV_INDEV_STATE_RELEASED;
    int sx = 0, sy = 0, lastx = 0, lasty = 0;
    uint32_t sms = 0;
    int s_press_scr = SCR_HOME;   /* swipe tracking + the screen the press began on */
    int cover_tap = 0;   /* press landed on the NP cover -> LVGL's cover click opens full-screen art (not a seek) */
    int shade_touch = 0; /* press began while the Shade was down: it owns the gesture, nothing beneath arms or hints */
    int fsart_touch = 0; /* press began while full-screen art was up -> LVGL's overlay click closes it; we only swallow */
    int dk_fired = 0;    /* Dunkel, Zune: this swipe already acted before the finger lifted; the release does nothing more */
    int seek_touch = 0;  /* press began on Disco Music's progress line / ring -> no swipe-left to Apps */
    int sleep_touch = 0; /* press began while the sleep popover was up -> swallow the whole gesture (no ring seek) */
    playstate_t g_ps = { -1, 0 };
    int last_playing = -1;   /* play/pause inference (playstate.c, host-tested) */
    char np_last_path[TRACK_PATH] = "";   /* last track whose art/backdrop was pushed - so a mere position tick doesn't re-invalidate the 360px backdrop */
    /* screensaver + screen-off timeouts come from the Settings cyclers (index ->
     * seconds via TMAP), re-read each loop so changes apply live. */
    static const int TMAP[5] = {0, 30, 60, 120, 300};
    uint32_t last_activity = lv_tick_get();
    int woke = 0;   /* a press that only wakes the saver is swallowed */
    int bl_state = 0;   /* 0 = normal, 1 = saver-dim, 2 = off */
    int touch_gate_on = 0;          /* LVGL touch switched off while the screen is dark */
    uint32_t touch_gate_wake = 0;   /* a waking touch still down: keep it off until the lift (tick | 1, 0 = none) */
    uint32_t last_blpoll = 0;   /* PW-10 backlight-rail poll cadence */
    int player_blanked = 0;     /* PW-10: we forced bl_power=4 because the player blanked via brightness=0 */
    uint32_t lock_sent = 0;     /* Lock on Timeout: press sent, waiting for the player to lock (tick | 1, 0 = none) */
    unsigned last_vol_seq = 0;
    int last_volume = -1; /* first player report establishes a baseline, not user input */
    /* Start the boot splash here - after all the blocking startup init (hwclock, bt_boot_restore,
     * IPC connect, etc.). Created earlier, its time-based animation would elapse during that
     * blocking init (the loop isn't ticking yet) and get skipped. Here it animates cleanly in the
     * loop from t=0. It's on lv_layer_top so it covers whatever's already drawn, then reveals it. */
    if (ui_source_switch_pending()) g_sd_deadline = lv_tick_get() + 20000;
    g_t_storage = lv_timer_create(storage_tick, 100, NULL);
    {
        system_ota_health_init();
    }   /* system.c: proves a trial OTA build healthy after 15 s */
    if (getenv("DISKOS_THEME_RELOAD")) unsetenv("DISKOS_THEME_RELOAD");   /* a theme re-launch: no boot splash */
    else splash_start();
    boot_step("start of the animation");
    /* Init is complete. Force the FIRST FRAME to actually paint (lv_refr_now flushes
     * synchronously on this fb), then disarm the boot watchdog - a painted frame, not
     * merely "lv_timer_handler returned", is what proves we're alive. Log before
     * disarming (a blocked write must never leave us alive-but-disarmed), and mask
     * SIGALRM across alarm(0) so an already-pending timer can't fire after we disarm. */
    lv_refr_now(NULL);
    if (g_sd_hold) {
        ui_toast("SD protection unavailable - library and artwork are off");
        lv_timer_create(sd_degraded_notice_cb, 300000, NULL);   /* keep saying so; a toast is missable */
    }
    boot_watchdog_disarm();
    log_maintenance_start();
    for (;;) {
        if (ipc_take_reconnected()) {       /* player restarted + /ui reattached: resync UI-owned state */
            /* Arm the post-restart settle window so BT routing (and the v2.40 local-init) wait out the
             * player's ~7s late-init before sending an output route that it could otherwise overwrite. */
            g_settle_armed = 1;
            g_settle_until = lv_tick_get() + 9000;
            /* A player restart stopped the book (the fresh player is idle) while our session is still set -
             * and a stale book-path in the reconnected state could keep book_tick treating it as playing,
             * which suppresses the local re-init (localplayer_workmode_cb bails under an active book) and wedges.
             * END the session WITHOUT flushing: the reconnected state can carry the restarted player's
             * shallow replay position (a valid path + fresh seq, but from the new instance), and saving that
             * would clobber a deep bookmark. So force g_book_ckpt_ok=0 before the cancel - BOOK_PROGRESS
             * keeps whatever was last durably saved (normal ~10s checkpoints, and a deliberate seek is saved
             * immediately by ui_book_user_seeked). The resume-aware adoption then restores from that saved
             * bookmark if the book is genuinely still playing. A brief embargo lets stale state settle. */
            if (book_session_active()) {
                g_book_ckpt_ok = 0;
                ui_cancel_book_resume();
                g_book_noadopt_until = lv_tick_get() + 4000;
            }
            /* the fresh player defaults to local/analog output, so our "routed to X" cache is stale: clear it
             * so ui_reapply_audio's local re-init isn't suppressed, then recover the still-connected speaker
             * via the (settle-deferred) auto-route poll. */
            ui_route_forget("player restarted");   /* with its codec switch, hold and guard (one place does it all) */
            bt_notify_player_restart();
            ui_reapply_audio();           /* re-send managed audio config (DRE/filter/etc.); the v2.40 local-init
                                           * is not here - it's sent from the play path when the player is ready. */
        }
        if (ON_DISCFW) discfw_tick();
        if (g_settle_armed) (void)ui_player_settling();   /* service the settle expiry every loop so a dormant armed flag can never wrap (~24.9d) into a false "settling" */
        ipc_get_state(&st);
        wifi_supervise();   /* keep wpa_supplicant alive when Wi-Fi should be on (auto-reconnect) */
        /* NOTE: the MAIN LOOP never re-sends audio settings per-tick. Managed settings are (re)applied
         * only by ui_reapply_audio() on a confirmed player reconnect (the ipc_take_reconnected() gate
         * above) and by the live apply_* handlers on a user change. Sending 0666 (output route) to an
         * IDLE, freshly-booted player re-inits its path and wedges it (g_fiio_local null) - which is
         * exactly why the v2.40 Local-init in ui_reapply_audio() rides on the reconnect (the player is
         * re-initialised by then), gated to Local + fw==240, rather than a blind boot send. At cold boot
         * the player recreates /ui after we start (main.c ~L590 note), so that reconnect reliably fires.
         * Volume persistence relies on the player's shutdown-save. */
        /* VOLUME MEMORY: handled NATIVELY by the player, which saves SYSCONFIG.VOLUME on real
         * shutdown and restores it on boot. diskOS does not restore/save volume - an earlier
         * attempt to infer it from a714 frames could corrupt cfg under a lossy/backlogged /ui
         * (no ack to correlate our restore's echo). The "boots at 0" seen in dev was our
         * `reboot`s skipping the player's shutdown-save, not a real power-off. VERIFY on device:
         * set a volume, power OFF with the button, power ON -> should return to that volume. */
        /* Player a714 frames also include route/query echoes. Only a changed level
         * after the initial baseline counts as activity; identical reports must not
         * keep the idle timer (or display timer) alive. This cannot distinguish a
         * physical key at the volume limit from an unchanged player echo.
         * Never wake a dimmed/off panel from player IPC. */
        if (st.volume_seq != last_vol_seq) {
            last_vol_seq = st.volume_seq;
            int changed = last_volume >= 0 && st.volume != last_volume;
            last_volume = st.volume;
            if (changed) {
                power_note_input();
                if (bl_state == 0) {
                    last_activity = lv_tick_get();
                    if (screen_current() == SCR_SAVER) screen_back();
                    ui_show_volume(st.volume);
                }
            }
        }
        /* the metadata 'state' field is unreliable (reports 0 while playing); infer play/pause from
         * whether position is advancing. One source of truth in playstate.c (host-tested); matches the
         * original heuristic except a backward/rewind jump no longer counts as advancing. max_adv_ms=0
         * keeps "any forward change counts"; the paused-forward-seek bound is device-tunable. */
        int playing = playstate_playing(&g_ps, st.have_track, st.position_ms, lv_tick_get(), 1600, 0);
        if (st.position_ms != g_pos_last || st.path_seq != g_pos_path) {
            g_pos_last = st.position_ms;
            g_pos_path = st.path_seq;
            g_pos_moved_at = lv_tick_get() | 1;
        }
        if (playing) g_play_sent_gen = ipc_generation();   /* playback observed this generation (any start, incl. hardware keys): its one-shot is moot */
        queue_tick(&st, playing);
        {
            ui_shufhist_tick(&st);
        }   /* Previous on shuffle: what played */
        {
            zthumb_tick();
        }
        if (th_zune()) {
            zune_ui_tick();
        }
        discshelf_tick();
        play_defer_tick();           /* a play waiting for the codec switch */
        crashlog_tick();
        crashlog_screen(screen_current());   /* freeze detector + memory watch; the stall reporter's screen (log only) */
        {   /* the player restarted underneath us: worth a line in the crash log (who went down first?) */
            static unsigned seen_gen;
            unsigned gen = ipc_generation();
            if (seen_gen && gen != seen_gen) crashlog_note("player restarted (connection %u -> %u)", seen_gen, gen);
            if (gen) seen_gen = gen;
        }
        route_hold_tick();
        resume_guard_tick(playing);
        stats_tick(&st, playing);   /* Listening Stats: log songs that really play */
        tagfix_auto_tick(&st, playing);
        int heard = playing || ma_playing();
        if (ON_DISCFW && !heard && g_source_mode == 2) {   /* Bluetooth receiver: the phone plays */
            bt_track_t t;
            (void)bt_peer_song(&t);
            heard = t.playing;
        }
        usage_tick(!g_screen_off, heard);
        g_playing = playing;   /* publish for ui_route_bt/ui_route_analog (raw st.state is unreliable) */
        st.state = playing ? 2 : 1;
        ui_history_tick(&st);
        /* when the backlight is off (deep idle) nothing is visible - skip the whole
         * UI refresh; it catches up on wake (last/ last_playing stay stale). */
        /* clear a pending play on a real track change (different path) OR a restart of
         * the same track (position jumped backwards >1.5s - covers replaying the current
         * track, which keeps the same path). Not on st.seq, which a1 frames from the old
         * still-streaming track also bump (would clear prematurely). */
        /* Confirm: the pending-clear acknowledges playback so "Starting..." / the 12 s "Couldn't start" timeout stop.
         * Tracks of one CUE/ISO file share a path, so a title or a2 pos_id change also counts. */
        if (g_play_pending && st.have_track &&
           (strcmp(st.path, g_play_initpath) != 0 ||
            (st.title[0] && strcmp(st.title, g_play_inittitle) != 0) ||        /* another track of one CUE/ISO file (an empty title is not a change) */
            (g_play_initposid > 0 && st.pos_id > 0 && st.pos_id != g_play_initposid) ||
            st.position_ms + 1500 < g_play_initpos)) {
            g_play_pending = 0;
            {
                system_ota_note_playback();
            }   /* OTA health: a real playback start was confirmed */
        }
        if (bl_state != 2 && (st.seq != last || playing != last_playing || ui_take_art_force())) {
            last = st.seq;
            last_playing = playing;
            if (strcmp(st.have_track ? st.path : "", np_last_path)) ui_perf_note("track-reported");
            ui_update(&st);
            /* Disco Options > Track Number: "3. Title" (the number from the tags, looked up once per track) */
            const char *np_title = st.have_track ? st.title : NULL;
            static char np_numbered[200];
            if (np_title && ((th_disco_family() && simple_cfg_get_int("disco_trackno", 0)) || (th_null() && simple_cfg_get_int("null_trackno", 0)))) {
                static char tn_path[TRACK_PATH];
                static int tn_posid = -1, tn_no;
                if (strcmp(tn_path, st.path) || tn_posid != st.pos_id) {
                    snprintf(tn_path, sizeof tn_path, "%s", st.path);
                    tn_posid = st.pos_id;
                    tn_no = 0;
                    int sub = 0, cue = 0, iso = 0;
                    if (st.pos_id > 0 && mdb_song_subtrack(st.path, st.pos_id, &sub, &cue, &iso) == 1) tn_no = sub;   /* a CUE/ISO track */
                    else if (!ipc_external_active()) tn_no = mdb_track_no_by_path(st.path);
                }
                if (tn_no > 0) {
                    snprintf(np_numbered, sizeof np_numbered, "%d. %s", tn_no, np_title);
                    np_title = np_numbered;
                }
            }
            home_set_now_playing(np_title,
                                 st.have_track ? st.artist : NULL,
                                 ui_current_accent(), playing);
            /* The art + backdrop surfaces only change on a TRACK change (or when a decode completes -
             * re-pushed below), not on every position tick. Re-setting the 360px backdrop image each
             * second re-invalidated the whole screen and defeated partial rendering. Track identity is
             * "" when nothing is playing (so stopping clears the art). */
            const char *idnow = st.have_track ? st.path : "";
            if (strcmp(idnow, np_last_path) != 0) {
                snprintf(np_last_path, sizeof np_last_path, "%s", idnow);
                ui_publish_art_surfaces(&st, playing);
            }
            quicksettings_refresh(playing);
            /* Song Info's file/DB probes are deferred until the page is visible. */
            npmenu_set(st.have_track ? &st : NULL, playing, ui_current_thumb_src());
        }
        /* album art decodes off-thread now, so it usually lands after the seq-gated
         * push above - re-push the art-dependent surfaces when a decode completes.
         * Test bl_state first so the one-shot flag is not consumed while the screen is
         * off (bl_state==2): it stays set and is applied on wake, else art goes stale. */
        if (bl_state != 2 && ui_take_art_applied()) {
            ui_publish_art_surfaces(&st, playing);
        }
        {
            static unsigned info_seq;
            static int info_active;
            if (bl_state != 2 && screen_current() == SCR_SONGINFO) {
                if (!info_active || info_seq != st.seq) {
                    songinfo_set(&st);
                    info_seq = st.seq;
                }
                else songinfo_output_tick();   /* the live BT codec lands between track updates */
                info_active = 1;
            } else info_active = 0;
        }
        /* playback-start timeout: no track update within 12 s of a rebuild-play. The time counts from when the play
         * actually reached the player: while it is still waiting in our outbound line (a busy player) the clock waits. */
        if (g_play_pending && ipc_tx_waiting()) {
            g_play_pending = lv_tick_get();
            if (!g_play_pending) g_play_pending = 1;
        }
        /* A big list can take the player longer than 6 s to rebuild (the toast then came a moment before the music did),
         * and a list that starts on the song already loaded never shows a "change". So: wait 12 s, and stay quiet if
         * music is playing by then - only a play that produced no sound at all is reported. */
        if (g_play_pending && lv_tick_elaps(g_play_pending) > 12000) {
            g_play_pending = 0;
            if (!playing) ui_toast("Couldn't start playback");
            /* No automatic 0666/0657 here: g_playing is only inferred from position updates, so it is not proof
             * that output stopped, and 0666 into a live stream releases the local output (release_local, then
             * NO_WORK_MODE, seen live). The next tap's preamble above re-asserts local init while stopped. */
        }
        /* spin the vinyl only while it's the visible, playing, lit Now Playing */
        ui_vinyl_spin(playing && screen_current() == SCR_NOWPLAYING && bl_state == 0);
        /* spin while the saver is visible, the screen is on, AND audio is actually
         * playing - a real platter stops when paused. `playing` (position advancing)
         * is the reliable signal; it freezes the vinyl ~1.6s after pause/stop. The saver
         * dims to bl_state==1 the moment it appears, so gate on !=2 (not ==0) for the
         * lit test; a FULLY-off screen (bl_state==2) stops the spin anyway. */
        saver_vinyl_spin(playing && screen_current() == SCR_SAVER && bl_state != 2);

        /* surface silent failures (sticky flags persist until the screen is on, so a
         * failure during screen-off is shown on wake rather than lost). */
        if (bl_state != 2) {
            /* one toast per tick - toast.c shows only one at a time, so an `if/if`
             * would let the 2nd clobber the 1st. else-if leaves the other flag set
             * to surface on the next tick (both are rare; the 1-tick stagger is unseen). */
            if (cfg_take_save_error())       ui_toast("Couldn't save settings");
            else if (ipc_take_send_error())  ui_toast("Player didn't respond");
        }
        ipc_tx_pump();   /* frames that waited for a busy player go out as soon as it reads again (in order) */
        struct timespec pa, pb;
        clock_gettime(CLOCK_MONOTONIC, &pa);
        simple_refresh_budget(bl_state != 2 && (lv_anim_count_running() > 0 || prev_ts == LV_INDEV_STATE_PRESSED));
        {   /* twice the frame rate while a finger is down, a flick runs on or a dial settles */
            static uint32_t moved;
            if (prev_ts == LV_INDEV_STATE_PRESSED || (g_touch && lv_indev_get_scroll_obj(g_touch))) moved = lv_tick_get();
            fbpan_fast(bl_state != 2 && moved && lv_tick_elaps(moved) < 600, g_touch);
        }
        uint32_t wait = lv_timer_handler();
        clock_gettime(CLOCK_MONOTONIC, &pb);
        unsigned long long prof_h = (unsigned long long)(pb.tv_sec - pa.tv_sec) * 1000000000ULL + (unsigned long long)(pb.tv_nsec - pa.tv_nsec);
        {
            static time_t last_slow;
            if (prof_h >= 150000000ULL && (!last_slow || pb.tv_sec-last_slow >= 10)) {
                last_slow = pb.tv_sec;
                fprintf(stderr, "slow UI frame: %llu ms screen=%d animations=%u\n", prof_h/1000000ULL, screen_current(), (unsigned)lv_anim_count_running());
            }
        }
        /* (boot watchdog was already disarmed before the loop, after the first frame
         * actually painted - see lv_refr_now above.) */

        if (g_app_pending) {          /* run a launched app between frames */
            g_app_pending = 0;
            screen_back();          /* leave the Apps screen first */
            app_run(g_app_exec);
            last = ~0u;             /* force a state refresh after returning */
            last_activity = lv_tick_get();   /* using an app counts as activity */
        }

        if (g_touch) {
            lv_indev_state_t ts = lv_indev_get_state(g_touch);
            lv_point_t p;
            lv_indev_get_point(g_touch, &p);
            static int kb_back, kb_sx, kb_sy;
            static uint32_t kb_ms;
            if (kbinput_active()) {
                /* the modal keyboard owns all touch, except a back swipe from the side edge: it cancels, as the
                 * keyboard's own cancel does (Zune's Search opens straight into this keyboard) */
                if (ts == LV_INDEV_STATE_PRESSED && prev_ts == LV_INDEV_STATE_RELEASED) {
                    last_activity = lv_tick_get();
                    kb_back = BACK_EDGE(p.x);
                    kb_sx = p.x;
                    kb_sy = p.y;
                    kb_ms = lv_tick_get();
                } else if (ts == LV_INDEV_STATE_PRESSED && kb_back) {
                    if (SIDE_DX(p.x - kb_sx) > 0 && abs(p.x - kb_sx) > 2 * abs(p.y - kb_sy)) ui_back_hint(p.y, SIDE_DX(p.x - kb_sx));
                    else ui_back_hint(0, 0);
                } else if (ts == LV_INDEV_STATE_RELEASED && prev_ts == LV_INDEV_STATE_PRESSED && kb_back) {
                    int dx = p.x - kb_sx, adx = abs(dx), ady = abs(p.y - kb_sy);
                    kb_back = 0;
                    ui_back_hint(0, 0);
                    if (SIDE_DX(dx) > 0 && adx > ady * 2 && adx >= g_swipe_thresh && lv_tick_elaps(kb_ms) < 700) {
                        onboarding_discovered(HINT_BACK);
                        kbinput_cancel();
                    }
                }
            } else if (ts == LV_INDEV_STATE_PRESSED && prev_ts == LV_INDEV_STATE_RELEASED) {
                /* press edge: start of a potential swipe */
                last_activity = lv_tick_get();
                if (screen_current() == SCR_SAVER) {
                    /* any touch wakes the saver; restore backlight, swallow gesture */
                    if (bl_state) {
                        ui_backlight(ui_effective_brightness());
                        bl_state = 0;
                    }
                    screen_back();
                    lv_indev_wait_release(g_touch);   /* nor does it tap what the screensaver covered */
                    woke = 1;
                } else {
                    sx = p.x;
                    sy = p.y;
                    lastx = p.x;
                    lasty = p.y;
                    sms = lv_tick_get();
                    dk_fired = 0;
                    g_press_sx = g_press_lx = p.x;
                    g_press_sy = g_press_ly = p.y;
                    s_press_scr = screen_current();   /* a gesture belongs to the screen it STARTED on */
                    cover_tap = 0;
                    shade_touch = npshade_active();
                    fsart_touch = ui_np_fsart_active() && screen_current() == SCR_NOWPLAYING;   /* latch: overlay owns this whole gesture
                                                         * (only on its own screen: Search, Queue or QS opened from it sit on top) */
                    sleep_touch = ui_volume_overlay_visible() || ui_np_overlay_active() || azjump_owns_point(p.x, p.y)   /* latch: the sleep popover owns this whole gesture, */
                               || ((screen_current() == SCR_EQ_EDITOR || screen_current() == SCR_EQ_BAND) && eqcustom_owns_point(p.x, p.y))    /* and so does the EQ dial (fork) */
                               || (screen_current() == SCR_SPHERE && sphere_ui_owns_point(p.x, p.y));     /* and SongSphere's card pages */
                    seek_touch = dhome_owns_point(p.x, p.y) || simple_owns_point(p.x, p.y);
                    if (th_null() && null_owns_point(p.x, p.y)) sleep_touch = 1;   /* Disco Music's seek line / ring (no swipe to Apps) */
                    if (fsart_touch || sleep_touch || shade_touch) {
                        /* a modal overlay is up -> LVGL handles it; arm no ring seek / rim scroll here */
                    } else if (screen_current() == SCR_NOWPLAYING) {
                        /* A press within the album-cover square (centre 180,116; ~148px) is a
                         * candidate to open full-screen art - don't arm a seek there, so the tap
                         * can't be eaten by the ring (LVGL's cover click opens it). Presses
                         * elsewhere on NP drive the seek. */
                        if (ui_np_cover_hit(sx, sy)) cover_tap = 1;   /* wherever the theme put the cover */
                        else ui_np_seek_press(sx, sy);
                    }
                    else {
                        rim_press(sx, sy);    /* arm rim-scroll candidate (long lists AND the cover flow) */
                        if (rim_state == RIM_IDLE && screen_current() == SCR_ALBUMWALL && sy >= 106 && !BACK_EDGE(sx))
                            albumwall_drag_begin(sx);   /* CENTRE press -> linear drag. Rim-band press is rim-only, and */
                    }                                   /* the left edge is reserved for the back-swipe (not armed as a drag) */
                    if (g_dbg || debug_is_on()) {        /* a write to the flash for each touch: only while someone looks */
                        fprintf(stderr, "TAP x=%d y=%d\n", sx, sy);
                        fflush(stderr);
                    }
                    if (g_dbg && g_dbgdot) {
                        lv_obj_set_pos(g_dbgdot, sx-13, sy-13);
                        lv_obj_clear_flag(g_dbgdot, LV_OBJ_FLAG_HIDDEN);
                    }
                }
            } else if (ts == LV_INDEV_STATE_PRESSED) {
                last_activity = lv_tick_get();
                lastx = p.x;
                lasty = p.y;
                g_press_lx = p.x;
                g_press_ly = p.y;
                g_hint_late = lv_tick_elaps(sms) >= 700;   /* the bubble only fills while the swipe would still count */
                if (!woke && !fsart_touch && !shade_touch && BACK_EDGE(sx) && screen_current() != SCR_NOWPLAYING && screen_current() != SCR_SAVER && !sleep_touch && SIDE_DX(p.x - sx) > 0
                   && !screen_back_leads_nowhere()                       /* no arrow where Back can't go anywhere */
                   && abs(p.x - sx) > 2 * abs(p.y - sy)) ui_back_hint(p.y, SIDE_DX(p.x - sx));   /* back-swipe feedback */
                else ui_back_hint(0, 0);
                if (!woke && !fsart_touch && !shade_touch && !sleep_touch && (!seek_touch || dhome_edge_yields()) && !dk_fired && th_dunkel() && screen_current() == SCR_HOME
                   && !dunkel_sheet_active() && sx >= 296 && sx - p.x >= g_swipe_thresh && sx - p.x > 2 * abs(p.y - sy) && lv_tick_elaps(sms) < 700) {
                    dk_fired = 1;                                 /* Dunkel: Next up as soon as the swipe counts, not on lift */
                    dhome_scrub_cancel();                         /* the ring under the edge never seeks for it */
                    ui_shortcuts_hint(0, 0);
                    dunkel_next_up_open();
                }
                /* Squash: the Shortcuts panel the same way */
                if (th_squash() && !dk_fired && !woke && !fsart_touch && !shade_touch && !sleep_touch && !seek_touch && screen_current() == SCR_HOME && s_press_scr == SCR_HOME
                   && SIDE_DX(p.x - sx) < 0 && abs(p.x - sx) >= g_swipe_thresh && abs(p.x - sx) > 2 * abs(p.y - sy) && lv_tick_elaps(sms) < 700) {
                    dk_fired = 1;
                    if (g_touch) lv_indev_wait_release(g_touch);
                    apps_reload();
                    onboarding_discovered(HINT_SHORTCUTS);
                    screen_show(SCR_APPS);
                }
                /* the other vertical swipes too: the menu, closing a sheet, Quick settings down and up */
                if (th_simple() && !dk_fired && !woke && !fsart_touch && !shade_touch && !sleep_touch && !seek_touch && !npshade_active()
                   && rim_state == RIM_IDLE && lv_tick_elaps(sms) < 700 && abs(p.y - sy) >= g_swipe_thresh && abs(p.y - sy) > 2 * abs(p.x - sx)) {
                    int down = p.y > sy, cur = screen_current();
                    dk_fired = 1;
                    if (dunkel_sheet_active()) {
                        if (down && sy < dunkel_sheet_top_y() + 46) dunkel_sheet_pop();
                        else dk_fired = 0;
                    } else if (down && sy < 40 && (cur == SCR_HOME || (th_squash() && cur != SCR_QUICK && cur != SCR_SAVER && cur != SCR_NOWPLAYING && !npshade_style()))) {
                        onboarding_discovered(HINT_QUICK);
                        screen_show(SCR_QUICK);
                        quicksettings_refresh(playing);
                    } else if (!down && cur == SCR_QUICK && s_press_scr == SCR_QUICK) {
                        onboarding_discovered(HINT_QUICK);
                        screen_back();
                    } else if (th_dunkel() && !down && cur == SCR_HOME && sy > 120) dunkel_nav_sheet();
                    else dk_fired = 0;
                    if (dk_fired && g_touch) lv_indev_wait_release(g_touch);   /* the button the swipe began on isn't tapped too */
                }
                /* Zune: Quick settings down and up during the swipe too (not while the press may still become a seek) */
                if (th_zune() && !dk_fired && !woke && !fsart_touch && !shade_touch && !sleep_touch && !seek_touch && !npshade_active()
                   && rim_state == RIM_IDLE && lv_tick_elaps(sms) < 700 && abs(p.y - sy) >= g_swipe_thresh && abs(p.y - sy) > 2 * abs(p.x - sx)) {
                    int down = p.y > sy, cur = screen_current();
                    dk_fired = 1;
                    if (down && sy < 40 && cur != SCR_QUICK && cur != SCR_SAVER && !(cur == SCR_NOWPLAYING && ui_np_seek_pending())) {
                        onboarding_discovered(HINT_QUICK);
                        if (npshade_style() && cur != SCR_HOME && cur != SCR_NOWPLAYING) npshade_open();
                        else {
                            screen_show(SCR_QUICK);
                            quicksettings_refresh(playing);
                        }
                    } else if (!down && cur == SCR_QUICK && s_press_scr == SCR_QUICK) {
                        onboarding_discovered(HINT_QUICK);
                        screen_back();
                    } else dk_fired = 0;
                    if (dk_fired && g_touch) lv_indev_wait_release(g_touch);
                }
                /* the Shade in every theme: it comes, goes on to Quick settings and leaves as soon as the swipe counts, not on lift */
                if (npshade_style() && !dk_fired && !woke && !fsart_touch && !sleep_touch && (shade_touch || !seek_touch)
                   && lv_tick_elaps(sms) < 900 && abs(p.y - sy) >= g_swipe_thresh && abs(p.y - sy) > 2 * abs(p.x - sx)) {
                    int down = p.y > sy, cur = screen_current();
                    dk_fired = 1;
                    if (npshade_active() && shade_touch) {
                        if (down) npshade_grow();
                        else if (sy <= 320) npshade_close();
                        else dk_fired = 0;                          /* from the bottom edge: Home, on lift */
                    } else if (!shade_touch && down && sy < 40 && rim_state == RIM_IDLE && !dunkel_sheet_active() && !npshade_active()
                              && cur != SCR_HOME && cur != SCR_NOWPLAYING && cur != SCR_QUICK && cur != SCR_SAVER) {
                        onboarding_discovered(HINT_QUICK);
                        npshade_open();
                    } else dk_fired = 0;
                    if (dk_fired && g_touch) lv_indev_wait_release(g_touch);
                }
                if (!woke && !fsart_touch && !shade_touch && !sleep_touch && !seek_touch && screen_current() == SCR_HOME && SIDE_DX(p.x-sx) < 0
                   && !th_dunkel() && abs(p.x-sx) > 2*abs(p.y-sy)) ui_shortcuts_hint(p.y, -SIDE_DX(p.x-sx));
                else ui_shortcuts_hint(0, 0);
                if (!woke && !fsart_touch && !shade_touch && sy > 320 && screen_current() != SCR_HOME && screen_current() != SCR_QUICK && screen_current() != SCR_SAVER && (screen_current() != SCR_NOWPLAYING || th_zune()) && !sleep_touch
                   && sy - p.y > 0 && abs(p.y - sy) > 2 * abs(p.x - sx)) ui_home_hint(p.x, sy - p.y);   /* home-swipe feedback */
                else ui_home_hint(0, 0);
                if (shade_touch) { /* the Shade's own swipes are classified on release */
                }
                else if (screen_current() == SCR_NOWPLAYING && !ui_np_fsart_active() && !sleep_touch) ui_np_seek_move(p.x, p.y);
                else if (rim_move(p.x, p.y)) { /* rim drag owns the gesture (list or cover flow) */
                }
                else if (screen_current() == SCR_ALBUMWALL && rim_state == RIM_IDLE && sy >= 106) albumwall_drag(p.x);  /* linear drag only when no rim gesture is armed */
            } else if (ts == LV_INDEV_STATE_RELEASED && prev_ts == LV_INDEV_STATE_PRESSED) {
                ui_back_hint(0, 0);
                ui_home_hint(0, 0);
                ui_shortcuts_hint(0, 0);
                /* The evdev driver can fuse the final movement into the release frame, so the last PRESSED
                 * sample (lastx/lasty) may lag the true lift point. Fold the release coordinates in (bounds-
                 * guarded against a garbage frame) before classifying, so a fast flick can't read as a small
                 * tap and open/play an album (cover flow) or misfire a seek/swipe. */
                if (p.x >= 0 && p.x < 360 && p.y >= 0 && p.y < 360) {
                    lastx = p.x;
                    lasty = p.y;
                    g_press_lx = p.x;
                    g_press_ly = p.y;
                }
                if (woke) {
                    woke = 0;   /* swallow the release that woke the saver */
                } else if (dk_fired) {
                    dk_fired = 0;   /* Dunkel, Zune: acted on mid-swipe */
                } else if (!fsart_touch && !sleep_touch && ui_zune_home_swipe(s_press_scr, sx, sy, lastx, lasty, lv_tick_elaps(sms))) {
                    /* Bottom-edge Home takes priority over a list's rim recognizer. */
                    rim_release();
                    screen_home();
                } else if (rim_release()) {
                    /* rim-scroll owned this gesture -> no nav/tap classification */
                } else {
                    /* release edge: classify the swipe */
                    int dx = lastx-sx, dy = lasty-sy;
                    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
                    uint32_t dt = lv_tick_elaps(sms);
                    int cur = screen_current();
                    /* fsart is owned entirely by LVGL (cover click opens, overlay click closes).
                     * Swallow (never open/close/seek/nav) when the overlay is up / the press began
                     * on it (fsart_touch), or when this is a genuine TAP that began on the cover
                     * (cover_tap + small travel) - LVGL's cover click opens that one. A SWIPE that
                     * merely started on the cover is not LVGL's (its cover click ignores slides), so
                     * it must still fall through to nav (back/hub). Order-independent: only LVGL
                     * mutates fsart state, so there's no open/close race. */
                    int cover_tap_gesture = cover_tap && adx < 20 && ady < 20;
                    int lvgl_owned = fsart_touch || cover_tap_gesture || sleep_touch;
                    /* a committed seek on Now Playing consumes the gesture. Replay the (fused) final
                     * position through the move handler first so the ring commits the release point, not
                     * the last PRESSED sample. */
                    int seek_consumed = 0;
                    if (!lvgl_owned && cur == SCR_NOWPLAYING && !ui_np_fsart_active()) {
                        ui_np_seek_move(lastx, lasty);
                        seek_consumed = ui_np_seek_release(lastx, lasty);
                    }
                    int vert = ady > adx*2, horiz = adx > ady*2;
                    if (lvgl_owned || (cur == SCR_NOWPLAYING && ui_np_fsart_active())) {
                        /* swallow - LVGL handled (or will handle) the open/close */
                    } else if (!seek_consumed) {
                        if (dunkel_sheet_active()) {   /* Dunkel's sheets: down from the top of one, or back, closes it */
                            if ((vert && dy > 0 && ady >= g_swipe_thresh && dt < 900 && sy < dunkel_sheet_top_y() + 46) ||
                                (horiz && SIDE_DX(dx) > 0 && adx >= g_swipe_thresh && dt < 700 && BACK_EDGE(sx)))
                                dunkel_sheet_pop();
                        } else if (npshade_active()) {   /* the shade: swipes start anywhere on it, even on the cover */
                            if (sy > 320 && vert && dy < 0 && ady >= g_swipe_thresh*2 && dt < 900) {
                                npshade_dismiss();
                                screen_show(SCR_HOME);
                            }   /* Home, as everywhere */
                            else if (vert && dy < 0 && ady >= g_swipe_thresh && dt < 900) npshade_close();       /* up: away */
                            else if (vert && dy > 0 && ady >= g_swipe_thresh && dt < 900) npshade_grow();        /* down: Quick settings */
                        } else
                            if (cur == SCR_QUICK && vert && dy < 0 && ady >= g_swipe_thresh && dt < 700) {
                                onboarding_discovered(HINT_QUICK);
                                screen_back();                       /* swipe up closes quick settings */
                            } else if (cur != SCR_HOME && cur != SCR_SAVER && (cur != SCR_NOWPLAYING || th_classic()) && sy > 320 &&
                                      vert && dy < 0 && ady >= g_swipe_thresh*2 && dt < 700) {
                                /* swipe UP from the bottom edge = go Home. Mirrors the top-edge pull-down.
                                 * Starts below y=320 and needs twice the normal travel so it can't be confused
                                 * with a list flick; Now Playing keeps its own gestures (seek ring). */
                                screen_show(SCR_HOME);
                            } else if (cur != SCR_QUICK && cur != SCR_SAVER && sy < 40 &&
                                      vert && dy > 0 && dy >= g_swipe_thresh && dt < 700) {
                                onboarding_discovered(HINT_QUICK);
                                if (npshade_style() && cur != SCR_HOME && cur != SCR_NOWPLAYING) npshade_open();   /* QS style "Shade": now playing first */
                                else {
                                    screen_show(SCR_QUICK);
                                    quicksettings_refresh(playing);
                                }       /* pull down from top edge */
                            } else if (cur == SCR_NOWPLAYING) {
                                /* On Now Playing a nav swipe must be a LONG, STRAIGHT,
                                 * horizontal slide (so it's not confused with a seek drag
                                 * along the ring): right = hub, left = back. */
                                if (adx >= NP_NAV_DIST && adx > ady*NP_NAV_STRAIGHT && dt < 900 && !ui_np_gz_owns(sx, sy)) {
                                    if (dx < 0) screen_show(SCR_NPHUB);
                                    else       screen_back();
                                }
                            } else if (cur == SCR_HOME && th_dunkel() && horiz && dx < 0 && sx >= 296 && adx >= g_swipe_thresh && dt < 700 && !seek_touch) {
                                dunkel_next_up_open();    /* Dunkel: from the right edge, what plays next */
                            } else if (cur == SCR_HOME && th_dunkel() && vert && dy < 0 && sy > 120 && ady >= g_swipe_thresh && dt < 700 && !seek_touch) {
                                dunkel_nav_sheet();       /* Dunkel: swipe up for the menu */
                            } else if (cur == SCR_HOME && !th_dunkel() && horiz && SIDE_DX(dx) < 0 && adx >= g_swipe_thresh && dt < 700 && !seek_touch) {
                                apps_reload();                                    /* (Dunkel: no Shortcuts panel) */
                                onboarding_discovered(HINT_SHORTCUTS);
                                screen_show(SCR_APPS);    /* slide in the Apps panel */
                            } else if (cur == SCR_ALBUMWALL && s_press_scr == SCR_ALBUMWALL) {
                                /* gated on s_press_scr so the very tap that OPENED the cover flow (a click on the
                                 * Library "Albums" row) is never re-read here as a cover tap that plays. */
                                if (BACK_EDGE(sx) && horiz && SIDE_DX(dx) > 0 && adx >= g_swipe_thresh && dt < 700) {
                                    albumwall_drag_cancel();            /* left-edge right-swipe = back (drag wasn't armed here) */
                                    screen_back();
                                } else if (sy < 106) {
                                    albumwall_drag_cancel();
                                } else if (adx < 18 && ady < 18 && sx >= 100 && sx <= 260 && sy >= 106 && sy <= 253 && dt < 900) {
                                    albumwall_drag_cancel();            /* a still touch on the centre cover = tap */
                                    if (dt >= 500) albumwall_play();     /* long-press the cover = play the whole album */
                                    else          albumwall_open();     /* tap the cover = open the album's track list */
                                } else {
                                    albumwall_drag(lastx);              /* apply the (fused) final finger position first */
                                    albumwall_drag_end();               /* then finger drag -> inertial fling + snap */
                                }
                            } else if (horiz && SIDE_DX(dx) > 0 && adx >= g_swipe_thresh && dt < 700 &&
                                      BACK_EDGE(sx)) {
                                onboarding_discovered(HINT_BACK);
                                if (g_dbg || debug_is_on()) {
                                    fprintf(stderr, "BACK swipe sx=%d dx=%d dy=%d dt=%u\n", sx, dx, dy, dt);
                                    fflush(stderr);
                                }
                                /* inside Library, step through its sub-views first */
                                {
                                    if (!(cur == SCR_LIBRARY && library_back()) && !(cur == SCR_FOLDER && folderbrowser_pick_back())) screen_back();
                                }
                            }
                    }
                }
            }
            prev_ts = ts;
        }

        /* 0201 is a play/pause TOGGLE, so we must only ever send it while genuinely playing (sending it
         * to a paused player would START playback). Skip briefly after a seek (the play-state read can be
         * transiently wrong), disarm without toggling if already paused, and keep the timer armed if the
         * pause command fails to send. */
        int sleep_guarded = lv_tick_get() < g_sleep_seek_guard;
        /* sleep timer: pause when it elapses */
        switch (power_sleep_decide(g_sleep_ms, g_sleep_ms ? lv_tick_elaps(g_sleep_start) : 0, sleep_guarded, playing,
                                  simple_cfg_get_int("sleep_action", POWER_SLEEP_PAUSE))) {
            case PW_SLEEP_SHUTDOWN:        /* stock "sleep" powers off: close the card, sync, then the player's own power-off */
                g_sleep_ms = 0;
                simple_cfg_set_int("sleep_idx", 0);
                power_shutdown_request();
                break;
            case PW_SLEEP_DISARM:
                g_sleep_ms = 0;
                simple_cfg_set_int("sleep_idx", 0);
                break;                 /* already stopped -> just disarm */
            case PW_SLEEP_PAUSE:
                if (ipc_send_cmd("0201000C0000") == 0) {
                    g_sleep_ms = 0;
                    simple_cfg_set_int("sleep_idx", 0);
                }  /* paused OK -> disarm */
                /* else: send failed -> keep armed, retry next loop */
                break;
            case PW_SLEEP_WAIT:
                break;
        }
        /* end-of-chapter sleep: pause once this book reaches the target position; disarm if the track
         * changed (the target is a position in a specific book, meaningless against another track). */
        if (g_sleep_eoc >= 0) {
            track_state_t sst;
            ipc_get_state(&sst);
            if (strcmp(sst.path, g_sleep_eoc_path) != 0) {
                /* the book rolled over to another track. If the last position we saw on it was near the
                 * target, the chapter/book finished and playback advanced before we caught the exact
                 * target (a last chapter, or a chapterless book, ends at the file end which may never be
                 * reported as a position) -> fulfil the sleep by pausing the track it rolled into. A path
                 * change is an unambiguous completion signal, so it overrides the post-seek guard. If the
                 * last position was not near the target, the user navigated away -> just disarm. */
                int completed = (g_sleep_eoc_atend && g_sleep_eoc_lastpos >= 0 && g_sleep_eoc_lastpos >= g_sleep_eoc - 8000);
                if (completed && playing && ipc_send_cmd("0201000C0000") != 0) {
                    /* pause send failed -> keep armed, retry next loop (path still differs) */
                } else {
                    ui_disarm_book_eoc();
                }
            } else {
                g_sleep_eoc_lastpos = sst.position_ms;
                if (sst.position_ms >= g_sleep_eoc && !sleep_guarded) {
                    if (!playing) {
                        ui_disarm_book_eoc();
                    }                          /* already stopped -> disarm */
                    else if (ipc_send_cmd("0201000C0000") == 0) {
                        ui_disarm_book_eoc();
                    }  /* paused OK -> disarm */
                    /* else: send failed -> keep armed, retry */
                }
            }
        }

        /* PW-10: the player owns the power button (event0) and blanks the screen by writing
         * brightness=0 while leaving bl_power=0 (FB_BLANK_UNBLANK) - the panel is black but the LED
         * rail is still powered (device-measured 2026-09-02: power-off -> br 6->0, bl_power stays 0).
         * diskOS never writes brightness=0 itself (ui_backlight(0) writes only bl_power=4), so
         * brightness==0 is unambiguously a player-side blank, whatever bl_power reads. Catch it on a slow poll,
         * fully power the rail down (bl_power=4) and sync bl_state=2 so only a touch wakes. When the
         * player raises brightness again (a second power press), bring the panel back to match. */
        if (lv_tick_elaps(last_blpoll) >= 250) {
            last_blpoll = lv_tick_get();
            int cbr = read_int_file("/sys/class/backlight/backlight/brightness");
            int cbp = read_int_file("/sys/class/backlight/backlight/bl_power");
            if (lock_sent) {
                /* Lock on Timeout: the player has locked once brightness reads 0. From then on it is a player blank,
                 * so the branch below brings the screen back on the next power press. Woken first, or no lock
                 * within 3 s: drop it (a late lock on a lit screen is caught by the branch below as a player blank). */
                if (bl_state != 2) lock_sent = 0;
                else if (cbr == 0) {
                    player_blanked = 1;
                    lock_sent = 0;
                }
                else if (lv_tick_elaps(lock_sent) > 3000) {
                    fprintf(stderr, "lock: the player did not lock\n");
                    lock_sent = 0;
                }
            }
            if (cbr == 0 && !player_blanked) {
                /* player blanked (brightness 0) -> cut the rail. Also when diskOS had already cut it itself: the
                 * Screen Off timer leaves the player believing the screen is lit, so a power press on that dark screen
                 * makes the player sleep panel and touch (touch can no longer wake it) while bl_power is already 4.
                 * Checking bl_power == 0 here missed that press, the next one woke the player but not the backlight,
                 * and the screen stayed black until a reboot. The press was meant to wake: press once more so the
                 * player wakes panel and touch, and the branch below lights the screen. Not with Lock on Timeout, whose
                 * own off already goes through the player and whose lock may land late. Won't re-fire (player_blanked). */
                int ui_was_off = cbp == 4 && bl_state == 2 && !simple_cfg_get_int("lock_on_timeout", 0);
                ui_backlight(0);
                bl_state = 2;
                player_blanked = 1;
                if (ui_was_off && player_power_press() != 0)
                    fprintf(stderr, "screen: could not wake the player after its blank\n");
            } else if (player_blanked && cbr > 0) {
                /* player un-blanked (2nd power press restored brightness) -> restore the panel. */
                /* The player restores ITS OWN remembered level, not the one set in Quick Settings / Display, so the
                 * brightness looked reset after every off > on cycle (fork fix): put the diskOS brightness back. */
                ui_backlight(ui_effective_brightness());
                bl_state = 0;
                last_activity = lv_tick_get();
                player_blanked = 0;
            }
        }

        {   /* the power key held - the player owns the key and starts its own shutdown, so show the themed
             * screen while that runs. The level is read from the GPIO pin (X2000 GPE bit 31, active low) because the
             * input layer never delivers this key to us. Released early and still running 3.5 s later: a false
             * alarm, the screen goes away. Hold time: cfg "pwr_hold_ms" (default 5000, the player's own 5 s hold). */
            static volatile uint32_t *gpe;
            static int gpe_tried;
            static uint32_t last_pkpoll;
            static int pk_down, pk_shown, pk_seen_up;
            static uint32_t pk_since, pk_rel;   /* pk_seen_up: ignore a key still held from power-on */
            if (lv_tick_elaps(last_pkpoll) >= 50) {
                last_pkpoll = lv_tick_get();
                if (!gpe && !gpe_tried && !ON_DISCFW) {   /* discsys says when it shuts down (discfw_tick) */
                    gpe_tried = 1;
                    int m = open("/dev/mem", O_RDONLY | O_SYNC | O_CLOEXEC);
                    if (m >= 0) {
                        void *mp = mmap(NULL, 4096, PROT_READ, MAP_SHARED, m, 0x10010000);
                        close(m);
                        if (mp != MAP_FAILED) gpe = (volatile uint32_t *)((char *)mp + 0x400);
                    }
                }
                int d = gpe ? (((*gpe >> 31) & 1u) == 0) : 0;
                if (!d) pk_seen_up = 1;
                if (d && !pk_down && pk_seen_up) {
                    pk_down = 1;
                    pk_since = lv_tick_get();
                }
                else if (!d && pk_down) {
                    pk_down = 0;
                    pk_rel = lv_tick_get();
                }
                int hold = simple_cfg_get_int("pwr_hold_ms", 5000);
                if (hold < 300) hold = 300;
                /* The player's own power-off (the 5 s hold) kills the interface and powers off without a sync. Save
                 * what diskOS holds in memory and flush the card well before that; harmless if the key is let go. */
                static int pk_saved;
                static pid_t pk_sync;
                if (pk_sync > 0 && waitpid(pk_sync, NULL, WNOHANG) != 0) pk_sync = 0;   /* reap the flush */
                if (!pk_down) pk_saved = 0;
                else if (!pk_saved && lv_tick_elaps(pk_since) >= (uint32_t)(hold > 2500 ? hold - 2500 : hold / 2)) {
                    pk_saved = 1;
                    stats_flush();
                    eqstore_flush();
                    usage_save();
                    char *sync_argv[] = { "sync", NULL };
                    pid_t sp = 0;
                    if (pk_sync <= 0 && command_spawn(&sp, sync_argv) == 0 && sp > 0) pk_sync = sp;
                    fprintf(stderr, "power key held: saved and flushed before the player's power-off\n");
                    fflush(stderr);
                }
                if (pk_down && !pk_shown && lv_tick_elaps(pk_since) >= (uint32_t)hold) {
                    pk_shown = 1;
                    if (bl_state) {
                        ui_backlight(ui_effective_brightness());
                        bl_state = 0;
                        player_blanked = 0;
                    }   /* lit, so it can be seen */
                    last_activity = lv_tick_get();
                    ui_shutdown_screen();
                } else if (pk_shown && !pk_down && lv_tick_elaps(pk_rel) > 3500 && power_shutdown_phase() == PW_OFF) {
                    ui_shutdown_hide();
                    pk_shown = 0;
                }
            }
        }

        /* screensaver + backlight power saving (the screen is the biggest drain):
         * idle > saver_timeout       -> show saver, dim backlight
         * idle > saver+screenoff      -> backlight off entirely */
        int si = simple_cfg_get_int("saver_idx", 2), oi = simple_cfg_get_int("screenoff_idx", 3);
        int saver_timeout   = (si >= 0 && si < 5) ? TMAP[si] : 60;
        int screenoff_extra = (oi >= 0 && oi < 5) ? TMAP[oi] : 120;
        /* Never sleep while the on-screen keyboard is open: it owns all touch, so a
         * dimmed/off saver couldn't be woken mid-typing (e.g. entering a Wi-Fi password). */
        /* Screen-off/dim wake on RAW touch: drain the raw evdev fd; any event means a finger touched,
         * so we wake even when LVGL coalesced the whole tap into a no-press-edge RELEASED (the reason
         * a dark panel needed many taps to wake). Drained every loop (even awake) so it never backs
         * up; only acts when the panel is dimmed/off (bl_state != 0). */
        int touched = 0;      /* the raw fd held something: LVGL's own copy of it may not be read yet, so no rest now */
        if (g_touch_raw >= 0) {
            struct input_event ev[32];
            ssize_t n;
            int any = 0, lifted = 0;
            while ((n = read(g_touch_raw, ev, sizeof ev)) > 0) {                /* evdev hands out whole events */
                any = 1;
                for (int k = 0; k < (int)(n / (ssize_t)sizeof ev[0]); k++) {
                    if (ev[k].type == EV_KEY && ev[k].code == BTN_TOUCH) lifted = ev[k].value == 0;
                    else if (ev[k].type == EV_ABS && ev[k].code == ABS_MT_TRACKING_ID) lifted = ev[k].value < 0;
                }
            }
            touched = any;
            if (any && bl_state) {
                last_activity = lv_tick_get();
                ui_backlight(ui_effective_brightness());
                bl_state = 0;
                if (g_touch) lv_evdev_forget(g_touch);   /* a whole tap may be waiting for LVGL: it only wakes */
                player_blanked = 0;   /* touch woke it; don't let the PW-10 poll re-restore */
                int saver = screen_current() == SCR_SAVER;   /* LVGL may still get this press: it would land on the screen below */
                if (saver) screen_back();
                if (touch_gate_on || saver) touch_gate_wake = lifted ? 0 : (lv_tick_get() - 1) | 1;   /* the waking touch never acts: wait for the lift (never 0, never ahead of now) */
                onboarding_woke_by_touch();                  /* once: the power button is the pocket lock */
            } else if (touch_gate_wake && lifted) touch_gate_wake = 0;
        }
        if (kbinput_active() || ma_pairing_shown()) last_activity = lv_tick_get();   /* typing / a pairing code on screen: stay lit */
        if (g_wake_req) {                                   /* something needs to be seen now (MA Sendspin pairing code) */
            g_wake_req = 0;
            last_activity = lv_tick_get();
            /* Lock on Timeout: a player lock leaves touch asleep, so a lit screen would ignore taps: unlock it too.
             * player_blanked stays set, so the PW-10 poll puts diskOS's brightness back over the player's own level. */
            int unlocking = player_blanked && simple_cfg_get_int("lock_on_timeout", 0)
                && read_int_file("/sys/class/backlight/backlight/brightness") == 0 && player_power_press() == 0;
            if (bl_state) {
                ui_backlight(ui_effective_brightness());
                bl_state = 0;
                player_blanked = unlocking;
            }
            if (screen_current() == SCR_SAVER) screen_back();
        }
        {   /* Idle power-off (issue #17): only "idle" when playing music locally and nothing is playing. A working mode
             * other than Playback (USB DAC, Bluetooth DAC, BT streaming, AirPlay, USB storage) is the Disc in use
             * without a song of its own moving, and a Disc on external power (plugged in, or charging) is on purpose:
             * neither powers off. */
            int busy = playing || ma_playing() || discshelf_busy() || ui_get_source_mode() != 0 || usage_charging() || usage_plugged_in() == 1;
            power_tick(last_activity, busy);
        }   /* Sendspin: AirPlay playback the player may not report */   /* After all input is consumed (a pending touch must win the race): SD-safe shutdown, diskOS idle power-off, temperature notice */
        int in_saver = (screen_current() == SCR_SAVER);
        /* a manual Sleep request ends the moment the panel is woken (we leave SCR_SAVER) */
        if (g_manual_sleep && !in_saver) g_manual_sleep = 0;
        int manual = g_manual_sleep;
        if (saver_timeout > 0 || manual || screenoff_extra > 0) {   /* Screensaver Off still lets Screen Off act */
            /* manual sleep runs its dim/off countdown from the tile tap, independent of the
             * (possibly disabled) auto-saver timer */
            uint32_t idle = manual ? lv_tick_elaps(g_manual_sleep_at) : lv_tick_elaps(last_activity);
            int past_dim = (saver_timeout > 0 && idle > (uint32_t)saver_timeout*1000);
            /* auto-enter only in timeout mode. The Sleep tile already opened SCR_SAVER (manual).
             * Gate on bl_state==0: enter only from the fully-lit state. Once dimmed (1) or off (2)
             * we never (re-)enter - after full-off we deliberately LEAVE the saver (below), and
             * re-entering each loop would churn screen_show and revive saver animation behind a
             * dark panel. */
            if (past_dim && !in_saver && bl_state == 0) {
                screen_show(SCR_SAVER);
                in_saver = 1;
            }
            /* dim once idle past the timeout (manual: immediately) */
            if ((in_saver || past_dim || manual) && bl_state == 0) {
                /* the GIF and the vinyl record stay at the user's brightness; everything else
                 * crushes to a low dim. bl_state still -> 1 so the screen-off timer powers the panel down. */
                int dim = ui_effective_brightness();
                if (dim > 6 && !(in_saver && saver_wants_bright())) dim = 6;
                ui_backlight(dim);
                bl_state = 1;
            }
            /* full off after the screen-off delay. Manual sleep uses the configured Screen Off
             * delay when set, else a 10s default so the tile actually powers the panel down. */
            uint32_t off_at = manual ? (uint32_t)(screenoff_extra > 0 ? screenoff_extra : 10)*1000
                                     : (uint32_t)(saver_timeout+screenoff_extra)*1000;
            /* Screensaver Off: nothing dims first, so the lit screen goes straight off Screen Off after the last touch */
            int straight_off = !manual && saver_timeout == 0 && bl_state == 0;
            if ((bl_state == 1 || straight_off) && (manual || screenoff_extra > 0) && idle > off_at) {
                ui_backlight(0);
                bl_state = 2;
                /* Lock on Timeout: the player locks itself (player_power_press). Only while it is unlocked: diskOS's
                 * own off leaves brightness alone, so brightness > 0 means unlocked; a press now would otherwise wake it. */
                if (simple_cfg_get_int("lock_on_timeout", 0) && !player_blanked
                   && read_int_file("/sys/class/backlight/backlight/brightness") > 0 && player_power_press() == 0)
                    lock_sent = lv_tick_get() | 1;
                /* screen fully off -> STOP the screensaver. Leaving SCR_SAVER: (a) satisfies "the
                 * saver stops when the screen turns off"; (b) pops back to the screen shown before
                 * the saver, so a later wake lands there, not on the saver; (c) makes saver_anim_cb
                 * a no-op (it self-gates on screen_current()==SCR_SAVER) so the analog seconds hand
                 * stops. SAVER transitions are instant (no slide) - one cheap repaint behind a dark
                 * panel. Guard on ==SCR_SAVER: a merely-dimmed non-saver screen has nothing to pop. */
                if (screen_current() == SCR_SAVER) screen_back();
            }
        }

        /* adaptive sleep: poll fast (5ms) while animating or finger-down for
         * responsiveness, otherwise let the CPU idle longer (30ms) to save power.
         * lv_timer_handler already returns a large 'wait' when nothing is pending. */
        /* screen fully off (pocket playback): pause the frequent polls + idle longer
         * so the loop wakes about once a second instead of ~33x/s. Derived from
         * bl_state each iteration so every wake path is covered. */
        /* A dark screen never acts on a touch: while it's off, or dimmed on anything but the screensaver (which
         * swallows its own waking tap), LVGL gets no touch at all; a touch only wakes it (the raw path above), and
         * the buttons listen again once that finger has lifted (or after 3 s, so touch can never stay dead). */
        if (g_touch) {
            /* what LVGL can't take now (dark screen, one screen sliding in) is not carried out later */
            if (touch_gate_on || lv_display_get_screen_prev(NULL)) lv_evdev_forget(g_touch);
            int gate = bl_state == 2 || (bl_state == 1 && screen_current() != SCR_SAVER);
            if (touch_gate_wake && lv_tick_elaps(touch_gate_wake) > 3000) touch_gate_wake = 0;
            int want_off = gate || touch_gate_wake;
            if (want_off != touch_gate_on) {
                touch_gate_on = want_off;
                if (!want_off) lv_indev_reset(g_touch, NULL);                   /* start clean: no half press left over */
                lv_indev_enable(g_touch, !want_off);
            }
        }
        polls_set_paused(bl_state == 2);
        int was_screen_off = g_screen_off;
        g_screen_off = (bl_state == 2);
        if (was_screen_off != g_screen_off) g_dark_brisk_at = lv_tick_get();
        if (was_screen_off && !g_screen_off) ui_clock_refresh();
        if (th_zune() && was_screen_off != g_screen_off) {
            zsaver_set_visible(!g_screen_off && screen_current() == SCR_SAVER);
            quicksettings_zune_visible(!g_screen_off && screen_current() == SCR_QUICK);
        }
        /* A's day/night appearance switches at an idle boundary, preserving the user's manual variant. */
        if (bl_state == 2 && theme_auto_supported() && (simple_cfg_get_int("theme_variant", 0) == 2) && !theme_outdoor()) {
            static uint32_t checked;
            uint32_t tick = lv_tick_get();
            if (!checked || lv_tick_elaps(checked) >= 60000) {
                checked = tick ? tick : 1;
                if (theme_variant() != !th_night_now()) ui_theme_reload("home");
            }
        }
        g_bl_idle = (bl_state >= 1);   /* prewarm worker reads this: only work while dimmed/off */
        int busy = lv_anim_count_running() > 0 || prev_ts == LV_INDEV_STATE_PRESSED;
        /* Rest (see ui_loop_wake): no finger down and a raw touch fd to wake on. Disc Shelf keeps the old cadence
         * (its tick applies network results), and so do frames waiting for a busy player. */
        int rest = bl_state != 2 && g_touch && g_touch_raw >= 0 && prev_ts != LV_INDEV_STATE_PRESSED && !touched && !lv_evdev_has_more(g_touch) &&
                   !lv_indev_get_scroll_obj(g_touch) && screen_current() != SCR_SHELF && !ipc_tx_waiting();
        if (bl_state != 2) {
            uint32_t cap = busy ? 5 : 30;
            if (wait > cap) wait = cap;
        }
        /* deep idle (panel off): dark_rest() sleeps REGARDLESS of any running animation. Nothing is
         * visible, so a stray infinite anim (e.g. a Wi-Fi/BT scan glyph left spinning, or the
         * saver's own motion) must not drop us to the 5ms 'busy' cap and spin the CPU at 200Hz -
         * that was the real reason "screen off" wasn't saving power. Wake stays reliable because
         * the raw evdev fd (drained every loop, above) holds a real finger-press in its kernel
         * queue across the sleep; we no longer rely on catching an LVGL press-edge. */
        if (rest) loop_rest();
        else if (bl_state == 2) dark_rest();
        else usleep(wait*1000);
    }
    return 0;
}
