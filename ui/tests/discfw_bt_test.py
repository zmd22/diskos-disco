#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Bluetooth on discfw: discfw.c and bt_discfw.h as they are, against fake_discsys_bt.py, ten times faster than real."""
import os, pathlib, subprocess, sys, tempfile, time

UI = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(UI / "tests"))
os.environ["BT_SPEED"] = "10"
import fake_discsys_bt as fake

A, B = "11:22:33:44:55:01", "11:22:33:44:55:02"
HARNESS = r'''
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include "discfw.h"
#include "ipc.h"
#define BT_DFW_CODEC_N 6
enum { BT_OFF, BT_ON, BT_TURNING_ON };
enum { SCR_HOME, SCR_BT, SCR_BT_INFO };
enum { LV_STATE_CHECKED, LV_ANIM_OFF };
typedef struct { void (*cb)(void *); } lv_timer_t;
typedef int lv_obj_t;
typedef struct { char mac[20], name[128]; int connected; char codec[16]; int saved, battery; } bt_scan_dev_t;
static pthread_mutex_t g_scan_mu = PTHREAD_MUTEX_INITIALIZER;
static bt_scan_dev_t g_scan_res[40];
static int g_scan_n, g_screen, g_switch, g_obj, g_hdr = -1;
static lv_obj_t *g_sw = &g_obj, *g_list = &g_obj;
static char g_sel_mac[20], g_bt_conn_mac[20], g_disc_mac[20], g_route[20], g_last[20], g_msg[64];
static uint32_t g_disc_until;
static int g_on, g_codec, g_moved = 1, g_shared = 1, g_sending;
static char g_quiet[4][28];
static int ma_send_is_on(void) { return g_sending; }
static uint32_t lv_tick_get(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint32_t)(t.tv_sec * 10000 + t.tv_nsec / 100000); }
static uint32_t lv_tick_elaps(uint32_t t) { return lv_tick_get() - t; }
static lv_timer_t *lv_timer_create(void (*cb)(lv_timer_t *), unsigned ms, void *u) { (void)cb; (void)ms; (void)u; static lv_timer_t t; return &t; }
static int screen_current(void) { return g_screen; }
static void ui_toast(const char *s) { printf("toast "); for (; *s; s++) putchar(*s == '\n' ? ' ' : *s); putchar('\n'); }
static int quiet(const char *k);
static int cfg_get_int(const char *k, int d) { return !strcmp(k, "bt_on") ? g_on : !strcmp(k, "bt_codec_dfw") ? g_codec : !strcmp(k, "bt_dfw") ? g_moved : !strcmp(k, "bt_volume") ? g_shared : !strncmp(k, "bt_vol_", 7) ? quiet(k) >= 0 : d; }
static int quiet(const char *k) { for (int i = 0; i < 4; i++) if (!strcmp(g_quiet[i], k)) return i; return -1; }
static void cfg_set_int(const char *k, int v) { if (!strncmp(k, "bt_vol_", 7)) snprintf(g_quiet[quiet("")], 28, "%s", k); if (!strcmp(k, "bt_on")) g_on = v; }
static const char *cfg_get_str(const char *k, const char *d) { (void)k; (void)d; return g_last; }
static int cfg_remove_if(int (*match)(const char *)) { for (int i = 0; i < 4; i++) if (match(g_quiet[i])) g_quiet[i][0] = 0; return 0; }
static void lv_obj_add_state(lv_obj_t *o, int s) { (void)o; (void)s; g_switch = 1; }
static void lv_obj_clear_state(lv_obj_t *o, int s) { (void)o; (void)s; g_switch = 0; }
static int32_t lv_obj_get_scroll_y(lv_obj_t *o) { (void)o; return 0; }
static void lv_obj_scroll_to_y(lv_obj_t *o, int32_t y, int a) { (void)o; (void)y; (void)a; }
static void hdr_set(int st, const char *a) { (void)a; g_hdr = st; }
static void info_title(const char *n) { (void)n; }
static void list_msg(const char *m) { snprintf(g_msg, sizeof g_msg, "%s", m); }
static void scan_render(void) { snprintf(g_msg, sizeof g_msg, "%d devices", g_scan_n); }
static void info_row(const char *k, const char *v) { printf("info %s=%s\n", k, v); }
static const char *ui_route_mac(void) { return g_route; }
static int ui_route_bt(const char *m) { snprintf(g_route, sizeof g_route, "%s", m); return 0; }
static void ui_route_forget(const char *w) { (void)w; g_route[0] = 0; }
static void bt_remember_last(const char *m) { snprintf(g_last, sizeof g_last, "%s", m); }
static const char *bt_codec_display(const char *c) { return c; }
static void dfw_scan(void);
static void start_scan(void) { list_msg("Scanning"); dfw_scan(); }
void ui_loop_wake(void) {}
static int ui_get_source_mode(void) { return 0; }
static int g_music, g_held;                                /* ipc_mpd.c's side: does music play, does it wait */
static uint32_t g_held_at;
int ipc_hold(void) { if (g_music) { g_music = 0; g_held_at = lv_tick_get(); g_held = IPC_HELD_ASKED; } return 0; }
int ipc_hold_end(int play) { if (g_held && play) g_music = 1; g_held = 0; return 0; }
int ipc_held(uint32_t *ms) { if (ms) *ms = lv_tick_elaps(g_held_at); return g_held; }
#include "bt_discfw.h"
static void cmd(char *l) {
    char a[32] = "", b[18] = "";
    sscanf(l, "%31s %17s", a, b);
    if (!strcmp(a, "power")) dfw_set_power(atoi(b));
    else if (!strcmp(a, "tap")) dfw_set_power(dfw_state() == BT_OFF);
    else if (!strcmp(a, "screen")) { g_screen = !strcmp(b, "bt") ? SCR_BT : SCR_HOME; if (g_screen == SCR_BT) dfw_open(); }
    else if (!strcmp(a, "connect")) { snprintf(g_bt_conn_mac, sizeof g_bt_conn_mac, "%s", b); g_disc_mac[0] = 0; dfw_connect(b); }
    else if (!strcmp(a, "disconnect")) { snprintf(g_disc_mac, sizeof g_disc_mac, "%s", b); g_disc_until = lv_tick_get() + 8000; discfw_send("bt disconnect %s", b); }
    else if (!strcmp(a, "forget")) discfw_send("bt forget %s", b);
    else if (!strcmp(a, "codec")) { g_codec = atoi(b); bt_dfw_codec_changed(); }
    else if (!strcmp(a, "shared")) { g_shared = atoi(b); bt_dfw_volume_changed(); }
    else if (!strcmp(a, "sending")) g_sending = atoi(b);
    else if (!strcmp(a, "music")) { g_music = atoi(b); g_held = 0; }
    else if (!strcmp(a, "error")) { g_music = 0; g_held_at = lv_tick_get(); g_held = IPC_HELD_ERROR; }
    else if (!strcmp(a, "first")) { g_moved = 0; g_on = 1; }
    else if (!strcmp(a, "info")) { snprintf(g_sel_mac, sizeof g_sel_mac, "%s", b); dfw_info(); }
    else if (!strcmp(a, "state")) {
        printf("state=%d switch=%d hdr=%d cfg=%d route=%s last=%s music=%d held=%d list=%s\n", dfw_state(), g_switch, g_hdr, g_on, g_route, g_last, g_music, g_held, g_msg);
        for (int i = 0; i < g_scan_n; i++) printf("row %s %s %d %s\n", g_scan_res[i].mac, g_scan_res[i].name, g_scan_res[i].connected, g_scan_res[i].codec);
    }
    printf(".\n");
    fflush(stdout);
}
#include <poll.h>
int main(int argc, char **argv) {
    (void)argv;
    if (argc > 1) { g_moved = 0; g_on = 1; }
    dfw_start();
    discfw_start();
    char l[128];
    int n = 0;
    for (uint32_t next = 0;;) {
        struct pollfd p = { 0, POLLIN, 0 };
        if (poll(&p, 1, 5) > 0) {
            if (read(0, l + n, 1) != 1) return 0;
            if (l[n] == '\n') { l[n] = 0; cmd(l); n = 0; } else n++;
        }
        if ((int32_t)(lv_tick_get() - next) < 0) continue;
        next = lv_tick_get() + DFW_TICK;
        dfw_tick(NULL);
    }
}
'''
failed = 0


def check(name, ok, detail=""):
    global failed
    failed += not ok
    print("%s  %s%s" % ("ok  " if ok else "FAIL", name, "" if ok else "   " + str(detail)))


class Ui:
    def __init__(self, exe, run, *args):
        self.p = subprocess.Popen([exe, *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                  env=dict(os.environ, DISC_RUN_DIR=run), text=True, bufsize=1)
        self.said = []

    def do(self, c):
        self.p.stdin.write(c + "\n")
        out = []
        while (l := self.p.stdout.readline().rstrip("\n")) != ".":
            (self.said if l.startswith("toast") else out).append(l)
        return out

    def state(self):
        o = self.do("state")
        s = dict(f.split("=", 1) for f in o[0].split(" list=")[0].split())
        s["list"] = o[0].split(" list=")[1]
        s["rows"] = [r[4:] for r in o[1:] if r.startswith("row ")]
        return s

    def until(self, want, s=8, **kw):
        end = time.time() + s
        while time.time() < end:
            st = self.state()
            if want(st):
                return st
            time.sleep(0.02)
        return None


OFF, ON, STARTING = "0", "1", "2"
with tempfile.TemporaryDirectory() as t:
    exe = t + "/h"
    pathlib.Path(t, "h.c").write_text(HARNESS)
    pathlib.Path(t, "o.c").write_text("#include \"screens.h\"\n")
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-Wextra", "-Wno-unused-function", "-DLV_CONF_INCLUDE_SIMPLE", "-I" + str(UI), "-I" + str(UI / "lvgl"), t + "/h.c",
                    str(UI / "discfw.c"), str(UI / "sysconfig.c"), str(UI / "sqlite3.c"), "-o", exe, "-lpthread", "-ldl", "-lm"], check=True)
    d = fake.start(t + "/discsys.sock", t + "/ctl")
    ui = Ui(exe, t)
    st = ui.until(lambda s: s["state"] == OFF)
    ui.do("screen bt")
    time.sleep(0.3)
    st = ui.state()
    check("off: the switch and the ring say so", (st["switch"], st["hdr"]) == ("0", OFF), st)
    ui.do("tap")
    st = ui.state()
    check("on: the switch follows at once", (st["state"], st["switch"], st["hdr"]) == (STARTING, "1", STARTING), st)
    for _ in range(4):
        ui.do("tap")
        time.sleep(0.05)
    ui.do("power 0")
    ui.do("power 1")
    st = ui.until(lambda s: s["state"] == ON)
    check("pressed again and again: ends on, scripts never overlap", st and d.enabled and d.powered and not d.overlaps, (st, d.overlaps, d.log))
    check("no false \"couldn't turn on\"", not any("Couldn't" in s for s in ui.said), ui.said)
    d.control("headset %s on" % B)
    st = ui.until(lambda s: len(s["rows"]) == 2)
    check("known and found headphones listed, the phone isn't", st and st["rows"][0].startswith(A) and "Kopfhörer Büro" in st["rows"][1], st)
    ui.do("connect " + B)
    st = ui.until(lambda s: s["route"] == B and s["rows"] and s["rows"][0].endswith("1 AAC"))
    check("pairs, connects, remembered and shown first", st and st["last"] == B, st)
    time.sleep(0.5)
    check("announced once, with the final codec", [s for s in ui.said if "Connected" in s] == ["toast Connected: Kopfhörer Büro AAC"], ui.said)
    check("one volume: the first time they start quietly, and only then", d.volume == ["shared 1", "vol 30"], d.volume)
    d.volume.clear()
    ui.do("shared 0")
    time.sleep(0.2)
    ui.do("sending 1")                           # Sendspin's level isn't theirs
    ui.do("shared 1")
    time.sleep(0.2)
    check("switched off, and not on again while Sendspin sends", d.volume == ["shared 0"], d.volume)
    ui.do("sending 0")
    time.sleep(0.2)
    check("on again: quietly once more", d.volume == ["shared 0", "vol 30", "shared 1"], d.volume)
    d.volume.clear()
    ui.do("codec 5")
    st = ui.until(lambda s: s["rows"][0].endswith("1 LDAC"))
    check("LDAC chosen: headphones that have it use it", bool(st), ui.state())
    check("the setting goes to every paired headphone", d.dev[A]["pref"] == "LDAC", d.dev[A])
    ui.do("codec 0")
    ui.until(lambda s: s["rows"][0].endswith("1 AAC"))
    check("details", {"info Connected=Yes", "info Codec=AAC", "info Battery=70%", "info Volume=Shared"} <= set(ui.do("info " + B)))
    d.log.clear()
    ui.do("disconnect " + B)
    st = ui.until(lambda s: not s["route"] and s["rows"][0].endswith("0 "))
    check("disconnected", bool(st), ui.state())
    time.sleep(6)
    check("not called back after that", not any("connect " + B in l and "dis" not in l for l in d.log), d.log)
    ui.said.clear()
    ui.do("connect " + A)
    ui.until(lambda s: any("Couldn't" in x for x in ui.said))
    check("headphones that are off: said once", [s for s in ui.said if "Couldn't" in s] == ["toast Couldn't connect"], ui.said)
    d.control("headset %s on" % A)
    st = ui.until(lambda s: s["route"] == A and s["rows"][0].endswith("1 aptX"))
    check("they reconnect by themselves on aptX", st and st["last"] == A, ui.state())
    check("sound that came by itself isn't asked for", not any(l.startswith("bt connect") for l in d.log), d.log)
    d.control("headset %s off" % A)
    ui.until(lambda s: not s["route"])
    d.log.clear()
    d.control("headset %s mute" % A)
    ui.until(lambda s: s["rows"][0].endswith("1 "))
    time.sleep(0.4)
    check("connected without sound: waited for at first", d.out == "dac" and "bt connect " + A not in d.log, (d.out, d.log))
    st = ui.until(lambda s: s["route"] == A and s["rows"][0].endswith("1 aptX"), 3)
    check("then asked for once, and the sound moves over", st and d.log.count("bt connect " + A) == 1, (st, d.log))
    d.log.clear()
    d.silent(A)                                  # the channel breaks down while they stay connected
    st = ui.until(lambda s: not s["route"], 3) and ui.until(lambda s: s["route"] == A, 5)
    check("lost again on the same connection: asked for a second time", st and d.log.count("bt connect " + A) == 1, (st, d.log))
    d.log.clear()
    d.silent(A)
    time.sleep(4)
    check("but not for ever", "bt connect " + A not in d.log, d.log)
    def away():
        d.control("headset %s off" % A)
        ui.until(lambda s: not s["route"] and not s["rows"][0].endswith("1 "))
        time.sleep(0.2)
    PLAYS, WAITS, PAUSED = ("1", "0"), ("0", "1"), ("0", "0")
    music = lambda s: (s["music"], s["held"])
    away()
    ui.do("music 1")
    d.control("headset %s late" % A)
    st = ui.until(lambda s: music(s) == WAITS, 1)
    check("headphones connect while a song plays: it waits", st and d.out == "dac", ui.state())
    st = ui.until(lambda s: d.out == "bt")
    time.sleep(0.2)
    check("still while their channel is new", music(ui.state()) == WAITS, ui.state())
    st = ui.until(lambda s: music(s) == PLAYS, 2)
    check("then it goes on in the headphones", st and d.out == "bt", ui.state())
    ui.do("error 1")                             # MPD's output broke down
    st = ui.until(lambda s: music(s) == PLAYS, 2)
    check("paused by a fault while the channel holds: goes on again", st and d.out == "bt", ui.state())
    ui.do("error 1")
    d.silent(A)
    time.sleep(0.6)
    check("paused by a fault, channel gone: waits, not out loud", d.out == "dac" and ui.state()["music"] == "0", ui.state())
    away()
    check("and headphones gone: stays paused", music(ui.state()) == PAUSED, ui.state())
    ui.do("music 1")
    d.control("headset %s late" % A)
    ui.until(lambda s: s["route"] == A)
    away()
    check("switched off while the song waits for them: stays paused", music(ui.state()) == PAUSED, ui.state())
    d.control("headset %s late" % A)
    ui.until(lambda s: d.out == "bt")
    time.sleep(1)
    check("paused by the user before: stays paused", music(ui.state()) == PAUSED, ui.state())
    away()
    ui.do("music 1")
    d.control("headset %s late" % A)
    ui.until(lambda s: music(s) == WAITS)
    ui.do("music 0")
    ui.until(lambda s: d.out == "bt")
    time.sleep(1)
    check("paused by the user meanwhile: stays paused", music(ui.state()) == PAUSED, ui.state())
    away()
    ui.do("music 1")
    d.dev[A]["audio_dead"] = 1                   # only their hands-free side answers
    d.control("headset %s mute" % A)
    st = ui.until(lambda s: music(s) == WAITS)
    began = time.time()
    st = ui.until(lambda s: music(s) == PLAYS, 4)
    check("they never take the sound: the song goes on where it was, after 20 s", st and d.out == "dac" and time.time() - began > 1.5, ui.state())
    d.dev[A]["audio_dead"] = 0
    away()
    ui.do("music 0")
    d.control("headset %s on" % A)
    ui.until(lambda s: s["route"] == A and s["rows"][0].endswith("1 aptX"))
    d.log.clear()
    ui.do("screen home")
    ui.do("screen bt")
    time.sleep(0.5)
    check("no search while they play", not any("scan 60" in l for l in d.log), d.log)
    check("headphones that had their quiet start keep their level", d.volume.count("vol 30") == 1, d.volume)
    d.event("!toast text=" + fake.enc("HD 350BT: no absolute volume"))
    ui.do("forget " + A)
    ui.until(lambda s: not s["route"])
    time.sleep(0.2)
    ui.state()
    check("forgotten", "toast Device forgotten" in ui.said and not d.dev[A]["paired"], ui.said)

    ui.do("power 0")
    st = ui.until(lambda s: s["state"] == OFF and not d.powered)
    time.sleep(0.3)
    d.dead = True
    ui.said.clear()
    ui.do("power 1")
    st = ui.until(lambda s: s["state"] == OFF, 10)
    check("a radio that doesn't start: said after a while, switch off", st and st["switch"] == "0" and ui.said == ["toast Couldn't turn on Bluetooth"], (st, ui.said))
    d.dead = False
    d.log.clear()
    ui.do("tap")
    st = ui.until(lambda s: s["state"] == ON, 10)
    check("the next press restarts it", st and [l for l in d.log if l.startswith("power")] == ["power 0", "power 1"] and not d.overlaps, (st, d.log, d.overlaps))
    d.command("set bt.enabled 0")
    st = ui.until(lambda s: s["state"] == OFF and s["switch"] == "0" and s["cfg"] == "0")
    check("turned off elsewhere: the screen follows", bool(st), ui.state())
    ui.p.kill()
    time.sleep(0.3)
    ui = Ui(exe, t, "first")
    st = ui.until(lambda s: s["state"] == ON)
    check("the first start on discfw keeps Bluetooth on", st and d.enabled, ui.state())
    ui.p.kill()
print("discfw_bt: %s" % ("all passed" if not failed else "%d failed" % failed))
sys.exit(bool(failed))
