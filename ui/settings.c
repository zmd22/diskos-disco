/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "gif_saver.h"
#include "saver_style.h"
#include "screenmgr.h"
#include "simple_theme.h"
#include "own_theme.h"
#include "null_theme.h"
#include "onboarding.h"
#include "quicksettings.h"
#include "home_shortcuts.h"
#include "screens.h"
#include "ma.h"
#include "fork_build.h"
#include "braun.h"
#include "theme.h"
#include "classic.h"
#include "curvelist.h"
#include "orbit.h"
#include "theme_kit.h"
#include "config.h"
#include "discfw.h"
#include "anim.h"
#include "musicdb.h"
#include "fwcaps.h"
#include "version.h"
#include "md5.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/reboot.h>
#include <pthread.h>
#include <stdatomic.h>
#include "command_spawn.h"
#include "sdio.h"
#include "art.h"
#include "scanner.h"
#include "sonic.h"
#include "power.h"
#include "system.h"
#include "ota.h"
#include "controls.h"
#include "i18n.h"
#include "netart.h"
#include "disco.h"
#include "disco_home.h"
#include "eqcustom.h"
#include "main.h"
#include "settings.h"
#include "ui.h"
#include "zune_dial.h"
#include "modes.h"

/* Killed children are always collected, so none is left a zombie: kill_and_reap() waits up to 300 ms (a SIGKILLed
 * child normally exits at once), and anything still unreaped (e.g. stuck in kernel I/O) is parked and swept by a
 * small self-deleting timer until it has been collected - also after the restart attempt that killed it has ended. */
#define RST_REAP_MAX 8
static pid_t g_rst_reap[RST_REAP_MAX];
static lv_timer_t *g_rst_reaper;
static int rst_reap_sweep(void) {                     /* returns how many are still parked */
    int left = 0;
    for (int i = 0; i < RST_REAP_MAX; i++)
        if (g_rst_reap[i] > 0) {
            pid_t w = waitpid(g_rst_reap[i], NULL, WNOHANG);
            if (w == g_rst_reap[i] || (w < 0 && errno == ECHILD)) g_rst_reap[i] = 0;
            else left++;
        }
    return left;
}
static void rst_reaper_cb(lv_timer_t *t) {
    if (rst_reap_sweep() == 0) {
        lv_timer_delete(t);
        g_rst_reaper = NULL;
    }
}
/* Free parking slots after a sweep. Every caller that may later kill children checks it has enough before forking,
 * so kill_and_reap() can always park - a killed child is never forgotten unreaped. */
static int rst_reap_free(void) {
    rst_reap_sweep();
    int n = 0;
    for (int i = 0; i < RST_REAP_MAX; i++) if (g_rst_reap[i] <= 0) n++;
    return n;
}
static void kill_and_reap(pid_t p) {
    if (p <= 0) return;
    kill(-p, SIGKILL);
    kill(p, SIGKILL);
    for (int k = 0; k < 30; k++) {
        pid_t w = waitpid(p, NULL, WNOHANG);
        if (w == p || (w < 0 && errno == ECHILD)) return;
        usleep(10000);
    }
    for (int i = 0; i < RST_REAP_MAX; i++) if (g_rst_reap[i] <= 0) {
        g_rst_reap[i] = p;
        break;
    }
    if (!g_rst_reaper) g_rst_reaper = lv_timer_create(rst_reaper_cb, 1000, NULL);
}

/* Run a shell command as a bounded child in its own process group, and never blocking-reap it: a child
 * stuck in kernel I/O must not be able to hold the UI thread - or a restart - even for a moment. */
static void bounded_detached(const char *cmd, int ms) {
    pid_t p = 0;                                   /* posix_spawn, not fork(): a fork of the big UI can fail for memory */
    char *argv[] = { "/bin/sh", "-c", (char *)cmd, NULL };
    if (command_spawn(&p, argv) != 0 || p <= 0) return;
    for (int i = 0; i < ms/100; i++) {
        if (waitpid(p, NULL, WNOHANG) == p) return;
        usleep(100000);
    }
    kill_and_reap(p);
}

/* ---- setting model ------------------------------------------------------ */
typedef enum { ST_TOGGLE, ST_SLIDER, ST_CYCLER, ST_READONLY, ST_ACTION, ST_CHOICE } st_type_t;   /* CHOICE: pick from a list */

typedef struct setting_s {            /* which page a row is on, and where: LAYOUT in settings_display.h */
    const char *label;
    st_type_t   type;
    const char *cfg_key;
    int         min, max, step;            /* slider */
    const char *const *opts;
    int nopts;    /* cycler */
    const char *ro_val;                    /* readonly */
    void (*apply)(int v);                  /* optional apply hook / decode seam */
    int  def;
    const char *desc;                      /* detail-page description */
    const char *const *opt_descs;          /* per-option descriptions (cyclers) */
} setting_t;

/* apply hooks (decode seams live in main.c) */

static const char *accent_disabled_reason(void) {
    if (th_braun()) return "Braun keeps its orange: it marks what is on.";
    return "Null uses fixed colour schemes. Choose a colour scheme in Colours instead of a custom accent.";
}
static void apply_open_colorpick(int v) {
    (void)v;
    if (th_null() || th_braun()) {
        ui_toast(accent_disabled_reason());
        return;
    }
    colorpick_open();
}   /* seed sliders from cfg + open */
static void apply_debug_mode(int v) {
    (void)v;
    debug_open();
}           /* Settings -> System -> Debug Mode */
static void apply_artcache(int v) {
    ui_set_prewarm_mode(v);
}   /* every mode preloads album covers; the mode picks the per-track sweep */

static void apply_swipe(int v) {
    ui_apply_swipe_thresh(v);
}   /* live; persisted on slider release */
static void apply_anim(int v) {
    screen_set_anim(v);
}
static void apply_weather(int v) {
    weather_set_enabled(v);
}
static void apply_mode(int v) {
    if (ui_book_active()) return;
    ui_set_workmode(v);
}   /* an active book stays in Single; cfg still updates for later music */
/* audio cluster: v<0 = "System default" (unmanaged) -> ui_set_* no-ops, leaving the player's
 * own state untouched. A real value sends the live command; persistence is via cfg + the
 * player-ready re-apply in main.c (ui_reapply_audio). */
static void apply_dre(int v) {
    ui_set_dre(v);
}
static void apply_replay_gain(int v) {
    ui_set_replay_gain(v);
}
static void apply_gain(int v) {
    ui_set_gain(v);
}
static void apply_dac_filter(int v) {
    ui_set_dac_filter(v);
}
static void apply_gapless(int v) {
    ui_set_gapless(v);
}
#ifdef DISKOS_TEST_OUTPUTS
static void apply_spdif(int v) {
    ui_set_output(v);
}   /* SPDIF: stock toggle form: pause -> silent -> 0666 -> 0657 8 -> resume (modes.c); the toggle then mirrors the real route */
#endif
static void apply_memory(int v) {
    ui_set_memory(v);
}
static void apply_maxvol(int v) {
    ui_set_maxvol(v);
}
static void apply_balance(int v) {
    ui_set_balance(v);
}
static void apply_time(int v) {
    (void)v;
    ui_clock_refresh();
}
static void apply_sleep(int idx) {
    static const int M[] = {0, 15, 30, 45, 60, 90};
    ui_set_sleep_timer((idx >= 0 && idx < 6) ? M[idx] : 0);
}
static void apply_np_style(int v) {
    ui_set_np_style(v);
}
/* Theme settings apply by re-launching the UI (palette + Outdoor backlight are read at startup). set_val has already
 * saved the new value; if the reload is refused (a library scan is running) the old value goes back, and the detail
 * view is rebuilt after this event finishes (it cannot be deleted from inside its own switch/button callback). */
static int g_set_prev;                                  /* the value set_val replaced */
static void detail_refresh_async(void *u) {
    (void)u;
    setting_detail_refresh();
}
/* Settings that re-launch the interface say so first (the same words everywhere), then restart a moment later so the
 * message is seen. Several quick taps on one row restart once, with the last choice. */
static lv_timer_t *g_reload_tm;
static char g_reload_key[32];
static int g_reload_prev;
static void reload_go(lv_timer_t *t) {
    (void)t;
    g_reload_tm = NULL;
    if (ui_theme_reload("settings") == 0) return;        /* not reached on success: the exec replaced us */
    simple_cfg_set_int(g_reload_key, g_reload_prev);
    lv_async_call(detail_refresh_async, NULL);
}
static void theme_reload_or_revert(const char *key) {
    if (g_reload_tm && !strcmp(g_reload_key, key)) {
        lv_timer_reset(g_reload_tm);
        return;
    }
    if (g_reload_tm) {
        lv_timer_delete(g_reload_tm);
        g_reload_tm = NULL;
    }
    snprintf(g_reload_key, sizeof g_reload_key, "%s", key);
    g_reload_prev = g_set_prev;
    ui_toast("Restarting the screen - your music keeps playing");
    g_reload_tm = lv_timer_create(reload_go, !strcmp(key, "theme_preset") ? 200 : 900, NULL);
    if (g_reload_tm) lv_timer_set_repeat_count(g_reload_tm, 1);
    else reload_go(NULL);
}
static void apply_appearance(int v) {
    (void)v;
    theme_reload_or_revert("theme_variant");
}
static void apply_backlight(int v) {
    (void)v;
    theme_reload_or_revert("classic_backlight");
}
static void apply_classic_bars(int v) {
    (void)v;
    classic_np_bars_apply();
}
static void apply_outdoor(int v) {
    (void)v;
    theme_reload_or_revert("outdoor");
}
static void apply_theme_preset(int v) {
    (void)v;
    theme_reload_or_revert("theme_preset");
}
static void apply_simple_background(int v) {
    (void)v;
    theme_reload_or_revert("simple_background");
}
/* Font Size and Language change every screen's text: like a theme change, the UI re-launches and re-reads them */
static void apply_np_font(int v) {
    (void)v;
    theme_reload_or_revert(th_simple() ? "simple_track_font" : "np_font");
}
static void apply_font_size(int v) {
    (void)v;
    theme_reload_or_revert("font_size");
}
static void apply_language(int v) {
    (void)v;
    theme_reload_or_revert("language");
}

static void rescan_go(void) {
    ui_rescan_library();
}
static void apply_autotag(int v) {
    (void)v;
}
static void apply_bt_aptx(int v) {
    bt_aptx_setting_changed(v);
}   /* bt.c: puts the files in place / says it's off */
static void apply_bt_codec(int v) {
    (void)v;
    bt_codec_setting_changed();
}   /* bt.c: skipped codecs get another chance */
static void apply_bt_codec_dfw(int v) {
    (void)v;
    bt_dfw_codec_changed();
}
static void apply_mpd_net(int v) {
    if (ON_DISCFW) discfw_mpd_net(v);
}
static void apply_zune_main(int v) {
    (void)v;
    home_shortcuts_refresh();
}
static void apply_upnext(int v) {
    (void)v;
    home_shortcuts_refresh();
}

/* ---- Date & Time (parity with stock: automatic time switch, set by hand, time zone) ---------------------------- */
static void apply_auto_time(int v) {
    if (mdb_sysconfig_set_auto_time(v) != 0) {           /* the player may hold its database: put the switch back */
        simple_cfg_set_int("auto_time", g_set_prev);
        ui_toast("Couldn't change it - try again");
        lv_async_call(detail_refresh_async, NULL);
        return;
    }
    if (ON_DISCFW) {                                       /* discfw does the syncing, straight away */
        discfw_set("time.ntp", v);
        return;
    }
    ui_toast("Applies after the next restart");        /* the player reads it only when it starts (see musicdb.c) */
}
/* Artists grouping (stock "Artist / Album Artist", ARTIST_CLASS_TYPE via 0648): the player owns the value (mirrored
 * at startup); a send that fails puts the choice back so the menu never shows a grouping the player isn't using. */
static void apply_artist_class(int v) {
    if (ui_set_artist_class(v) != 0) {
        simple_cfg_set_int("artist_class", g_set_prev);
        ui_toast("Couldn't change it - try again");
        lv_async_call(detail_refresh_async, NULL);
    }
}
/* Play Through Folders (stock FOLDER_JUMP via 0687): the player owns the value (mirrored at startup); a failed send
 * puts the switch back. */
static void apply_folder_jump(int v) {
    if (ui_set_folder_jump(v) != 0) {
        simple_cfg_set_int("folder_jump", g_set_prev);
        ui_toast("Couldn't change it - try again");
        lv_async_call(detail_refresh_async, NULL);
    }
}
/* Charging optimization (stock 0808, SYSCONFIG.CHARGE_PROTECT): the player owns it (mirrored at startup, power.c); a
 * failed send puts the choice back. Idle Power-off has NO apply hook on purpose: diskOS runs that timer itself (power.c)
 * and keeps the player's own idle power-off (0664) off, because the player's path powers off without syncing the card. */
/* Screen Rotation and the volume keys' actions (stock 0646 / 0820-0822, controls.c): the player stores them; a refused
 * send puts the choice back so the menu never shows what the player isn't using. */
static void apply_screen_rot(int v) {
    if (ui_set_screen_rot(v) != 0) {
        simple_cfg_set_int(CTL_CFG_ROT, g_set_prev);
        ui_toast("Couldn't change it - try again");
        lv_async_call(detail_refresh_async, NULL);
    } else if (ctl_rotation_pending())
        simple_cfg_set_int(CTL_CFG_ROT, g_set_prev);   /* stored only when the user taps Keep (controls.c); the row keeps the old one till then */
}
static void key_act_apply(int key, const char *cfg_key, int v) {
    if (ui_set_volume_key(key, v) != 0) {
        simple_cfg_set_int(cfg_key, g_set_prev);
        ui_toast("Couldn't change it - try again");
        lv_async_call(detail_refresh_async, NULL);
    }
}
static void apply_key_single(int v) {
    key_act_apply(CTL_KEY_SINGLE, "key_single", v);
}
static void apply_key_double(int v) {
    key_act_apply(CTL_KEY_DOUBLE, "key_double", v);
}
static void apply_key_long(int v) {
    key_act_apply(CTL_KEY_LONG, "key_long", v);
}
static void apply_charge_protect(int v) {
    if (power_apply_charge(v) != 0) {
        simple_cfg_set_int("charge_protect", g_set_prev);
        ui_toast("Couldn't change it - try again");
        lv_async_call(detail_refresh_async, NULL);
    }
}
/* discfw's charging settings (Battery & power > Charging). discfw keeps them, so a change made elsewhere shows here too:
 * settings_charge_tick copies its values into the config, which is what the rows read. */
#define CHARGE_ONCE "charge_once"                      /* never saved: discfw forgets it when the cable comes out */
static const int CHARGE_HEAT[] = { 0, 40, 45, 50 };    /* degrees C, in the order of OPT_CHEAT */
#define N_CHEAT ((int)(sizeof CHARGE_HEAT / sizeof *CHARGE_HEAT))
static void charge_sent(const char *key, int rc) {
    if (rc == 0) return;
    simple_cfg_set_int(key, g_set_prev);
    ui_toast("Couldn't change it - try again");
    lv_async_call(detail_refresh_async, NULL);
}
static void apply_charge_limit(int v) {
    int rc = discfw_set("battery.limit", v);
    if (rc == 0) power_apply_charge(v < 100);          /* FiiO's switch, for a Disc that goes back to its firmware */
    charge_sent("charge_limit", rc);
}
static void apply_charge_gentle(int v) {
    charge_sent("charge_gentle", discfw_send("set battery.current %s", v ? "reduced" : "normal"));
}
static void apply_charge_heat(int v) {
    charge_sent("charge_heat", discfw_set("battery.temp_max", v > 0 && v < N_CHEAT ? CHARGE_HEAT[v] : 0));
}
static int is_charge_once(const setting_t *s);
static int charge_once_get(void) {
    discfw_battery_t b;
    return discfw_battery(&b) && b.powered && b.skip;
}
static void charge_once_set(int on) {
    discfw_battery_t b;
    if (simple_cfg_get_int("charge_limit", 100) >= 100) ui_toast("Already charges to 100%");
    else if (!discfw_battery(&b) || !b.powered) ui_toast("Plug in the charger first");
    else if (discfw_charge_once(on) != 0) ui_toast("Couldn't change it - try again");
}
void settings_charge_tick(void) {
    discfw_charge_t c;
    if (!discfw_take_charge(&c)) return;
    /* The first start with these settings. A limit switched on under FiiO's firmware never reached discfw. */
    if (simple_cfg_get_int("charge_limit", -1) < 0 && c.limit >= 100 && simple_cfg_get_int("charge_protect", 0)) {
        if (discfw_set("battery.limit", 80) != 0) return;   /* asked again when the link is back */
        c.limit = 80;
    }
    int heat = 0;
    if (c.temp_max > 0) for (heat = 1; heat < N_CHEAT - 1 && CHARGE_HEAT[heat] < c.temp_max; heat++) {
        }
    cfg_begin();
    if (simple_cfg_get_int("charge_limit", -1) != c.limit) simple_cfg_set_int("charge_limit", c.limit);
    if (simple_cfg_get_int("charge_gentle", -1) != c.gentle) simple_cfg_set_int("charge_gentle", c.gentle);
    if (simple_cfg_get_int("charge_heat", -1) != heat) simple_cfg_set_int("charge_heat", heat);
    if (cfg_commit()) fprintf(stderr, "settings: charging settings not saved\n");
}
static void apply_hide_dups(int v) {
    mdb_set_hide_dups(v);
    library_refresh();
}
/* Track Numbers: album song lists show each song's track number (stock "TRACK_DISPLAY", drawn by diskOS) */
static void apply_track_numbers(int v) {
    ui_set_track_display(v);
    library_refresh();
}
/* Online Album Art (stock "Online cover", done by diskOS - netart.c): on tries the current song now; off drops any
 * queued lookup and redraws the current cover without an online picture */
static void apply_online_art(int v) {
    if (!v) netart_cancel();
    ui_art_redo();
}
static void apply_open_datetime(int v) {
    (void)v;
    screen_show(SCR_DATETIME);
}
/* Time Zone: "Automatic" leaves the zone to the player (looked up online when Wi-Fi connects, with Automatic Time
 * on); any other entry copies that zone's rules to /usr/data/localtime (what /etc/localtime points at, for every
 * process), atomically, then re-launches the UI so its clock uses them. */
static const char *const TZ_LABEL[] = { "Automatic", "UTC", "London", "Paris / Berlin", "Athens / Helsinki",
    "Moscow", "Cairo", "Johannesburg", "Dubai", "Karachi", "India", "Bangkok / Jakarta", "China / Singapore",
    "Hong Kong", "Tokyo", "Seoul", "Perth", "Adelaide", "Darwin", "Brisbane", "Sydney / Melbourne", "Hobart",
    "Auckland", "Honolulu", "Anchorage", "Los Angeles", "Denver", "Phoenix", "Chicago", "Mexico City", "New York",
    "Toronto", "Sao Paulo", "Buenos Aires" };
static const char *const TZ_ZONE[] = { NULL, "UTC", "Europe/London", "Europe/Berlin", "Europe/Athens",
    "Europe/Moscow", "Africa/Cairo", "Africa/Johannesburg", "Asia/Dubai", "Asia/Karachi", "Asia/Kolkata",
    "Asia/Bangkok", "Asia/Shanghai", "Asia/Hong_Kong", "Asia/Tokyo", "Asia/Seoul", "Australia/Perth",
    "Australia/Adelaide", "Australia/Darwin", "Australia/Brisbane", "Australia/Sydney", "Australia/Hobart",
    "Pacific/Auckland", "Pacific/Honolulu", "America/Anchorage", "America/Los_Angeles", "America/Denver",
    "America/Phoenix", "America/Chicago", "America/Mexico_City", "America/New_York", "America/Toronto",
    "America/Sao_Paulo", "America/Argentina/Buenos_Aires" };
#define TZ_COUNT ((int)(sizeof TZ_LABEL / sizeof TZ_LABEL[0]))
_Static_assert(sizeof TZ_LABEL / sizeof TZ_LABEL[0] == sizeof TZ_ZONE / sizeof TZ_ZONE[0], "time zone tables");
/* write n bytes over /usr/data/localtime: temp + fsync + rename + directory fsync */
static int tz_write(const unsigned char *buf, size_t n) {
    const char *tmp = "/usr/data/localtime.diskos-tmp", *dst = "/usr/data/localtime";
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int ok = write(fd, buf, n) == (ssize_t)n && fsync(fd) == 0;
    if (close(fd) != 0) ok = 0;
    if (!ok || rename(tmp, dst) != 0) {
        unlink(tmp);
        return -1;
    }
    int dfd = open("/usr/data", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) {
        fsync(dfd);
        close(dfd);
    }
    return 0;
}
static size_t tz_read(const char *path, unsigned char *buf, size_t cap) {   /* 0 = unreadable, too big, or not TZif */
    FILE *in = fopen(path, "rb");
    if (!in) return 0;
    size_t n = fread(buf, 1, cap, in);
    int more = fgetc(in) != EOF;
    fclose(in);
    return (more || n < 44 || memcmp(buf, "TZif", 4)) ? 0 : n;
}
/* Install a zone. This firmware keeps the RTC in LOCAL time and every UI start reloads the clock from it (hwclock -s),
 * so the RTC is rewritten in the new zone's local time straight away (hwclock -w, bounded); if that fails the old
 * zone goes back - a relaunch would otherwise read the old local time as the new zone's and shift the clock by the
 * zones' difference (device-verified 2026-09-26: +10 h going Sydney -> UTC without it). */
static int tz_install(const char *zone) {
    if (ON_DISCFW) return discfw_send("set time.zone %s", zone);   /* discfw keeps the clock in UTC and saves it itself */
    static unsigned char nbuf[65536], obuf[65536];
    char src[160];
    snprintf(src, sizeof src, "/usr/share/zoneinfo/%s", zone);
    size_t n = tz_read(src, nbuf, sizeof nbuf);
    if (!n) return -1;
    size_t on = tz_read("/usr/data/localtime", obuf, sizeof obuf);
    if (tz_write(nbuf, n) != 0) return -1;
    char *a[] = { "hwclock", "-w", NULL };
    if (ui_run_bounded(a, 4000) != 0) {
        if (on) tz_write(obuf, on);                     /* back to the zone the RTC still matches */
        return -1;
    }
    return 0;
}
static void apply_timezone(int v) {
    if (v > 0 && v < TZ_COUNT && tz_install(TZ_ZONE[v]) != 0) {
        simple_cfg_set_int("tz_idx", g_set_prev);
        ui_toast("Couldn't set the time zone");
        lv_async_call(detail_refresh_async, NULL);
        return;
    }
    theme_reload_or_revert("tz_idx");                  /* the UI re-reads the zone rules at start */
}
/* Smart Playlists (sonic.h): the switch, and the scan's own row */
static void smart_rows_async(void *u);
static void apply_smart_on(int v) {
    library_refresh();                                 /* its entry comes and goes */
    if (v) ui_toast(simple_cfg_get_int("smart_charging", 1) && usage_plugged_in() != 1 ? "Experimental\nSongs are scanned while charging" : "Experimental\nScanning your songs");
    lv_async_call(smart_rows_async, NULL);             /* the rows below it */
}
static void apply_sound_scan(int v) {
    (void)v;
    sonic_status_t s;
    sonic_status(&s);
    if (s.state != SONIC_DONE) sonic_pause(!sonic_paused());
    char state[64], detail[96];
    sonic_status_text(state, sizeof state, detail, sizeof detail);
    if (sonic_paused() || s.state == SONIC_PAUSED) snprintf(state, sizeof state, "%s", sonic_paused() ? "Scan paused" : "Scan goes on");
    if (detail[0]) snprintf(state + strlen(state), sizeof state - strlen(state), "\n%.40s", detail);
    ui_toast(state);
}
static void apply_rescan(int v) {
    (void)v;
    if (scanner_active()) {
        scanner_abort();
        return;
    }
    fileops_confirm("Rescan library?", "Looks for new and changed music", "Rescan", rescan_go);
}
static void do_shutdown(void) {
    ui_power_off();
}
static void apply_shutdown(int v) {
    (void)v;
    fileops_confirm("Shut down player?", "Switches the player off", "Shut down", do_shutdown);
}
static void import_tick(lv_timer_t *t) {
    int n = 0;
    if (mdb_import_step(&n)) return;
    lv_timer_delete(t);
    char b[48];
    if (n < 0) snprintf(b, sizeof b, "Library busy - try again");
    else if (!n) snprintf(b, sizeof b, "No new playlists found");
    else       snprintf(b, sizeof b, "Imported %d playlist%s", n, n == 1 ? "" : "s");
    ui_toast(b);
}
static void apply_import_m3u(int v) {
    (void)v;
    if (scanner_active()) ui_toast("Wait for the scan to finish");
    else if (!sd_io_allowed()) ui_toast("SD card is not ready");
    else if (mdb_import_start("/tmp/sdcard") != 0) ui_toast("Already looking for playlists");    /* every folder on the card, like stock V2.57 */
    else {
        lv_timer_create(import_tick, 50, NULL);
        ui_toast("Looking for playlists...");
    }
}
static void apply_wifi(int v) {
    (void)v;
    wifi_open();
}   /* opens SCR_WIFI */
static void apply_volkeys_group(int v);                   /* Settings > System > Volume Keys */
static void apply_ma_group(int v);                        /* Settings > Connectivity > Sendspin */
static void apply_ma_on(int v) {
    ma_set_on(v);
}
static void apply_ma_server(int v) {
    (void)v;
    ma_edit_server();
}
static void apply_ma_name(int v) {
    (void)v;
    ma_edit_name();
}
static void apply_ma_unpaired(int v) {
    (void)v;
    ma_unpaired_changed();
}
static void apply_ma_pair(int v) {
    (void)v;
    ma_pair_code();
}
static void apply_ma_token(int v) {
    (void)v;
    ma_show_token();
}
static void apply_ma_forget(int v) {
    (void)v;
    ma_forget_servers();
}

static void apply_workmode(int v) {
    (void)v;
    modes_open();
}
static void apply_eq_custom(int v) {
    (void)v;
    screen_show(SCR_EQ);
}  /* shared Equalizer screen, including user profiles */
static void apply_disco_menu(int v) {
    (void)v;
    disco_menu_open();
}     /* Disco theme only */
static void apply_null_reload(int v) {
    (void)v;
    theme_reload_or_revert("null_palette");
}
static void apply_null_qs_layout(int v) {
    (void)v;
    null_qs_build();
}
static void apply_null_live(int v) {
    (void)v;
    null_options_changed();
}
static const char *OPT_LIBRARY_SEEK[] = {"A-Z keys", "A-Z wheel"};
static const char *OPT_NULLFONTS[] = {"Original", "Jersey", "Handjet", "Matrix"};
static const char *OPT_NULLQS[] = {"Text", "Icons"};
static const char *OPT_NULLPAL[] = {"Cyan / Yellow", "Red / Lime", "Matrix"};
static const char *OPT_NULLTEXT[] = {"Center", "Left"};
static const char *OPT_NULLBG[] = {"Black", "Dark cover", "Pixel cover"};
static const char *OPT_NULLAUTO[] = {"Off", "5 seconds", "10 seconds", "30 seconds"};
static void apply_theme_settings(int v);
static void apply_sleep_settings(int v);
static void apply_bluetooth_connection(int v);
static void apply_grp_musicinfo(int v);
static void apply_own_music(int v) {
    (void)v;
    own_theme()->home_apply();
}
#define MIX_NAME(name, air, water) , name
static const char *OPT_TIDE_MIX[1 + THEME_TIDE_MIXES] = { "From the cover" TIDE_MIXES(MIX_NAME) };
static const char *OPT_PEEK_SCREEN[] = { "Middle", "Spotlight", "Curtain" };
static void apply_tide_mix(int v) {
    (void)v;
    if (theme_tide_mix_changed()) simple_accent_changed(0, 0);
}
/* a small tile with a mix's two colours, or stripes of several for the cover's. A picture in a round frame: the
 * water leaves those as they are, and a new pair does not repaint them. */
#define MIX_W 42
#define MIX_H 24
static lv_obj_t *tide_mix_tile(lv_obj_t *row, int mix) {
    static uint8_t px[1 + THEME_TIDE_MIXES][MIX_W * MIX_H * 4];
    static lv_image_dsc_t dsc[1 + THEME_TIDE_MIXES];
    static const uint8_t covers[] = {1, 3, 5, 8, 10, 12};
    lv_image_dsc_t *d = &dsc[mix];
    if (!d->data) {
        d->header.magic = LV_IMAGE_HEADER_MAGIC;
        d->header.cf = LV_COLOR_FORMAT_XRGB8888;
        d->header.w = MIX_W;
        d->header.h = MIX_H;
        d->header.stride = MIX_W * 4;
        d->data_size = sizeof px[mix];
        for (int y = 0; y < MIX_H; y++) for (int x = 0; x < MIX_W; x++) {
            uint32_t air, water;
            int n = (int)sizeof covers;
            theme_tide_pair(mix ? THEME_TIDE_PAIRS + mix - 1 : covers[x * n / MIX_W], &air, &water);
            uint32_t c = mix ? (x < MIX_W / 2 ? air : water) : x * n / MIX_W % 2 ? water : air;
            uint8_t *p = px[mix] + (y * MIX_W + x) * 4;
            p[0] = (uint8_t)c;
            p[1] = (uint8_t)(c >> 8);
            p[2] = (uint8_t)(c >> 16);
            p[3] = 255;
        }
        d->data = px[mix];
    }
    lv_obj_t *rim = lv_obj_create(row);                                 /* so a half in the row's own colour has an edge */
    lv_obj_remove_style_all(rim);
    lv_obj_remove_flag(rim, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(rim, MIX_W + 4, MIX_H + 4);
    lv_obj_align(rim, LV_ALIGN_LEFT_MID, 16, 0);
    lv_obj_set_style_radius(rim, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(rim, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(rim, LV_OPA_COVER, 0);
    kit_bare(rim);
    lv_obj_t *frame = lv_obj_create(rim);
    lv_obj_remove_style_all(frame);
    lv_obj_remove_flag(frame, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(frame, MIX_W, MIX_H);
    lv_obj_center(frame);
    lv_obj_set_style_radius(frame, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(frame, true, 0);
    lv_obj_t *img = lv_image_create(frame);
    lv_image_set_src(img, d);
    return rim;
}
static void apply_clockinfo(int v) {
    (void)v;
    void null_clockinfo_apply(void);
    dhome_clockinfo_apply();
    null_clockinfo_apply();
}
static void apply_grp_immersive(int v);
static void apply_grp_textlayout(int v);
static void apply_grp_screenstandby(int v);
static void apply_grp_onlineextras(int v);
static void apply_grp_musicscreen(int v);
static void apply_grp_discocolours(int v);
static void apply_grp_discolayout(int v);
static void apply_disco_qs(int v) {
    (void)v;
    quicksettings_build();
}
static void apply_disco_qs_items(int v) {
    (void)v;
    disco_qs_menu_open();
}
static const char *OPT_QS_STYLE[] = {"List", "Arc"};
static void apply_grp_datetime(int v);
static void apply_grp_about(int v);
static void apply_howto(int v);
static void apply_grp_help(int v);
static void apply_hints(int v) {
    (void)v;
    onboarding_mode_changed();
}
static void apply_hints_reset(int v) {
    (void)v;
    ui_toast(onboarding_reset() < 0 ? "Couldn't save settings" : "Hints reset");
}
static const char *OPT_HINTS[] = {"Automatic", "On", "Off"};
static void apply_disco_clock(int v) {
    dhome_show_clock(v);
}
static void apply_disco_progress(int v) {
    (void)v;
    disco_progress_apply();
}
static void apply_disco_times(int v) {
    (void)v;
    dhome_times_apply();
}
static void apply_disco_sheen(int v) {
    (void)v;
    disco_sheen_apply();
}
static const char *OPT_DPROG[] = { "Disco", "Accent", "Off" };
static const char *OPT_DEQ[] = { "Disco", "Accent" };
static const char *OPT_DSHAPE[] = { "Linear", "Arc" };
static const char *OPT_DTAL[] = { "Centred", "Left" };
static const char *OPT_SIMPLE_BG[] = {"Plain", "Blur", "Cover"};
static const char *OPT_QSSTYLE[] = { "Classic", "Shade" };   /* QS style 1 and 2 (all themes) */
static const char *OPT_DSCROLL[] = { "Classic", "Straight", "Disco", "Wheel" };
static const char *OPT_DSIDE[] = { "Right", "Left" };
/* Side: pick with the arrows, then Apply (on the Side page) - the interface restarts with the hub (and everything around it) on that side */
static void apply_disco_side_ok(int v) {
    (void)v;
    int pick = simple_cfg_get_int("disco_side_pick", simple_cfg_get_int("disco_side", 0)), cur = simple_cfg_get_int("disco_side", 0);
    if (pick == cur) {
        ui_toast(cur ? "Already on the left" : "Already on the right");
        return;
    }
    g_set_prev = cur;
    simple_cfg_set_int("disco_side", pick);
    theme_reload_or_revert("disco_side");
}
static void side_apply_cb(lv_event_t *e) {
    (void)e;
    apply_disco_side_ok(0);
}
static const char *OPT_NAV_ACTION[] = { "Music screen", "Search", "Queue", "Up Next", "Shortcuts", "Quick Settings", "Volume", "Screen off", "Play/Pause", "Next track", "Nothing", "Shuffle!" };
_Static_assert(sizeof OPT_NAV_ACTION/sizeof *OPT_NAV_ACTION == DISCO_NAV_COUNT, "one label per menu action");
static const char *OPT_DHOLD[] = { "Immersive", "Favourite", "Nothing" };
static const char *OPT_DCTRL[] = { "Buttons", "Auto-hide", "Gestures" };
static void apply_disco_controls(int v) {
    (void)v;
    dhome_controls_apply();
    if (th_dunkel()) dhome_title_apply();                               /* Dunkel: Gestures has its own layout */
}
static const char *OPT_BRCTRL[] = { "Buttons", "Gestures" };
static const char *OPT_BRLAYOUT[] = { "Record", "Radio" };
static void apply_braun_np(int v) {
    (void)v;
    ui_braun_np_apply();
}   /* Braun Music: rebuilt live */
static void apply_disco_title(int v) {
    (void)v;
    dhome_title_apply();
}
static void apply_disco_hold(int v) {
    (void)v;
}
static const char *OPT_IMM_CONTROL[] = {"Duration", "Volume"};
static void apply_imm_control(int v) {
    (void)v;
    ui_imm_control_apply();
}
static const char *OPT_DIMM[] = { "Vinyl", "CD", "Cover" };
static void apply_imm(int v) {
    (void)v;
    ui_imm_style_apply();
}                       /* Immersive look and lyrics: applied at once */
static void apply_disco_eq(int v) {
    (void)v;
    eqcustom_style_apply();
}
static void apply_shortcuts(int v) {
    (void)v;
    screen_show(SCR_SCCONFIG);
}  /* opens the Shortcuts picker */

/* ---- Default-UI preference + Restart ------------------------------------- *
 * Boot model: the user picks a persistent default UI (diskOS or Stock) here;
 * holding Vol-Up at power-on boots the OTHER one for that boot. The boot hook
 * (fiio_init.sh) reads a flag file: /usr/data/boot_default_stock present => the
 * default is Stock; absent => the default is diskOS. We mirror the cycler value
 * to that flag so the choice persists across reboots. */
/* This is the user's route to the STOCK firmware, so it must not be able to hang. It used to shell out
 * to `touch|rm && sync`: a full filesystem sync can block indefinitely on a stuck device, and it ran
 * after the boot watchdog was already disarmed. Done natively now - create/remove the flag and fsync only
 * the directory holding it, which is what actually makes the choice durable - with no shell and no
 * global sync. Failure is reported rather than silently diverging from the shown setting. */
/* The write runs on its own small thread (no fork() of the big UI, no child that could look like "mq_ui" to the
 * watchdog): the UI waits at most ~3 s for it. A write stuck in storage I/O only parks that thread; until it ends, no
 * second one is started and the change is reported as failed. */
static _Atomic int g_bd_busy;                                       /* a writer thread is running */
static _Atomic int g_bd_res;                                        /* 0 running, 1 recorded, 2 failed */
static void *boot_default_writer(void *arg) {
    const char *flag = "/usr/data/boot_default_stock";
    int v = (int)(intptr_t)arg, r = 0;
    if (v == 1) {
        int fd = open(flag, O_WRONLY|O_CREAT|O_CLOEXEC, 0644);
        if (fd < 0) r = -1;
        else {
            if (fsync(fd) != 0) r = -1;
            if (close(fd) != 0) r = -1;
        }
    } else {
        if (unlink(flag) != 0 && errno != ENOENT) r = -1;
    }
    if (r == 0) {                                                     /* the directory entry durable too */
        int dfd = open("/usr/data", O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if (dfd < 0) r = -1;
        else {
            if (fsync(dfd) != 0) r = -1;
            if (close(dfd) != 0) r = -1;
        }
    }
    atomic_store(&g_bd_res, r == 0 ? 1 : 2);
    atomic_store(&g_bd_busy, 0);
    return NULL;
}
static void apply_boot_default(int v) {
    int ok = 0;
    if (!atomic_exchange(&g_bd_busy, 1)) {
        atomic_store(&g_bd_res, 0);
        pthread_t t;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&a, 64 * 1024);
        if (pthread_create(&t, &a, boot_default_writer, (void *)(intptr_t)v) != 0) atomic_store(&g_bd_busy, 0);
        else for (int i = 0; i < 30; i++) {                           /* ~3 s */
            int r = atomic_load(&g_bd_res);
            if (r) {
                ok = r == 1;
                break;
            }
            usleep(100000);
        }
        pthread_attr_destroy(&a);
    }
    if (!ok) ui_toast("Couldn't change boot UI");
}

static lv_obj_t *g_boot_modal;
static void boot_modal_close(void) {
    if (g_boot_modal) {
        lv_obj_delete_async(g_boot_modal);
        g_boot_modal = NULL;
    }
}
static lv_timer_t *g_rst_timer;
static void boot_cancel_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && !g_rst_timer) boot_modal_close();
}   /* no cancel once a restart is under way */
/* Restart: only reboots once every admitted SD writer has finished AND a full `sync` has SUCCEEDED; otherwise it
 * refuses, reopens card access and says so. (v1.1.3 withheld it: it gave the flush 2 s, then rebooted regardless.)
 * Runs as a timer state machine, so the UI never blocks while it waits. */
#define RESTART_WRITERS_MS 10000   /* admitted writers must drain within this */
#define RESTART_SYNC_MS    15000   /* and the flush must complete within this */
static int         g_rst_phase;    /* 0 = waiting for writers, 1 = waiting for sync */
static uint32_t    g_rst_t0;
static pid_t       g_rst_sync, g_rst_clock;
static pid_t spawn_detached(const char *cmd) {      /* own process group; posix_spawn (see bounded_detached) */
    pid_t p = 0;
    char *argv[] = { "/bin/sh", "-c", (char *)cmd, NULL };
    return command_spawn(&p, argv) == 0 ? p : -1;
}
static void stop_child(pid_t *p) {
    kill_and_reap(*p);
    *p = 0;
}
/* For diagnosis over SSH: cat /tmp/restart_last. tmpfs, so writing it can never block on the card it is about (the
 * restart did not happen, so it is still there); det names what failed with its own code, not a stale errno. */
static void restart_fail(const char *why, const char *det) {
    {
        FILE *f = fopen("/tmp/restart_last", "w");
        if (f) {
            fprintf(f, "%s: %s (phase %d, drained %d, %u ms)\n", why, det ? det : "-", g_rst_phase, ui_sd_quiesce_drained(), (unsigned)lv_tick_elaps(g_rst_t0));
            fclose(f);
        }
    }
    stop_child(&g_rst_sync);
    stop_child(&g_rst_clock);
    if (g_rst_timer) {
        lv_timer_delete(g_rst_timer);
        g_rst_timer = NULL;
    }
    ui_sd_quiesce_end();           /* reopen card access (readers + writers) if the card is still local */
    boot_modal_close();
    ui_toast(why);
}
static void restart_tick(lv_timer_t *t) {
    (void)t;
    rst_reap_sweep();
    if (g_rst_phase == 0) {
        if (ui_sd_quiesce_drained()) {                           /* every admitted reader AND writer has finished */
            g_rst_sync = spawn_detached("sync");
            if (g_rst_sync <= 0) {
                g_rst_sync = 0;
                restart_fail("Couldn't restart - try again", "sync could not be started");
                return;
            }
            g_rst_phase = 1;
            g_rst_t0 = lv_tick_get();
        } else if (lv_tick_elaps(g_rst_t0) >= RESTART_WRITERS_MS) {
            restart_fail("Couldn't restart - card busy, try again", "card readers/writers still busy");
        }
        return;
    }
    int st = 0;
    pid_t w = waitpid(g_rst_sync, &st, WNOHANG);
    if (w == g_rst_sync) {
        g_rst_sync = 0;
        if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
            char d[48];
            if (WIFEXITED(st)) snprintf(d, sizeof d, "sync exit %d", WEXITSTATUS(st));
            else snprintf(d, sizeof d, "sync killed by signal %d", WIFSIGNALED(st) ? WTERMSIG(st) : -1);
            restart_fail("Couldn't restart - card flush failed", d);
            return;
        }
        stop_child(&g_rst_clock);   /* the RTC save had the whole wait; a still-running one is stuck */
        if (ON_DISCFW && discfw_send("reboot") == 0) {      /* discfw saves the player state and unmounts first */
            lv_timer_delete(g_rst_timer);
            g_rst_timer = NULL;
            return;
        }
        reboot(RB_AUTOBOOT);        /* direct syscall: no shell, no PATH, no binary on disk */
        char d[48];
        snprintf(d, sizeof d, "reboot() refused, errno %d", errno);   /* read right after the call */
        bounded_detached("reboot", 5000);   /* only reached if the syscall was refused */
        restart_fail("Couldn't restart - try again", d);
        return;
    }
    if (lv_tick_elaps(g_rst_t0) >= RESTART_SYNC_MS) restart_fail("Couldn't restart - card busy, try again", "sync still running after 15 s");
}
static void boot_confirm_go(void);
static void boot_confirm_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) boot_confirm_go();
}
static void boot_confirm_go(void) {
    if (g_rst_timer) return;                         /* already restarting */
    if (rst_reap_free() < 3) {
        ui_toast("Couldn't restart - try again");
        return;
    }   /* sync + clock + reboot fallback */
    /* Stop our own SD work: closing admission alone is not enough - a scan holds one lease for its whole walk and
     * the prewarm decoder is non-cancellable, so both are stopped explicitly. Then wait for the rest to drain. */
    ui_sd_quiesce_begin();          /* closes sd_io leases AND sd_write_begin writers; storage_tick won't reopen them */
    scanner_abort();
    sonic_stop();
    art_kill_all();
    /* Save the (NTP-corrected) clock to the RTC alongside - the periodic save runs only every 5 min and the stock
     * player saves the RTC only on ITS power-off path. Best effort, its own process group, never waited on. */
    g_rst_clock = ON_DISCFW ? 0 : spawn_detached("hwclock -w 2>/dev/null");
    if (g_rst_clock < 0) g_rst_clock = 0;
    g_rst_phase = 0;
    g_rst_t0 = lv_tick_get();
    g_rst_timer = lv_timer_create(restart_tick, 100, NULL);
    if (!g_rst_timer) {
        restart_fail("Couldn't restart - try again", "no timer");
        return;
    }
    ui_toast("Restarting...");
}
static void boot_modal_pill(lv_obj_t *card, int x, const char *txt, theme_color_role_t col, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(card);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 108, 42);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, x, -16);
    lv_obj_set_ext_click_area(b, 4);   /* 42px pill -> ~50px touch target */
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    ui_on(b, cb, LV_EVENT_CLICKED, NULL, "settings.cb", UI_CORE);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, TF(UI_16), 0);
    lv_obj_set_style_text_color(l, theme_color(col), 0);
    lv_obj_center(l);
}
static const char *g_restart_note;   /* one-shot subtitle for the next restart modal (settings_restart_prompt) */
static void apply_restart(int v) {
    (void)v;
    if (th_zune()) {
        const char *n = g_restart_note;
        g_restart_note = NULL;
        char b[160];
        snprintf(b, sizeof b, "%s", n ? n : ON_DISCFW ? "the music stops while the disc restarts." : "boots your default ui. hold vol-up at power-on for the other one.");
        if (n) for (char *c = b; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        zune_confirm("restart now?", b, "cancel", "restart", boot_confirm_go);
        return;
    }
    boot_modal_close();
    g_boot_modal = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_boot_modal);
    lv_obj_set_size(g_boot_modal, 360, 360);
    lv_obj_center(g_boot_modal);
    lv_obj_set_style_bg_color(g_boot_modal, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_boot_modal, LV_OPA_70, 0);
    lv_obj_clear_flag(g_boot_modal, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_boot_modal, LV_OBJ_FLAG_CLICKABLE);                       /* absorb taps */
    ui_on(g_boot_modal, boot_cancel_cb, LV_EVENT_CLICKED, NULL, "settings.boot_cancel", UI_CORE);  /* tap outside = cancel */
    lv_obj_t *card = lv_obj_create(g_boot_modal);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 280, 184);
    lv_obj_center(card);
    lv_obj_set_style_radius(card, 18, 0);
    lv_obj_set_style_bg_color(card, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, "Restart now?");
    lv_obj_set_style_text_font(t, TF(UI_16), 0);
    lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 22);
    lv_obj_t *s = lv_label_create(card);
    lv_label_set_text(s, g_restart_note ? g_restart_note : ON_DISCFW ? "The music stops while the Disc restarts." : "Boots your default UI. Hold Vol-Up at power-on for the other one.");
    g_restart_note = NULL;
    lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s, 236);
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s, TF(UI_14), 0);
    lv_obj_set_style_text_color(s, TC(TEXT_MUTED), 0);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 50);
    boot_modal_pill(card, -58, "Cancel",  0xC7C7CC, boot_cancel_cb);
    boot_modal_pill(card,  58, "Restart", UI_RED, boot_confirm_cb);
}
/* write the backlight sysfs only (no config change) - used for transient dimming.
 * v==0 fully powers the panel backlight DOWN: writing brightness 0 alone leaves the
 * LED driver enabled at its minimum (screen looks black but the backlight glows), so
 * we also toggle bl_power (0 = FB_BLANK_UNBLANK on, 4 = FB_BLANK_POWERDOWN off). */
void ui_backlight(int v) {
    if (v < 0) v = 0;
    if (v > 40) v = 40;
    if (v > 0) {                     /* set target level first, then power on (no flash) */
        FILE *f = fopen("/sys/class/backlight/backlight/brightness", "w");
        if (f) {
            fprintf(f, "%d", v);
            fclose(f);
        }
        else  fprintf(stderr, "backlight brightness open failed: %s\n", strerror(errno));
    }
    FILE *p = fopen("/sys/class/backlight/backlight/bl_power", "w");
    if (p) {
        fprintf(p, "%d", v ? 0 : 4);
        fclose(p);
    }
    else  fprintf(stderr, "backlight bl_power open failed: %s\n", strerror(errno));
}
static void apply_brightness(int v) {
    if (v < 1) v = 1;
    ui_backlight(v);
    discfw_set("ui.brightness", v);                        /* the level discfw lights the screen with after the power button */
}
void settings_apply_startup(void) {
    apply_brightness(ui_effective_brightness());
    {
        int at = mdb_sysconfig_auto_time();              /* mirror the player's switch (it owns the value) */
        if (at >= 0 && at != simple_cfg_get_int("auto_time", 1)) simple_cfg_set_int("auto_time", at);
    }
    {
        int ac = mdb_artist_class_type();                 /* the player's Artist / Album Artist grouping (it owns it) */
        if (ac >= 0 && ac != simple_cfg_get_int("artist_class", 0)) simple_cfg_set_int("artist_class", ac);
        mdb_set_artist_mode(ac == 1);
        mdb_set_hide_dups(simple_cfg_get_int("hide_dups", 1));
    }                   /* unknown -> by artist, as the player's queue can't be matched */
    {
        int fj = mdb_sysconfig_folder_jump();             /* the player's Play Through Folders switch (it owns it) */
        if (fj >= 0 && fj != simple_cfg_get_int("folder_jump", 0)) simple_cfg_set_int("folder_jump", fj);
    }
    power_startup_mirror();        /* the player's own Idle poweroff / Charging optimization values */
    controls_startup_mirror();     /* the player's Screen rotation and volume-key actions */
    simple_cfg_set_int("sleep_idx", 0);   /* never auto-arm a sleep timer across reboots */
    if (!ON_DISCFW) apply_boot_default(simple_cfg_get_int("boot_default", 0));  /* keep the boot-hook flag in sync */
    /* Supply fork defaults only for absent preferences; upstream and user choices survive. */
    cfg_begin();
    if (!simple_cfg_get_int("np_poster_v1", 0)) {          /* this fork's Now Playing is the Poster style, once */
        if (simple_cfg_get_int("np_style", -1) < 0) simple_cfg_set_int("np_style", 2);
        simple_cfg_set_int("np_poster_v1", 1);
    }
    saver_style_migrate();
    if (!simple_cfg_get_int("accent_red_v1", 0)) {
        if (simple_cfg_get_int("accent_mode", -1) < 0) simple_cfg_set_int("accent_mode", 1);
        if (simple_cfg_get_int("accent_color", -1) < 0) simple_cfg_set_int("accent_color", UI_RED);
        simple_cfg_set_int("accent_red_v1", 1);
    }
    if (cfg_commit()) fprintf(stderr, "settings: fork defaults save failed\n");
    /* Tide, Blink and Peek take their colours from the cover and have no accent setting: one fixed for the other themes is not theirs */
    ui_set_accent_config(own_theme() ? 0 : simple_cfg_get_int("accent_mode", 1), simple_cfg_get_int("accent_color", UI_RED));
    apply_artcache(simple_cfg_get_int("artcache", 0));          /* prewarm off by default */
}

/* shared brightness API (used by Quick Settings too) - persists the value */
void ui_set_brightness(int v) {
    if (v < 1) v = 1;
    if (v > 40) v = 40;
    apply_brightness(v);
    simple_cfg_set_int("brightness", v);
}
int ui_get_brightness(void) {
    int v = simple_cfg_get_int("brightness", 16);
    return v < 1 ? 16 : v;   /* never 0/negative: wake paths pass this to ui_backlight,
                              * and 0 would power the panel DOWN while logically awake */
}
/* the level the screen actually runs at: full in Outdoor mode, else the user's. The user's own level stays saved
 * and comes back when Outdoor mode is turned off. */
int ui_effective_brightness(void) {
    return theme_outdoor() ? 40 : ui_get_brightness();
}
static void apply_brightness_row(int v) {
    if (!theme_outdoor()) apply_brightness(v);
}   /* Outdoor holds full */

static const char *const OPT_MODE[] = { "Sequential", "Shuffle", "Repeat One", "Repeat All", "Single" };
/* 0..10 = built-in presets; 11..20 = the ten user PEQ slots (USER1..USER10), edited in Custom EQ.
 * Index here maps 1:1 to STYLE_PRESET, so the cycler value is exactly what ui_apply_eq() selects. */
static const char *const OPT_EQ[]   = { "Off", "Jazz", "Rock", "R&B", "Hip-Hop", "Pop", "Dance", "Classical", "Retro", "Sibilance 1", "Sibilance 2",
                                        "USER1", "USER2", "USER3", "USER4", "USER5", "USER6", "USER7", "USER8", "USER9", "USER10" };
static const char *const OPT_SLEEP[] = { "Off", "15 min", "30 min", "45 min", "60 min", "90 min" };
static const char *const OPT_SLEEP_ACT[] = { "Pause", "Shut down" };
static const char *const OPT_IDLE_OFF[POWER_IDLE_N] = { "Off", "5 min", "10 min", "30 min", "60 min", "90 min", "120 min" };
static const char *const OPT_POWER[] = { "Off", "30 sec", "1 min", "2 min", "5 min" };  /* idx->TMAP secs in main.c */
static const char *const OPT_NPSTYLE[] = { "Cover", "Vinyl", "Poster", "Ring" };
static const char *const OPT_APPEARANCE[] = { "Dark", "Light", "Auto" };
static const char *const OPT_BACKLIGHT[] = { "White", "Grey", "Amber" };
static const char *const OPT_NPFONT[] = {"Original", "Inter Semibold", "Nunito Bold"};
static const char *const OPT_FONTSIZE[] = { "Small", "Medium", "Large" };
static const char *const OPT_ALBUMVIEW[] = { "List", "Wall", "Coverflow" };
#define GIF_SAVER_HELP "Add your own: Screensavers folder on the SD card."
static const char *const OPT_ZLOCK[] = { "Album Art", "Clock Only" };                 /* Zune lock screen (Figma 78) */
static const char *const OPT_ZLOCK_D[] = { "The cover, time and song while music plays.", "Always the big clock." };
static const char *const OPT_ZTINT[] = { "White", "All Accent", "Minutes", "Colon", "Hours" };
static const char *const OPT_BOOTDEF[] = { "diskOS", "Stock" };
static const char *const OPT_ARTCACHE[] = { "Covers only", "When Idle", "Idle & Charging" };

/* Public EQ preset name lookup (Quick Settings drawer toast, etc.); mirrors OPT_EQ indexing 0..20. */
const char *ui_eq_name(int i) {
    if (i >= 11 && i <= 20) {
        char key[24];
        snprintf(key, sizeof key, "eq_name%d", i);
        const char *name = simple_cfg_get_str(key, NULL);
        if (name && *name) return name;
    }
    return (i >= 0 && i < 21) ? OPT_EQ[i] : "Off";
}
/* audio cluster cyclers - all use min=-1 so the value can be "System default" (unmanaged) */
static const char *const OPT_DRE[]    = { "Off", "On" };
static const char *const OPT_AUTOTAG[] = { "Off", "On" };
static const char *const OPT_BTAPTX[] = { "Off", "On" };
static const char *const OPT_BTWQ[] = { "Off", "On" };
static const char *const OPT_REPLAYGAIN[] = { "Off", "Track", "Album" };
static const char *const OPT_GAIN[]   = { "Low", "High" };
static const char *const OPT_DFILTER[] = { "Fast LL", "Slow LL", "Slow PC", "Fast PC", "NOS", "Wideband" };
static const char *const OPT_MEMORY[] = { "Off", "Position", "Song" };
static const char *const OPT_SMART_SPEED[] = { "Background", "Full speed" };
static const char *const OPT_SMART_SPEED_D[] = { "Uses a quarter of one of the two processor cores.", "Uses whatever nothing else needs. Faster, warmer, more battery." };
static const char *const OPT_SMART_LEN[] = { "30 seconds", "1 minute", "Whole song" };
static const char *const OPT_SMART_LEN_D[] = { "From the middle of each song. The fastest.",
    "A little closer to the whole song. Takes twice as long.", "The most exact, and by far the slowest." };
static const char *const OPT_SMART_COUNT[] = { "20 songs", "30 songs", "50 songs", "100 songs" };
static const char *const OPT_CSPEED[] = { "Normal", "Gentle" };
static const char *const OPT_CSPEED_D[] = { "Up to 1.3 A.", "Up to 0.6 A: takes longer, stays cooler." };
static const char *const OPT_CHEAT[] = { "Off", "40\xC2\xB0""C", "45\xC2\xB0""C", "50\xC2\xB0""C" };
static const char *const OPT_ARTISTCLASS[] = { "By Artist", "By Album Artist" };
static const char *const OPT_ROTATION[] = { "Normal", "Turn 90", "Turn 180", "Turn 270" };   /* stock values 0..3 */
static const char *const OPT_VOLKEY[] = { "Switch Track", "Adjust Volume" };
static const char *const D_ARTCACHE[] = {
    "Preload album covers; decode track art only during playback (default).",
    "Preload covers and decode track art while idle. Pauses if the player gets hot.",
    "Preload covers; decode track art only while idle and charging. Pauses if hot.",
};

/* per-option descriptions for the cyclers (parallel to the OPT_ arrays) */
static const char *const D_MODE[] = {
    "Play through the list in order, then stop.",
    "Play tracks in a random order.",
    "Repeat the current track over and over.",
    "Loop the whole list when it ends.",
    "Play the current track once, then stop.",
};
static const char *const D_NPSTYLE[] = {
    "Album cover shown as a rounded square.",
    "Spinning vinyl record while a track plays.",
    "Full-cover Poster with the existing immersive record and lyrics view.",
};

static void apply_battery(int v) {
    (void)v;
    screen_show(SCR_USAGE);
}

static void apply_shared_navigation(int v);
static void apply_grp_charging(int v);
static void apply_grp_smart(int v);
static const setting_t TABLE[] = {
    {"Navigation", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_shared_navigation, 0, "Shared navigation preferences", NULL},
    {"Bluetooth", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_bluetooth_connection, 0, ON_DISCFW ? "Pair Bluetooth devices. Audio goes to connected headphones or speakers." :
      "Pair Bluetooth devices. Audio routes to connected headphones or speakers (SBC, beta).", NULL},
    {"Sleep timer", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_sleep_settings, 0, "", NULL},
    {"Theme settings", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_theme_settings, 0, "", NULL},
    {"Battery details", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_battery, 0, "Charge level and recorded listening/screen usage.", NULL},
    {"Main icon", ST_CHOICE, "zune_main", 0, 0, 0, zune_main_names, ZMAIN_COUNT, NULL, apply_zune_main, ZMAIN_UPNEXT, "Tap the edge icon on the main menu.", NULL},
    {"Main icon double-tap", ST_CHOICE, "zune_double", 0, 0, 0, zune_main_names, ZMAIN_COUNT, NULL, NULL, ZMAIN_SEARCH, "Double-tap the main icon for this shortcut.", NULL},
    {"Main icon hold", ST_CHOICE, "zune_hold", 0, 0, 0, zune_main_names, ZMAIN_COUNT, NULL, NULL, ZMAIN_MUSIC, "Hold the main icon for this shortcut.", NULL},
    {"Menu hold", ST_CYCLER, "zune_nav_hold", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_MUSIC, "Hold a row on the Zune main menu. Shuffle! starts the whole library.", NULL},
    { "Library seek", ST_CYCLER, "library_seeking", 0, 0, 0, OPT_LIBRARY_SEEK, 2, NULL, NULL, 0,
      "A-Z keys use the letter grid. A-Z wheel: hold the scrollbar letter, turn around the screen, then tap the centre to jump. After release, 1 second without touching also jumps. Disc Shelf always uses the keys.", NULL },
    { "Play Mode",   ST_CYCLER, "work_mode", 0, 0, 0, OPT_MODE, 5, NULL, apply_mode, 0,
      "How the player advances through tracks.", D_MODE },
    { "Up Next", ST_TOGGLE, "up_next", 0, 1, 0, NULL, 0, NULL, apply_upnext, 0,
      "Up Next sits beside Home favourites. Hold Queue for Up Next; tap for the editable queue.", NULL },
    { "Auto-tag",    ST_CYCLER, "autotag", 0, 0, 0, OPT_AUTOTAG, 2, NULL, apply_autotag, 0,
      "After 10 s on Wi-Fi, add missing art and synced lyrics to tags. Retry failures on later plays, at most daily.", NULL },
    { "Equalizer",    ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_eq_custom, 0,
      "Choose an EQ preset, toggle EQ, or edit and rename user profiles. Editing requires verified firmware support.", NULL },
    { "DSD Output",  ST_READONLY, NULL, 0, 0, 0, NULL, 0, "Player-managed", NULL, 0,
      "Disco has no verified DSD output selector. DSD handling remains with the stock player; this information row sends no command.", NULL },
    { "Resume Playback", ST_CYCLER, "memory_play", 0, 0, 0, OPT_MEMORY, 3, NULL, apply_memory, 0,
      "On startup: Off starts fresh; Position resumes the spot; Song resumes the track.", NULL },
    { "Artists",     ST_CYCLER, "artist_class", 0, 0, 0, OPT_ARTISTCLASS, 2, NULL, apply_artist_class, 0,
      "Group Artists by song artist or album artist.", NULL },
    { "SongSphere", ST_TOGGLE, "songsphere", 0, 1, 1, NULL, 0, NULL, NULL, 1,
      "Assign moods to albums, artists or songs. Off hides SongSphere and Mood actions.", NULL },
    { "Play Through Folders", ST_TOGGLE, "folder_jump", 0, 1, 1, NULL, 0, NULL, apply_folder_jump, 0,
      "Continue to the next album, artist, genre or folder. Works in Sequential, Shuffle and Loop All.", NULL },
    /* Audio/DAC cluster - cyclers with min=-1 so they can read "System default" (unmanaged):
     * until you pick a value diskOS sends nothing + the player keeps its own setting. */
    { "Working Mode", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_workmode, 0,
      "Switch the audio source: local playback, USB DAC, Bluetooth receiving, or USB storage.", NULL },
    { "Gain",        ST_CYCLER, "audio_gain",   0, 0, 0, OPT_GAIN, 2, NULL, apply_gain, 0,
      "Headphone output gain. High drives demanding headphones louder.", NULL },
    { "DAC Filter",  ST_CYCLER, "audio_filter", 0, 0, 0, OPT_DFILTER, 6, NULL, apply_dac_filter, 1,
      "CS43131 digital filter roll-off. A subtle tone/transient tradeoff.", NULL },
    { "ReplayGain",  ST_CYCLER, "replay_gain",  0, 0, 0, OPT_REPLAYGAIN, 3, NULL, apply_replay_gain, 0,
      "Match loudness by track, or by album while preserving relative track levels.", NULL },
    { "DRE",         ST_CYCLER, "audio_dre",    0, 0, 0, OPT_DRE, 2, NULL, apply_dre, 1,
      "Dynamic Range Enhancement (CS43131) for quieter listening.", NULL },
    { "Gapless",     ST_CYCLER, "gapless",      0, 0, 0, OPT_DRE, 2, NULL, apply_gapless, 0,
      "Play tracks with no silent gap between them.", NULL },
    { "Max Volume",  ST_SLIDER, "max_vol",      10, 120, 5, NULL, 0, NULL, apply_maxvol, 120,
      "Cap the maximum volume level (protects your ears / headphones).", NULL },
    { "Balance",     ST_SLIDER, "balance",      -10, 10, 1, NULL, 0, NULL, apply_balance, 0,
      "Left/right channel balance. 0 = centred; negative = left, positive = right.", NULL },
#ifdef DISKOS_TEST_OUTPUTS   /* device-unverified: test builds only */
    { "SPDIF Output", ST_TOGGLE, "spdif",   0, 1, 1, NULL, 0, NULL, apply_spdif, 0,
      "Use digital SPDIF instead of the internal DAC. Switching briefly pauses playback.", NULL },
#endif
    {"Information", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_musicinfo, 0, "Clock, album and track details", NULL},
    {"Immersive", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_immersive, 0, "Disc style and lyrics", NULL},
    { "Brightness",  ST_SLIDER, "brightness", 4, 40, 2, NULL, 0, NULL, apply_brightness_row, 16,
      "Screen backlight level. While Outdoor Mode is on the screen stays at full brightness.", NULL },
    { "QS style", ST_CYCLER, "qs_style", 0, 0, 0, OPT_QSSTYLE, 2, NULL, NULL, 0,
      "Pulling down from the top: Classic opens Quick settings. Shade shows what's playing first; pull again for Quick settings.", NULL },
    {"Palette", ST_CYCLER, "null_palette", 0, 0, 2, OPT_NULLPAL, 3, NULL, apply_null_reload, 0, "Cyan/yellow, red/lime or Matrix white/green on black", NULL},
    {"Background", ST_CYCLER, "null_music_background", 0, 0, 2, OPT_NULLBG, 3, NULL, apply_null_live, 0, "Black, dark cover or cached20x20 pixel cover", NULL},
    {"Title hold", ST_CYCLER, "null_title_hold", 0, 0, 0, OPT_DHOLD, 3, NULL, NULL, 0, "Immersive, favourite/unfavourite, or no action when holding track text.", NULL},
    {"Controls", ST_CYCLER, "null_controls", 0, 0, 2, OPT_DCTRL, 3, NULL, apply_null_live, 0, "Buttons, autofade or gestures", NULL},
    {"QS layout", ST_CYCLER, "null_qs_layout", 0, 0, 1, OPT_NULLQS, 2, NULL, apply_null_qs_layout, 0, "Text labels or a grid of icons. Tap, hold and active colours stay the same.", NULL},
    {"Fonts", ST_CYCLER, "null_music_fonts", 0, 0, 3, OPT_NULLFONTS, 4, NULL, apply_null_reload, 0, "Original, Jersey, Handjet or Matrix. Matrix pairs dot titles with terminal text.", NULL},
    {"Text", ST_CYCLER, "null_text_align", 0, 0, 1, OPT_NULLTEXT, 2, NULL, apply_null_live, 0, "Align only Music title, artist, album and time", NULL},
    {"Show Clock", ST_TOGGLE, "null_clock", 0, 1, 1, NULL, 0, NULL, apply_null_live, 1, "Clock and Wi-Fi, Bluetooth and battery icons. Hold the top strip to show or hide them.", NULL},
    {"Album", ST_TOGGLE, "null_music_album", 0, 1, 1, NULL, 0, NULL, apply_null_live, 1, "Show album on Music", NULL},
    {"Track number", ST_TOGGLE, "null_trackno", 0, 1, 1, NULL, 0, NULL, NULL, 0, "Prefix the Music title with its tag track number.", NULL},
    {"Close nav bar", ST_CYCLER, "null_autohide", 0, 0, 3, OPT_NULLAUTO, 4, NULL, apply_null_live, 2, "Navigation drawer timeout", NULL},
    {"Side", ST_CYCLER, "null_side", 0, 0, 1, OPT_DSIDE, 2, NULL, apply_null_live, 0, "Navigation opener handedness", NULL},
    {"Scroll", ST_CYCLER, "null_scroll", 0, 0, 0, OPT_DSCROLL, 4, NULL, NULL, 0, "Classic curves; Straight stays flat; Disco swings rows. Saved separately for Null.", NULL},
    {"Double tap", ST_CYCLER, "null_nav_double", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_SEARCH, "Double-tap the centre of the open menu handle. Dragging still scrolls.", NULL},
    {"Handle hold", ST_CYCLER, "null_nav_hold", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_MUSIC, "Hold the centre of the open menu handle. Its ends retain continuous scroll.", NULL},
    {"Arrow colours", ST_TOGGLE, "null_drawer_state_colours", 0, 1, 1, NULL, 0, NULL, apply_null_live, 1, "Closed blue/red; open yellow/lime", NULL},
    { "Text & Layout", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_textlayout, 0,
      "Text size, rotation, clock, track numbers, animations and back-swipe distance.", NULL },
    { "Standby", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_screenstandby, 0,
      "What the screen does when you leave it: screensaver and when the screen switches off.", NULL },
    { "Online & Extras", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_onlineextras, 0,
      "Online album art and lyrics, the art cache, weather on Home, Shortcuts and the album view.", NULL },
    { "Theme",       ST_CHOICE, "theme_preset", 0, 0, 0, theme_preset_names, THEME_PRESET_COUNT, NULL, apply_theme_preset, THEME_PRESET_DUNKEL,
      "Choose the UI theme. Restarts the screen; music continues.", NULL },
    { "Backlight", ST_CYCLER, "classic_backlight", 0, 0, 0, OPT_BACKLIGHT, 3, NULL, apply_backlight, 0,
      "Graphite: the LCD backlight colour in Light. Dark is always ink on black.", NULL },
    { "Spectrum bars", ST_TOGGLE, "classic_bars", 0, 1, 1, NULL, 0, NULL, apply_classic_bars, 1,
      "Graphite: decorative bars on Now Playing. Off shows the track's format instead.", NULL },
    { "Appearance",  ST_CYCLER, "theme_variant", 0, 0, 0, OPT_APPEARANCE, 3, NULL, apply_appearance, 0,
      "For themes supporting light and dark appearances only. Auto uses Dark from 7pm to 7am and Light from 7am to 7pm, using the device clock. Automatic changes apply when the screen is off. Outdoor mode keeps Light on.", NULL },
    { "Outdoor Mode", ST_TOGGLE, "outdoor",  0, 1, 1, NULL, 0, NULL, apply_outdoor, 0,
      "Light UI at full brightness for sunlight; uses more battery. Off restores your brightness.", NULL },
    { "Accent Colour", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_open_colorpick, 0,
      "Now Playing accent: derived from album art, or any fixed colour you pick. Squash can also keep its own orange.", NULL },
    { "Quick items", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_disco_qs_items, 0,
      "Choose and reorder quick actions, including playback mode.", NULL },
    { "Font Size",   ST_CYCLER, "font_size", 0, 0, 0, OPT_FONTSIZE, 3, NULL, apply_font_size, 1,
      "Small, Medium or Large list/body text; titles and clocks stay fixed. Restarts the UI; music continues.", NULL },
    { "Screen Rotation", ST_CYCLER, CTL_CFG_ROT, 0, 0, 0, OPT_ROTATION, CTL_ROT_N, NULL, apply_screen_rot, 0,
      "Rotate display and touch clockwise: 0, 90, 180 or 270 degrees. Saved by the player.", NULL },
    { "24-Hour Time", ST_TOGGLE, "time_24h",  0, 1, 1, NULL, 0, NULL, apply_time, 1,
      "Use a 24-hour clock instead of AM/PM.", NULL },
    { "Track Numbers", ST_TOGGLE, "track_numbers", 0, 1, 1, NULL, 0, NULL, apply_track_numbers, 0,
      "Show each song's track number in album lists.", NULL },
    { "Animations",  ST_TOGGLE, "anim",      0, 1, 1, NULL, 0, NULL, apply_anim, 1,
      "Slide animations between screens.", NULL },
    { "Progressive lyrics", ST_TOGGLE, "lyrics_progressive", 0, 1, 1, NULL, 0, NULL, apply_imm, 1,
      "Smooth line movement and word highlights in Lyrics and Immersive. Exact word timestamps take priority; Estimate word timing can fill in line-only lyrics. Off highlights whole lines. Tap a timed line to seek in either mode.", NULL },
    { "Estimate word timing", ST_TOGGLE, "lyrics_estimate_words", 0, 1, 1, NULL, 0, NULL, apply_imm, 1,
      "Approximate word highlights between line timestamps in Lyrics and Immersive. May differ from the singer. Requires Progressive lyrics; exact Enhanced LRC word timestamps always take priority. Off uses exact word timing only.", NULL },
    { "Back-swipe",  ST_SLIDER, "swipe_thresh", 30, 120, 5, NULL, 0, NULL, apply_swipe, 60,
      "Swipe distance needed to go back. Lower is more sensitive.", NULL },
    { "Now Playing", ST_CYCLER, "np_style",   0, 0, 0, OPT_NPSTYLE, 4, NULL, apply_np_style, 0,
      "Album art style on the Now Playing screen.", D_NPSTYLE },
    { "Immersive", ST_CYCLER, "imm_style", 0, 0, 0, OPT_DIMM, 3, NULL, apply_imm, 0,
      "Vinyl: spinning grooves. CD: spinning disc with a fixed rainbow sheen. Cover: spinning artwork, without a disc overlay.", NULL },
    { "Immersive Lyrics", ST_TOGGLE, "imm_lyrics", 0, 1, 1, NULL, 0, NULL, apply_imm, 1,
      "Show synced lyrics over a darkened part of Immersive. Off shows artwork only.", NULL },
    {"Circular control", ST_TOGGLE, "imm_scrub", 0, 1, 1, NULL, 0, NULL, apply_imm_control, 0, "Drag the artwork clockwise or counterclockwise. Tap shows playback controls; swipe from the left edge to go Back.", NULL},
    {"Control action", ST_CYCLER, "imm_scrub_action", 0, 0, 1, OPT_IMM_CONTROL, 2, NULL, apply_imm_control, 0, "Duration seeks on release and holds lyrics during the drag. Volume adjusts live.", NULL},
    { "Screensaver", ST_CYCLER, "saver_idx",  0, 0, 0, OPT_POWER, 5, NULL, NULL, 2,
      "Idle time before the clock screensaver appears and the screen dims.", NULL },
    { "Saver Style", ST_CYCLER, SAVER_STYLE_KEY, 0, 0, 0, saver_style_names, SAVER_STYLES, NULL, NULL, 0,
      "Theme is the theme's own screensaver. Cover and Vinyl show the time while nothing plays.", NULL },
    { "Screensaver GIF", ST_CHOICE, "saver_gif", 0, 0, 0, gif_saver_names, GIF_SAVER_MAX, NULL, NULL, 0,
      GIF_SAVER_HELP, NULL },
    { "Clock on GIF", ST_TOGGLE, "saver_gif_clock", 0, 1, 1, NULL, 0, NULL, NULL, 1,
      "Shows the time over the screensaver GIF.", NULL },
    { "Screen Off",  ST_CYCLER, "screenoff_idx", 0, 0, 0, OPT_POWER, 5, NULL, NULL, 3,
      "How long after the screensaver the screen turns fully off. With the screensaver Off, how long after the last touch.", NULL },
    { "Lock on Timeout", ST_TOGGLE, "lock_on_timeout", 0, 1, 1, NULL, 0, NULL, NULL, 0,
      "On: when the screen turns off by itself, it locks like the power button. Touches can't wake it; one press does.", NULL },
    { "Lock Screen", ST_CYCLER, "zlock_src", 0, 0, 0, OPT_ZLOCK, 2, NULL, NULL, 0,
      "What the lock screen shows while music plays.", OPT_ZLOCK_D },
    { "Clock Accent", ST_CYCLER, "zlock_tint", 0, 0, 0, OPT_ZTINT, 5, NULL, NULL, 4,
      "Which part of the lock-screen clock takes the accent colour.", NULL },
    { "Online Album Art", ST_TOGGLE, "online_art", 0, 1, 1, NULL, 0, NULL, apply_online_art, 0,
      "Fetch missing covers over Wi-Fi, once per album. Playback is unaffected.", NULL },
    { "Online Lyrics", ST_TOGGLE, "online_lyrics", 0, 1, 1, NULL, 0, NULL, NULL, 1,
      "Fetch missing lyrics from lrclib.net over Wi-Fi. Off stops lookups; SD-card and embedded lyrics still work.", NULL },
    { "Album Art Cache", ST_CYCLER, "artcache", 0, 0, 0, OPT_ARTCACHE, 3, NULL, apply_artcache, 0,
      "Cache decoded covers for faster display. Background work slows down if the player gets hot.", D_ARTCACHE },
    { "Weather on Home", ST_TOGGLE, "weather_on", 0, 1, 1, NULL, 0, NULL, apply_weather, 1,
      "Show Home/saver weather; tap for forecasts. Off stops fetching to save battery.", NULL },
    { "Shortcuts", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_shortcuts, 0,
      "Choose up to five shortcuts for the panel opened by swiping left from Home.", NULL },
    { "Album View",  ST_CYCLER, "album_view", 0, 0, 0, OPT_ALBUMVIEW, 3, NULL, NULL, 0,
      "Text rows without artwork, a three-column cover wall, or curved Coverflow.", NULL },
    { "Disco Menu", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_disco_menu, 0,
      "Add, remove and reorder menu destinations. Music and Settings stay available.", NULL },
    { "Background", ST_CYCLER, "simple_background", 0, 0, 0, OPT_SIMPLE_BG, 3, NULL, apply_simple_background, 0, "Plain, blurred art, or cover with a dark/light wash.", NULL },
    { "Music Screen", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_musicscreen, 0,
      "Music clock, times, track numbers, title position and hold action.", NULL },
    { "Colours", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_discocolours, 0,
      "Rim sheen and the colours of the equalizer, volume and progress, plus the progress shape.", NULL },
    { "Layout", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_discolayout, 0,
      "Which side the navigation circle sits on, and how lists scroll.", NULL },
    { "Style", ST_CYCLER, "disco_qs_style", 0, 0, 1, OPT_QS_STYLE, 2, NULL, apply_disco_qs, 0,
      "List uses rows; Arc uses round buttons with Wi-Fi in the middle. Both keep the music disc.", NULL },
    { "Battery percentage", ST_TOGGLE, "clock_batt_pct", 0, 1, 0, NULL, 0, NULL, apply_clockinfo, 1,
      "Show the battery level as a number (67%) next to the battery icon above the clock.", NULL },
    { "Weather", ST_TOGGLE, "clock_weather", 0, 1, 1, NULL, 0, NULL, apply_clockinfo, 1,
      "Show the weather under the clock. Off: tapping the clock no longer opens Weather.", NULL },
    { "Show Clock", ST_TOGGLE, "disco_clock", 0, 1, 1, NULL, 0, NULL, apply_disco_clock, 1,
      "Show the clock, weather and temperature over the cover on Music.", NULL },
    { "Track Times", ST_TOGGLE, "disco_times", 0, 1, 1, NULL, 0, NULL, apply_disco_times, 1,
      "Small elapsed and remaining times under the ends of the progress line on Music.", NULL },
    { "Playback state", ST_TOGGLE, "simple_play_state", 0, 1, 1, NULL, 0, NULL, apply_disco_times, 1,
      "Show the read-only play/pause indicator beside the D! logo.", NULL },
    { "Playback mode", ST_TOGGLE, "simple_play_mode", 0, 1, 1, NULL, 0, NULL, apply_disco_times, 1,
      "Show the read-only playback mode beside the D! logo.", NULL },
    { "Number Before Title", ST_TOGGLE, "disco_trackno", 0, 1, 1, NULL, 0, NULL, NULL, 0,
      "Prefix the Music title with its tag track number, e.g. 3. Northern Lights.", NULL },
    { "Track Font", ST_CYCLER, "np_font", 0, 0, 0, OPT_NPFONT, 3, NULL, apply_np_font, 0,
      "Title/artist font: Original, Inter Semibold or Nunito Bold. Restarts the UI; music continues.", NULL },
    { "Title Position", ST_CYCLER, "disco_title_al", 0, 0, 0, OPT_DTAL, 2, NULL, apply_disco_title, 0,
      "Where the title and artist sit on Music: centred, or from the left.", NULL },
    { "Title Hold", ST_CYCLER, "disco_title_hold", 0, 0, 0, OPT_DHOLD, 3, NULL, apply_disco_hold, 0,
      "Hold the title for Immersive, favourite/unfavourite, or nothing. Tap still opens track actions.", NULL },
    { "Colours", ST_CHOICE, "tide_colours", 0, 0, 0, OPT_TIDE_MIX, 1 + THEME_TIDE_MIXES, NULL, apply_tide_mix, 0,
      "The two colours of Tide: from the cover of each song, or one mix that stays.", NULL },
    { "Controls", ST_CYCLER, "tide_controls", 0, 0, 0, OPT_BRCTRL, 2, NULL, apply_own_music, 0,
      "Buttons, or Gestures on title and artist: swipe right for next, left for previous, double-tap for play/pause.", NULL },
    { "Waves", ST_TOGGLE, "tide_waves", 0, 1, 1, NULL, 0, NULL, apply_own_music, 1,
      "The water moves while music plays. Off: it stays flat and uses a little less battery.", NULL },
    { "Main screen", ST_CHOICE, "peek_screen", 0, 0, 0, OPT_PEEK_SCREEN, 3, NULL, apply_own_music, 0,
      "Middle: the strips open from the centre. Spotlight: the music lights up the cover from below. Curtain: the strips hang from the edge.", NULL },
    { "Colours", ST_CHOICE, "peek_colours", 0, 0, 0, OPT_TIDE_MIX, 1 + THEME_TIDE_MIXES, NULL, apply_tide_mix, 0,
      "Text and background: from the cover of each song, or one mix that stays.", NULL },
    { "Controls", ST_CYCLER, "peek_controls", 0, 0, 0, OPT_BRCTRL, 2, NULL, apply_own_music, 0,
      "Buttons, or Gestures on title and artist: swipe right for next, left for previous, double-tap for play/pause.", NULL },
    { "Moving strips", ST_TOGGLE, "peek_moves", 0, 1, 1, NULL, 0, NULL, apply_own_music, 1,
      "The strips move to the music. Off: they stay open and use a little less battery.", NULL },
    { "Controls", ST_CYCLER, "ring_controls", 0, 0, 0, OPT_BRCTRL, 2, NULL, apply_own_music, 0,
      "Buttons, or Gestures on title and artist: swipe right for next, left for previous, double-tap for play/pause.", NULL },
    { "Daylight", ST_TOGGLE, "ring_day", 0, 1, 1, NULL, 0, NULL, apply_own_music, 1,
      "The light on the cover follows the sun from the start of the song to its end. Off: it is always noon.", NULL },
    { "Blinking", ST_TOGGLE, "blink_blinks", 0, 1, 1, NULL, 0, NULL, apply_own_music, 1,
      "The eyes blink and look around while music plays. Off: they stay still and use a little less battery.", NULL },
    { "Cover in the eyes", ST_TOGGLE, "blink_cover", 0, 1, 1, NULL, 0, NULL, apply_own_music, 1,
      "Both pupils show the cover. Off: plain dark pupils.", NULL },
    { "Controls", ST_CYCLER, "braun2_controls", 0, 0, 0, OPT_BRCTRL, 2, NULL, apply_braun_np, 0,
      "Buttons, or Gestures at the bottom: double-tap play/pause; swipe right next, left previous.", NULL },
    { "Layout", ST_CYCLER, "braun_layout", 0, 0, 0, OPT_BRLAYOUT, 2, NULL, apply_braun_np, 0,
      "Record: the cover is round, with the title below. Radio: the whole cover, with title, artist and album beside it. Drag the scale to seek in both.", NULL },
    { "Controls", ST_CYCLER, "disco_controls", 0, 0, 0, OPT_DCTRL, 3, NULL, apply_disco_controls, 0,
      "Buttons, Auto-fade after 5 s (tap to reveal), or Gestures: double-tap play/pause; swipe right next, left previous.", NULL },
    { "Rim Sheen", ST_TOGGLE, "disco_sheen", 0, 1, 1, NULL, 0, NULL, apply_disco_sheen, 1,
      "The faint CD rainbow around the edge of Music and playlists.", NULL },
    { "Equalizer", ST_CYCLER, "disco_eq", 0, 0, 0, OPT_DEQ, 2, NULL, apply_disco_eq, 0,
      "Disco gives bands rainbow colours; Accent uses the cover or chosen colour.", NULL },
    { "Volume", ST_CYCLER, "disco_vol", 0, 0, 0, OPT_DEQ, 2, NULL, apply_disco_eq, 0,
      "Volume arc: Disco rainbow or the cover/chosen accent colour.", NULL },
    { "Progress Bar", ST_CYCLER, "disco_progress", 0, 0, 0, OPT_DPROG, 3, NULL, apply_disco_progress, 0,
      "Music progress: Disco rainbow, cover/chosen Accent, or Off. Its shape is in Music screen.", NULL },
    { "Progress Shape", ST_CYCLER, "disco_prog_shape", 0, 0, 0, OPT_DSHAPE, 2, NULL, apply_disco_progress, 0,
      "Linear below the title, or Arc round the rim. Tap or drag either to seek.", NULL },
    { "Side", ST_CYCLER, "disco_side_pick", 0, 0, 0, OPT_DSIDE, 2, NULL, NULL, 0,
      "Pick a side, then Apply. The screen restarts; your music keeps playing.", NULL },
    { "Scroll", ST_CYCLER, "disco_scroll", 0, 0, 0, OPT_DSCROLL, 4, NULL, NULL, 0,
      "Classic follows the rim; Straight keeps rows flat; Disco swings rows round the menu.", NULL },
    { "Double tap", ST_CYCLER, "disco_nav_double", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_SEARCH,
      "Double-tap the icon in the open navigation circle.", NULL },
    { "Hold", ST_CYCLER, "disco_nav_hold", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_MUSIC,
      "Hold the icon in the open navigation circle.", NULL },
    { "Date & Time", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_datetime, 0,
      "Automatic time, setting the date and time by hand, and the time zone.", NULL },
    { "How to", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_howto, 0,
      "Gestures, navigation and useful shortcuts for the current theme.", NULL },
    { "First-use hints", ST_CYCLER, "disco_hints", 0, 0, 0, OPT_HINTS, 3, NULL, apply_hints, 0,
      "Automatic stops after discovery or five starts. On keeps tips available. Off hides tips.", NULL },
    { "Help", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_help, 0,
      "Gestures, shortcuts and the first-use hints.", NULL },
    { "Show hints again", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_REFRESH, apply_hints_reset, 0,
      "Start first-use tips again. Your other settings stay as they are.", NULL },
    { "About", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_about, 0,
      "Version, device information and temperature.", NULL },
    { "Sleep Timer", ST_CYCLER, "sleep_idx", 0, 0, 0, OPT_SLEEP, 6, NULL, apply_sleep, 0,
      "Pause or shut down when the timer ends, as chosen below. Timer resets on restart.", NULL },
    { "When Sleep Ends", ST_CYCLER, "sleep_action", 0, 0, 0, OPT_SLEEP_ACT, 2, NULL, NULL, POWER_SLEEP_PAUSE,
      "At timer end: pause or shut down. Shutdown safely closes the card first.", NULL },
    { "Idle Power-off", ST_CYCLER, "idle_off_idx", 0, 0, 0, OPT_IDLE_OFF, POWER_IDLE_N, NULL, NULL, 0,
      "Shut down after no playback or input. Disabled on external power, in other working modes, or during Disc Shelf work. Closes the card safely.", NULL },
    { "Charging Limit", ST_TOGGLE, "charge_protect", 0, 1, 1, NULL, 0, NULL, apply_charge_protect, 0,
      "The player's Charging optimization: stops charging at about 80% to slow battery wear.", NULL },
    { "Charging", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_charging, 0,
      "Charging limit, speed and temperature.", NULL },
    { "Charging Limit", ST_SLIDER, "charge_limit", 50, 100, 5, NULL, 0, NULL, NULL, 100,      /* applied when the finger lifts */
      "Charging stops here. Lower is easier on the battery.", NULL },
    { "Skip Limit Once", ST_TOGGLE, CHARGE_ONCE, 0, 1, 1, NULL, 0, NULL, NULL, 0,
      "Charges to 100% until you unplug.", NULL },
    { "Charging Speed", ST_CYCLER, "charge_gentle", 0, 0, 0, OPT_CSPEED, 2, NULL, apply_charge_gentle, 0, NULL, OPT_CSPEED_D },
    { "Heat Limit", ST_CYCLER, "charge_heat", 0, 0, 0, OPT_CHEAT, N_CHEAT, NULL, apply_charge_heat, 0,
      "Pauses charging while the battery is warmer than this.", NULL },
    { "Shut down", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_POWER, apply_shutdown, 0,
      "Switch the player off.", NULL },
    { "Automatic Time", ST_TOGGLE, "auto_time", 0, 1, 1, NULL, 0, NULL, apply_auto_time, 1,
      ON_DISCFW ? "Set the clock from the internet when Wi-Fi is connected." : "Sync time/zone on Wi-Fi connection. Changes take effect after restart.", NULL },
    { "Set Date & Time", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_open_datetime, 0,
      "Set the clock by hand. With Automatic Time on, Wi-Fi may correct it later.", NULL },
    { "Time Zone",   ST_CHOICE, "tz_idx", 0, 0, 0, TZ_LABEL, TZ_COUNT, NULL, apply_timezone, 0,
      ON_DISCFW ? "Choose the zone the Disc is in. Automatic leaves it as it is." : "Automatic follows your location on Wi-Fi, with Automatic Time on. Or choose a zone.", NULL },
    { "Smart Playlists", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_grp_smart, 0,
      "Experimental: playlists of songs that sound alike, without the internet.", NULL },
    { "Smart Playlists", ST_TOGGLE, "smart_on", 0, 1, 1, NULL, 0, NULL, apply_smart_on, 0,
      "Experimental: playlists of songs that sound alike, in the Library. Off stops the scan and hides them; what was scanned is kept.", NULL },
    { "Sound Scan", ST_ACTION, NULL, 0, 0, 0, NULL, 0, "", apply_sound_scan, 0,
      "Listens to every song once. Stops and goes on at any time.", NULL },
    { "Only When Charging", ST_TOGGLE, "smart_charging", 0, 1, 1, NULL, 0, NULL, NULL, 1,
      "Scan only while the player is plugged in.", NULL },
    { "Scan Speed", ST_CYCLER, "smart_speed", 0, 0, 0, OPT_SMART_SPEED, 2, NULL, NULL, 0, NULL, OPT_SMART_SPEED_D },
    { "Listen To", ST_CYCLER, "smart_len", 0, 0, 0, OPT_SMART_LEN, 3, NULL, NULL, 0, NULL, OPT_SMART_LEN_D },
    { "Playlist Length", ST_CYCLER, "smart_count", 0, 0, 0, OPT_SMART_COUNT, 4, NULL, NULL, 1,
      "Songs in a smart playlist.", NULL },
    { "Follow Recent Songs", ST_TOGGLE, "smart_follow", 0, 1, 1, NULL, 0, NULL, NULL, 0,
      "Mix goes more by what the last songs you let play have in common. The song it starts from still leads.", NULL },
    { "Rescan Library", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_REFRESH, apply_rescan, 0,
      "Re-scan the SD card for new or removed music.", NULL },
    { "Rescan When Charging", ST_TOGGLE, "rescan_charging", 0, 1, 1, NULL, 0, NULL, NULL, 0,
      "Looks for new, changed and deleted music each time you plug the player in, quietly in the background.", NULL },
    { "Import Playlists", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_PLUS, apply_import_m3u, 0,
      "Import .m3u / .m3u8 playlists found on the SD card.", NULL },
    { "Hide Duplicates", ST_TOGGLE, "hide_dups", 0, 1, 1, NULL, 0, NULL, apply_hide_dups, 1,
      "Albums show a song once when it is also in another folder, such as a playlist folder. No files are changed.", NULL },
    { "Volume Keys", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_volkeys_group, 0,
      "Choose volume-key actions for press, double-press and hold: volume or track change.", NULL },
    { "Default UI",  ST_CYCLER, "boot_default", 0, 0, 0, OPT_BOOTDEF, 2, NULL, apply_boot_default, 0,
      "Choose the startup UI. Hold Vol-Up during power-on to start the other UI.", NULL },
    { "Language",    ST_CHOICE, "language", 0, 0, 0, i18n_lang_names, LANG_COUNT, NULL, apply_language, LANG_EN,
      "Interface language. Song, artist and album names are always shown as they are tagged.", NULL },
#ifdef DISKOS_DISCFW
    { "Update Disco", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, system_discfw_update_open, 0,
      "Look for a new version over Wi-Fi and install it. If it doesn't start, the Disc goes back to this one.", NULL },
#else
    { "Update from SD Card", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, system_update_sd_open, 0,
      "Install a signed update from SD /diskos-update, made by your signing script. Otherwise shows stock-update instructions.", NULL },
#endif
    /* Disco: no online updates (Update diskOS / Automatic Updates are gone); updates come from the SD card or a flash */
    { "Restart",     ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_REFRESH, apply_restart, 0,
      ON_DISCFW ? "Restart the device." : "Restart the device. Boots your default UI; hold Vol-Up for the other one.", NULL },
    { "Reset Disco Settings", ST_ACTION, NULL, 0, 0, 0, NULL, 0, "Reset", system_reset_open, 0,
      "Reset UI appearance/behaviour. Keep music, Wi-Fi, Bluetooth, Last.fm, EQ and audio settings.", NULL },
    { "Debug Mode",  ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_debug_mode, 0,
      "Enable temporary SSH over Wi-Fi (fresh random password) for debugging. Off by default.", NULL },
    { "Version",     ST_READONLY, NULL, 0, 0, 0, NULL, 0, "@about", NULL, 0,
      "The Disco version and its build.", NULL },
    { "Device Info", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, system_about_open, 0,
      ON_DISCFW ? "Model, firmware, Disco build, MAC addresses, storage and battery." : "Model, stock firmware, diskOS build, MAC addresses, storage and battery.", NULL },
    { "Temperature", ST_READONLY, NULL, 0, 0, 0, NULL, 0, "@temp", NULL, 0,
      "Battery/board temperature from the fuel gauge (this SoC exposes no core sensor).", NULL },
    { "Press", ST_CYCLER, "key_single", 0, 0, 0, OPT_VOLKEY, 2, NULL, apply_key_single, CTL_ACT_VOLUME,
      "Single volume-key press: volume or track change.", NULL },
    { "Double Press", ST_CYCLER, "key_double", 0, 0, 0, OPT_VOLKEY, 2, NULL, apply_key_double, CTL_ACT_VOLUME,
      "What the volume keys do on a double press: adjust the volume or switch track.", NULL },
    { "Long Press", ST_CYCLER, "key_long", 0, 0, 0, OPT_VOLKEY, 2, NULL, apply_key_long, CTL_ACT_VOLUME,
      "What the volume keys do when held: adjust the volume or switch track.", NULL },
    { "Wi-Fi",       ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_wifi, 0,
      "Scan for and connect to Wi-Fi networks.", NULL },
    { "Sendspin", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_ma_group, 0,
      ON_DISCFW ? "Appear as a Music Assistant speaker via Sendspin. Requires Wi-Fi." : "Appear as a Music Assistant speaker via Sendspin. Requires Wi-Fi; uses AirPlay while active.", NULL },
    { "Sendspin", ST_TOGGLE, "ma_on", 0, 1, 1, NULL, 0, NULL, apply_ma_on, 0,
      ON_DISCFW ? "On: connect to Music Assistant and wait for audio. Playing a song on the Disc pauses it." : "On: connect to Music Assistant and wait for audio via AirPlay. Off: return to Playback.", NULL },
    { "Server", ST_ACTION, NULL, 0, 0, 0, NULL, 0, g_ma_server_lbl, apply_ma_server, 0,
      "Auto finds Music Assistant on your network. Or type its address, such as 192.168.0.10. Clear to restore Auto.", NULL },
    { "Player Name", ST_ACTION, NULL, 0, 0, 0, NULL, 0, g_ma_name_lbl, apply_ma_name, 0,
      "How the Disc is called in Music Assistant.", NULL },
    { "Sync Delay", ST_SLIDER, "ma_delay_ms", -2000, 2000, 10, NULL, 0, NULL, NULL, 0,
      "Sync speakers: positive milliseconds delay the Disc; negative values play it earlier. Double-tap the slider to reset to 0; - and + move it by 10 ms.", NULL },
    { "Allow Unpaired", ST_TOGGLE, "ma_unpaired", 0, 1, 1, NULL, 0, NULL, apply_ma_unpaired, 1,
      "On: Music Assistant can play once you approve the Disc there. Off: only paired servers can play.", NULL },
    { "Pair with a Code", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_ma_pair, 0,
      "Pair Music Assistant securely: the Disc shows a six-digit code to type there. You can also start from Music Assistant.", NULL },
    { "Pairing Token", ST_ACTION, NULL, 0, 0, 0, NULL, 0, LV_SYMBOL_RIGHT, apply_ma_token, 0,
      "A QR code that pairs Music Assistant without a code. Anyone with it can pair, so keep it private.", NULL },
    { "Forget Servers", ST_ACTION, NULL, 0, 0, 0, NULL, 0, g_ma_pairs_lbl, apply_ma_forget, 0,
      "Remove every pairing. Each Music Assistant has to pair again.", NULL },
    { "MPD Remote Control", ST_TOGGLE, DISCFW_CFG_MPD_NET, 0, 1, 1, NULL, 0, NULL, apply_mpd_net, 0,
      "Let MPD apps control playback, port 6600. No password: anyone on your network can. Changing this pauses the music.", NULL },
    { "Bluetooth Codec", ST_CHOICE, "bt_codec", 0, 0, 0, BT_CODEC_LABEL, BT_CODEC_N, NULL, apply_bt_codec, 0,
      "aptX/LDAC uses LDAC or aptX, whichever the headphones have, then AAC, then SBC (the quality is LDAC's). AAC caps at AAC. Applies from the next connection. Experimental.", NULL },
    { "Bluetooth Codec", ST_CHOICE, "bt_codec_dfw", 0, 0, 0, BT_DFW_CODEC_LABEL, BT_DFW_CODEC_N, NULL, apply_bt_codec_dfw, 0,   /* discfw */
      "Which codec Bluetooth headphones use. Changing it pauses the music for about 2 seconds.", NULL },
    { "aptX (experimental)", ST_CYCLER, "bt_aptx", 0, 0, 0, OPT_BTAPTX, 2, NULL, apply_bt_aptx, 0,
      "Lets Bluetooth Codec's aptX/LDAC choices use aptX HD and aptX on headphones without LDAC, using an open-source aptX BlueALSA built into Disco. Takes effect when Bluetooth next starts; the first connection after that can still use SBC, the next ones use aptX. Off uses FiiO's Bluetooth, as before.", NULL },
    { "Quiet Wi-Fi for Bluetooth", ST_CYCLER, "bt_wifi_quiet", 0, 0, 0, OPT_BTWQ, 2, NULL, NULL, 1,
      "Wi-Fi and Bluetooth share one radio. While you listen over Bluetooth, Wi-Fi saves power and stops searching for networks, so the headphones get more airtime (fewer dropouts). Wi-Fi still works.", NULL },
};
#define N_SETTINGS ((int)(sizeof(TABLE)/sizeof(TABLE[0])))

#include "settings_display.h"
#include "settings_order.h"

/* Options a list offers: the Bluetooth codec list shows aptX / aptX HD only with the aptX BlueALSA installed.
 * Value labels still use the full table (a saved aptX choice keeps its name; it falls back as described). */
static int is_gif(const setting_t *s) {                /* saved as the file's name, not as a number */
    return s->cfg_key && !strcmp(s->cfg_key, "saver_gif");
}
static int is_charge_once(const setting_t *s) {
    return s->cfg_key && !strcmp(s->cfg_key, CHARGE_ONCE);
}
static int shown_opts(const setting_t *s) {
    if (s->cfg_key && !strcmp(s->cfg_key, "bt_codec")) return bt_codec_choices();
    if (is_gif(s)) return gif_saver_count();
    return s->nopts;
}
static int nav_setting(const setting_t *s) {
    return s->cfg_key && (!strcmp(s->cfg_key, "disco_nav_double") || !strcmp(s->cfg_key, "disco_nav_hold"));
}
static const char *setting_key(const setting_t *s) {
    if (th_simple() && s->cfg_key && !strcmp(s->cfg_key, "np_font")) return "simple_track_font";
    return th_null() && s->cfg_key && !strcmp(s->cfg_key, "disco_hints") ? "null_hints" : s->cfg_key;
}
static int get_val(const setting_t *s) {
    if (is_gif(s)) return gif_saver_get();
    if (is_charge_once(s)) return charge_once_get();
    const char *key = setting_key(s);
    return key ? simple_cfg_get_int(key, th_simple() && s->cfg_key && !strcmp(s->cfg_key, "np_font") ? 2 : s->def) : 0;
}
static void set_val(const setting_t *s, int v) {
    /* EQ selection persists in SCR_EQ. These rows retain their existing saved keys. */
    if (display_blocked(s)) return;
    if (is_gif(s)) {
        const char *why = gif_saver_set(v);
        if (why) ui_toast(tr(why));
        return;
    }
    if (is_charge_once(s)) {
        charge_once_set(v);
        return;
    }
    g_set_prev = get_val(s);
    if (s->cfg_key && simple_cfg_set_int(setting_key(s), v) < 0) {
        ui_toast("Couldn't save settings");
        return;
    }
    if (s->apply) s->apply(v);
    if (th_simple()) simple_action_feedback();
}
/* battery/board temp from the fuel gauge; power-supply ABI = tenths of a degree C */
/* "1.2.0 (8c29ecbf)": the release plus the first 8 hex of the RUNNING binary's md5 - the build id used in every
 * test record, and true even for a hand-deployed build. Hashed once (the binary is ~2.5 MB), then cached. */
static void read_about(char *buf, int n) {
    static char id[9];
    if (!id[0]) {
        snprintf(id, sizeof id, "?");
        int fd = open("/proc/self/exe", O_RDONLY | O_CLOEXEC);
        struct stat st;
        if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size > 0 && st.st_size < 64*1024*1024) {
            unsigned char *b = malloc((size_t)st.st_size);
            size_t got = 0;
            while (b && got < (size_t)st.st_size) {
                ssize_t r = read(fd, b + got, (size_t)st.st_size - got);
                if (r < 0 && errno == EINTR) continue;
                if (r <= 0) break;
                got += (size_t)r;
            }
            if (b && got == (size_t)st.st_size) {
                char hex[33];
                md5_hex(b, got, hex);
                snprintf(id, sizeof id, "%.8s", hex);
            }
            free(b);
        }
        if (fd >= 0) close(fd);
    }
    if (DISCO_TEST_LABEL[0]) snprintf(buf, n, "Disco! %s %s (%s)", DISCO_VERSION, DISCO_TEST_LABEL, id);   /* test builds */
    else snprintf(buf, n, "Disco! %s (%s)", DISCO_VERSION, id);   /* "Disco! 0.9 (8c29ecbf)" - on diskOS DISKOS_VERSION */
}
void settings_diskos_id(char *buf, int n) {
    read_about(buf, n);
}   /* system.c About */
void settings_restart_prompt(const char *note) {
    g_restart_note = note;
    apply_restart(0);
}
static void read_batt_temp(char *buf, int n) {
    FILE *f = fopen("/sys/class/power_supply/cw221X-bat/temp", "r");
    int t;
    if (f && fscanf(f, "%d", &t) == 1) {
        fclose(f);
        unsigned at = t < 0 ? 0u-(unsigned)t : (unsigned)t;   /* unsigned negate: INT_MIN-safe; sign explicit */
        snprintf(buf, n, "%s%u.%u\xC2\xB0""C", t < 0 ? "-" : "", at/10, at%10);   /* 305->"30.5°C", -5->"-0.5°C" */
    } else {
        if (f) fclose(f);
        snprintf(buf, n, "--");
    }
}
/* Format a slider value WITH its unit - shared by val_text (committed value) and the live drag
 * callback (uncommitted value) so brightness shows "%" and swipe-thresh "px" while dragging too. */
static int is_charge_limit(const setting_t *s) {
    return s && s->cfg_key && !strcmp(s->cfg_key, "charge_limit");
}
static void fmt_slider(const setting_t *s, int v, char *buf, int n) {
    if (s->cfg_key && !strcmp(s->cfg_key, "swipe_thresh"))    snprintf(buf, n, "%d px", v);
    else if (s->cfg_key && !strcmp(s->cfg_key, "brightness")) snprintf(buf, n, "%d%%", v*100/40);  /* 4..40 -> 10..100% */
    else if (is_charge_limit(s)) snprintf(buf, n, "%d%%", v);
    else if (s->cfg_key && !strcmp(s->cfg_key, "ma_delay_ms")) snprintf(buf, n, v ? "%+d ms" : "0 ms", v);
    else                                                    snprintf(buf, n, "%d", v);
}
/* A setting the running firmware cannot apply (only Gain today: its player command is mapped per verified
 * firmware in fwcaps.c, and an unmapped firmware gets no command). The row stays visible so it is not a mystery,
 * but says so and is not editable - otherwise the menu would show a choice that silently does nothing. */
static int setting_unavailable(const setting_t *s) {
    return s->cfg_key && ((!strcmp(s->cfg_key, "audio_gain") && fw_gain_tag() == NULL)
                       || (!strcmp(s->cfg_key, "artist_class") && !fw_artist_class_settable())
                       || (!strcmp(s->cfg_key, "folder_jump") && !fw_folder_jump_settable())
                       || (!strcmp(s->cfg_key, "bt_codec") && fw_os_ver() != 257)
                       || (!strcmp(s->cfg_key, "bt_aptx") && fw_os_ver() != 257)
                       || (!strcmp(s->cfg_key, "ota_allow") && !ota_supported(&OTA_DEV))
                       || ((!strcmp(s->cfg_key, "idle_off_idx") || !strcmp(s->cfg_key, "charge_protect")
                            || !strcmp(s->cfg_key, "sleep_action")) && !power_supported())
                       || ((!strcmp(s->cfg_key, CTL_CFG_ROT) || !strcmp(s->cfg_key, "key_single")
                            || !strcmp(s->cfg_key, "key_double") || !strcmp(s->cfg_key, "key_long")) && !ctl_supported()));
}
static const char *val_text_value(const setting_t *s, char *buf, int n) {
    if (s->cfg_key && (!strcmp(s->cfg_key, "bt_codec") || !strcmp(s->cfg_key, "bt_codec_dfw"))) return LV_SYMBOL_RIGHT;   /* the codec's name doesn't fit beside the label: shown inside */
    if (setting_unavailable(s)) return tr(s->cfg_key && !strcmp(s->cfg_key, "ota_allow") ? "Not supported on this install" : "Not on this firmware");
    /* Outdoor Mode overrides these two while it is on: show what is really in effect, not the saved choice (which
     * stays untouched and comes back when Outdoor Mode is turned off) */
    if ((th_null() || th_dunkel()) && s->cfg_key && !strcmp(s->cfg_key, "theme_variant")) return "Dark";
    if (theme_outdoor() && s->cfg_key && !strcmp(s->cfg_key, "theme_variant")) return "Light (Outdoor)";
    if (theme_auto_supported() && (simple_cfg_get_int("theme_variant", 0) == 2) && s->cfg_key && !strcmp(s->cfg_key, "theme_variant"))
        return theme_variant() ? "Light (Auto)" : "Dark (Auto)";
    if (theme_outdoor() && s->cfg_key && !strcmp(s->cfg_key, "brightness")) return "Full (Outdoor)";
    int v = get_val(s);
    switch (s->type) {
        case ST_TOGGLE:
            return tr(v ? "On" : "Off");
        case ST_SLIDER:
            fmt_slider(s, v, buf, n);
            break;
        case ST_CYCLER:
        case ST_CHOICE:
            return (v >= 0 && v < s->nopts) ? tr(s->opts[v]) : "?";
        case ST_READONLY:
            if (s->ro_val && !strcmp(s->ro_val, "@temp")) read_batt_temp(buf, n);
            else if (s->ro_val && !strcmp(s->ro_val, "@about")) read_about(buf, n);
            else return tr(s->ro_val ? s->ro_val : "");
            break;
        case ST_ACTION:
            return tr((s->apply == apply_rescan && scanner_active()) ? "Stop" : (s->ro_val ? s->ro_val : ""));
    }
    return buf;
}

static const char *val_text(const setting_t *s, char *buf, int n) {
    if (n <= 0) return "";
    buf[0] = 0;
    const char *v = val_text_value(s, buf, n);
    if (v != buf) snprintf(buf, n, "%s", v ? v : "");
    return buf;
}

/* ---- shared widgets ----------------------------------------------------- */
#define ACCENT UI_RED

static lv_obj_t *g_list_rows[N_SETTINGS];   /* value labels, to refresh in place */

/* Rescan Library row: title shows "Scanning... N songs" and the action word reads "Stop" ("Cancel" is cut off in the 96 px box) while the scanner thread
 * runs. The timer lives and dies with the row, so leaving the screen and coming back rebuilds it from the counter. */
typedef struct {
    lv_obj_t *lbl, *vl;
    lv_timer_t *tm;
    int sound;                                         /* the Sound Scan row (Smart Playlists) */
} rescan_row_t;
static void setting_text_if_changed(lv_obj_t *label, const char *text) {
    if (strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}
static int is_live_row(const setting_t *s) {
    return s->apply == apply_rescan || (s->apply == apply_sound_scan && sonic_enabled());
}
/* Sound Scan: "Scanned 30%", with what a tap does beside it; where it stands exactly is on the Library's page and in the toast */
static void sound_row_tick(rescan_row_t *rr) {
    sonic_status_t s;
    char b[40], state[64], detail[96];
    sonic_status(&s);
    int all = s.total > 0 && s.done >= s.total, pct = s.total > 0 ? (int)((long long)s.done * 100 / s.total) : 0;
    if (all) snprintf(b, sizeof b, "%s", tr("All songs scanned"));
    else if (s.total > 0) snprintf(b, sizeof b, "Scanned %d%%", pct);
    else snprintf(b, sizeof b, "%s", tr("Sound Scan"));
    if (th_zune()) {
        sonic_status_text(state, sizeof state, detail, sizeof detail);
        for (char *c = b; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        for (char *c = state; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        setting_text_if_changed(rr->vl, all ? detail : state);
    } else setting_text_if_changed(rr->vl, all ? LV_SYMBOL_OK : sonic_paused() ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    setting_text_if_changed(rr->lbl, b);
}
static void rescan_row_tick(lv_timer_t *t) {
    rescan_row_t *rr = lv_timer_get_user_data(t);
    char b[40];
    if (rr->sound) {
        sound_row_tick(rr);
        return;
    }
    if (scanner_active()) {
        int done = 0;
        scanner_progress(&done, NULL);
        if (done >= 1000) snprintf(b, sizeof b, "Scanning... %d,%03d", done / 1000, done % 1000);
        else             snprintf(b, sizeof b, "Scanning... %d", done);
        if (th_zune()) {
            for (char *c = b; *c; c++) if (*c >= 'A' && *c <= 'Z') *c += 32;
        }
        setting_text_if_changed(rr->lbl, b);
        setting_text_if_changed(rr->vl, th_zune() ? "tap to stop" : tr("Stop"));
    } else {
        setting_text_if_changed(rr->lbl, th_zune() ? "rescan library" : tr("Rescan Library"));
        setting_text_if_changed(rr->vl, th_zune() ? "looks for new and changed music" : LV_SYMBOL_REFRESH);
    }
}
static void rescan_row_del_cb(lv_event_t *e) {
    rescan_row_t *rr = lv_event_get_user_data(e);
    lv_timer_delete(rr->tm);
    free(rr);
}
static int g_nav_pending;
static const setting_t *g_active;           /* setting shown in the detail screen */
static lv_obj_t *g_detail_root;
static lv_obj_t *g_setlist_root;            /* SCR_SETLIST root: one category's rows, rebuilt per entry */
static const char *g_active_group;          /* which category SCR_SETLIST is currently showing */
static void apply_grp_musicinfo(int v) {
    (void)v;
    g_active_group = "Show on screen";
    setlist_refresh();
}
static void apply_grp_immersive(int v) {
    (void)v;
    g_active_group = "Lyrics & Immersive";
    setlist_refresh();
}
/* Settings sub-groups: short pages within a category; back steps up one level */
static void apply_grp_textlayout(int v) {
    (void)v;
    g_active_group = "Text & layout";
    setlist_refresh();
}
static void apply_grp_screenstandby(int v) {
    (void)v;
    g_active_group = "Screensaver & lock";
    setlist_refresh();
}
static void apply_grp_onlineextras(int v) {
    (void)v;
    g_active_group = "Online services";
    setlist_refresh();
}
static void apply_grp_musicscreen(int v) {
    (void)v;
    g_active_group = "Music screen";
    setlist_refresh();
}
static void apply_grp_discocolours(int v) {
    (void)v;
    g_active_group = "Colours";
    setlist_refresh();
}
static void apply_grp_discolayout(int v) {
    (void)v;
    g_active_group = "Gestures";
    setlist_refresh();
}
static void apply_grp_datetime(int v) {
    (void)v;
    g_active_group = "Date & Time";
    setlist_refresh();
}
static void apply_howto(int v) {
    (void)v;
    g_active_group = "How to";
    setlist_refresh();
}
static void apply_grp_help(int v) {
    (void)v;
    g_active_group = "Help";
    setlist_refresh();
}
static void apply_grp_about(int v) {
    (void)v;
    g_active_group = "About";
    setlist_refresh();
}
static void apply_volkeys_group(int v) {
    (void)v;
    g_active_group = "Volume Keys";
    setlist_refresh();
}
static void apply_grp_charging(int v) {
    (void)v;
    g_active_group = "Charging";
    setlist_refresh();
}
static void smart_rows_async(void *u) {
    (void)u;
    if (screen_current() == SCR_SETLIST && g_active_group && !strcmp(g_active_group, "Smart Playlists")) setlist_refresh();
}
static void apply_grp_smart(int v) {
    (void)v;
    g_active_group = "Smart Playlists";
    setlist_refresh();
}
static void apply_ma_group(int v) {
    (void)v;
    ma_settings_load();
    g_active_group = "Sendspin";
    setlist_refresh();
}
void settings_open_ma(void) {
    apply_ma_group(0);
}      /* host renders */
void settings_open_volkeys(void) {
    apply_volkeys_group(0);
}   /* host renders */
void settings_open_ma_delay(void) {
    for (int i = 0; i < (int)(sizeof TABLE / sizeof TABLE[0]); i++) if (TABLE[i].cfg_key && !strcmp(TABLE[i].cfg_key, "ma_delay_ms")) {
        settings_open_detail(i);
        return;
    }
}
/* screen_back() on SCR_SETLIST: a sub-group (Screensaver & lock, Sendspin) steps back to its parent on the same screen */
static void apply_theme_settings(int v) {
    (void)v;
    g_active_group = "Theme settings";
    setlist_refresh();
}
static void apply_sleep_settings(int v) {
    (void)v;
    g_active_group = "Sleep timer";
    setlist_refresh();
}
static void apply_bluetooth_connection(int v) {
    (void)v;
    bt_open();
}
static void apply_shared_navigation(int v) {
    (void)v;
    g_active_group = "Menus & gestures";
    setlist_refresh();
}
static const struct {
    const char *child, *parent;
} SUBGROUP[] = {
    { "Text & layout", "Display" },
    { "Lyrics & Immersive", "Display" },
    { "Screensaver & lock", "Display" },
    { "Menus & gestures", "Display" },
    { "Gestures", "Menus & gestures" },
    { "Theme settings", "Display" },
    { "Colours", "Theme settings" },
    { "Music screen", "Theme settings" },
    { "Show on screen", "Music screen" },
    { "Sleep timer", "Playback" },
    { "Sendspin", "Connectivity" },
    { "Online services", "Connectivity" },
    { "Smart Playlists", "Library" },
    { "Charging", "Battery & power" },
    { "Date & Time", "System" },
    { "Volume Keys", "System" },
    { "Help", "System" },
    { "How to", "Help" },
    { "About", "System" } };
/* Some themes have a page's rows one level up (settings_page): a page never has just one. */
static const char *subgroup_parent(int i) {
    if (own_theme() && !strcmp(SUBGROUP[i].child, "Show on screen")) return "Theme settings";
    if (!has_hints() && !strcmp(SUBGROUP[i].child, "How to")) return "System";
    return SUBGROUP[i].parent;
}
static const char *g_only;                               /* the page setlist_open_only() opened */
int settings_back_consumed(void) {
    if (!g_active_group) return 0;
    if (g_only && !strcmp(g_active_group, g_only)) {
        g_only = NULL;
        return 0;
    }
    for (size_t i = 0; i < sizeof SUBGROUP / sizeof SUBGROUP[0]; i++)
        if (!strcmp(g_active_group, SUBGROUP[i].child)) {
            g_active_group = subgroup_parent((int)i);
            setlist_refresh();
            return 1;
        }
    return 0;
}
/* Category order for the top-level Settings screen (the page names are those in LAYOUT). */
static const char *const GROUPS[] = { "Display", "Playback", "Audio", "Library", "Connectivity", "Battery & power", "System" };
static const char *const GROUP_ICONS[] = { LV_SYMBOL_IMAGE, LV_SYMBOL_PLAY, LV_SYMBOL_AUDIO, LV_SYMBOL_DIRECTORY,
    LV_SYMBOL_WIFI, LV_SYMBOL_BATTERY_3, LV_SYMBOL_SETTINGS };
#define N_GROUPS ((int)(sizeof(GROUPS)/sizeof(GROUPS[0])))



/* ---- detail screen ------------------------------------------------------ */
static void detail_back_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) screen_back();
}

/* VALUE_CHANGED: apply live only (no flash write); RELEASED persists once. This
 * avoids rewriting the whole config file on every pixel of a slider drag. */
static int is_sync_delay(const setting_t *s) {
    return s && s->cfg_key && !strcmp(s->cfg_key, "ma_delay_ms");
}
static int snap_step(const setting_t *s, int v) {
    return s->step > 1 ? s->min + (v - s->min + s->step / 2) / s->step * s->step : v;
}
static int slider_snaps(const setting_t *s) {
    return is_sync_delay(s) || is_charge_limit(s);
}
/* A slider let go at v: saved, and passed on where dragging didn't already do it */
static void slider_commit(const setting_t *s, int v) {
    if (!s->cfg_key) return;
    g_set_prev = get_val(s);
    simple_cfg_set_int(s->cfg_key, v);
    if (is_sync_delay(s)) ma_delay_changed();          /* restart with the saved value */
    if (is_charge_limit(s) && v != g_set_prev) apply_charge_limit(v);
}
static void detail_slider_cb(lv_event_t *e) {
    if (!g_active || display_blocked(g_active)) return;
    lv_obj_t *sl = lv_event_get_target(e);
    int v = lv_slider_get_value(sl);
    if (slider_snaps(g_active)) {
        int sv = snap_step(g_active, v);
        if (sv != v) {
            v = sv;
            lv_slider_set_value(sl, v, LV_ANIM_OFF);
        }
    }   /* 10 ms or 5 % steps */
    if (g_active->apply) g_active->apply(v);
    lv_obj_t *vl = lv_event_get_user_data(e);
    if (vl) {
        char b[16];
        fmt_slider(g_active, v, b, sizeof b);
        lv_label_set_text(vl, b);
    }   /* keep %/px unit while dragging */
}
static int outdoor_holds(const setting_t *s) {
    return theme_outdoor() && s->cfg_key && !strcmp(s->cfg_key, "brightness");
}
static void detail_slider_release_cb(lv_event_t *e) {
    if (!g_active || display_blocked(g_active)) return;
    lv_obj_t *sl = lv_event_get_target(e);
    if (outdoor_holds(g_active)) return;                 /* Outdoor keeps the user's own level untouched */
    int v = lv_slider_get_value(sl);
    if (slider_snaps(g_active)) {
        v = snap_step(g_active, v);
        lv_slider_set_value(sl, v, LV_ANIM_OFF);
    }
    slider_commit(g_active, v);
}
/* Sync Delay: a double tap on the slider puts it back to 0 ms (LVGL 9.2 has no double-click event: two short clicks
 * on the same slider within 400 ms) */
static int slider_double_tap(lv_obj_t *o) {
    static lv_obj_t *last_o;
    static uint32_t last_t;
    uint32_t now = lv_tick_get();
    int dbl = last_o == o && now - last_t < 400;
    last_o = dbl ? NULL : o;
    last_t = now;
    return dbl && g_active && g_active->cfg_key && !strcmp(g_active->cfg_key, "ma_delay_ms");
}
static void detail_slider_dbl_cb(lv_event_t *e) {
    lv_obj_t *sl = lv_event_get_target(e);
    if (!slider_double_tap(sl)) return;
    lv_slider_set_value(sl, 0, LV_ANIM_ON);
    lv_obj_t *vl = lv_event_get_user_data(e);
    if (vl) {
        char b[16];
        fmt_slider(g_active, 0, b, sizeof b);
        lv_label_set_text(vl, b);
    }
    simple_cfg_set_int("ma_delay_ms", 0);
    ma_delay_changed();
}
/* Sync Delay: - / + nudge it by one 10 ms step */
static void detail_nudge_cb(lv_event_t *e) {
    if (!g_active || !is_sync_delay(g_active)) return;
    lv_obj_t *sl = lv_event_get_user_data(e);
    int d = (int)(intptr_t)lv_obj_get_user_data(lv_event_get_target(e));
    int v = snap_step(g_active, lv_slider_get_value(sl)) + d * g_active->step;
    if (v < g_active->min) v = g_active->min;
    if (v > g_active->max) v = g_active->max;
    lv_slider_set_value(sl, v, LV_ANIM_OFF);
    lv_obj_send_event(sl, LV_EVENT_VALUE_CHANGED, NULL);     /* the value label follows */
    simple_cfg_set_int("ma_delay_ms", v);
    ma_delay_changed();
}
static void nudge_button(lv_obj_t *parent, lv_obj_t *sl, const char *txt, int dir, int x) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 52, 40);
    lv_obj_align(b, LV_ALIGN_TOP_MID, x, 198);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_user_data(b, (void *)(intptr_t)dir);
    lv_obj_add_event_cb(b, detail_nudge_cb, LV_EVENT_CLICKED, sl);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, TF(UI_16), 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
}
static void detail_cycle_cb(lv_event_t *e) {
    if (!g_active || display_blocked(g_active)) return;
    if (th_null() && g_active->cfg_key && !strcmp(g_active->cfg_key, "null_side")) {
        ui_toast("Null is right-handed only");
        return;
    }
    if ((th_null() || th_dunkel()) && g_active->cfg_key && !strcmp(g_active->cfg_key, "theme_variant")) {
        ui_toast(th_blink() ? "Blink takes its skin colour from the cover" : th_tide() ? "Tide has its own two colours" : th_peek() ? "Peek has its own two colours" : th_ring() ? "Ring takes its colours from the cover" : th_dunkel() ? "Dunkel is always dark" : "Null uses a fixed dark appearance");
        return;
    }
    if (theme_outdoor() && g_active->cfg_key && !strcmp(g_active->cfg_key, "theme_variant")) {
        ui_toast("Outdoor Mode keeps Light on");   /* a Dark/Light change could not show until Outdoor Mode is off */
        return;
    }
    int dir = (int)(uintptr_t)lv_event_get_user_data(e);
    int v = (nav_setting(g_active) ? g_nav_pending : get_val(g_active)) + dir;
    if (v < 0) v = shown_opts(g_active)-1;
    if (v >= shown_opts(g_active)) v = 0;
    if (nav_setting(g_active)) g_nav_pending = v;
    else set_val(g_active, v);
    /* rebuild detail body to reflect new value */
    void setting_detail_refresh(void);
    setting_detail_refresh();
}
static void detail_toggle_cb(lv_event_t *e) {
    if (!g_active || display_blocked(g_active)) return;
    lv_obj_t *sw = lv_event_get_target(e);
    set_val(g_active, lv_obj_has_state(sw, LV_STATE_CHECKED) ? 1 : 0);
}
static lv_obj_t *make_list(lv_obj_t *root);
static lv_obj_t *setting_card(lv_obj_t *list);
/* Dunkel, Tide, Blink and Disco: menu rows follow Settings > Text size, close to the Library's spacing */
static int menu_tight(void) {
    return th_dunkel() || th_disco();
}
static int menu_row_h(void) {
    return th_null() ? 64 : !menu_tight() ? TH_ROW_H : theme_font_size() == 0 ? 40 : 46;
}
/* a menu row's name: Disco's is one size up (18 / 20 / 22 px) */
static const lv_font_t *menu_face(void) {
    if (th_disco()) return theme_font_size() == 2 ? TF(UI_22) : TF(UI_20);
    return th_dunkel() ? TF(UI_20) : th_simple() ? ui_font_cjk(20) : TH_F_LIST;
}
/* one-line rows: every label on the row's middle line, whatever its height */
static void menu_row_centre(lv_obj_t *row) {
    if (!menu_tight()) return;
    for (uint32_t i = 0; i < lv_obj_get_child_count(row); i++) {
        lv_obj_t *l = lv_obj_get_child(row, i);
        if (!lv_obj_check_type(l, &lv_label_class) || lv_obj_get_style_align(l, 0) != LV_ALIGN_DEFAULT) continue;
        int h = lv_font_get_line_height(lv_obj_get_style_text_font(l, 0));
        lv_obj_set_height(l, h);
        lv_obj_set_y(l, (menu_row_h() - h) / 2);
    }
}
static lv_obj_t *g_choice_list;                         /* the open choice's rows */
static void detail_choice_async(void *u) {
    (void)u;
    int y = g_choice_list && lv_obj_is_valid(g_choice_list) ? lv_obj_get_scroll_y(g_choice_list) : 0;
    g_choice_list = NULL;
    setting_detail_refresh();
    if (y > 0 && g_choice_list) {                       /* stay where the tapped row is */
        lv_obj_update_layout(g_choice_list);
        lv_obj_scroll_to_y(g_choice_list, y, LV_ANIM_OFF);
    }
}
static void detail_choice_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (!g_active) return;
    /* Until exec, every widget still belongs to the running theme. Do not let a second
     * tap on moving/rebuilt rows overwrite the pending theme selection. */
    if (g_active->cfg_key && !strcmp(g_active->cfg_key, "theme_preset")) {
        if (g_reload_tm) return;
        if (i == theme_preset() && i == get_val(g_active)) return;
    } else if (i == get_val(g_active)) return;
    set_val(g_active, i);                               /* a theme re-launches the UI from here */
    if (g_active->cfg_key && !strcmp(g_active->cfg_key, "theme_preset") && g_reload_tm) return;
    lv_async_call(detail_choice_async, NULL);           /* the tick moves after this event (rows can't delete themselves) */
}

static void nav_apply_cb(lv_event_t *e) {
    if (!g_active || display_blocked(g_active)) return;
    (void)e;
    if (!g_active || !nav_setting(g_active)) return;
    if (simple_cfg_set_int(g_active->cfg_key, g_nav_pending) < 0) {
        ui_toast("Couldn't save settings");
        return;
    }
    ui_toast("Saved");
    screen_back();
}
/* ==== Zune settings (Figma 49-59, 76): the root as a dial of sections, each section a pivot page of rows (name over
 * its value in the accent, on/off rows as a switch), choices as a dial, sliders as an arc on the rim ==== */
LV_FONT_DECLARE(font_zune_regular_16) LV_FONT_DECLARE(font_zune_regular_19) LV_FONT_DECLARE(font_zune_regular_12) LV_FONT_DECLARE(font_zune_semibold_11)
LV_FONT_DECLARE(font_zune_light_96) LV_FONT_DECLARE(font_zune_regular_14)
static void row_cb(lv_event_t *e);
static void list_back_cb(lv_event_t *e);
static lv_obj_t *make_list(lv_obj_t *root);
/* Themes offered: Disco first; the other presets stay in the code and keep working if already selected, but are not
 * offered here for now (retired IDs have no name). Rows still carry the real preset index. */
static const int THEME_SHOWN[] = { THEME_PRESET_DUNKEL, THEME_PRESET_TIDE, THEME_PRESET_BLINK, THEME_PRESET_PEEK, THEME_PRESET_RING, THEME_PRESET_DISCO, THEME_PRESET_NULL, THEME_PRESET_SIMPLE, THEME_PRESET_ZUNE, THEME_PRESET_BRAUN, THEME_PRESET_STONE, THEME_PRESET_CLASSIC };
#define N_THEME_SHOWN ((int)(sizeof THEME_SHOWN / sizeof THEME_SHOWN[0]))
static void detail_choice_cb(lv_event_t *e);
static void classic_choice_cb(lv_event_t *e) {
    if (g_active && theme_outdoor() && g_active->cfg_key && !strcmp(g_active->cfg_key, "theme_variant")) {
        ui_toast("Outdoor Mode keeps Light on");
        return;
    }
    detail_choice_cb(e);
}
/* Graphite: a cycler / choice as its menu list, the current option ticked; Light / dark reads Light, Dark, Auto.
 * Returns the y under the list (for the description), 0 when the setting keeps the shared layout. */
static int classic_detail_list(const setting_t *s, int v) {
    if (!th_classic() || !(s->type == ST_CYCLER || s->type == ST_CHOICE) || !s->opts || nav_setting(s)
       || (s->cfg_key && !strcmp(s->cfg_key, "disco_side_pick"))) return 0;
    int is_theme = s->cfg_key && !strcmp(s->cfg_key, "theme_preset");
    int is_variant = s->cfg_key && !strcmp(s->cfg_key, "theme_variant");
    static const int VARIANT_ORDER[3] = { 1, 0, 2 };
    int n = is_theme ? N_THEME_SHOWN : shown_opts(s);
    int h = (n < 6 ? n : 6) * 34;
    lv_obj_t *list = classic_list(g_detail_root, 78, h), *cur = NULL;
    if (n <= 6) {
        lv_obj_set_style_pad_bottom(list, 0, 0);
        lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLLABLE);
    }   /* all fit: a still list */
    for (int r = 0; r < n; r++) {
        int i = is_theme ? THEME_SHOWN[r] : (is_variant && n == 3) ? VARIANT_ORDER[r] : r;
        char nm[40];
        snprintf(nm, sizeof nm, "%s", tr(s->opts[i]));
        if (is_theme && nm[0] >= 'a' && nm[0] <= 'z' && !strchr(nm, '_')) nm[0] -= 'a' - 'A';   /* "stone" -> "Stone" */
        lv_obj_t *row = classic_row(list, nm, 0);
        if (s->opts == i18n_lang_names) lv_obj_set_style_text_font(lv_obj_get_child(row, 0), TF(USER_16), 0);   /* native names: any script */
        ui_on(row, classic_choice_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "settings.detail_choice", UI_CORE);
        if (i == v) {
            lv_obj_t *ck = lv_label_create(row);
            lv_label_set_text(ck, LV_SYMBOL_OK);
            lv_obj_set_style_text_font(ck, TF(UI_16), 0);
            lv_obj_set_style_text_color(ck, TC(TEXT_PRIMARY), 0);
            lv_obj_align(ck, LV_ALIGN_RIGHT_MID, -10, 0);
            cur = row;
        }
    }
    if (cur && n > 6) {
        lv_obj_update_layout(list);
        lv_obj_scroll_to_view(cur, LV_ANIM_OFF);
    }   /* a long list: the ticked option in view */
    return 78 + h + 10;
}
static void zlower(char *o, size_t n, const char *s) {
    size_t i = 0;
    for (; s && s[i] && i + 1 < n; i++) o[i] = (s[i] >= 'A' && s[i] <= 'Z') ? s[i] + 32 : s[i];
    o[i] = 0;
}
/* Descriptions follow GROUPS; category names/order come from that shared root. */
static const char *const GROUP_DESCRIPTIONS[] = {
    "theme, screensaver, menus, lyrics", "play mode, resume, sleep timer",
    "equalizer, volume, balance, modes", "rescan, artists, album view",
    "wi-fi, sendspin, bluetooth", "battery, charging, shut down",
    "update, language, date, help, about"
};
_Static_assert(sizeof GROUP_DESCRIPTIONS/sizeof *GROUP_DESCRIPTIONS == N_GROUPS, "one description per category");
static int g_zset_focus;
static void zset_go(void *p) {
    int i = (int)(intptr_t)p;
    g_active_group = GROUPS[i];
    screen_show(SCR_SETLIST);
}
static void zset_pick(int i) {
    if (i < 0 || i >= N_GROUPS) return;
    g_zset_focus = i;
    lv_async_call(zset_go, (void *)(intptr_t)i);
}
static void zsettings_root(lv_obj_t *root) {
    lv_obj_clean(root);
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    static char names[N_GROUPS][64];
    const char *lb[N_GROUPS];
    for (int i = 0; i < N_GROUPS; i++) {
        zlower(names[i], sizeof names[i], GROUPS[i]);
        lb[i] = names[i];
    }
    zdial_wrap_next();                                             /* the settings dial loops, like home */
    zdial_build(root, lb, N_GROUPS, g_zset_focus, zset_pick, 74, "settings.zune");
    for (int i = 0; i < N_GROUPS; i++) zdial_set_sub(i, GROUP_DESCRIPTIONS[i]);
    zune_status(root, SCR_SETTINGS);
    lv_obj_t *t = lv_label_create(root);
    kit_keep(t);
    lv_label_set_text(t, "SETTINGS");
    lv_obj_set_style_text_font(t, &font_zune_semibold_11, 0);
    lv_obj_set_style_text_letter_space(t, 2, 0);
    lv_obj_set_style_text_color(t, TC(TEXT_MUTED), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 38);
}

/* a section page */
static void zswitch_paint(lv_obj_t *sw, int on) {
    lv_obj_set_style_bg_color(sw, on ? TC(ACCENT_PRIMARY) : TC(CONTROL_TRACK), 0);
    lv_obj_t *k = lv_obj_get_child(sw, 0);
    if (k) lv_obj_align(k, on ? LV_ALIGN_RIGHT_MID : LV_ALIGN_LEFT_MID, on ? -3 : 3, 0);
}
static void zrow_toggle_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    lv_obj_t *row = lv_event_get_current_target(e);
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    const setting_t *s = &TABLE[idx];
    if (display_blocked(s)) return;
    if (setting_unavailable(s)) {
        ui_toast(tr("Not supported on this install"));
        return;
    }
    set_val(s, !get_val(s));
    lv_obj_t *sw = lv_obj_get_child(row, -1);
    if (sw) zswitch_paint(sw, get_val(s) != 0);
}
/* rows hug the glass: the further from the middle, the further in */
static void zcurve(lv_obj_t *list) {
    for (uint32_t i = 0; i < lv_obj_get_child_count(list); i++) {
        lv_obj_t *r = lv_obj_get_child(list, i);
        lv_area_t a;
        lv_obj_get_coords(r, &a);
        if (a.y2 < -60 || a.y1 > 420) continue;
        int cy = (a.y1 + a.y2) / 2, dy = abs(cy - 172), x = 30 + dy * dy / 190;
        if (x > 150) x = 150;
        int e = abs(cy - 180) + 12;
        int right = e < 178 ? 180 + (int)sqrtf((float)(180 * 180 - e * e)) - 24 : 200;
        if (right > 330) right = 330;
        if (lv_obj_get_style_translate_x(r, 0) != x) lv_obj_set_style_translate_x(r, x, 0);      /* on every scroll step: only what moved */
        int w = right - x > 230 ? right - x : 230;               /* near the rim a name runs into the fade; squeezed, it shrank or began to scroll sideways */
        if (lv_obj_get_style_width(r, 0) != w) lv_obj_set_width(r, w);
    }
}
static void zcurve_cb(lv_event_t *e) {
    zcurve(lv_event_get_target(e));
}
static void zsetlist(lv_obj_t *root) {
    LV_FONT_DECLARE(font_zune_light_21) LV_FONT_DECLARE(font_zune_light_24) LV_FONT_DECLARE(font_zune_regular_17)
    char t[64];
    zlower(t, sizeof t, settings_page_title(g_active_group));
    lv_obj_t *list = make_list(root);
    lv_obj_set_pos(list, 0, 100);
    lv_obj_set_size(list, 360, 260);
    lv_obj_set_style_pad_row(list, 5, 0);
    lv_obj_set_style_pad_top(list, 6, 0);
    lv_obj_set_style_pad_bottom(list, 110, 0);
    lv_obj_set_style_pad_left(list, 0, 0);
    lv_obj_set_style_pad_right(list, 0, 0);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_add_event_cb(list, zcurve_cb, LV_EVENT_SCROLL, NULL);
    int indices[N_SETTINGS], count = settings_collect(g_active_group, indices);
    for (int ri = 0; ri < count; ri++) {
        int i = indices[ri];
        const setting_t *s = &TABLE[i];
        lv_obj_t *row = lv_obj_create(list);
        lv_obj_remove_style_all(row);
        kit_keep(row);
        lv_obj_set_size(row, 300, 66);
        lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_remove_flag(row, LV_OBJ_FLAG_SCROLLABLE);
        int onoff = setting_is_onoff(s);
        if (onoff) ui_on(row, zrow_toggle_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i, "settings.zrow", UI_CORE);
        else ui_on(row, row_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i, "settings.row", UI_CORE);
        char nm[64];
        zlower(nm, sizeof nm, tr(display_label(s)));
        lv_obj_t *l = lv_label_create(row);
        kit_keep(l);
        lv_label_set_text(l, nm);
        lv_obj_set_style_text_font(l, zune_font(theme_font_size() == 0 ? &font_zune_light_21 : &font_zune_light_24), 0);
        lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
        lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_width(l, onoff ? lv_pct(70) : lv_pct(96));
        char b[48], v[48];
        v[0] = 0;
        if (!onoff && s->type != ST_TOGGLE) {
            const char *vt = (s->type == ST_ACTION && !s->ro_val) ? "" : val_text(s, b, sizeof b);
            if (is_live_row(s)) vt = "looks for new and changed music";             /* kept current by rescan_row_tick */
            if (vt && (unsigned char)vt[0] != 0xEF) zlower(v, sizeof v, vt);        /* an icon says nothing under the name */
        }
        lv_obj_t *vl = lv_label_create(row);
        kit_keep(vl);
        lv_label_set_text(vl, v);
        lv_obj_set_style_text_font(vl, zune_font(&font_zune_regular_17), 0);
        lv_obj_set_style_text_color(vl, (s->type == ST_READONLY || s->type == ST_ACTION || setting_unavailable(s)) ? TC(TEXT_MUTED) : TC(ACCENT_PRIMARY), 0);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_width(vl, lv_pct(92));
        if (v[0]) {
            lv_obj_set_pos(l, 0, 2);
            lv_obj_set_pos(vl, 2, 35);
        }
        else {
            lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
            lv_obj_add_flag(vl, LV_OBJ_FLAG_HIDDEN);
        }
        g_list_rows[i] = vl;
        if (display_disabled_reason(s)) {
            lv_obj_set_style_opa(row, 150, 0);
            lv_label_set_text(vl, "unavailable");
            lv_obj_remove_flag(vl, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_pos(l, 0, 2);
            lv_obj_set_pos(vl, 2, 35);
        }
        if (is_live_row(s)) {
            rescan_row_t *rr = malloc(sizeof *rr);
            if (rr) {
                rr->sound = s->apply == apply_sound_scan;
                rr->lbl = l;
                rr->vl = vl;
                lv_obj_remove_flag(vl, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_pos(l, 0, 2);
                lv_obj_set_pos(vl, 2, 35);
                rr->tm = lv_timer_create(rescan_row_tick, 400, rr);
                lv_obj_add_event_cb(row, rescan_row_del_cb, LV_EVENT_DELETE, rr);
                rescan_row_tick(rr->tm);
            }
        }
        if (onoff) {
            lv_obj_t *sw = lv_obj_create(row);
            lv_obj_remove_style_all(sw);
            kit_keep(sw);
            lv_obj_set_size(sw, 36, 20);
            lv_obj_set_style_radius(sw, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
            lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -4, 0);
            lv_obj_remove_flag(sw, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            lv_obj_t *k = lv_obj_create(sw);
            lv_obj_remove_style_all(k);
            kit_keep(k);
            lv_obj_set_size(k, 14, 14);
            lv_obj_set_style_radius(k, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(k, TC(FIXED_MEDIA_WHITE), 0);
            lv_obj_set_style_bg_opa(k, LV_OPA_COVER, 0);
            lv_obj_remove_flag(k, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
            zswitch_paint(sw, get_val(s) != 0);
            if (setting_unavailable(s)) lv_obj_set_style_opa(sw, LV_OPA_40, 0);
        }
    }
    if (!count) {
        lv_obj_t *e = lv_label_create(list);
        kit_keep(e);
        lv_label_set_text(e, "nothing to set here");
        lv_obj_set_style_text_font(e, zune_font(&font_zune_regular_14), 0);
        lv_obj_set_style_text_color(e, TC(TEXT_MUTED), 0);
    }
    for (int k = 0; k < 2; k++) {                                           /* fades: top and bottom */
        lv_obj_t *f = lv_obj_create(root);
        lv_obj_remove_style_all(f);
        kit_keep(f);
        lv_obj_set_size(f, 360, k ? 100 : 112);
        lv_obj_align(f, k ? LV_ALIGN_BOTTOM_MID : LV_ALIGN_TOP_MID, 0, 0);
        lv_obj_set_style_bg_color(f, TC(CANVAS), 0);
        lv_obj_set_style_bg_grad_color(f, TC(CANVAS), 0);
        lv_obj_set_style_bg_grad_dir(f, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_main_opa(f, k ? LV_OPA_TRANSP : LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_opa(f, k ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_main_stop(f, k ? 0 : 150, 0);
        lv_obj_set_style_bg_grad_stop(f, k ? 170 : 255, 0);
        lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE);
    }
    zune_pivot(root, t, list_back_cb);
    zune_status(root, SCR_SETLIST);
    lv_obj_update_layout(list);
    zcurve(list);
}

/* a choice: the options as a dial, the current one in the accent; a slider: an arc on the rim with the value big */
static void zdetail_back(void *u) {
    (void)u;
    screen_back();
}
static int g_zdetail_theme;                                 /* the dial lists THEME_SHOWN: a row is not a preset ID */
static void zdetail_pick(int i) {
    const setting_t *s = g_active;
    if (g_zdetail_theme) {
        if (i < 0 || i >= N_THEME_SHOWN) return;
        i = THEME_SHOWN[i];
    }
    if (!s || display_blocked(s) || i < 0 || i >= shown_opts(s)) return;
    int is_theme = s->cfg_key && !strcmp(s->cfg_key, "theme_preset");
    if (is_theme && g_reload_tm) return;
    if (i != get_val(s) || (is_theme && i != theme_preset())) set_val(s, i);
    if (is_theme && g_reload_tm) return;                     /* the UI re-launches into the new theme */
    lv_async_call(zdetail_back, NULL);
}
static lv_obj_t *g_zsl_num, *g_zsl_unit;
static void zslider_show(const setting_t *s, int v) {
    char b[24];
    fmt_slider(s, v, b, sizeof b);
    char num[24];
    size_t n = 0;                             /* the figure big; any unit letters small under it */
    for (const char *p = b; *p && n + 1 < sizeof num; p++) if ((*p >= '0' && *p <= '9') || *p == '%' || *p == '.' || *p == '-' || *p == ':') num[n++] = *p;
    num[n] = 0;
    lv_label_set_text(g_zsl_num, n ? num : b);
    char u[48];
    if (n && strlen(num) != strlen(b)) zlower(u, sizeof u, b);
    else u[0] = 0;
    lv_label_set_text(g_zsl_unit, u);
}
static void zarc_cb(lv_event_t *e) {
    const setting_t *s = g_active;
    if (!s || display_blocked(s)) return;
    lv_obj_t *a = lv_event_get_target(e);
    int v = lv_arc_get_value(a);
    if (s->step > 1) v = s->min + (v - s->min + s->step / 2) / s->step * s->step;
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) {
        if (!slider_double_tap(a)) return;
        lv_arc_set_value(a, 0);
        zslider_show(s, 0);
        simple_cfg_set_int("ma_delay_ms", 0);
        ma_delay_changed();
        return;
    }
    if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
        if (s->apply) s->apply(v);
        zslider_show(s, v);
    }
    else if (lv_event_get_code(e) == LV_EVENT_RELEASED && !outdoor_holds(s)) slider_commit(s, v);
}
static int zdetail(lv_obj_t *root) {
    const setting_t *s = g_active;
    if (s->type == ST_SLIDER) {
        lv_obj_clean(root);
        lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
        int v = get_val(s);
        if (outdoor_holds(s)) v = ui_effective_brightness();
        lv_obj_t *a = lv_arc_create(root);
        kit_keep(a);
        lv_obj_set_size(a, 336, 336);
        lv_obj_center(a);
        lv_arc_set_rotation(a, 135);
        lv_arc_set_bg_angles(a, 0, 270);
        lv_arc_set_range(a, s->min, s->max);
        lv_arc_set_value(a, v);
        lv_obj_set_style_arc_width(a, 4, LV_PART_MAIN);
        lv_obj_set_style_arc_width(a, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_color(a, TC(CONTROL_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_color(a, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(a, true, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(a, TC(ACCENT_PRIMARY), LV_PART_KNOB);
        lv_obj_set_style_bg_opa(a, LV_OPA_COVER, LV_PART_KNOB);
        lv_obj_set_style_pad_all(a, 6, LV_PART_KNOB);
        lv_obj_set_ext_click_area(a, 16);
        if (outdoor_holds(s)) lv_obj_add_state(a, LV_STATE_DISABLED);
        lv_obj_add_event_cb(a, zarc_cb, LV_EVENT_VALUE_CHANGED, NULL);
        lv_obj_add_event_cb(a, zarc_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(a, zarc_cb, LV_EVENT_SHORT_CLICKED, NULL);
        lv_obj_t *cap = lv_label_create(root);
        kit_keep(cap);
        char c[64], cu[64];
        zlower(c, sizeof c, tr(display_label(s)));
        for (size_t k = 0; ; k++) {
            cu[k] = (c[k] >= 'a' && c[k] <= 'z') ? c[k] - 32 : c[k];
            if (!c[k] || k + 2 >= sizeof cu) {
                cu[k] = 0;
                break;
            }
        }
        lv_label_set_text(cap, cu);
        lv_obj_set_style_text_font(cap, &font_zune_semibold_11, 0);
        lv_obj_set_style_text_letter_space(cap, 2, 0);
        lv_obj_set_style_text_color(cap, TC(TEXT_MUTED), 0);
        lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 104);
        g_zsl_num = lv_label_create(root);
        kit_keep(g_zsl_num);
        lv_obj_set_style_text_font(g_zsl_num, zune_font(&font_zune_light_96), 0);
        lv_obj_set_style_text_color(g_zsl_num, TC(TEXT_PRIMARY), 0);
        lv_obj_align(g_zsl_num, LV_ALIGN_TOP_MID, 0, 118);
        g_zsl_unit = lv_label_create(root);
        kit_keep(g_zsl_unit);
        lv_obj_set_style_text_font(g_zsl_unit, zune_font(&font_zune_regular_16), 0);
        lv_obj_set_style_text_color(g_zsl_unit, TC(TEXT_MUTED), 0);
        lv_obj_align(g_zsl_unit, LV_ALIGN_TOP_MID, 0, 250);
        zslider_show(s, v);
        lv_obj_t *h = lv_label_create(root);
        kit_keep(h);
        lv_label_set_text(h, "drag around the rim");
        lv_obj_set_style_text_font(h, zune_font(&font_zune_regular_16), 0);
        lv_obj_set_style_text_color(h, TC(TEXT_MUTED), 0);
        lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 272);
        return 1;
    }
    if ((s->type == ST_CYCLER || s->type == ST_CHOICE) && !nav_setting(s) && shown_opts(s) > 0 && shown_opts(s) <= ZDIAL_MAX
       && !(s->cfg_key && !strcmp(s->cfg_key, "disco_side_pick"))) {
        lv_obj_clean(root);
        lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
        lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
        lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
        static char names[ZDIAL_MAX][40];
        const char *lb[ZDIAL_MAX];
        int is_theme = s->cfg_key && !strcmp(s->cfg_key, "theme_preset");
        int n = is_theme ? N_THEME_SHOWN : shown_opts(s);       /* themes: only the offered presets, no nameless rows */
        g_zdetail_theme = is_theme;
        int v = get_val(s), f = 0;
        for (int r = 0; r < n; r++) {
            int i = is_theme ? THEME_SHOWN[r] : r;
            zlower(names[r], sizeof names[r], tr(s->opts[i]));
            lb[r] = names[r];
            if (i == v) f = r;
        }
        zdial_build(root, lb, n, f, zdetail_pick, 100, "settings.zdetail");
        if ((is_theme ? THEME_SHOWN[f] : f) == v) zdial_set_color(f, TC(ACCENT_PRIMARY));
        if (s->opt_descs) for (int r = 0; r < n; r++) {
            int i = is_theme ? THEME_SHOWN[r] : r;
            if (s->opt_descs[i]) {
                char d[120];
                zlower(d, sizeof d, tr(s->opt_descs[i]));
                zdial_set_sub(r, d);
            }
        }
        char t[64];
        zlower(t, sizeof t, tr(display_label(s)));
        zune_pivot(root, t, detail_back_cb);
        zune_status(root, SCR_SETTING_DETAIL);
        return 1;
    }
    return 0;
}
void setting_detail_refresh(void) {
    if (!g_detail_root || !g_active) return;
    if (is_gif(g_active)) gif_saver_scan();
    if (th_zune() && zdetail(g_detail_root)) return;
    lv_obj_clean(g_detail_root);
    lv_obj_set_style_bg_color(g_detail_root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_detail_root, LV_OPA_COVER, 0);
    ui_header_cb(g_detail_root, display_label(g_active), detail_back_cb);   /* shared header */

    const setting_t *s = g_active;
    int v = nav_setting(s) ? g_nav_pending : get_val(s);
    if (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) v = 0;

    int clist = classic_detail_list(s, v);   /* Graphite: every option as a menu row */
    if (clist) {
    }
    else if (s->type == ST_SLIDER) {
        lv_obj_t *sl = lv_slider_create(g_detail_root);
        lv_obj_set_size(sl, 220, 12);
        lv_obj_set_ext_click_area(sl, 14);
        lv_obj_align(sl, LV_ALIGN_TOP_MID, 0, 174);
        lv_slider_set_range(sl, s->min, s->max);
        if (outdoor_holds(s)) {
            v = ui_effective_brightness();
            lv_obj_add_state(sl, LV_STATE_DISABLED);
        }
        lv_slider_set_value(sl, v, LV_ANIM_OFF);
        lv_obj_set_style_bg_color(sl, TC(SURFACE_RAISED), LV_PART_MAIN);
        lv_obj_set_style_bg_color(sl, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(sl, TC(TEXT_PRIMARY), LV_PART_KNOB);
        lv_obj_t *vl = lv_label_create(g_detail_root);
        char b[16];
        lv_label_set_text(vl, val_text(s, b, sizeof b));
        lv_obj_set_width(vl, 240);
        lv_obj_align(vl, LV_ALIGN_TOP_MID, 0, 204);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(vl, th_null() ? TC(TEXT_PRIMARY) : ui_current_accent(), 0);
        lv_obj_set_style_text_font(vl, TF(UI_20), 0);
        ui_on(sl, detail_slider_cb, LV_EVENT_VALUE_CHANGED, vl, "settings.detail_slider.value", UI_CORE);
        lv_obj_add_event_cb(sl, detail_slider_release_cb, LV_EVENT_RELEASED, NULL);
        lv_obj_add_event_cb(sl, detail_slider_release_cb, LV_EVENT_PRESS_LOST, NULL);
        lv_obj_add_event_cb(sl, detail_slider_dbl_cb, LV_EVENT_SHORT_CLICKED, vl);
        if (is_sync_delay(s)) {                                  /* exact 10 ms nudges either side of the value */
            lv_obj_set_width(vl, 120);
            nudge_button(g_detail_root, sl, LV_SYMBOL_MINUS, -1, -96);
            nudge_button(g_detail_root, sl, LV_SYMBOL_PLUS, 1, 96);
        }
    } else if (s->type == ST_TOGGLE) {
        lv_obj_t *sw = lv_switch_create(g_detail_root);
        lv_obj_align(sw, LV_ALIGN_TOP_MID, 0, 160);
        lv_obj_set_style_bg_color(sw, ui_current_accent(), LV_PART_INDICATOR | LV_STATE_CHECKED);
        if (v) lv_obj_add_state(sw, LV_STATE_CHECKED);
        ui_on(sw, detail_toggle_cb, LV_EVENT_VALUE_CHANGED, NULL, "settings.detail_toggle.value", UI_CORE);
    } else if (s->type == ST_CHOICE) {
        /* every option as a row; the current one ticked. Themes also show three colour dots (background, surface,
         * accent) in the current Dark/Light variant, so each can be judged before picking. */
        lv_obj_t *list = make_list(g_detail_root);
        lv_obj_set_height(list, s->opts == OPT_TIDE_MIX || (menu_tight() && !strcmp(s->cfg_key, "theme_preset")) ? 250 : 210);
        g_choice_list = list;
        int is_theme = !strcmp(s->cfg_key, "theme_preset");
        int nrows = is_theme ? N_THEME_SHOWN : shown_opts(s);
        for (int r = 0; r < nrows; r++) {
            int i = is_theme ? THEME_SHOWN[r] : r;
            lv_obj_t *row = setting_card(list);
            int cur = (i == v);
            if (cur) lv_obj_set_style_bg_color(row, TC(SURFACE_SELECTED), 0);
            ui_on(row, detail_choice_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "settings.detail_choice", UI_CORE);
            int x = 18;
            if (is_theme) {
                static const theme_color_role_t DOTS[3] = { THEME_CLR_CANVAS, THEME_CLR_SURFACE_RAISED, THEME_CLR_ACCENT_PRIMARY };
                for (int k = 0; k < 3; k++) {
                    lv_obj_t *dot = lv_obj_create(row);
                    lv_obj_remove_style_all(dot);
                    lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);
                    lv_obj_set_size(dot, 16, 16);
                    lv_obj_align(dot, LV_ALIGN_LEFT_MID, x + k * 12, 0);
                    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
                    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
                    lv_obj_set_style_bg_color(dot, theme_preset_color(i, i == THEME_PRESET_BLINK && k == 1 ? THEME_CLR_DECOR_1 : DOTS[k]), 0);   /* Blink: its skin */
                    lv_obj_set_style_border_width(dot, 1, 0);
                    lv_obj_set_style_border_color(dot, TC(BORDER_STRONG), 0);
                }
                x += 3 * 12 + 14;
            } else if (s->opts == OPT_TIDE_MIX) {
                tide_mix_tile(row, i);
                x = 74;
            }
            lv_obj_t *lbl = lv_label_create(row);
            if (is_theme) {
                char nm[32];
                snprintf(nm, sizeof nm, "%s", tr(s->opts[i]));      /* "stone" -> "Stone" */
                if (nm[0] >= 'a' && nm[0] <= 'z') nm[0] -= 'a' - 'A';
                lv_label_set_text(lbl, nm);
            }
            else lv_label_set_text(lbl, tr(s->opts[i]));
            if (is_gif(s)) {
                lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
                lv_obj_set_size(lbl, 200, lv_font_get_line_height(TF(USER_16)));
            }
            lv_obj_align(lbl, LV_ALIGN_LEFT_MID, x, 0);
            lv_obj_set_style_text_font(lbl, is_gif(s) || s->opts == i18n_lang_names ? TF(USER_16) : th_disco() ? menu_face() : TF(UI_16), 0);   /* native names: any script */
            lv_obj_set_style_text_color(lbl, TC(TEXT_PRIMARY), 0);
            if (cur) {
                lv_obj_t *ck = lv_label_create(row);
                lv_label_set_text(ck, LV_SYMBOL_OK);
                lv_obj_align(ck, LV_ALIGN_RIGHT_MID, -16, 0);
                lv_obj_set_style_text_color(ck, ui_current_accent(), 0);
            }
            theme_list_row(row);
        }
    } else if (s->type == ST_CYCLER) {
        /* < value > stepper */
        lv_obj_t *vl = lv_label_create(g_detail_root);
        char b[24];
        lv_label_set_text(vl, nav_setting(s) ? tr(s->opts[v]) : (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) ? "Right" : val_text(s, b, sizeof b));
        lv_obj_set_size(vl, 176, 40);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_align(vl, LV_ALIGN_TOP_MID, 0, 160);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(vl, th_null() ? TC(TEXT_PRIMARY) : ui_current_accent(), 0);
        lv_obj_set_style_text_font(vl, TF(UI_28), 0);
        lv_obj_t *lb = lv_button_create(g_detail_root);
        lv_obj_remove_style_all(lb);
        lv_obj_set_size(lb, 48, 48);
        lv_obj_align(lb, LV_ALIGN_TOP_MID, -116, 156);
        lv_obj_t *li = lv_label_create(lb);
        lv_label_set_text(li, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_color(li, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_text_font(li, TF(UI_24), 0);
        lv_obj_center(li);
        lv_obj_add_event_cb(lb, detail_cycle_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)-1);
        lv_obj_t *rb = lv_button_create(g_detail_root);
        lv_obj_remove_style_all(rb);
        lv_obj_set_size(rb, 48, 48);
        lv_obj_align(rb, LV_ALIGN_TOP_MID, 116, 156);
        lv_obj_t *ri = lv_label_create(rb);
        lv_label_set_text(ri, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_color(ri, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_text_font(ri, TF(UI_24), 0);
        lv_obj_center(ri);
        lv_obj_add_event_cb(rb, detail_cycle_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)1);
        if ((th_null() || th_dunkel()) && s->cfg_key && (!strcmp(s->cfg_key, "theme_variant") || !strcmp(s->cfg_key, "null_side"))) {
            lv_obj_add_state(lb, LV_STATE_DISABLED);
            lv_obj_add_state(rb, LV_STATE_DISABLED);
            lv_obj_set_style_opa(lb, 90, 0);
            lv_obj_set_style_opa(rb, 90, 0);
            lv_obj_add_flag(vl, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(vl, detail_cycle_cb, LV_EVENT_CLICKED, NULL);
        }
        if (nav_setting(s) || (s->cfg_key && !strcmp(s->cfg_key, "disco_side_pick"))) { /* choices with explicit Apply */
            lv_obj_t *ab = lv_button_create(g_detail_root);
            lv_obj_remove_style_all(ab);
            lv_obj_set_size(ab, 132, 46);
            lv_obj_align(ab, LV_ALIGN_TOP_MID, 0, 224);
            lv_obj_set_style_radius(ab, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(ab, ui_current_accent(), 0);
            lv_obj_set_style_bg_opa(ab, LV_OPA_COVER, 0);
            lv_obj_set_style_bg_opa(ab, LV_OPA_70, LV_STATE_PRESSED);
            lv_obj_add_flag(ab, LV_OBJ_FLAG_USER_2);                        /* the kit leaves its colours alone */
            lv_obj_t *al = lv_label_create(ab);
            lv_label_set_text(al, "Apply");
            lv_obj_center(al);
            lv_obj_set_style_text_font(al, TF(UI_20), 0);
            lv_obj_set_style_text_color(al, theme_on_color(ui_current_accent()), 0);
            lv_obj_add_event_cb(ab, nav_setting(s) ? nav_apply_cb : side_apply_cb, LV_EVENT_CLICKED, NULL);
        }
    } else { /* readonly */
        lv_obj_t *vl = lv_label_create(g_detail_root);
        char b[128];
        lv_label_set_text(vl, val_text(s, b, sizeof b));
        lv_obj_set_width(vl, 240);
        lv_obj_align(vl, LV_ALIGN_TOP_MID, 0, 160);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_color(vl, TC(TEXT_LYRICS), 0);
        lv_obj_set_style_text_font(vl, TF(UI_20), 0);
    }

    /* description at the bottom - per-option for cyclers (refreshes on change) */
    const char *desc = s->desc;
    if (s->type == ST_CYCLER && s->opt_descs && v >= 0 && v < s->nopts) desc = s->opt_descs[v];
    if (s->type == ST_CHOICE) desc = (s->opts == i18n_lang_names) ? "Screen redraws after selection."
                                  : (s->cfg_key && !strcmp(s->cfg_key, "bt_codec")) ? bt_codec_hint(v)
                                  : (s->cfg_key && !strcmp(s->cfg_key, "bt_codec_dfw")) ? bt_dfw_codec_hint(v)
                                  : is_gif(s) ? s->desc : NULL;
    if (th_null() && s->cfg_key && !strcmp(s->cfg_key, "theme_variant")) desc = "Null uses a fixed dark appearance.\nLight/Dark is unavailable in this theme.";
    if (th_dunkel() && s->cfg_key && !strcmp(s->cfg_key, "theme_variant")) desc = th_blink() ? "Blink takes its skin colour from the cover.\nLight/Dark is unavailable in this theme." : th_tide() ? "Tide has its own two colours: Tide settings > Colours.\nLight/Dark is unavailable in this theme." : th_peek() ? "Peek has its own two colours: Peek settings > Colours.\nLight/Dark is unavailable in this theme." : th_ring() ? "Ring takes its colours from the cover.\nLight/Dark is unavailable in this theme." : "Dunkel always uses its own dark colours.\nLight/Dark is unavailable in this theme.";
    if (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) desc = "Null is right-handed only. This option is disabled.";
    if (s->type == ST_SLIDER && is_sync_delay(s)) {                 /* what it does above the slider, how to set it below */
        static const char *const SD_HELP[2] = { "Positive values delay the Disc; negative values play it earlier.",
                                                "Double-tap the slider to reset to 0. - and + move it by 10 ms." };
        static const int SD_Y[2] = { 100, 248 };
        for (int k = 0; k < 2; k++) {
            lv_obj_t *d = lv_label_create(g_detail_root);
            lv_label_set_text(d, tr(SD_HELP[k]));
            lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(d, k ? 236 : 264);
            lv_obj_align(d, LV_ALIGN_TOP_MID, 0, SD_Y[k]);
            lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
            lv_obj_set_style_text_font(d, TF(UI_16), 0);
            lv_obj_set_style_text_color(d, TC(TEXT_MUTED), 0);
        }
        desc = NULL;
    }
    if (desc && desc[0]) {
        lv_obj_t *d = lv_label_create(g_detail_root);
        lv_label_set_text(d, tr(desc));
        lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
        int apply = nav_setting(s) || (s->cfg_key && !strcmp(s->cfg_key, "disco_side_pick"));
        int y = apply ? 282 : clist ? clist : s->type == ST_CHOICE ? 286 : 238;
        lv_obj_t *help = lv_obj_create(g_detail_root);
        lv_obj_remove_style_all(help);
        lv_obj_set_size(help, 264, 326-y);
        lv_obj_align(help, LV_ALIGN_TOP_MID, 0, y);
        lv_obj_set_scroll_dir(help, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(help, LV_SCROLLBAR_MODE_AUTO);
        lv_obj_add_flag(help, LV_OBJ_FLAG_SCROLL_MOMENTUM);
        lv_obj_set_parent(d, help);
        lv_obj_set_width(d, 264);
        lv_obj_set_pos(d, 0, 0);
        lv_obj_set_style_text_align(d, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(d, TF(UI_18), 0);
        lv_obj_set_style_text_color(d, TC(TEXT_MUTED), 0);
    }
}

void setting_detail_create(lv_obj_t *root) {
    g_detail_root = root;
}

/* open a specific setting's detail page directly (verification / deep-link) */
void settings_open_detail(int idx) {
    screen_need(SCR_SETTINGS);
    if (idx < 0 || idx >= N_SETTINGS) return;
    if (display_blocked(&TABLE[idx])) return;
    g_active = &TABLE[idx];
    if (nav_setting(g_active)) {
        g_nav_pending = get_val(g_active);
        if (g_nav_pending < 0 || g_nav_pending >= DISCO_NAV_COUNT) g_nav_pending = g_active->def;
    }
    screen_show(SCR_SETTING_DETAIL);
    setting_detail_refresh();
}

/* open a setting's detail page by its cfg key (robust to TABLE reordering). No-op if not found. */
void settings_open_key(const char *key) {
    if (!key) return;
    if (th_null() && !strcmp(key, "null_hints")) key = "disco_hints";
    for (int i = 0; i < N_SETTINGS; i++)
        if (TABLE[i].cfg_key && !strcmp(TABLE[i].cfg_key, key)) {
            if (setting_unavailable(&TABLE[i])) {
                ui_toast("Not supported on this firmware yet");
                return;
            }
            settings_open_detail(i);
            return;
        }
}

/* ---- master list -------------------------------------------------------- */
static void list_back_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        if (settings_back_consumed()) return;
        screen_back();
    }
}

static void row_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    const setting_t *s = &TABLE[idx];
    if (display_blocked(s)) return;
    if (s->type == ST_TOGGLE) {
        if (setting_unavailable(s)) {
            ui_toast(tr("Not supported on this install"));
            return;
        }   /* only Allow diskOS Updates is a toggle that can be unavailable */
        int nv = !get_val(s);
        set_val(s, nv);
        char b[16];
        if (g_list_rows[idx]) lv_label_set_text(g_list_rows[idx], val_text(s, b, sizeof b));
        return;
    }
    if (s->type == ST_ACTION) {
        if (th_null() && s->apply == apply_disco_menu) {
            apply_disco_menu(0);
            return;
        }
        /* Actions provide their own completion feedback via ui_toast (in-place
         * actions like Rescan/Import) or by navigating to a screen (Wi-Fi/BT).
         * No permanent "Working..." label (it never resolved). */
        if (s->apply) s->apply(0);
        return;
    }
    if (s->type == ST_READONLY) return;   /* info rows (Temperature/About) aren't tappable */
    if (setting_unavailable(s)) {
        ui_toast("Not supported on this firmware yet");
        return;
    }
    g_active = s;
    if (nav_setting(s)) {
        g_nav_pending = get_val(s);
        if (g_nav_pending < 0 || g_nav_pending >= DISCO_NAV_COUNT) g_nav_pending = s->def;
    }
    screen_show(SCR_SETTING_DETAIL);
    setting_detail_refresh();
}

/* the scrolling column that holds setting rows, positioned in the round screen's safe area */
static lv_obj_t *make_list(lv_obj_t *root) {
    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 30, 70);
    lv_obj_set_size(list, 300, 250);
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_row(list, menu_tight() ? 4 : 8, 0);       /* small gap between cards (matches the design) */
    lv_obj_set_style_pad_bottom(list, 44, 0);   /* round bottom bezel: last row must scroll fully clear */
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);   /* rows on the centre line */
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    return list;
}

/* one row card: a plain dark rounded pill (no accent bar - kept clean). */
static lv_obj_t *setting_card(lv_obj_t *list) {
    lv_obj_t *row = lv_button_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, 288, menu_row_h());
    lv_obj_set_style_radius(row, th_disco_family() ? LV_RADIUS_CIRCLE : TH_R_ROW, 0);   /* Disco: rounded line containers */
    lv_obj_set_style_bg_color(row, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(row, TC(SURFACE_RAISED), LV_STATE_PRESSED);
    lv_obj_add_flag(row, LV_OBJ_FLAG_USER_1);                         /* curves with the circle */
    lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
    return row;
}

/* ---- shared top-level category structure (all themes) ---- */
__attribute__((unused)) static void cat_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    int gi = (int)(uintptr_t)lv_event_get_user_data(e);
    if (gi < 0 || gi >= N_GROUPS) return;
    g_active_group = GROUPS[gi];
    screen_show(SCR_SETLIST);   /* transition() rebuilds the rows via setlist_refresh */
}

static orbit_t g_set_orb;
static void cat_pick(int gi) {
    if (gi < 0 || gi >= N_GROUPS) return;
    g_active_group = GROUPS[gi];
    screen_show(SCR_SETLIST);
}
static const char *page_find(const char *g) {
    g = display_group_alias(g);
    for (int i = 0; i < N_GROUPS; i++) if (!strcmp(g, GROUPS[i])) return GROUPS[i];
    for (size_t i = 0; i < sizeof SUBGROUP / sizeof SUBGROUP[0]; i++) if (!strcmp(g, SUBGROUP[i].child)) return SUBGROUP[i].child;
    return NULL;
}
void setlist_open(const char *group) {
    screen_need(SCR_SETTINGS);
    const char *page = group ? page_find(group) : NULL;
    if (!page) return;
    g_only = NULL;
    g_active_group = page;
    screen_show(SCR_SETLIST);
}
void setlist_open_only(const char *group) {
    setlist_open(group);
    g_only = g_active_group;
}
static void hub_cb(lv_event_t *e) {
    list_back_cb(e);
}
/* Disco: the categories as a curved list of rounded rows (as Quick Settings), clear of the navigation sliver */
static void disco_cat_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) cat_pick((int)(intptr_t)lv_event_get_user_data(e));
}
static int g_settings_motion = -1;   /* cached category list must match the selected motion */
static void settings_disco_list(lv_obj_t *root) {          /* styled like the submenus: curved rows, 4 in view, scroll dots */
    lv_obj_t *t = lv_label_create(root);
    lv_label_set_text(t, th_null() ? "SETTINGS" : "Settings");   /* Null: titles in capitals */
    lv_obj_set_style_text_font(t, (th_simple() || th_null()) ? TF(HEADER) : TF(UI_20), 0);
    lv_obj_set_style_text_color(t, th_simple() ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), 0);
    if (th_null()) {
        lv_obj_add_flag(t, THEME_TITLE_STEPPED);
        kit_keep(t);
    }
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, (th_simple() ? 24 : th_null() ? 36 : 28) - library_lift());   /* on the raised header line */
    lv_obj_t *list = make_list(root);
    static curvelist_t cl;
    curvelist_attach(&cl, list, root, 288);
    for (int g = 0; g < N_GROUPS; g++) {
        lv_obj_t *r = setting_card(list);
        lv_obj_add_event_cb(r, disco_cat_cb, LV_EVENT_CLICKED, (void *)(intptr_t)g);
        lv_obj_t *ic = lv_label_create(r);
        lv_label_set_text(ic, GROUP_ICONS[g]);
        lv_obj_set_style_text_font(ic, th_disco() ? TH_F_LIST : menu_face(), 0);   /* Disco: a wide icon stays clear of the name */
        lv_obj_set_style_text_color(ic, ui_current_accent(), 0);
        lv_obj_set_pos(ic, 18, 16);
        lv_obj_t *n = lv_label_create(r);
        lv_label_set_text(n, GROUPS[g]);
        lv_obj_set_style_text_font(n, menu_face(), 0);
        lv_obj_set_style_text_color(n, TC(TEXT_PRIMARY), 0);
        lv_obj_set_pos(n, th_simple() ? 52 : 50, th_simple() ? 14 : 16);
        if (th_simple()) lv_obj_set_y(ic, 14);
        lv_obj_set_width(n, 192);
        lv_label_set_long_mode(n, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_t *c = lv_label_create(r);
        lv_label_set_text(c, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_font(c, TH_F_DETAIL, 0);
        lv_obj_set_style_text_color(c, TC(TEXT_SECONDARY), 0);
        lv_obj_set_size(c, 120, 22);
        lv_obj_set_pos(c, 150, 18);
        lv_obj_set_style_text_align(c, LV_TEXT_ALIGN_RIGHT, 0);
        theme_list_row(r);
        menu_row_centre(r);
    }
    curvelist_update(&cl);
    g_settings_motion = curvelist_disco_scroll();
}
void settings_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    if (th_braun()) {
        ui_header(root, "Settings");
        lv_obj_t *list = make_list(root);
        static curvelist_t cl;
        curvelist_attach(&cl, list, root, 288);
        for (int g = 0; g < N_GROUPS; g++) {
            lv_obj_t *r = setting_card(list);
            ui_on(r, disco_cat_cb, LV_EVENT_CLICKED, (void *)(intptr_t)g, "settings.category", UI_CORE);
            lv_obj_t *n = lv_label_create(r);
            lv_label_set_text(n, GROUPS[g]);
            lv_obj_set_pos(n, 24, 16);
            lv_obj_set_width(n, 222);
            lv_label_set_long_mode(n, LV_LABEL_LONG_DOT);
            theme_list_row(r);
        }
        curvelist_update(&cl);
        return;
    }
    if (th_classic()) {
        ui_header(root, "Settings");
        lv_obj_t *list = classic_list(root, CLASSIC_LIST_Y, CLASSIC_LIST_H);   /* Classic: the categories as its menu */
        for (int g = 0; g < N_GROUPS; g++) {
            lv_obj_t *r = classic_row(list, GROUPS[g], 1);
            ui_on(r, disco_cat_cb, LV_EVENT_CLICKED, (void *)(intptr_t)g, "settings.category", UI_CORE);
        }
        return;
    }
    if (th_disco_family() || th_null()) {
        settings_disco_list(root);
        return;
    }
    if (th_zune()) return;                                   /* Zune: the dial is built on every entry */
    /* The same seven categories, presented with this theme's circular controls. */
    orbit_title(root, "Settings");
    orbit_item_t it[N_GROUPS];
    for (int g = 0; g < N_GROUPS; g++) {
        it[g].glyph = GROUP_ICONS[g];
        it[g].cap = GROUPS[g];
    }
    orbit_create(&g_set_orb, root, it, N_GROUPS, -60, cat_pick);
    orbit_cap_width(&g_set_orb, 96, TH_F_CAPTION);
    for (int g = 0; g < N_GROUPS; g++) if (g_set_orb.cap[g]) {
        lv_label_set_long_mode(g_set_orb.cap[g], LV_LABEL_LONG_WRAP);
        lv_obj_set_height(g_set_orb.cap[g], LV_SIZE_CONTENT);
        lv_obj_align_to(g_set_orb.cap[g], g_set_orb.btn[g], LV_ALIGN_OUT_BOTTOM_MID, 0, 5);
    }
    for (int g = 0; g < N_GROUPS; g++)
        lv_obj_set_style_text_color(g_set_orb.icon[g], TC(ACCENT_PRIMARY), 0);
    orbit_hub_create(&g_set_orb, root, hub_cb, LV_SYMBOL_SETTINGS, "Back");
}

/* Most themes cache the category list. Wheel changes geometry, transforms and snap settings,
 * so rebuild on motion changes instead of leaving part of the old layout behind. */
void settings_refresh_list(void) {
    lv_obj_t *r = screen_get_root(SCR_SETTINGS);
    if (!r) return;
    if (th_zune()) {
        zsettings_root(r);
        return;
    }
    if ((th_disco_family() || th_null()) && g_settings_motion != curvelist_disco_scroll()) {
        lv_obj_clean(r);
        settings_disco_list(r);
    }
}
static const char *row_value(const setting_t *s, char *buf, int n) {
    if (display_disabled_reason(s)) {
        snprintf(buf, n, "Disabled");
        return buf;
    }
    if (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) {
        snprintf(buf, n, "Disabled");
        return buf;
    }
    if (s->type == ST_CYCLER && s->nopts == 2 && !strcmp(s->opts[0], "Off") && !strcmp(s->opts[1], "On")) return val_text(s, buf, n);
    if (s->type == ST_SLIDER || s->type == ST_CYCLER || s->type == ST_CHOICE ||
       (s->type == ST_ACTION && (s->apply == apply_ma_server || s->apply == system_reset_open))) {
        snprintf(buf, n, "%s", setting_unavailable(s) ? "Unavailable" : LV_SYMBOL_RIGHT);
        return buf;
    }
    return val_text(s, buf, n);
}
void settings_row_values_refresh(void) {
    char b[40];
    for (int i = 0; i < N_SETTINGS; i++) if (g_list_rows[i] && lv_obj_is_valid(g_list_rows[i])) setting_text_if_changed(g_list_rows[i], row_value(&TABLE[i], b, sizeof b));
}

/* Graphite: one category as the theme's compact list, value right-aligned on each row */
static void classic_setlist(void) {
    lv_obj_t *list = classic_list(g_setlist_root, CLASSIC_LIST_Y, CLASSIC_LIST_H);
    int indices[N_SETTINGS], count = settings_collect(g_active_group, indices);
    for (int ri = 0; ri < count; ri++) {
        int i = indices[ri];
        const setting_t *s = &TABLE[i];
        lv_obj_t *row = classic_row(list, display_label(s), 0);
        ui_on(row, row_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i, "settings.row", UI_CORE);
        lv_obj_t *lbl = lv_obj_get_child(row, 0);
        char b[40];
        const char *v = row_value(s, b, sizeof b);
        lv_obj_t *vl = lv_label_create(row);
        lv_label_set_text(vl, v);
        lv_obj_set_style_text_font(vl, TF(UI_16), 0);
        lv_obj_set_style_text_color(vl, TC(TEXT_SECONDARY), 0);
        lv_point_t sz;
        lv_text_get_size(&sz, v, TF(UI_16), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        int vw = sz.x > 110 ? 110 : sz.x + 2;
        lv_obj_set_width(vl, vw);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_align(vl, LV_ALIGN_RIGHT_MID, -10, 0);
        lv_obj_set_width(lbl, 260 - 30 - vw);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        if (display_disabled_reason(s)) {
            lv_obj_set_style_text_color(lbl, TC(TEXT_MUTED), 0);
            lv_obj_set_style_text_color(vl, TC(TEXT_MUTED), 0);
        }
        g_list_rows[i] = vl;
        if (is_live_row(s)) {
            rescan_row_t *rr = malloc(sizeof *rr);
            if (rr) {
                rr->sound = s->apply == apply_sound_scan;
                rr->lbl = lbl;
                rr->vl = vl;
                rr->tm = lv_timer_create(rescan_row_tick, 400, rr);
                lv_obj_add_event_cb(row, rescan_row_del_cb, LV_EVENT_DELETE, rr);
                rescan_row_tick(rr->tm);
            }
        }
    }
}

/* ---- one category's rows (SCR_SETLIST), rebuilt on every entry so values are always live ---- */
void setlist_create(lv_obj_t *root) {
    g_setlist_root = root;
}

void settings_open_howto(void) {
    g_active_group = "How to";
    screen_show(SCR_SETLIST);
}
static void howto_next(lv_event_t *e) {
    lv_obj_t *list = lv_event_get_user_data(e);
    int pitch = th_zune() ? 208 : 240;
    int page = (lv_obj_get_scroll_y(list)+pitch/2)/pitch;
    int count = (int)lv_obj_get_child_count(list);
    lv_obj_scroll_to_y(list, ((page+1)%count)*pitch, LV_ANIM_ON);
}
static void howto_body(lv_obj_t *root) {
    static const char *titles[] = {"Navigate", "Navigation menu", "Music", "Seek / artwork", "Quick Settings", "Library", "Queue / picking", "Clock / volume", "More shortcuts", "Start-up / battery", "Disc Shelf", "Shuffle!"};
    char music[256], nav[256], quick[320], more[256], seek[256], lib[320];
    snprintf(lib, sizeof lib, "Hold an item for its round menu; the middle goes back. %s Drag the rim to scroll; hold it still to pick a letter. List motion > Wheel keeps the current row in the middle. Cover flow: drag to browse; tap for tracks; hold to play.",
             simple_cfg_get_int("library_seeking", 0) == 1 ? "Tap the letter dot, then turn: clockwise forward, counter-clockwise back." : "Tap A-Z, then a letter on the round keypad.");
    int hold = simple_cfg_get_int(th_null() ? "null_title_hold" : "disco_title_hold", 0);
    int mode = simple_cfg_get_int(th_null() ? "null_controls" : "disco_controls", 0);
    snprintf(nav, sizeof nav, "%s", th_null() ? "Side arrow: open menu. Drag text or handle. Hold handle ends to scroll; double-tap / hold its centre for your shortcuts." : "Side tab: open menu. Arrows: browse. Centre icon: open. Double-tap / hold the centre for your chosen shortcuts.");
    snprintf(music, sizeof music, "Title tap: track actions / Mood. Hold: %s. %s", hold == 0 ? "Immersive" : hold == 1 ? "favourite / unfavourite" : "no action", mode == 2 ? "Double-tap the gesture field: play/pause. Swipe right: next; left: previous." : mode == 1 ? "Auto-fade: tap once to reveal controls, then tap a button." : "Use the previous, play/pause and next buttons.");
    snprintf(quick, sizeof quick, "%sTap Wi-Fi / BT to toggle; hold for connections. Tap EQ to switch it on or off; hold for the Equalizer. Drag brightness. %s",
             simple_cfg_get_int("qs_style", 0) == 1 ? "Shade: pull down for what's playing (tap the cover: play/pause; the title: its album), pull again for QS. " : "",
             th_null() ? "Tap outside / bottom arrow, or swipe up beside the panel to close." : "Swipe up to close.");
    snprintf(more, sizeof more, "%s EQ: tap a band; drag or use +/-. Tap gain/frequency to switch. Power button: pocket lock.", onboarding_gesture_text(HINT_SHORTCUTS));
    {   /* Immersive: with Circular control on, taps don't close it */
        int circ = simple_cfg_get_int("imm_scrub", 0), vol = simple_cfg_get_int("imm_scrub_action", 0) == 1;
        const char *imm = circ ? (vol ? "Full-screen artwork: turn it for volume; swipe from the edge to return." : "Full-screen artwork: turn it to seek; swipe from the edge to return.") : "Tap full-screen artwork for playback controls; swipe from the left edge to return.";
        snprintf(seek, sizeof seek, "%s %s The track menu closes from its middle.", th_null() ? "Tap or drag progress to seek; hold for a big time preview, let go to jump." : "Tap / drag progress to seek; hold for a big time preview, let go to jump.", imm);
    }
    const char *bodies[] = {disco_mirror() ? "Swipe left from the right edge: back. Swipe up from the bottom on other screens: Music. Pull down from the top: QS." : "Swipe right from the left edge: back. Swipe up from the bottom on other screens: Music. Pull down from the top: QS.", nav, music, seek, quick, lib, "Swipe across songs, albums, artists or folders to pick several. Queue: add songs, then Play on the Queue screen, even with nothing playing.", "Clock: tap for Weather; hold the top strip to hide/show. Drag volume to adjust; tap outside to dismiss.", more, ON_DISCFW ? "Battery: hold the line under the bar to reset totals." : "Hold Volume Up at power-on: the other interface, once. Always: System > Default UI. Battery: hold the line under the bar to reset totals.", "Open Disc Shelf. In Server, choose Navidrome or SMB3. Swipe rows to select, then Download. Nothing syncs with it closed. SMB3 is experimental.", "Set Menus & gestures > Gestures > Menu hold to Shuffle! Hold the open menu control to shuffle all songs, return to Music and see Happy listening!"};
    _Static_assert(sizeof titles/sizeof *titles == sizeof bodies/sizeof *bodies, "one body per how-to page");
    if (th_classic()) bodies[1] = "Home is the main menu: scroll the list and tap a row. Shortcuts has your shortcuts and all apps.";
    if (apps_menu_entry()) bodies[1] = "Swipe left on Home for Shortcuts, then tap Menu: Library, Queue, Search, Settings and the rest, on two pages.";
    if (ON_DISCFW) titles[9] = "Battery";
    if (th_zune()) {
        bodies[1] = "Main menu: drag the list and tap an item. Tap, double-tap or hold the edge icon for your shortcuts. Set them in Display > Menus & gestures > Gestures.";
    }
    if (th_simple()) {
        snprintf(nav, sizeof nav, "Tap D! to open. Drag the wheel to browse; release to snap. Tap the icon to open. D! closes; double-tap D! / hold either icon for your shortcuts.");
        snprintf(quick, sizeof quick, "%sEight icon slots. Tap Wi-Fi / Bluetooth to toggle; hold for connections. Tap EQ to switch it; hold for the Equalizer. Hold other icons for names. Drag the sun arc for brightness; battery arc shows charge.", simple_cfg_get_int("qs_style", 0) == 1 ? "Shade: pull down for what's playing, again for QS. " : "");
        bodies[7] = "Clock: tap for Weather; hold the top strip to hide/show. Drag the bottom volume arc. Tap D! / outside to close; it auto-hides after input stops.";
        bodies[1] = th_blink() ? "Tap the mouth to play or pause, an eye to skip. Swipe up for the menu; tap a row to open it." : th_tide() ? "Swipe up on Music for the menu; tap a row to open it. Drag the cover up or down to move in the song." : th_peek() ? "Swipe up on Music for the menu; tap a row to open it. Swipe the cover to skip, double-tap it to play or pause." : th_ring() ? "Swipe up on Music for the menu; tap a row to open it. Drag the sun to move in the song." : th_dunkel() ? "Swipe up on Music for the menu; tap a row to open it. Swipe in from the right edge for Next up." : nav;
        bodies[2] = "Tap track text for actions / Mood. Double-tap: play/pause. Swipe right: next; left: previous. Hold uses your Title hold setting.";
        bodies[4] = quick;
    }
    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 42, th_zune() ? 104 : 72);
    lv_obj_set_size(list, 276, th_zune() ? 208 : 240);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scroll_snap_y(list, LV_SCROLL_SNAP_START);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLL_ONE|LV_OBJ_FLAG_SCROLL_MOMENTUM);
    for (unsigned i = 0; i < sizeof titles/sizeof *titles; i++) {
        lv_obj_t *card = lv_obj_create(list);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, 276, th_zune() ? 208 : 240);
        lv_obj_add_flag(card, LV_OBJ_FLAG_SNAPPABLE);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_t *head = lv_label_create(card);
        char upper[80];
        theme_upper(upper, sizeof upper, titles[i]);
        lv_label_set_text(head, th_null() ? upper : titles[i]);
        lv_obj_set_size(head, 276, 38);
        lv_label_set_long_mode(head, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_style_text_align(head, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(head, TF(UI_24), 0);
        lv_obj_set_style_text_color(head, TC(TEXT_PRIMARY), 0);
        lv_obj_t *area = lv_obj_create(card);
        lv_obj_remove_style_all(area);
        lv_obj_set_pos(area, 0, 46);
        lv_obj_set_size(area, 276, th_zune() ? 156 : 182);
        lv_obj_set_scroll_dir(area, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(area, LV_SCROLLBAR_MODE_AUTO);
        lv_obj_t *body = lv_label_create(area);
        lv_label_set_text(body, bodies[i]);
        lv_obj_set_width(body, 276);
        lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_font(body, TF(UI_20), 0);
        lv_obj_set_style_text_color(body, TC(TEXT_SECONDARY), 0);
    }
    lv_obj_t *next = lv_button_create(root);
    lv_obj_remove_style_all(next);
    lv_obj_set_pos(next, 148, 312);
    lv_obj_set_size(next, 64, 44);
    lv_obj_t *arrow = lv_label_create(next);
    lv_label_set_text(arrow, LV_SYMBOL_DOWN);
    lv_obj_set_style_text_font(arrow, TF(UI_24), 0);
    lv_obj_set_style_text_color(arrow, TC(TEXT_PRIMARY), 0);
    lv_obj_center(arrow);
    lv_obj_add_event_cb(next, howto_next, LV_EVENT_CLICKED, list);

}
void setlist_refresh(void) {
    if (!g_setlist_root || !g_active_group) return;
    lv_obj_clean(g_setlist_root);
    memset(g_list_rows, 0, sizeof g_list_rows);   /* the old rows are gone: never write to their freed labels */
    lv_obj_set_style_bg_color(g_setlist_root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_setlist_root, LV_OPA_COVER, 0);
    const char *ttl = settings_page_heading(g_active_group);
    if (th_classic() && !strcmp(ttl, "Graphite settings")) ttl = "Graphite";   /* fits the title bar */
    ui_header_cb(g_setlist_root, ttl, list_back_cb);   /* title = category; back pops to categories */

    if (th_zune() && strcmp(g_active_group, "How to")) {
        lv_obj_clean(g_setlist_root);
        zsetlist(g_setlist_root);
        return;
    }
    if (!strcmp(g_active_group, "How to")) {
        howto_body(g_setlist_root);
        return;
    }
    if (th_classic()) {
        classic_setlist();
        return;
    }
    lv_obj_t *list = make_list(g_setlist_root);
    static curvelist_t cl;
    curvelist_attach(&cl, list, g_setlist_root, 288);   /* theme: every list curves + dots */
    int indices[N_SETTINGS], count = settings_collect(g_active_group, indices);
    for (int ri = 0; ri < count; ri++) {
        int i = indices[ri];
        const setting_t *s = &TABLE[i];
        lv_obj_t *row = setting_card(list);
        ui_on(row, row_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i, "settings.row", UI_CORE);

        lv_obj_t *lbl = lv_label_create(row);
        lv_label_set_text(lbl, display_label(s));
        lv_obj_set_pos(lbl, 18, th_simple() ? 14 : 16);
        lv_obj_set_width(lbl, s->type == ST_READONLY || setting_unavailable(s) || display_disabled_reason(s) || (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) ? 116 : 202);
        lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_style_text_font(lbl, menu_face(), 0);
        lv_obj_set_style_text_color(lbl, TC(TEXT_PRIMARY), 0);

        char b[40];
        row_value(s, b, sizeof b);
        lv_obj_t *vl = lv_label_create(row);
        lv_label_set_text(vl, b);
        lv_obj_set_pos(vl, s->type == ST_READONLY || setting_unavailable(s) || display_disabled_reason(s) || (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) ? 144 : 228, 18);
        lv_obj_set_size(vl, s->type == ST_READONLY || setting_unavailable(s) || display_disabled_reason(s) || (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) ? 126 : 42, 24);
        lv_label_set_long_mode(vl, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_font(vl, TH_F_DETAIL, 0);
        lv_obj_set_style_text_color(vl, TC(TEXT_SECONDARY), 0);
        lv_obj_set_style_text_color(vl, s->type == ST_READONLY ? TC(TEXT_MUTED) : TC(TEXT_LYRICS), 0);
        if (s->ro_val && !strcmp(s->ro_val, "Player-managed")) {
            lv_obj_set_style_text_font(vl, TF(UI_14), 0);
            kit_keep(vl);
        }
        g_list_rows[i] = vl;
        if (is_live_row(s)) {                  /* live scan progress on this row while a scan runs */
            rescan_row_t *rr = malloc(sizeof *rr);
            if (rr) {
                rr->sound = s->apply == apply_sound_scan;
                rr->lbl = lbl;
                rr->vl = vl;
                rr->tm = lv_timer_create(rescan_row_tick, 400, rr);
                lv_obj_add_event_cb(row, rescan_row_del_cb, LV_EVENT_DELETE, rr);
                rescan_row_tick(rr->tm);
            }
        }
        theme_list_row(row);
        {
            int disabled = display_disabled_reason(s) != NULL;
            lv_obj_set_width(lbl, disabled ? (th_null() ? 166 : 180) : th_dunkel() || th_braun() ? 222 : 202);   /* Dunkel's bold rows need every pixel */
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
            if (menu_tight()) {                                        /* one line: a long name steps down first, and gives way to the arrow in a narrow row */
                const char *nm = display_label(s);                     /* the label may already hold a shortened copy */
                int room = disabled ? 180 : th_dunkel() ? 222 : 202;
                const lv_font_t *f = th_dunkel() ? TF(USER_20) : lv_obj_get_style_text_font(lbl, 0);   /* the kit's row face */
                const char *val = lv_label_get_text(vl);
                int upto = 270 - lv_text_get_width(val, strlen(val), lv_obj_get_style_text_font(vl, 0), 0) - 6 - 18;
                if (!disabled && room > upto) room = upto;
                if (lv_text_get_width(nm, strlen(nm), f, 0) > room) {
                    lv_obj_set_style_text_font(lbl, TF(UI_18), 0);
                    kit_keep(lbl);
                    lv_obj_add_flag(lbl, THEME_TITLE_STEPPED);          /* Dunkel's pass leaves this face alone */
                }
                if (s->apply != apply_rescan) lv_label_set_text(lbl, nm);   /* Rescan keeps its live progress */
                lv_label_set_long_mode(lbl, LV_LABEL_LONG_DOT);
            }
            if (th_braun()) {                                          /* Braun: one line between two rules; a long name steps down first */
                lv_point_t sz;
                lv_text_get_size(&sz, lv_label_get_text(lbl), br_font(20, 0), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);   /* the kit's row face */
                if (sz.x > (disabled ? 180 : 222)) {
                    lv_obj_set_style_text_font(lbl, br_font(16, 1), 0);
                    kit_keep(lbl);
                }
            }
            lv_obj_set_height(lbl, menu_tight() ? lv_font_get_line_height(lv_obj_get_style_text_font(lbl, 0)) : LV_SIZE_CONTENT);
            lv_obj_align(lbl, LV_ALIGN_LEFT_MID, 18, 0);
            if (th_braun()) lv_obj_align(vl, LV_ALIGN_LEFT_MID, 228, 0);
            if (disabled) {
                lv_obj_set_x(vl, th_null() ? 194 : 204);
                lv_obj_set_width(vl, th_null() ? 86 : 76);
                lv_obj_set_style_text_font(vl, TF(UI_14), 0);
                lv_label_set_long_mode(vl, LV_LABEL_LONG_CLIP);
                kit_keep(vl);
            }
        }
        /* Keep the explanatory tap available while clearly dimming the inactive action. */
        if (display_disabled_reason(s)) {
            lv_obj_set_style_opa(row, 150, 0);
            lv_obj_set_style_text_color(lbl, TC(TEXT_MUTED), 0);
            lv_obj_set_style_text_color(vl, TC(TEXT_MUTED), 0);
        }
        if (th_null() && s->cfg_key && !strcmp(s->cfg_key, "null_side")) {
            lv_obj_set_style_text_color(lbl, TC(TEXT_MUTED), 0);
            lv_obj_set_style_text_color(vl, TC(TEXT_MUTED), 0);
        }
        /* Read-only/unsupported status belongs beneath its title. Two narrow
         * columns clipped long names at the curved screen edge. */
        if (s->type == ST_READONLY || setting_unavailable(s) || display_disabled_reason(s)) {
            lv_obj_set_align(lbl, LV_ALIGN_TOP_LEFT);          /* centred above */
            if (menu_tight()) lv_obj_set_height(row, TH_ROW_H);   /* two lines need the full height */
            lv_obj_set_pos(lbl, 18, 4);
            lv_obj_set_width(lbl, lv_pct(88));
            lv_obj_set_height(lbl, lv_font_get_line_height(TH_F_LIST));
            lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
            lv_obj_set_pos(vl, 18, 36);
            lv_obj_set_width(vl, lv_pct(88));
            lv_obj_set_height(vl, 18);
            lv_obj_set_style_text_align(vl, LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_font(vl, TF(UI_14), 0);
            lv_label_set_long_mode(vl, LV_LABEL_LONG_SCROLL_CIRCULAR);
            kit_keep(lbl);
            kit_keep(vl);
        } else menu_row_centre(row);
    }
    curvelist_update(&cl);
}
void settings_open_disco(void) {
    apply_theme_settings(0);
}   /* host renders */
void settings_open_group(const char *g) {
    screen_need(SCR_SETTINGS);
    const char *page = g ? page_find(g) : NULL;
    if (!page) return;
    g_active_group = page;
    setlist_refresh();
}   /* host renders */
void settings_test_scroll(int y) {                                     /* host renders: scroll the rows by y px */
    if (!g_setlist_root) return;
    lv_obj_t *st[64];
    int n = 0;
    st[n++] = g_setlist_root;
    while (n) {
        lv_obj_t *c = st[--n];
        if (lv_obj_get_scroll_bottom(c) > 0) {
            lv_obj_scroll_to_y(c, y, LV_ANIM_OFF);
            return;
        }
        for (uint32_t i = 0; i < lv_obj_get_child_count(c) && n < 64; i++) st[n++] = lv_obj_get_child(c, i);
    }
}
/* host renders: open the detail page of the setting saved under key */
void settings_test_open_key(const char *key) {
    for (int i = 0; key && i < N_SETTINGS; i++) if (TABLE[i].cfg_key && !strcmp(TABLE[i].cfg_key, key)) {
        g_active = &TABLE[i];
        screen_show(SCR_SETTING_DETAIL);
        setting_detail_refresh();
        return;
    }
}

/* Host verification uses the production collector; no saved preferences change. */
void settings_test_manifest(void) {
    for (int g = 0; g < N_GROUPS; g++) printf("SETTINGS_ROOT|%d|%s\n", g, GROUPS[g]);
    for (int i = 0; i < N_SETTINGS; i++) if (layout_index(&TABLE[i]) < 0) printf("SETTINGS_UNPLACED|%s\n", TABLE[i].label);
    const char *pages[N_SETTINGS];
    int np = 0;
    for (int i = 0; i < N_SETTINGS; i++) {
        const char *page = settings_page(&TABLE[i]);
        if (!page || display_variant_hidden(&TABLE[i])) continue;
        int seen = 0;
        for (int j = 0; j < np; j++) if (!strcmp(page, pages[j])) seen = 1;
        if (!seen) pages[np++] = page;
    }
    for (int g = 0; g < np; g++) {
        int indices[N_SETTINGS], n = settings_collect(pages[g], indices);
        for (int j = 0; j < n; j++) {
            const setting_t *s = &TABLE[indices[j]];
            printf("SETTINGS_ROW|%s|%s|%d|%s|%d\n", pages[g], display_label(s), setting_is_onoff(s), s->cfg_key ? s->cfg_key : "", s->type);
        }
    }
}

/* Exercise actual submenu handlers and Back paths without invoking device actions. */
void settings_test_submenus(void) {
    int saved[N_SETTINGS];
    for (int i = 0; i < N_SETTINGS; i++) saved[i] = TABLE[i].cfg_key ? simple_cfg_get_int(TABLE[i].cfg_key, -999) : 0;
    for (int i = 0; i < N_SETTINGS; i++) {
        const setting_t *s = &TABLE[i];
        const char *parent = settings_page(s);
        if (!parent || display_variant_hidden(s) || settings_hidden(s)) continue;
        void (*f)(int) = s->apply;
        if (!(f == apply_theme_settings || f == apply_sleep_settings || f == apply_shared_navigation || f == apply_grp_musicinfo ||
             f == apply_grp_immersive || f == apply_grp_textlayout || f == apply_grp_screenstandby || f == apply_grp_onlineextras ||
             f == apply_grp_musicscreen || f == apply_grp_discocolours || f == apply_grp_discolayout || f == apply_grp_datetime ||
             f == apply_grp_about || f == apply_volkeys_group || f == apply_ma_group || f == apply_howto || f == apply_grp_help)) continue;
        g_active_group = parent;
        f(0);
        int indices[N_SETTINGS];
        if (strcmp(g_active_group, "How to") && settings_collect(g_active_group, indices) < 2) {
            fprintf(stderr, "Submenu with fewer than two rows: %s\n", g_active_group);
            abort();
        }
        if (!settings_back_consumed() || strcmp(g_active_group, parent)) {
            fprintf(stderr, "Wrong Back path for %s; expected %s got %s\n", display_label(s), parent, g_active_group);
            abort();
        }
    }
    for (int i = 0; i < N_SETTINGS; i++) if (TABLE[i].cfg_key && saved[i] != simple_cfg_get_int(TABLE[i].cfg_key, -999)) {
        fprintf(stderr, "Navigation changed %s\n", TABLE[i].cfg_key);
        abort();
    }
    puts("PASS all visible submenu handlers, nonempty destinations, Back paths and saved settings");
}

void settings_test_open_accent(void) {
    apply_open_colorpick(0);
}
