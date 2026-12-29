#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Two robots that use Disco in the simulator, started by `tools/disco robot`.

crawl   opens everything it finds, in one theme: every row, button and popup, each at least once, and comes back out of each.
monkey  taps, holds and swipes anywhere, for a time; a seed repeats the same touches.

Both fail when the interface ends, when it stands still, and when a screen can't be left. They touch the panel like a finger; what
is on the screen they ask the test build (ui/tests/robot.c). The interface is built with AddressSanitizer, so wrong memory
accesses end it too, with the place in the code. Everything happens on a copy of the card and the settings, without a network.
The idea is discfw's (test/test_crawl.py, test/test_monkey.py), by Oleg Antonyan."""
import json
import os
from pathlib import Path
import random
import re
import signal
import socket
import subprocess
import sys
import time

import importlib.machinery
import importlib.util
_l = importlib.machinery.SourceFileLoader("disco", str(Path(__file__).resolve().parents[1] / "disco"))
disco = importlib.util.module_from_spec(importlib.util.spec_from_loader("disco", _l))
_l.exec_module(disco)

HOME = 0                                     # SCR_HOME
FREEZE_MS = 4000                             # the main loop stands still; on this slow build a heavy screen takes under 1000
SOCKET = "/tmp/robot.sock"
# What ends the session or takes the card away. The rest may be pressed: it is all a copy.
LEAVE_ALONE = re.compile(r"\b(restart|shut ?down|power off|switch off|reset|delete|erase|format|install|"
                         r"check for updates?|download update|debug mode)\b", re.I)
# Faults found once, tried again in every run: a screen, what to touch there (a point or a row's words); then it must be possible to leave.
FOUND_BEFORE = [(15, [(284, 88)]),           # a playlist's menu stayed open over the home screen
                (3, ["Connectivity", "Sendspin", "Pairing Token"])]      # so did the token
PINNED = ("theme_preset", "font_size", "language", "disco_side_pick", "work_mode", "ma_on", "ma_send")
BACKS = [(4, 180, 190, 180), (24, 262, 200, 262), (24, 98, 200, 98)]    # Null's open drawer takes swipes across the middle for itself
PER_PLACE = 30                               # touches in one place, so that a long page doesn't use up the time


class Found(Exception):
    """a fault of the interface"""


class Ui:
    def __init__(self, exe, conf, out):
        self.exe, self.conf, self.out = exe, conf, out
        self.env = disco.sim_services()
        self.con = self.p = None
        self.did, self.worst, self.starts = [], 0, 0
        self.log = out.with_suffix(".log")
        self.log.unlink(missing_ok=True)
        self.base = disco.CONF.read_text()
        self.start()

    # ---- the program
    def start(self):
        self.stop()
        disco.CONF.write_text(self.base)
        disco.set_conf(self.conf)
        asan = disco.out("gcc", "-print-file-name=libasan.so")
        env = {**self.env, "DISCO_ROBOT": SOCKET, "LD_PRELOAD": f"{asan} {disco.SIM}/shim.so",
               "ASAN_OPTIONS": "detect_leaks=0:allow_user_segv_handler=0:handle_abort=1:handle_segv=2:log_path=/tmp/asan:exitcode=66"}
        self.p = subprocess.Popen([self.exe, "home"], env=env, cwd=disco.SIM, stdout=open(self.log, "a"), stderr=subprocess.STDOUT, start_new_session=True)
        self.starts += 1
        self.connect(40)
        end = time.monotonic() + 20                             # the boot animation, and the screens that are built after it
        while time.monotonic() < end and disco.settled(0.8, 3) is None and self.state()["top"]:
            time.sleep(0.2)

    def stop(self):
        if self.con:
            self.con.close()
        self.con = None
        if self.p and self.p.poll() is None:
            os.killpg(self.p.pid, signal.SIGKILL)
            self.p.wait()

    def connect(self, most):
        end = time.monotonic() + most
        while time.monotonic() < end:
            if self.p.poll() is not None:
                self.ended()
            try:
                self.con = socket.socket(socket.AF_UNIX)
                self.con.settimeout(12)
                self.con.connect(SOCKET)
                self.ask("state")
                return
            except (OSError, EOFError):
                self.con.close()
                time.sleep(0.05)
        raise Found("doesn't answer after a start")

    def ended(self):
        raise Found(f"the interface ended ({self.p.returncode})")

    def ask(self, what):
        self.con.sendall(what.encode() + b"\n")
        got = b""
        while not got.endswith(b"\n.\n") and got != b".\n":
            part = self.con.recv(1 << 20)
            if not part:
                raise EOFError
            got += part
        return got.decode(errors="replace").split("\n")[:-2]

    def query(self, what):
        try:
            return self.ask(what)
        except TimeoutError:
            raise Found("stands still for 12 seconds") from None
        except (EOFError, OSError):                        # a new theme or text size starts the program again, in the same process
            self.con.close()
            time.sleep(0.3)
            if self.p.poll() is not None:
                self.ended()
            self.connect(40)
            if self.changed():
                self.start()
                return self.query(what) if what in ("state", "list") else ["0\t-1\t-1"]
            time.sleep(1.5)
            return self.query("state") if what == "state" else ["0\t-1\t-1"] if what.startswith("see") else self.ask("list")

    def changed(self):
        now = dict(x.split("=", 1) for x in disco.CONF.read_text().splitlines() if "=" in x)
        return any(str(now.get(k, "")) != str(self.want(k)) for k in PINNED)

    def want(self, key):
        if key in self.conf:
            return self.conf[key]
        m = re.search(rf"^{key}=(.*)$", self.base, re.M)
        return m.group(1) if m else ""

    # ---- what is there
    def state(self):
        s = self.query("state")[0].split("\t")
        late = int(s[3])
        self.worst = max(self.worst, late)
        if late > FREEZE_MS:
            raise Found(f"stood still for {late / 1000:.1f} s")
        return {"screen": int(s[0]), "anims": int(s[1]), "theme": int(s[2]), "count": int(s[4]), "turn": int(s[5]), "text": s[6], "top": s[7]}

    def things(self):
        out = []
        for line in self.query("list"):
            f = line.split("\t")
            if len(f) == 7:
                out.append({"id": f[0], "hit": f[1] == "1", "x": int(f[2]), "y": int(f[3]), "action": f[4], "events": int(f[5]), "text": f[6].strip()})
        return out

    def settle(self, least=0.15, most=1.5):
        start = time.monotonic()
        was, since = None, start
        while True:
            s = self.state()
            now = (s["screen"], s["text"], s["top"])
            if now != was:
                was, since = now, time.monotonic()
            t = time.monotonic()
            if t - start > most or (t - start > least and t - since > 0.15):
                return s
            time.sleep(0.02)

    # ---- the finger
    def note(self, *what):
        self.did.append(what)

    def finger(self):
        """Where a point of the picture is on the panel: Screen Rotation turns the one against the other."""
        turn = self.state()["turn"]
        return lambda x, y: disco.at(*{180: (x, y), 0: (359 - x, 359 - y), 90: (y, 359 - x), 270: (359 - y, x)}[turn])

    def tap(self, x, y, hold=0.06):
        at = self.finger()
        disco.touch(at(x, y) + [(1, 330, 1), (0, 0, 0)])
        time.sleep(hold)
        disco.touch([(1, 330, 0), (0, 0, 0)])

    def swipe(self, x0, y0, x1, y1, seconds=0.16):
        at = self.finger()
        disco.touch(at(x0, y0) + [(1, 330, 1), (0, 0, 0)])
        for i in range(1, 13):
            time.sleep(seconds / 12)
            disco.touch(at(x0 + (x1 - x0) * i // 12, y0 + (y1 - y0) * i // 12) + [(0, 0, 0)])
        disco.touch([(1, 330, 0), (0, 0, 0)])

    def back(self, height=0):
        self.note("back")
        self.swipe(*BACKS[height % len(BACKS)])
        return self.settle()

    def go_home(self):
        """Out of wherever this is, as a user would: back, again and again. The way can be long; it is a fault when nothing changes any more."""
        same, was, swipes = 0, None, 0
        while True:
            s = self.settle() if was is None else self.back(same)
            popups = [t for t in self.things() if t["id"][0] == "t"]
            if s["screen"] == HOME and not popups:
                return
            now = (s["screen"], plain(s["text"]), [t["id"] for t in popups])
            waits = any("Reverting in" in t["text"] for t in popups)      # Screen Rotation's question answers itself after 10 seconds, back doesn't
            same = same + 1 if now == was and not waits else 0
            if same == 4 and popups:
                time.sleep(2.5)      # the volume closes 1.8 s after the last touch; where it fills the screen, every swipe is one
            was = now
            swipes += 1
            if same == 9 or swipes == 100:
                raise Found(f"can't be left: screen {s['screen']} ({s['text'][:60]!r}) after {swipes} back swipes"
                            + "".join(f", open: {t['action']} {t['text'][:40]!r}" for t in popups)[:300])

    def blank(self):
        return len(disco.picture().convert("RGB").getcolors(1 << 18) or [0, 0]) < 2

    def picture(self):
        f = self.out.with_suffix(".png")
        disco.picture().save(f)
        return f


def plain(text):
    return re.sub(r"[^\w& ]+", " ", re.sub(r"\d+", "#", text)).strip().lower()


def name_of(s, things):
    """What counts as the same place: the screen, its first words, and what a popup offers."""
    first = " ".join(plain(s["text"]).split()[:3]) if s["screen"] != HOME else ""
    popup = [plain(t["text"])[:14] for t in things if t["id"][0] == "t"]
    popup = "keyboard" if len(popup) > 20 else "/".join(popup)[:60]
    return f"{s['screen']}:{first}" + (f" +{popup}" if popup else "")


def choices(things, rng):
    """What to touch here. Of a long list the first, the last and a few between."""
    groups = {}
    for t in things:
        if t["events"] == 0 or LEAVE_ALONE.search(t["text"]):
            continue
        groups.setdefault((t["id"].rpartition(".")[0], t["action"]), []).append(t)
    out = []
    for g in groups.values():
        if len(g) > 14:
            g = g[:4] + rng.sample(g[4:-2], 3) + g[-2:]
        out += [("tap", t) for t in g] + [("hold", t) for t in g[:2]]
    rng.shuffle(out)
    return out[:PER_PLACE]


def crawl(ui, budget, seed):
    rng = random.Random(seed)
    places, order = {}, []                                 # name -> what is left to do there, and the way to it
    seen = set()
    way = []
    end = time.monotonic() + budget

    def arrive():
        s = ui.settle()
        things = ui.things()
        name = name_of(s, things)
        seen.add(s["screen"])
        if name not in places:
            places[name] = {"todo": {(k, t["id"], t["action"], plain(t["text"])): None for k, t in choices(things, rng)}, "way": list(way), "done": 0}
            order.append(name)
        return name, things

    def do(key, things):
        kind, ident, action, text = key
        t = next((t for t in things if t["id"] == ident and t["action"] == action and plain(t["text"]) == text), None) or \
            next((t for t in things if t["action"] == action and plain(t["text"]) == text), None)
        if not t:
            return False
        x, y, hit = t["x"], t["y"], t["hit"]
        if not hit:
            hit, x, y = (int(v) for v in ui.query("see " + t["id"])[0].split("\t"))
            if not hit:
                return False
        ui.note(kind, x, y, t["text"][:40] or t["action"] or t["id"])
        ui.tap(x, y, 0.75 if kind == "hold" else 0.06)
        return True

    def start_at(screen):
        """The way in that needs no luck: straight to a screen, then on like a finger."""
        nonlocal way
        if screen != HOME:
            ui.note("show", screen)
            ui.query(f"show {screen}")
        way = [(None, screen)]
        return arrive()

    ui.go_home()
    for screen in range(ui.state()["count"]):              # every screen once, and out of each
        start_at(screen)
        if ui.blank():
            raise Found(f"screen {screen} shows nothing")
        ui.go_home()
    for screen, touches in FOUND_BEFORE:
        _, things = start_at(screen)
        for t in touches:
            if isinstance(t, str):
                row = next((r for r in things if r["events"] and plain(r["text"]).startswith(plain(t))), None)
                if not row or not do(("tap", row["id"], row["action"], plain(row["text"])), things):
                    break                                  # Zune, Stone and Squash draw the settings' first page without rows
            else:
                ui.note("tap", *t)
                ui.tap(*t)
            ui.settle()
            things = ui.things()
        ui.go_home()
    name, things = start_at(HOME)
    while time.monotonic() < end:
        p = places[name]
        if p["todo"]:
            key = next(iter(p["todo"]))
            del p["todo"][key]
            if do(key, things):
                p["done"] += 1
                way = p["way"] + [(name, key)]
                name, things = arrive()
            continue
        rest = [n for n in order if places[n]["todo"]]
        if not rest:
            break
        ui.go_home()                                       # also shows that this place can be left
        goal = min(rest, key=lambda n: places[n]["done"])  # new places first
        name, things = start_at(places[goal]["way"][0][1])
        for _, key in places[goal]["way"][1:]:
            if name == goal or not do(key, things):
                break
            name, things = arrive()
        if name != goal:                                   # it isn't there any more, or somewhere else now
            places[goal]["lost"] = places[goal].get("lost", 0) + 1
            if places[goal]["lost"] > 2:
                places[goal]["todo"] = {}
    ui.go_home()
    left = sum(len(p["todo"]) for p in places.values())
    return {"places": len(places), "screens": sorted(seen), "touches": len(ui.did), "left": left, "names": order}


def monkey(ui, budget, seed):
    rng = random.Random(seed)
    end = time.monotonic() + budget
    seen, sinceback = set(), 0

    def point():
        while True:
            x, y = rng.randint(8, 351), rng.randint(8, 351)
            if (x - 180) ** 2 + (y - 180) ** 2 < 172 ** 2:
                return x, y
    while time.monotonic() < end:
        things = ui.things()
        banned = [t for t in things if LEAVE_ALONE.search(t["text"])]
        x, y = point()
        r = rng.random()
        good = [t for t in things if t["hit"] and t not in banned]
        if r < .45 and good:                               # something that does something
            t = rng.choice(good)
            x, y = t["x"], t["y"]
        elif banned and r < .75:
            continue                                       # blind touches only where nothing bad can be hit
        if r < .6:
            ui.note("tap", x, y)
            ui.tap(x, y, rng.choice([.03, .06, .15]))
        elif r < .68:
            ui.note("hold", x, y)
            ui.tap(x, y, rng.choice([.5, .8, 1.2]))
        elif r < .9:
            x1, y1 = point()
            d = rng.choice([.06, .15, .4])
            ui.note("swipe", x, y, x1, y1, d)
            ui.swipe(x, y, x1, y1, d)
        elif r < .97:
            ui.note("back")
            ui.swipe(*rng.choice(BACKS))
        elif not banned:                                   # two at once: the second finger's touch before the first one's end
            for _ in range(6):
                x, y = point()
                ui.note("tap", x, y)
                ui.tap(x, y, .02)
        time.sleep(rng.choice([0, 0, .05, .2, .5]))        # often into the middle of an animation
        seen.add(ui.state()["screen"])
        sinceback += 1
        if sinceback == 60:                                # and out again
            sinceback = 0
            ui.go_home()
    ui.go_home()
    return {"screens": sorted(seen), "touches": len(ui.did)}


def main():
    j = json.loads(Path(sys.argv[1]).read_text())
    out = Path(j["out"])
    result = {"name": out.stem}
    ui = None
    start = time.monotonic()
    try:
        ui = Ui.__new__(Ui)
        ui.did, ui.worst, ui.con, ui.p = [], 0, None, None
        ui.__init__(j["exe"], j["conf"], out)
        result |= (crawl if j["what"] == "crawl" else monkey)(ui, j["seconds"], j["seed"])
        result["ok"] = True
    except Found as e:
        time.sleep(0.5)
        report = "".join(p.read_text(errors="replace") for p in Path("/tmp").glob("asan.*"))
        why = re.search(r"ERROR: AddressSanitizer: (.*)", report)
        result |= {"ok": False, "why": str(e) + (f": {why.group(1)[:120]}" if why else ""), "last": ui.did[-30:]}
        frames = re.findall(r"#\d+ \S+ in (\S+) (\S*ui/\S+|/\S+\.c:\d+|\S+\.c:\d+)", report)[:8]
        result["where"] = [f"{f} {p}" for f, p in frames]
        out.with_suffix(".asan.txt").write_text(report)
        ui.picture()
    finally:
        if ui:
            ui.stop()
    result |= {"seconds": round(time.monotonic() - start), "worst_ms": ui.worst if ui else 0}
    out.write_text(json.dumps(result, indent=1, ensure_ascii=False))


if __name__ == "__main__":
    main()
