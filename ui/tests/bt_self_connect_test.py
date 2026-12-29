#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Headphones that connect by themselves: BlueZ leaves them alone while they set up the sound, and MPD and BlueALSA agree on the rate.

    bt_self_connect_test.py ROOT        (discfw 1.0.2's bluetoothd, S35radio and mpd-run, under their paths in the image)
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile

if len(sys.argv) != 2:
    sys.exit(__doc__)
sys.dont_write_bytecode = True
DISCFW = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../discfw")
sys.path.insert(0, DISCFW)
fix = __import__("fix-bt-connect")

RADIO, MPD = "etc/init.d/S35radio", "usr/libexec/discfw/mpd-run"


def rates(root):
    """(what BlueALSA is held to, what MPD sends) as the startup scripts say it"""
    radio = open(os.path.join(root, RADIO)).read()
    source = next(l for l in radio.splitlines() if "-p a2dp-source" in l)
    codecs = re.search(r'^\s*codecs="(.*)"', radio, re.M).group(1)
    held = 44100 if "--a2dp-force-audio-cd" in source and "opus" not in codecs else None
    bt = open(os.path.join(root, MPD)).read().split('name "BT"', 1)[1]
    return held, int(re.search(r'format "(\d+):', bt).group(1))


def target(image):
    """where endpoint_setconf_ind() goes when the endpoints aren't known (v0 = 1): on to a2dp_discover(), or back"""
    word = struct.unpack_from("<I", image, fix.AT)[0]
    always = word >> 16 == 0x1000                               # b; else beqz v0
    return fix.AT + 4 + ((word & 0xFFFF ^ 0x8000) - 0x8000) * 4 if always else fix.AT + 8


old = open(os.path.join(sys.argv[1], "usr/libexec/bluetooth/bluetoothd"), "rb").read()
new = fix.patched(old)
assert target(old) == 0x288E4 and target(new) == 0x28784        # the bug, so the test does see it
assert [k for k in range(len(old)) if old[k] != new[k]] == [fix.AT + 2]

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
