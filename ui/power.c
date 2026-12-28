/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Power settings and the SD-safe shutdown (see power.h). */
#include "stats.h"
#include "eqstore.h"
#include "musicdb.h"
#include "command_spawn.h"
#include "power.h"
#include <stdio.h>
#include <string.h>
#include "main.h"
#include "screens.h"
#include "config.h"
#include "discfw.h"
#include "ipc.h"
#include "art.h"
#include "scanner.h"
#include "sonic.h"
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <sys/wait.h>

/* ---- option tables ---- */
static const int IDLE_SECS[POWER_IDLE_N] = { 0, 300, 600, 1800, 3600, 5400, 7200 };

int power_idle_secs(int idx) {
    return (idx >= 0 && idx < POWER_IDLE_N) ? IDLE_SECS[idx] : -1;
}

/* Tenths of a degree, the limits FiiO's player used: from 55.1 C too high, below 0 too low. */
int power_temp_state(int tenths_c) {
    return tenths_c >= 551 ? 1 : (tenths_c < 0 ? 2 : 0);
}
const char *power_temp_msg(int state) {
    return state == 1 ? "Temperature too high" : (state == 2 ? "Temperature too low" : NULL);
}

/* ---- idle power-off run by diskOS ---- */
static struct {
    uint32_t since;
    int started, fired;
} g_idle;
void power_idle_reset(void) {
    memset(&g_idle, 0, sizeof g_idle);
}
int power_idle_tick(uint32_t now, uint32_t limit_secs, int playing, uint32_t last_input, int (*request)(void)) {
    if (limit_secs == 0 || playing) {
        g_idle.started = 0;
        g_idle.fired = 0;
        return 0;
    }
    if (!g_idle.started) {
        g_idle.started = 1;
        g_idle.fired = 0;
        g_idle.since = now;
    }
    if ((int32_t)(last_input - g_idle.since) > 0 && (int32_t)(now - last_input) >= 0) {
        g_idle.since = last_input;
        g_idle.fired = 0;
    }   /* input restarts it */
    if (g_idle.fired || now - g_idle.since < limit_secs * 1000u) return 0;
    g_idle.fired = 1;
    if (request && request() != 0) {
        g_idle.since = now;
        g_idle.fired = 0;
    }   /* refused: try again after another period */
    return 1;
}
/* ---- sleep timer expiry ------------------------------------------------------------------------------------------ */
pw_sleep_act_t power_sleep_decide(uint32_t armed_ms, uint32_t elapsed_ms, int guarded, int playing, int action) {
    if (!armed_ms || elapsed_ms < armed_ms) return PW_SLEEP_WAIT;
    if (action == POWER_SLEEP_SHUTDOWN) return PW_SLEEP_SHUTDOWN;   /* not a toggle: the seek guard does not apply */
    if (guarded) return PW_SLEEP_WAIT;
    return playing ? PW_SLEEP_PAUSE : PW_SLEEP_DISARM;
}

/* ---- SD-safe shutdown -------------------------------------------------------------------------------------------- */
/* Same order as the Restart action: close SD admission, wait for every admitted writer, a full `sync` that must succeed,
 * and only then ask discfw to power off. Any failure reopens the card and says so; nothing is powered off after a failed step. */
static struct {
    power_ops_t ops;
    pw_phase_t phase;
    uint32_t t0;
} g_pw;

static uint32_t pw_elapsed(void) {
    return g_pw.ops.now_ms(g_pw.ops.ctx) - g_pw.t0;
}
static void pw_fail(const char *msg) {
    if (g_pw.phase == PW_HANDOFF) {
        /* the order can't be taken back: keep the card CLOSED (power.h, PW_PROTECTED) */
        g_pw.phase = PW_PROTECTED;
        g_pw.t0 = g_pw.ops.now_ms(g_pw.ops.ctx);
        g_pw.ops.toast(g_pw.ops.ctx, "Shutdown didn't complete - restart the Disc to use the card");
        return;
    }
    g_pw.ops.quiesce_end(g_pw.ops.ctx);
    g_pw.phase = PW_OFF;
    g_pw.ops.toast(g_pw.ops.ctx, msg);
}
int power_shutdown_begin(const power_ops_t *o) {
    if (g_pw.phase != PW_OFF) return -1;
    if (!o || !o->quiesce_begin || !o->drained || !o->quiesce_end || !o->sync_start || !o->sync_poll || !o->sync_kill ||
       !o->poweroff || !o->now_ms || !o->toast) return -1;
    g_pw.ops = *o;
    g_pw.ops.quiesce_begin(g_pw.ops.ctx);
    g_pw.phase = PW_DRAIN;
    g_pw.t0 = g_pw.ops.now_ms(g_pw.ops.ctx);
    g_pw.ops.toast(g_pw.ops.ctx, "Shutting down...");
    return 0;
}
pw_phase_t power_shutdown_phase(void) {
    return g_pw.phase;
}
void power_shutdown_new_generation(void) {
    if (g_pw.phase != PW_PROTECTED) return;
    g_pw.ops.quiesce_end(g_pw.ops.ctx);
    g_pw.phase = PW_OFF;
}
/* Only pre-handoff work can be cancelled safely. Once discfw has the order, keep the
 * protected-card contract: neither input nor playback reopens the card. */
static int pw_guard(int handoff) {
    if (!g_pw.ops.allow_shutdown || g_pw.ops.allow_shutdown(g_pw.ops.ctx, handoff)) return 1;
    if (g_pw.phase == PW_SYNC) g_pw.ops.sync_kill(g_pw.ops.ctx);
    pw_fail("Idle shutdown cancelled");
    return 0;
}
pw_phase_t power_shutdown_tick(void) {
    if ((g_pw.phase == PW_DRAIN || g_pw.phase == PW_SYNC) && !pw_guard(0)) return g_pw.phase;
    switch (g_pw.phase) {
        case PW_OFF:
            break;
        case PW_DRAIN:
            if (g_pw.ops.drained(g_pw.ops.ctx)) {
                if (g_pw.ops.sync_start(g_pw.ops.ctx) != 0) {
                    pw_fail("Couldn't shut down - try again");
                    break;
                }
                g_pw.phase = PW_SYNC;
                g_pw.t0 = g_pw.ops.now_ms(g_pw.ops.ctx);
            } else if (pw_elapsed() >= POWER_DRAIN_MS) pw_fail("Couldn't shut down - card busy, it reopens when free");
            break;
        case PW_SYNC: {
            int r = g_pw.ops.sync_poll(g_pw.ops.ctx);
            if (r < 0) {
                pw_fail("Couldn't shut down - card flush failed");
                break;
            }
            if (r == 1) {
                if (!pw_guard(1)) break;   /* fresh audio evidence immediately before handoff */
                if (g_pw.ops.poweroff(g_pw.ops.ctx) != 0) {
                    pw_fail("Couldn't shut down - try again");
                    break;
                }
                g_pw.phase = PW_HANDOFF;
                g_pw.t0 = g_pw.ops.now_ms(g_pw.ops.ctx);
            } else if (pw_elapsed() >= POWER_SYNC_MS) {
                g_pw.ops.sync_kill(g_pw.ops.ctx);
                pw_fail("Couldn't shut down - card busy, try again");
            }
            break;
        }
        case PW_PROTECTED:
            break;
        case PW_HANDOFF:
            if (pw_elapsed() >= POWER_HANDOFF_MS) pw_fail("Couldn't shut down - try again");   /* still running */
            break;
    }
    return g_pw.phase;
}

#ifndef POWER_CORE_ONLY

static uint32_t g_key_ms;
static int g_have_key;   /* physical-key input the main loop's touch timestamp misses */
static int g_idle_active, g_idle_busy, g_idle_launch;
static uint32_t g_idle_input, g_idle_request_input;
static unsigned g_idle_gen;                                /* the MPD connection the pending idle shutdown was asked under */
/* For idle power-off the song position must have stood still for the whole idle period, not just at its end. */
static int idle_position_still(int secs) {
    return secs > 0 && ui_position_still_ms() >= (uint32_t)secs * 1000u;
}
static int idle_allow_shutdown(void *ctx, int handoff) {
    (void)ctx;
    int secs = power_idle_secs(cfg_get_int("idle_off_idx", 0));
    if (g_idle_busy || g_idle_input != g_idle_request_input ||
       ipc_generation() != g_idle_gen || secs <= 0) return 0;
    return !handoff || idle_position_still(secs);   /* fresh evidence right before the hand-off */
}
/* Refused: the idle period starts again. */
static int idle_request(void) {
    if (!idle_position_still(power_idle_secs(cfg_get_int("idle_off_idx", 0)))) {
        fprintf(stderr, "idle power-off postponed: the song position moved during the idle period\n");
        fflush(stderr);
        return -1;
    }
    g_idle_launch = 1;
    g_idle_request_input = g_idle_input;
    g_idle_gen = ipc_generation();
    int r = power_shutdown_request();
    g_idle_launch = 0;
    g_idle_active = r == 0;
    return r;
}
void power_note_input(void) {
    g_key_ms = lv_tick_get();
    g_have_key = 1;
}
static pid_t g_sync_pid;
static void real_quiesce_begin(void *c) {
    (void)c;
    mdb_history_hold(1);
    ui_sd_quiesce_begin();
    scanner_abort();
    sonic_stop();
    art_kill_all();
}
static int  real_drained(void *c) {
    (void)c;
    return ui_sd_quiesce_drained() && mdb_history_drained();
}
static void real_quiesce_end(void *c) {
    (void)c;
    mdb_history_hold(0);
    ui_sd_quiesce_end();
}
static int  real_sync_start(void *c) {
    (void)c;
    pid_t p = 0;                                   /* posix_spawn, not fork(): a fork of the big UI can fail for memory */
    char *argv[] = { "sync", NULL };
    if (command_spawn(&p, argv) != 0 || p <= 0) return -1;
    g_sync_pid = p;
    return 0;
}
static int  real_sync_poll(void *c) {
    (void)c;
    int st = 0;
    pid_t w = waitpid(g_sync_pid, &st, WNOHANG);
    if (w == 0) return 0;
    g_sync_pid = 0;
    return (w > 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 1 : -1;
}
static void real_sync_kill(void *c) {
    (void)c;
    if (g_sync_pid > 0) {
        kill(-g_sync_pid, SIGKILL);
        kill(g_sync_pid, SIGKILL);
        waitpid(g_sync_pid, NULL, WNOHANG);
    }
    g_sync_pid = 0;
}
static int  real_poweroff(void *c) {
    (void)c;
    return discfw_send("poweroff");
}
static uint32_t real_now(void *c) {
    (void)c;
    return lv_tick_get();
}
static void real_toast(void *c, const char *m) {
    (void)c;
    /* The full-screen overlay already reports startup. Failures must restore the UI
     * before presenting the state machine's error, including a protected card. */
    fprintf(stderr, "power shutdown: %s\n", m);
    if (!strcmp(m, "Shutting down...")) return;
    ui_shutdown_hide();
    ui_toast(m);
}

int power_shutdown_request(void) {
    if (power_shutdown_phase() == PW_PROTECTED) {
        ui_toast("Shutdown didn't complete - restart the Disc to use the card");
        return -1;
    }
    if (power_shutdown_phase() != PW_OFF) return -1;
    power_ops_t o = { real_quiesce_begin, real_drained, real_quiesce_end, real_sync_start, real_sync_poll, real_sync_kill,
                      real_poweroff, real_now, real_toast, NULL, g_idle_launch ? idle_allow_shutdown : NULL };
    /* Manual, idle and sleep-timer shutdown all enter here. Flush the themed screen
     * to the panel before saving usage or stopping card work. */
    ui_shutdown_screen(0);
    stats_flush();   /* the song playing now still counts */
    eqstore_flush();
    usage_save();
    int result = power_shutdown_begin(&o);
    if (result != 0) ui_shutdown_hide();
    return result;
}

static int read_temp_tenths(int *out) {
    FILE *f = fopen("/sys/class/power_supply/cw221X-bat/temp", "r");
    if (!f) return -1;
    int t = 0, ok = fscanf(f, "%d", &t) == 1;
    fclose(f);
    if (!ok) return -1;
    *out = t;
    return 0;
}
void power_tick(uint32_t last_input_ms, int playing) {
    static uint32_t last;
    static int have_last, temp_state;
    uint32_t now = lv_tick_get();
    if (g_have_key && (int32_t)(g_key_ms - last_input_ms) > 0) last_input_ms = g_key_ms;
    g_idle_input = last_input_ms;
    g_idle_busy = playing;
    {
        static unsigned pg;
        static int pg_set;
        unsigned g = ipc_generation();
        if (pg_set && g != pg) {                           /* MPD restarted: discfw isn't switching off, and idle time starts over */
            power_shutdown_new_generation();
            power_idle_reset();
        }
        pg = g;
        pg_set = 1;
    }
    power_shutdown_tick();
    if (g_idle_active && power_shutdown_phase() == PW_OFF) {
        g_idle_active = 0;
        power_idle_reset();   /* asynchronous failure/cancellation gets a fresh full idle period */
    }
    if (power_shutdown_phase() == PW_OFF) {
        int secs = power_idle_secs(cfg_get_int("idle_off_idx", 0));
        power_idle_tick(now, secs > 0 ? (uint32_t)secs : 0, playing, last_input_ms, idle_request);
    }
    if (have_last && now - last < 5000u) return;
    last = now;
    have_last = 1;
    int t;
    if (read_temp_tenths(&t) != 0) return;
    int s = power_temp_state(t);
    if (s != temp_state) {
        temp_state = s;
        const char *m = power_temp_msg(s);
        if (m) ui_toast(m);
    }
}
#endif
