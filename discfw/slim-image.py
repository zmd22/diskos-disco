#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Takes out of discfw's root filesystem what only discfw's own interface or AirPlay used: Disco replaces the one and doesn't offer the
other. A Disc must have room for the whole image to update over Wi-Fi, so every MB counts.

    slim-image.py ROOT       (called by build-image.sh, before Disco's own files go in)

Stops when a file to take out isn't there (a newer discfw: look again), or when a program left in needs a library that went."""
import glob
import os
import shutil
import subprocess
import sys

GONE = [
    "usr/bin/discui",                                       # discfw's interface; Disco goes in under the same name
    "usr/share/fonts",                                      # its fonts; Disco's are inside the program
    "usr/lib/libjpeg.so*", "usr/lib/libturbojpeg.so*", "usr/lib/libpng*.so*",   # its covers
    "usr/share/sounds",                                     # speaker-test's voice samples
    "usr/bin/shairport-sync", "usr/bin/plistutil", "usr/lib/libplist*.so*", "usr/lib/libsodium.so*", "usr/lib/libconfig*.so*",   # AirPlay
    "usr/bin/mpicalc", "usr/bin/gpg-error", "usr/lib/libgcrypt.so*", "usr/lib/libgpg-error.so*",
]
PACKAGES = {"dejavu", "font-droid-fallback", "jpeg-turbo", "libconfig", "libgcrypt", "libgpg-error", "libplist", "libpng", "libsodium", "lvgl", "shairport-sync"}


def needed(path):
    with open(path, "rb") as f:
        if f.read(4) != b"\x7fELF":
            return []
    out = subprocess.run(["readelf", "-d", path], capture_output=True, text=True, check=True).stdout
    return [line.split("[")[1].split("]")[0] for line in out.splitlines() if "(NEEDED)" in line]


def missing(root):
    names, wants = set(), []
    for folder, _, files in os.walk(root):
        for name in files:
            path = os.path.join(folder, name)
            names.add(name)
            if os.path.isfile(path) and not os.path.islink(path):
                wants += [(lib, os.path.relpath(path, root)) for lib in needed(path)]
    return {(lib, path) for lib, path in wants if lib not in names}


def main():
    root = sys.argv[1]
    before = missing(root)
    for pattern in GONE:
        found = glob.glob(os.path.join(root, pattern))
        if not found:
            sys.exit(f"slim-image: {pattern} isn't in this discfw")
        for path in found:
            shutil.rmtree(path) if os.path.isdir(path) and not os.path.islink(path) else os.remove(path)
    broken = missing(root) - before
    if broken:
        sys.exit("slim-image: still needed: " + ", ".join(f"{lib} by {path}" for lib, path in sorted(broken)))
    table = os.path.join(root, "usr/share/discfw/packages.tsv")      # the list of what is in the image
    with open(table) as f:
        lines = f.readlines()
    with open(table, "w") as f:
        f.writelines(line for line in lines if line.split(" ")[0] not in PACKAGES)


if __name__ == "__main__":
    main()
