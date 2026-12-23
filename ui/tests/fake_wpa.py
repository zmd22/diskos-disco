#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""A stand-in for wpa_supplicant's control socket: fake_wpa.py SOCKET LOG. Knows one saved network (0, "Home", joined)
and two in the air. "slow" in the environment variable FAKE_WPA makes it answer nothing at all."""
import os, socket, sys

path, log = sys.argv[1], open(sys.argv[2], "a", buffering=1)
os.makedirs(os.path.dirname(path), exist_ok=True)
if os.path.exists(path):
    os.unlink(path)
s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
s.bind(path)
nets = {0: {"ssid": "Home", "flags": "[CURRENT]"}}
air = [("aa:bb:cc:dd:ee:01", 2412, -48, "[WPA2-PSK-CCMP][ESS]", "Home"), ("aa:bb:cc:dd:ee:02", 2437, -70, "[ESS]", "Caf\\xc3\\xa9")]


def answer(line):
    w = line.split(" ", 3)
    if w[0] == "PING":
        return "PONG\n"
    if w[0] == "STATUS":
        cur = [n for n in nets.values() if n["flags"] == "[CURRENT]"]
        return "wpa_state=COMPLETED\nssid=%s\nkey_mgmt=WPA2-PSK\nip_address=192.168.0.77\n" % cur[0]["ssid"] if cur else "wpa_state=DISCONNECTED\n"
    if w[0] == "LIST_NETWORKS":
        return "network id / ssid / bssid / flags\n" + "".join("%d\t%s\tany\t%s\n" % (i, n["ssid"], n["flags"]) for i, n in nets.items())
    if w[0] == "SCAN_RESULTS":
        return "bssid / frequency / signal level / flags / ssid\n" + "".join("%s\t%d\t%d\t%s\t%s\n" % a for a in air)
    if w[0] == "SIGNAL_POLL":
        return "RSSI=-48\nLINKSPEED=65\n"
    if w[0] == "ADD_NETWORK":
        i = max(nets, default=-1) + 1
        nets[i] = {"ssid": "", "flags": "[DISABLED]"}
        return "%d\n" % i
    if w[0] == "SET_NETWORK" and int(w[1]) in nets:
        name, value = w[2], w[3]
        if name == "ssid":
            nets[int(w[1])]["ssid"] = bytes.fromhex(value).decode()
        if name == "psk" and not (value[0] == value[-1] == '"' and 8 <= len(value) - 2 <= 63):
            return "FAIL\n"
        return "OK\n"
    if w[0] == "SELECT_NETWORK":
        for i, n in nets.items():
            n["flags"] = "[CURRENT]" if i == int(w[1]) else "[DISABLED]"
        return "OK\n"
    if w[0] == "REMOVE_NETWORK":
        return "OK\n" if nets.pop(int(w[1]), None) else "FAIL\n"
    if w[0] in ("SCAN", "SET", "ENABLE_NETWORK", "SAVE_CONFIG", "DISCONNECT", "RECONNECT"):
        return "OK\n"
    return "UNKNOWN COMMAND\n"


while True:
    data, who = s.recvfrom(4096)
    print(data.decode(), file=log)
    if os.environ.get("FAKE_WPA") != "slow" and who:
        try:
            s.sendto(answer(data.decode()).encode(), who)
        except OSError:
            pass
