#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The battery link (discfw.c) against a stand-in for discd that behaves as discfw 1.0.2 does: "battery" looks at the charger first, so a
change it finds is never announced. discsys, the other listener, has to hear about it all the same, and only then."""
import os, pathlib, socket, subprocess, tempfile, threading, time
UI = pathlib.Path(__file__).resolve().parent.parent
MAIN = r'''
#include <stdio.h>
#include <unistd.h>
#include "discfw.h"
void ui_loop_wake(void) { }
int main(void) {
    discfw_start();
    for (;;) {
        discfw_battery_t b;
        if (discfw_battery(&b)) printf("%d %s %d\n", b.pct, b.state, b.powered), fflush(stdout);
        usleep(20000);
    }
}
'''
class Discd:
    def __init__(self, path):
        self.hw = self.known = dict(cap=50, mv=3700, ma=-40, temp=300, limit=80, skip=0, state="battery", vbus="none", stage="none")
        self.heard, self.asked, self.charge, self.lock, self.watch = [], 0, [], threading.Lock(), []
        s = socket.socket(socket.AF_UNIX); s.bind(path); s.listen(4)
        threading.Thread(target=lambda: [threading.Thread(target=self.client, args=(s.accept()[0],), daemon=True).start() for _ in iter(int, 1)], daemon=True).start()
    def line(self): return " ".join(f"{k}={v}" for k, v in self.known.items())
    def announce(self):
        self.heard.append(dict(self.known))                # what discsys gets
        for c in self.watch: c.sendall(f"!bat {self.line()}\n".encode())
    def tick(self):                                        # power_tick(): 1 = something to announce
        old, self.known = self.known, dict(self.hw)
        return any(old[k] != self.known[k] for k in ("cap", "state", "vbus", "stage"))
    def own_look(self):                                    # every 5 s
        with self.lock:
            if self.tick(): self.announce()
    def client(self, c):
        for l in c.makefile():
            with self.lock:
                if l == "watch\n": self.watch.append(c); c.sendall(b"ok\n")
                elif l == "battery\n": self.asked += 1; self.tick(); c.sendall(f"ok {self.line()} cycles=1\n".encode())
                elif l.startswith("charge "): self.charge.append(l.split()[1]); self.hw = {**self.hw, "skip": int("full" in l)}; self.tick(); self.announce(); c.sendall(f"ok {self.line()}\n".encode())
with tempfile.TemporaryDirectory(prefix="discfw-bat-") as tmp:
    (pathlib.Path(tmp) / "m.c").write_text(MAIN)
    subprocess.run(["gcc", "-g", "-w", "-fsanitize=address,undefined", f'-DDISCFW_DATA="{tmp}"', "-DBATTERY_EVERY_MS=200", f"-I{UI}", f"{tmp}/m.c", str(UI / "discfw.c"), str(UI / "sysconfig.c"),
                    "-o", f"{tmp}/run", "-lsqlite3", "-lpthread"] if os.path.exists("/usr/include/sqlite3.h") else
                   ["gcc", "-g", "-w", f'-DDISCFW_DATA="{tmp}"', "-DBATTERY_EVERY_MS=200", "-DSQLITE_THREADSAFE=1", f"-I{UI}", f"{tmp}/m.c", str(UI / "discfw.c"), str(UI / "sysconfig.c"), str(UI / "sqlite3.c"),
                    "-o", f"{tmp}/run", "-lpthread", "-lm", "-ldl"], check=True)
    d = Discd(f"{tmp}/discd.sock")
    p = subprocess.Popen([f"{tmp}/run"], stdout=open(f"{tmp}/out", "w"), stderr=subprocess.DEVNULL, env={**os.environ, "DISC_RUN_DIR": tmp})
    try:
        until = time.time() + 10
        while d.asked < 3 and time.time() < until: time.sleep(.01)
        def change(**kv):
            d.hw = {**d.hw, **kv}; n = d.asked
            while d.asked < n + 2: time.sleep(.01)
            d.own_look()
            assert d.heard and all(d.heard[-1][k] == v for k, v in kv.items()), (kv, d.heard[-1:])
        change(state="charging", vbus="sdp", stage="fast", ma=400); change(state="battery", vbus="none", stage="none", ma=-60)
        change(cap=49); change(vbus="adapter", state="charging")
        assert set(d.charge) == {"limit"}, d.charge
        d.hw = {**d.hw, "skip": 1}; change(cap=50)
        assert d.charge[-1] == "full" and d.hw["skip"] == 1, d.charge      # "Skip Limit Once" stays on
        n, a = len(d.heard), d.asked
        d.hw = {**d.hw, "mv": 3701, "ma": 380}
        while d.asked < a + 4: time.sleep(.01)
        assert len(d.heard) == n, "announced without news"
        d.hw = {**d.hw, "cap": 51}; d.own_look(); time.sleep(.3)
        assert len(d.heard) == n + 1, "announced twice"
        assert p.poll() is None and open(f"{tmp}/out").read().split("\n")[-2] == "51 charging 1"
    finally: p.kill()
print("PASS discsys hears every change of the battery and the cable, once, and Skip Limit Once stays as it was")
