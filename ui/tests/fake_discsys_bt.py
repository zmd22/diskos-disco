#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""A stand-in for discfw's discsys that behaves like the Disc's Bluetooth: a radio that takes seconds to start, scripts
that must not overlap, headphones that are switched on and off, codecs that change after connecting.
Used by discfw_bt_test.py; also runs alone:  fake_discsys_bt.py SOCKET CONTROL_SOCKET
Control commands: "headset MAC on|off|mute|late" (mute: they connect from their side, without a sound channel; late: that comes 3 s after), "radio dead|good", "state" (one line of what the Disc would be doing)."""
import os, socket, sys, threading, time

START_S, STOP_S = 4, 0.6
SPEED = float(os.environ.get("BT_SPEED", 1))        # the tests run it 10 times faster
BEST = ["aptX-HD", "aptX", "AAC", "SBC"]


def enc(s):
    return "".join(c if c.isalnum() or c in ":-_./," else "".join("%%%02X" % b for b in c.encode()) for c in str(s))


class Disc:
    def __init__(self):
        self.mu = threading.RLock()
        self.clients = []
        self.enabled = self.powered = 0
        self.dead = False
        self.jobs = 0                    # radio scripts running
        self.overlaps = 0                # times two ran at once
        self.scan_until = 0
        self.cur = ""
        self.codec = ""
        self.out = "dac"
        self.log = []
        self.shared = 0
        self.volume = []                 # "vol" and bt.abs_volume, in the order they came
        self.dev = {}
        self.add("11:22:33:44:55:01", "HD 350BT", ["aptX", "AAC", "SBC"], paired=1)
        self.add("11:22:33:44:55:02", "Kopfhörer Büro", ["LDAC", "AAC", "SBC"])
        self.add("11:22:33:44:55:03", "Phone", [], paired=1, audio=0)

    def add(self, mac, name, codecs, paired=0, audio=1):
        self.dev[mac] = dict(name=name, codecs=codecs, paired=paired, audio=audio, on=0, pref="auto", refuse=0)

    def event(self, line):
        for c in list(self.clients):
            try:
                c.sendall((line + "\n").encode())
            except OSError:
                self.clients.remove(c)

    def later(self, s, fn, *a):
        t = threading.Timer(s / SPEED, lambda: self.locked(fn, *a))
        t.daemon = True
        t.start()

    def locked(self, fn, *a):
        with self.mu:
            fn(*a)

    def bt_event(self):
        d = self.dev.get(self.cur)
        self.event("!bt dev=%s name=%s battery=%d codec=%s" % (self.cur, enc(d["name"]) if d else "", 70 if d else -1, enc(self.codec)))

    def drop(self):
        if self.cur:
            self.cur = self.codec = ""
            self.out = "dac"
            self.bt_event()
            self.event("!vol pct=40 out=dac")

    def want_codec(self, mac):
        d = self.dev[mac]
        return d["pref"] if d["pref"] in d["codecs"] else next(c for c in BEST if c in d["codecs"])

    def link(self, mac):
        self.cur, self.codec, self.out = mac, "SBC", "bt"
        self.bt_event()
        self.event("!vol pct=40 out=bt")
        self.later(2, self.best)

    def silent(self, mac):
        self.cur, self.codec, self.out = mac, "", "dac"
        self.bt_event()
        self.event("!vol pct=40 out=dac")

    def best(self):
        if self.cur and self.codec and self.codec != self.want_codec(self.cur):
            self.codec = self.want_codec(self.cur)
            self.bt_event()
            self.event("!toast text=" + enc("Bluetooth codec: " + self.codec))

    def radio(self):                     # S35radio: "off" first in either case, then "on"
        self.jobs += 1
        if self.jobs > 1:
            self.overlaps += 1
        self.drop()
        on = self.enabled

        def stopped():
            self.powered = 0
            if not on:
                self.jobs -= 1
            else:
                self.later(START_S, started)

        def started():
            self.jobs -= 1
            if self.enabled and not self.dead:
                self.powered = 1
                for mac, d in self.dev.items():
                    if d["paired"] and d["on"] and d["audio"]:
                        return self.link(mac)
        self.later(STOP_S, stopped)

    def connect(self, mac, what):
        d = self.dev[mac]
        if not d["on"]:
            return self.event("!toast text=" + enc("Connect failed: br-connection-page-timeout"))
        if not d["paired"]:
            if d["refuse"]:
                return self.event("!toast text=" + enc("Pairing failed: Authentication Failed"))
            d["paired"] = 1
            self.event("!toast text=" + enc("Paired, connecting…"))
        if d.get("audio_dead"):
            return self.event("!toast text=" + enc("Connect failed: br-connection-busy"))
        self.link(mac)
        self.event("!toast text=" + enc("Connect: done"))

    def shown(self, mac):
        d = self.dev[mac]
        return d["paired"] or (d["on"] and time.time() < self.scan_until + 30 / SPEED)

    def command(self, line):
        w = line.split()
        if w[0] == "hello":
            return ["!state screen=on vol=40 out=%s btdev=%s btname=%s btbat=-1 btcodec=%s mode=player" % (
                self.out, self.cur, enc(self.dev[self.cur]["name"]) if self.cur else "", self.codec), "ok"]
        if w[0] == "set":
            if w[1] == "bt.enabled" and int(w[2]) != self.enabled:
                self.enabled = int(w[2])
                self.log.append("power %d" % self.enabled)
                self.event("!set key=bt.enabled val=%d" % self.enabled)
                self.radio()
            elif w[1] == "bt.abs_volume":
                self.shared = int(w[2])
                self.volume.append("shared " + w[2])
            return ["ok"]
        if w[0] == "vol":
            self.volume.append(line)
        if w[0] != "bt":
            return ["ok"]
        if w[1] == "list":
            r = ["= adapter present=%d powered=%d discovering=0 enabled=%d" % (self.powered, self.powered, self.enabled)]
            for mac, d in self.dev.items():
                if self.powered and self.shown(mac):
                    r.append("= device mac=%s name=%s icon=x paired=%d connected=%d trusted=1 audio=%d rssi=0 battery=%d codec_pref=%s%s" % (
                        mac, enc(d["name"]), d["paired"], mac == self.cur, d["audio"], 70 if mac == self.cur else -1, d["pref"],
                        " codec=%s codecs=%s absvol=%s" % (self.codec, ",".join(d["codecs"]), "on" if self.shared else "off") if mac == self.cur else ""))
            return r + ["ok"]
        self.log.append(line)
        if w[1] == "codec":
            self.dev[w[2]]["pref"] = w[3]
            if w[2] == self.cur:
                self.later(1, self.best)
            return ["ok"]
        if not self.powered:
            return ["err msg=" + enc("Bluetooth is off")]
        if w[1] == "scan":
            self.scan_until = time.time() + int(w[2]) / SPEED
            return ["ok"]
        if w[2] not in self.dev or not self.shown(w[2]):
            return ["err msg=" + enc("unknown device")]
        if w[1] in ("pair", "connect"):
            self.later(1.5, self.connect, w[2], w[1])
        elif w[1] == "disconnect":
            self.later(0.5, self.drop)
        elif w[1] == "forget":
            self.dev[w[2]]["paired"] = 0
            if self.cur == w[2]:
                self.drop()
            self.event("!toast text=" + enc("Forget: done"))
        return ["ok"]

    def control(self, line):
        w = line.split()
        if w[0] == "headset":
            d = self.dev[w[1]]
            d["on"] = w[2] != "off"
            if d["on"] and d["paired"] and self.powered:
                self.later(1, self.link if w[2] == "on" else self.silent, w[1])
                if w[2] == "late":
                    self.later(4, self.link, w[1])
            if not d["on"] and self.cur == w[1]:
                self.drop()
        elif w[0] == "refuse":
            self.dev[w[1]]["refuse"] = 1
        elif w[0] == "radio":
            self.dead = w[1] == "dead"
        elif w[0] == "log":
            r, self.log = self.log, []
            return "|".join(r)
        return "enabled=%d powered=%d overlaps=%d cur=%s codec=%s" % (self.enabled, self.powered, self.overlaps, self.cur, self.codec)


def serve(path, handler):
    if os.path.exists(path):
        os.unlink(path)
    s = socket.socket(socket.AF_UNIX)
    s.bind(path)
    s.listen(4)

    def loop():
        while True:
            c, _ = s.accept()
            threading.Thread(target=handler, args=(c,), daemon=True).start()
    threading.Thread(target=loop, daemon=True).start()


def start(path, ctl):
    d = Disc()

    def ui(c):
        d.clients.append(c)
        for line in c.makefile("r", encoding="utf-8"):
            if line.strip():
                with d.mu:
                    for r in d.command(line.strip()):
                        c.sendall((r + "\n").encode())

    def control(c):
        for line in c.makefile("r"):
            with d.mu:
                c.sendall((d.control(line.strip()) + "\n").encode())
    serve(path, ui)
    serve(ctl, control)
    return d


if __name__ == "__main__":
    start(sys.argv[1], sys.argv[2])
    while True:
        time.sleep(60)
