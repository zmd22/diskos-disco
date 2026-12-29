#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Headphones that connect by themselves: the image gets the bluetoothd that was tried with them, and MPD and BlueALSA agree on the rate.

    bt_self_connect_test.py ROOT        (discfw 1.0.2's S35radio and mpd-run, under their paths in the image)
"""
import hashlib
import lzma
import os
import re
import shutil
import subprocess
import sys
import tempfile

if len(sys.argv) != 2:
    sys.exit(__doc__)
DISCFW = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../discfw")

RADIO, MPD = "etc/init.d/S35radio", "usr/libexec/discfw/mpd-run"


def rates(root):
    """(what BlueALSA is held to, what MPD sends) as the startup scripts say it"""
    radio = open(os.path.join(root, RADIO)).read()
    source = next(l for l in radio.splitlines() if "-p a2dp-source" in l)
    codecs = re.search(r'^\s*codecs="(.*)"', radio, re.M).group(1)
    held = 44100 if "--a2dp-force-audio-cd" in source and "opus" not in codecs else None
    bt = open(os.path.join(root, MPD)).read().split('name "BT"', 1)[1]
    return held, int(re.search(r'format "(\d+):', bt).group(1))


with lzma.open(os.path.join(DISCFW, "bluez/bluetoothd.xz")) as f:
    program = f.read()
script = open(os.path.join(DISCFW, "build-image.sh")).read()
assert program[:5] == b"\x7fELF\x01" and hashlib.sha256(program).hexdigest() == re.search(r"^BLUETOOTHD_SHA256=(\w+)", script, re.M).group(1)
assert b"/home/" not in program                                 # nothing of the machine that built it

with tempfile.TemporaryDirectory() as root:
    for f in (RADIO, MPD):
        os.makedirs(os.path.dirname(os.path.join(root, f)), exist_ok=True)
        shutil.copy(os.path.join(sys.argv[1], f), os.path.join(root, f))
    assert rates(root) == (None, 48000), rates(root)
    patch = open(os.path.join(DISCFW, "rootfs.patch")).read()
    ours = [p for p in re.split(r"(?m)^(?=diff -ru )", patch) if p.split("\n", 1)[0].endswith((RADIO, MPD))]
    subprocess.run(["patch", "-s", "-p1", "-d", root], input="".join(ours), text=True, check=True)
    assert rates(root) == (44100, 44100), rates(root)
print("bt_self_connect_test: ok")
