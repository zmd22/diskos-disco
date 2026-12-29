#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The simulator's battery and charger: answers on discd.sock as discfw's hardware service does. discsys --fake-hw doesn't need it, but Disco
asks discd itself. The values are the ones of the simulator's gauge; "charge full" and "charge limit" are accepted.

    fake_discd.py SOCKET [key=value ...]        e.g. state=charging cap=52 ma=900"""
import os, socket, sys, threading

bat = dict(cap=87, mv=4050, ma=-60, temp=250, limit=100, skip=0, state="battery", vbus="none", stage="none")
bat.update(a.split("=", 1) for a in sys.argv[2:])


def client(c):
    for line in c.makefile():
        cmd = line.strip()
        if cmd.startswith("charge "):
            bat["skip"] = int(cmd == "charge full")
        full = " cycles=12 health=Good" if cmd == "battery" else ""
        c.sendall(("ok\n" if cmd == "watch" else "ok " + " ".join(f"{k}={v}" for k, v in bat.items()) + full + "\n").encode())


if os.path.exists(sys.argv[1]):
    os.unlink(sys.argv[1])
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[1])
s.listen(4)
while True:
    threading.Thread(target=client, args=(s.accept()[0],), daemon=True).start()
