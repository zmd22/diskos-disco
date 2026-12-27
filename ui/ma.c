/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Music Assistant (Sendspin) - the Disc as a Music Assistant player.
 * The sendspin-disc helper talks to Music Assistant and hands the audio to the Disc's own AirPlay receiver (mq_player
 * owns the audio hardware), or on discfw plays it itself while MPD is paused. This file is the UI side: the on/off switch, the helper's status
 * and Settings > Connectivity > Sendspin; the app itself (SCR_MA) is ma_screen.c. While music plays, Music shows it like any song.
 * Status from the helper: /tmp/ma/status, "key=value" lines (state=off|connecting|waiting|ready|playing|error, server=, msg=,
 * paired=, pair=digits:<code>|qr:<token> while a pairing code is shown, pair_note=). Sendspin 1.0 pairing: the code is
 * shown here on top of everything (the screen wakes), the Pairing PSK token lives in Settings > MA Sendspin. */
#include "screens.h"
#include "theme.h"
#include "config.h"
#include "ma.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <strings.h>
#include "theme_kit.h"
#include "ipc.h"
#include "sendspin_crypto.h"
#include "discfw.h"
#include "textutil.h"
#include "monotime.h"
#include "sendsign.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <spawn.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/wait.h>

static int g_state = MA_OFF;
static char g_server_seen[64];                             /* the server the helper is connected to */
static char g_msg[96];
static int g_test = -1;                                    /* host renders force a state */
static char g_pair_show[160], g_pair_note[96];             /* the pairing code / token on screen; a short note */
static _Atomic int g_local = ON_DISCFW;                    /* discfw: Music shows the Disc's own song, not Music Assistant's */
static int g_paired;                                       /* the connection runs on a pairing */
static void pair_overlay_sync(void);

/* ---------------------------------------------------------------- settings values (Settings > Network > Music Assistant) */
char g_ma_server_lbl[48] = "Auto";
char g_ma_name_lbl[48] = "Snowsky Disc";
char g_ma_pairs_lbl[24] = "None";

static void labels_load(void) {
    const char *b = cfg_get_str("ma_server", "");
    snprintf(g_ma_server_lbl, sizeof g_ma_server_lbl, "%s", b && b[0] ? b : "Auto");
    b = cfg_get_str("ma_name", "");
    snprintf(g_ma_name_lbl, sizeof g_ma_name_lbl, "%s", b && b[0] ? b : "Snowsky Disc");
}
static void pairs_label(void) {                              /* Settings > MA Sendspin > Forget Servers: how many pairings */
    ssc_keys k;
    int n = ssc_keys_load(&k, 0) == 0 ? k.nrec : 0;
    ssc_wipe(&k, sizeof k);
    if (n) snprintf(g_ma_pairs_lbl, sizeof g_ma_pairs_lbl, "%d paired", n);
    else snprintf(g_ma_pairs_lbl, sizeof g_ma_pairs_lbl, "None");
}
int ma_is_on(void) {
    return cfg_get_int("ma_on", 0);
}

static int helper_wanted(void) {                           /* to receive, or to send (ma_send.c) */
    return ma_is_on() || ma_send_is_on();
}

/* ---------------------------------------------------------------- the helper: this binary, run as "ma-sendspin --sendspin ..." */
static pid_t g_pid;                                        /* the running helper, 0 none */
static uint32_t g_restart_at;                              /* lv_tick to (re)start it at, 0 none */
static int g_leaving;                                      /* ma_set_on(0) is switching the mode itself */
static char g_mt[160], g_martist[160], g_malbum[160], g_track[128];   /* what Music Assistant plays */
static uint32_t g_delay_restart;                           /* Sync Delay slider: restart once it settles */
static long g_dur, g_prog;
static long long g_prog_at;
static int g_speed;

static void client_id(char *out, size_t n) {                /* stable per Disc: from the Wi-Fi MAC */
    char mac[32] = "";
    FILE *f = fopen("/sys/class/net/wlan0/address", "r");
    if (f) {
        if (!fgets(mac, sizeof mac, f)) mac[0] = 0;
        fclose(f);
    }
    char hex[16] = "";
    int k = 0;
    for (const char *p = mac; *p && k < 12; p++) if (isxdigit((unsigned char)*p)) hex[k++] = (char)tolower((unsigned char)*p);
    hex[k] = 0;
    snprintf(out, n, "snowsky-disc-%s", k ? hex : "0");
}
static void helper_kill_stale(void) {                       /* a helper left over from a previous mq_ui */
    FILE *f = fopen("/tmp/ma/status", "r");
    if (!f) return;
    char line[96];
    int pid = 0;
    while (fgets(line, sizeof line, f)) if (!strncmp(line, "pid=", 4)) pid = atoi(line + 4);
    fclose(f);
    if (pid <= 1) return;
    char p[64], cmd[64] = "";
    snprintf(p, sizeof p, "/proc/%d/cmdline", pid);
    FILE *c = fopen(p, "r");
    if (!c) return;
    size_t n = fread(cmd, 1, sizeof cmd - 1, c);
    fclose(c);
    cmd[n] = 0;
    if (!strcmp(cmd, "ma-sendspin")) {
        kill(-pid, SIGTERM);
        kill(pid, SIGTERM);
    }
    unlink("/tmp/ma/status");
}
static void helper_start(void) {
    if (g_pid > 0) return;
    labels_load();
    char srv[64], name[48], id[48], delay[16], unp[4];
    snprintf(srv, sizeof srv, "%s", strcmp(g_ma_server_lbl, "Auto") ? g_ma_server_lbl : "auto");
    snprintf(name, sizeof name, "%s", g_ma_name_lbl);
    client_id(id, sizeof id);
    snprintf(delay, sizeof delay, "%d", cfg_get_int("ma_delay_ms", 0));
    snprintf(unp, sizeof unp, "%d", cfg_get_int("ma_unpaired", 1) ? 1 : 0);
    /* id: unused since Sendspin 1.0 (the client_id is the Disc's key, made by the helper); 2000 / 5000: AirPlay latency, port */
    char *argv[] = { "ma-sendspin", "--sendspin", srv, name, id, delay, ON_DISCFW ? "500" : "2000", "5000", unp, ma_send_is_on() ? "send" : NULL, NULL };
    pid_t pid = 0;
    /* the running binary itself: the OTA launcher runs mq_ui from a private in-RAM copy, so its path ("/memfd:...
     * (deleted)") can't be opened by name - /proc/self/exe can (in the spawned child it is still this binary) */
    const char *exe = "/proc/self/exe";
    /* posix_spawn the binary by path with our argv[0]: command_spawn uses argv[0] as the program, so go direct */
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    posix_spawn_file_actions_init(&fa);
    posix_spawnattr_init(&at);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    mkdir("/tmp/ma", 0755);
    posix_spawn_file_actions_addopen(&fa, 2, "/tmp/ma/log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    for (int fd = 3; fd < 256; fd++) posix_spawn_file_actions_addclose(&fa, fd);
    sigset_t mask;
    sigemptyset(&mask);
    posix_spawnattr_setsigmask(&at, &mask);
    posix_spawnattr_setpgroup(&at, 0);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETPGROUP | POSIX_SPAWN_SETSIGMASK);
    extern char **environ;
    int rc = posix_spawn(&pid, exe, &fa, &at, argv, environ);
    if (rc != 0) rc = posix_spawn(&pid, "/usr/data/mq_ui", &fa, &at, argv, environ);   /* the installed copy */
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&at);
    if (rc == 0) {
        g_pid = pid;
        fprintf(stderr, "ma: sendspin started (pid %d, server %s)\n", (int)pid, srv);
    }
    else {
        fprintf(stderr, "ma: sendspin spawn failed: %s\n", strerror(rc));
        g_restart_at = lv_tick_get() + 5000;
    }
}
/* Never waits on the UI thread: the old helper is asked to quit and reaped by helper_watch (SIGKILL after 2 s).
 * A new one only starts once the old one is gone (they'd share the AirPlay session and /tmp/ma/cmd). */
static pid_t g_dying;
static uint32_t g_dying_at;
static void helper_stop(void) {
    g_restart_at = 0;
    if (g_pid > 0) {
        kill(-g_pid, SIGTERM);
        kill(g_pid, SIGTERM);
        g_dying = g_pid;
        g_dying_at = lv_tick_get();
        g_pid = 0;
    }
    unlink("/tmp/ma/status");
    ipc_clear_external();
    g_mt[0] = 0;
    g_pair_show[0] = 0;
    pair_overlay_sync();
}
static void helper_watch(void) {                            /* reap / restart; called from the timer */
    if (g_dying > 0) {
        pid_t r = waitpid(g_dying, NULL, WNOHANG);
        if (r == g_dying || (r < 0 && errno == ECHILD)) g_dying = 0;
        else if (lv_tick_elaps(g_dying_at) > 2000) {
            kill(-g_dying, SIGKILL);
            kill(g_dying, SIGKILL);
        }
        if (g_dying > 0) return;
    }
    if (g_pid > 0) {
        int st = 0;
        pid_t r = waitpid(g_pid, &st, WNOHANG);
        /* gone: reaped here, or already reaped by one of the UI's general child reapers (ECHILD) */
        if (r == g_pid || (r < 0 && errno == ECHILD && kill(g_pid, 0) < 0)) {
            fprintf(stderr, "ma: sendspin exited (%d), restarting\n", st);
            g_pid = 0;
            g_restart_at = lv_tick_get() + 3000;
        }
    }
    if (!helper_wanted()) return;
    if (g_delay_restart && (int32_t)(lv_tick_get() - g_delay_restart) >= 0) {
        g_delay_restart = 0;
        ma_restart();
    }
    if (g_pid == 0 && g_restart_at && (int32_t)(lv_tick_get() - g_restart_at) >= 0) {
        g_restart_at = 0;
        helper_start();
    }
    if (ON_DISCFW) return;                                   /* no AirPlay there: the helper plays by itself */
    static int tries;                                        /* AirPlay must be on for the audio (boot, after a player restart): */
    if (ui_get_source_mode() == 5) tries = 0;                 /* three quiet tries 10 s apart, not a toast every 10 s forever */
    else if (!g_leaving && tries < 3) {
        static uint32_t last;
        if (!last || lv_tick_elaps(last) > 10000) {
            last = lv_tick_get();
            tries++;
            ui_set_source_mode(5);
        }
    }
}
/* restart with new settings (server / name / delay changed) */
void ma_restart(void) {
    if (helper_wanted()) {
        helper_stop();
        g_restart_at = lv_tick_get() + 300;
    }
}
void ma_delay_changed(void) {
    if (ma_is_on()) g_delay_restart = lv_tick_get() + 1000;
}   /* called on release, after the value is saved */

static void status_read(void) {
    if (g_test >= 0) {
        g_state = g_test;
        return;
    }
    if (!helper_wanted()) {
        g_state = MA_OFF;
        return;
    }
    FILE *f = fopen("/tmp/ma/status", "r");
    if (!f) {
        g_state = MA_CONNECTING;
        g_pair_show[0] = 0;
        return;
    }
    char line[300];
    int have = 0;
    char note[96] = "";
    g_mt[0] = g_martist[0] = g_malbum[0] = g_track[0] = 0;
    g_msg[0] = 0;
    g_pair_show[0] = 0;
    g_paired = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *v = strchr(line, '=');
        if (!v) continue;
        *v++ = 0;
        if (!strcmp(line, "state")) g_state = !strcmp(v, "ready") ? MA_READY : !strcmp(v, "playing") ? MA_PLAYING : !strcmp(v, "error") ? MA_ERROR
                                           : !strcmp(v, "waiting") ? MA_WAITING : MA_CONNECTING;
        else if (!strcmp(line, "pair")) snprintf(g_pair_show, sizeof g_pair_show, "%s", v);
        else if (!strcmp(line, "pair_note")) snprintf(note, sizeof note, "%s", v);
        else if (!strcmp(line, "paired")) g_paired = atoi(v);
        else if (!strcmp(line, "server")) snprintf(g_server_seen, sizeof g_server_seen, "%s", v);
        else if (!strcmp(line, "msg")) snprintf(g_msg, sizeof g_msg, "%s", v);
        else if (!strcmp(line, "title")) {
            snprintf(g_mt, sizeof g_mt, "%s", v);
            have = 1;
        }
        else if (!strcmp(line, "artist")) snprintf(g_martist, sizeof g_martist, "%s", v);
        else if (!strcmp(line, "album")) snprintf(g_malbum, sizeof g_malbum, "%s", v);
        else if (!strcmp(line, "track")) snprintf(g_track, sizeof g_track, "%s", v);
        else if (!strcmp(line, "duration_ms")) g_dur = atol(v);
        else if (!strcmp(line, "progress_ms")) g_prog = atol(v);
        else if (!strcmp(line, "progress_at_ms")) g_prog_at = atoll(v);
        else if (!strcmp(line, "speed")) g_speed = atoi(v);
    }
    fclose(f);
    if (strcmp(note, g_pair_note)) {
        snprintf(g_pair_note, sizeof g_pair_note, "%s", note);
        if (note[0]) ui_toast(note);
    }
    /* the track goes to Music while the helper is connected and knows one */
    if (g_state == MA_PLAYING && !ma_send_is_on()) atomic_store(&g_local, 0);
    if (have && g_mt[0] && (g_state == MA_READY || g_state == MA_PLAYING) && !atomic_load(&g_local))
        ipc_set_external(g_mt, g_martist, g_malbum, g_track, g_dur, g_prog, g_prog_at, g_state == MA_PLAYING ? g_speed : 0);
    else ipc_clear_external();
}
void ma_helper(int run) {
    if (run) {
        helper_kill_stale();
        if (g_dying > 0) g_restart_at = lv_tick_get() + 300;
        else helper_start();
    } else helper_stop();
    status_read();
}
int ma_helper_state(char *why, int cap) {
    if (g_state == MA_ERROR && why && cap > 0) snprintf(why, (size_t)cap, "%s", g_msg);
    return g_state == MA_READY ? 2 : g_state == MA_PLAYING ? 3 : g_state == MA_ERROR ? 4 : g_state == MA_WAITING ? 5 : 1;
}
void ma_set_on(int on) {
    if (on) ma_send_set_on(0);
    cfg_set_int("ma_on", on ? 1 : 0);
    if (on && !wifi_radio_live()) ui_toast("Wi-Fi is off - turn it on for Sendspin");   /* it waits, and connects once Wi-Fi is up */
    if (on) {
        helper_kill_stale();
        if (!ON_DISCFW && ui_get_source_mode() != 5) ui_set_source_mode(5);
        if (g_dying > 0) g_restart_at = lv_tick_get() + 300;
        else helper_start();
    }   /* AirPlay carries the audio into mq_player */
    else {
        helper_stop();
        if (!ON_DISCFW && ui_get_source_mode() == 5) {
            g_leaving = 1;
            ui_set_source_mode(0);
            g_leaving = 0;
        }
    }
    status_read();
    if (screen_current() == SCR_MA) ma_refresh();
}
/* another working mode was picked: Sendspin can't play without AirPlay, so it turns off */
void ma_mode_leaving(void) {
    ma_send_set_on(0);
    if (g_leaving || !ma_is_on()) return;
    cfg_set_int("ma_on", 0);
    helper_stop();
}
/* Music's buttons drive Music Assistant while it's connected */
int ma_controls(void) {
    return ma_is_on() && g_pid > 0 && (g_state == MA_READY || g_state == MA_PLAYING) && !atomic_load(&g_local);
}
/* Called by the player's thread. Music then shows the local song until Music Assistant plays again. */
void ma_yield(void) {
    if (!ON_DISCFW) return;
    if (access("/tmp/ma/dac", F_OK) == 0) {
        ma_send("release");
        for (int i = 0; i < 50 && access("/tmp/ma/dac", F_OK) == 0; i++) usleep(20000);
    }
    atomic_store(&g_local, 1);
    ipc_clear_external();
}
void ma_send(const char *cmd) {
    int fd = open("/tmp/ma/cmd", O_WRONLY | O_NONBLOCK);
    if (fd < 0) return;
    char b[48];
    int n = snprintf(b, sizeof b, "%s\n", cmd);
    if (write(fd, b, n) != n) fprintf(stderr, "ma: command '%s' not delivered\n", cmd);
    close(fd);
}
int ma_seek(long ms) {
    char b[40];
    snprintf(b, sizeof b, "seek %ld", ms < 0 ? 0 : ms);
    ma_send(b);
    return 0;
}
/* boot: if Sendspin was on, bring it back once the UI is up */
static void boot_cb(lv_timer_t *t) {
    (void)t;
    if (helper_wanted()) {
        helper_kill_stale();
        helper_start();
    }
}
void ma_boot(void) {
    ma_send_boot();
    lv_timer_t *t = lv_timer_create(boot_cb, 8000, NULL);
    lv_timer_set_repeat_count(t, 1);
}

/* ---------------------------------------------------------------- what the app shows (ma_screen.c) */
const ma_view_t *ma_view(void) {
    static ma_view_t v;
    labels_load();
    status_read();
    v.state = g_state;
    v.wifi = g_test >= 0 || wifi_radio_live();
    v.paired = g_paired;
    v.shown = g_test >= 0 || ipc_external_active();
    v.server = g_server_seen[0] ? g_server_seen : strcmp(g_ma_server_lbl, "Auto") ? g_ma_server_lbl : "";
    v.msg = g_msg;
    v.title = g_mt;
    v.artist = g_martist;
    v.dur = g_dur;
    v.pos = g_prog + (g_state == MA_PLAYING && g_speed > 0 ? (long)((mono_ms() - g_prog_at) * g_speed / 1000) : 0);
    if (v.pos < 0) v.pos = 0;
    return &v;
}
void ma_test_state(int s) {                                 /* host renders */
    g_test = s;
    if (s == MA_READY || s == MA_PLAYING || s == MA_WAITING) snprintf(g_server_seen, sizeof g_server_seen, "Music Assistant");
    ma_refresh();
}
void ma_test_track(const char *title, const char *artist) {
    snprintf(g_mt, sizeof g_mt, "%s", title);
    snprintf(g_martist, sizeof g_martist, "%s", artist);
    g_dur = 243000;
    g_prog = 91000;
    g_speed = 0;
    ma_refresh();
}
static void tick(lv_timer_t *t) {
    (void)t;
    helper_watch();
    send_sign_sync();
    if (screen_current() == SCR_MA) ma_refresh();
    else status_read();
    pair_overlay_sync();
}
void ma_start_tick(void) {                                   /* with the screen: a pairing code shows within half a second */
    lv_timer_create(tick, 500, NULL);
}
/* playing through Music Assistant: keeps the Disc from its idle power-off (main.c -> power_tick) */
int ma_playing(void) {
    return ma_is_on() && g_state == MA_PLAYING;
}
/* ---------------------------------------------------------------- Settings > Network > Music Assistant: text rows */
static void server_done(const char *t) {
    if (!t) return; /* cancel is distinct from saving an empty field (Auto) */
    cfg_set_str("ma_server", (t && t[0] && strcasecmp(t, "auto")) ? t : "");
    labels_load();
    setlist_refresh();
    ma_restart();
}
static void name_done(const char *t) {
    if (t && t[0]) {
        cfg_set_str("ma_name", t);
        labels_load();
        setlist_refresh();
        ma_restart();
    }
}
void ma_edit_server(void) {
    kbinput_open("Server (empty = Auto)", strcmp(g_ma_server_lbl, "Auto") ? g_ma_server_lbl : "", server_done);
}
void ma_edit_name(void) {
    kbinput_open("Player name", g_ma_name_lbl, name_done);
}
void ma_settings_load(void) {
    labels_load();
    pairs_label();
}
void ma_unpaired_changed(void) {
    ma_restart();
}            /* the helper advertises it in client/hello */

/* ---------------------------------------------------------------- pairing: the code on screen, the token, forgetting */
static lv_obj_t *g_pov;                                    /* the pairing overlay (top layer) */
static char g_pov_for[160];                                /* what it shows */
static int g_pov_token;                                    /* it is the Settings token view, not a code */
static char g_pov_cancelled[160];                          /* answered here: not shown again until the helper has dealt with it */
static void pov_close(void) {
    if (g_pov) {
        lv_obj_delete(g_pov);
        g_pov = NULL;
    }
    g_pov_for[0] = 0;
    g_pov_token = 0;
}
static void pov_cancel_cb(lv_event_t *e) {
    (void)e;
    if (!g_pov_token) {
        snprintf(g_pov_cancelled, sizeof g_pov_cancelled, "%s", g_pov_for);
        ma_send("pair-cancel");
    }
    pov_close();
}
static lv_obj_t *pov_label(lv_obj_t *p, const char *t, const lv_font_t *f, lv_color_t c, int y, int w) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, t);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(l, w);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}
static void pov_qr(lv_obj_t *p, const char *text, int size, int y) {
    lv_obj_t *qr = lv_qrcode_create(p);
    lv_qrcode_set_size(qr, size);
    lv_qrcode_set_dark_color(qr, TC(FIXED_QR_DARK));
    lv_qrcode_set_light_color(qr, TC(FIXED_QR_LIGHT));
    lv_qrcode_update(qr, text, (uint32_t)strlen(text));
    lv_obj_set_style_border_width(qr, 5, 0);
    lv_obj_set_style_border_color(qr, TC(FIXED_QR_LIGHT), 0);
    lv_obj_align(qr, LV_ALIGN_CENTER, 0, y);
}
static lv_obj_t *pov_button(lv_obj_t *p, const char *txt, int y) {
    lv_obj_t *b = lv_button_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 120, 44);
    lv_obj_align(b, LV_ALIGN_CENTER, 0, y);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, theme_color_from_rgb(TH_SURF1), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(b, pov_cancel_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, TH_F_DETAIL, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
    return b;
}
/* "Pair": the tap that Sendspin wants before the Disc shows a code (a pairing window, five minutes) */
static void pov_allow_cb(lv_event_t *e) {
    (void)e;
    snprintf(g_pov_cancelled, sizeof g_pov_cancelled, "%s", g_pov_for);          /* the question goes; the code comes next */
    ma_send("pair-open");
    pov_close();
}
static void pov_allow(lv_obj_t *p, int y) {
    lv_obj_t *b = pov_button(p, "Pair", y);
    lv_obj_remove_event_cb(b, pov_cancel_cb);
    lv_obj_add_event_cb(b, pov_allow_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_set_style_bg_color(b, theme_color_from_rgb(TH_ACCENT), 0);
}
static lv_obj_t *pov_open(void) {
    pov_close();
    g_pov = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_pov);
    lv_obj_set_size(g_pov, 360, 360);
    lv_obj_set_style_bg_color(g_pov, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(g_pov, LV_OPA_COVER, 0);
    lv_obj_add_flag(g_pov, LV_OBJ_FLAG_CLICKABLE);          /* swallow taps behind it */
    lv_obj_remove_flag(g_pov, LV_OBJ_FLAG_SCROLLABLE);
    return g_pov;
}
/* a pairing code from the helper: shown over everything, the screen woken, until it is used or cancelled */
static void pair_overlay_sync(void) {
    if (g_pov_token) return;                                  /* the token view stays until closed */
    if (!g_pair_show[0]) {
        g_pov_cancelled[0] = 0;
        if (g_pov) pov_close();
        return;
    }
    if (!strcmp(g_pair_show, g_pov_cancelled)) return;
    if (g_pov && !strcmp(g_pov_for, g_pair_show)) return;
    lv_obj_t *o = pov_open();
    snprintf(g_pov_for, sizeof g_pov_for, "%s", g_pair_show);
    if (!strncmp(g_pair_show, "digits:", 7) && strlen(g_pair_show) == 13) {
        char code[8];
        snprintf(code, sizeof code, "%.3s-%.3s", g_pair_show + 7, g_pair_show + 10);   /* grouped 3-3 */
        pov_label(o, "Pair with Music Assistant", TH_F_TITLE, TC(TEXT_PRIMARY), -96, 280);
        pov_label(o, "Enter this code there", TH_F_DETAIL, TC(TEXT_SECONDARY), -58, 260);
        pov_label(o, code, TF(UI_44), ui_current_accent(), 0, 300);
        pov_label(o, "The code stays the same if you mistype it", TF(UI_14), TC(TEXT_MUTED), 50, 240);
        pov_button(o, "Cancel", 112);
    } else if (!strcmp(g_pair_show, "ask")) {
        pov_label(o, "Pair with Music Assistant?", TH_F_TITLE, TC(TEXT_PRIMARY), -84, 280);
        char who[120];
        text_format(who, sizeof who, "%s wants to pair. The Disc then shows a code to type there.", g_server_seen[0] ? g_server_seen : "Music Assistant");
        pov_label(o, who, TH_F_DETAIL, TC(TEXT_SECONDARY), -24, 260);
        pov_allow(o, 52);
        pov_button(o, "Cancel", 108);
    } else if (!strcmp(g_pair_show, "open")) {
        pov_label(o, "Ready to pair", TH_F_TITLE, TC(TEXT_PRIMARY), -92, 280);
        pov_label(o, "Open this player's settings in Music Assistant and choose to pair it. The code then appears here.", TH_F_DETAIL, TC(TEXT_SECONDARY), -10, 260);
        pov_button(o, "Cancel", 108);
    } else if (!strncmp(g_pair_show, "qr:", 3)) {
        pov_label(o, "Scan with Music Assistant", TH_F_DETAIL, TC(TEXT_PRIMARY), -124, 260);
        pov_qr(o, g_pair_show + 3, 170, -10);
        pov_button(o, "Cancel", 122);
    }
    ui_request_wake();
}
int ma_pairing_shown(void) {
    return g_pov != NULL;
}        /* keeps the screen on */
void ma_pair_code(void) {                                  /* Settings > MA Sendspin > Pair with a Code */
    if (!ma_is_on() || g_pid <= 0) {
        ui_toast("Turn Sendspin on first");
        return;
    }
    if (g_state != MA_READY && g_state != MA_PLAYING && g_state != MA_WAITING) {
        ui_toast("Not connected to Music Assistant yet");
        return;
    }
    if (g_paired) {
        ui_toast("Already paired with this server");
        return;
    }
    ma_send("pair-open");
}
void ma_show_token(void) {
    ssc_keys k;
    char tok[160];
    if (ssc_keys_load(&k, 1) || ssc_keys_token(&k, tok, sizeof tok) < 0) {
        ssc_wipe(&k, sizeof k);
        ui_toast("Can't read the Sendspin keys");
        return;
    }
    ssc_wipe(&k, sizeof k);
    lv_obj_t *o = pov_open();
    g_pov_token = 1;
    pov_label(o, "Pairing token", TH_F_DETAIL, TC(TEXT_PRIMARY), -134, 260);
    pov_qr(o, tok, 176, -16);
    pov_label(o, "Scan it in Music Assistant. Keep it private.", TF(UI_14), TC(TEXT_MUTED), 92, 250);
    pov_button(o, "Close", 134);
    ssc_wipe(tok, sizeof tok);
}
static void forget_yes(void) {
    ssc_keys k;
    if (ssc_keys_load(&k, 0) == 0) {
        int n = k.nrec;
        k.nrec = 0;
        memset(k.rec, 0, sizeof k.rec);
        int r = ssc_keys_save(&k);
        ssc_wipe(&k, sizeof k);
        char b[64];
        snprintf(b, sizeof b, r ? "Couldn't forget the servers" : n == 1 ? "Forgot 1 server" : "Forgot %d servers", n);
        ui_toast(b);
    }
    pairs_label();
    setlist_refresh();
    ma_restart();
}
void ma_forget_servers(void) {
    pairs_label();
    if (!strcmp(g_ma_pairs_lbl, "None")) {
        ui_toast("No paired servers");
        return;
    }
    fileops_confirm("Forget paired servers?", "Each server must pair again", "Forget", forget_yes);
}
