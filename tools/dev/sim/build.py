#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Makes the simulator in /tmp/sim: discfw's own service and player, built for this computer from the version our image is built on, and
songs, covers and settings to go with them. tools/disco setup runs it and keeps the result; started by hand: build.py DISCFW_VERSION."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
TOP = HERE.parents[2]
SIM = Path("/tmp/sim")                                       # pcm_discsim.c, mpd.conf and asound.conf name it too
PACKAGES = """build-essential pkg-config meson ninja-build rsync git patch libglib2.0-dev libasound2-dev libfmt-dev libflac-dev libmpg123-dev
    libvorbis-dev libopus-dev libsndfile1-dev libsamplerate0-dev libid3tag0-dev libavcodec-dev libavformat-dev libavutil-dev libavfilter-dev
    libexpat1-dev libbz2-dev zlib1g-dev libmpdclient-dev ffmpeg python3-pil""".split()
MPD = ("https://github.com/MusicPlayerDaemon/MPD", "v0.24.8")
# as discfw builds it for its tests (docker/hosttest.Dockerfile there)
MPD_WITH = """alsa iconv flac mpg123 vorbis opus sndfile ffmpeg id3tag libsamplerate expat zlib bzip2""".split()

ALBUMS = [   # artist, album, genre, year, seconds, pitch in Hz, cover: two colours and where the second one starts; titles
    ("Marina Vale", "Tidewater", "Ambient", 2024, (10, 14, 18, 22, 26), 220, ((18, 48, 84), (64, 192, 176), .72),
     ["First Light", "Paper Boats", "Low Tide", "Glass Harbour", "Night Ferry"]),
    ("The Subways of Ulm", "Concrete", "Electronic", 2021, (97, 104, 111, 118), 110, ((232, 68, 92), (48, 16, 80), .22),
     ["Neon Rain", "Turnstile", "Last Train Home", "Vending Machine"]),
    ("Äther & Söhne", "Ünicode", "Jazz", 2019, (40, 40, 40), 330, ((240, 192, 64), (192, 80, 32), .6), ["Ämne", 'Ça Va "Bien"', "雨の日"]),
]
CUE = """PERFORMER "Cue Band"
TITLE "Live"
FILE "live.flac" WAVE
  TRACK 01 AUDIO
    TITLE "Opening"
    INDEX 01 00:00:00
  TRACK 02 AUDIO
    TITLE "Middle"
    INDEX 01 00:20:00
  TRACK 03 AUDIO
    TITLE "Encore"
    INDEX 01 00:40:00
"""


def run(*cmd, **kw):
    subprocess.run([str(c) for c in cmd], check=True, **kw)


def source(url, tag, to):
    shutil.rmtree(to, ignore_errors=True)
    run("git", "-c", "advice.detachedHead=false", "clone", "-q", "--depth", "1", "-b", tag, url, to)
    return to


def tone(path, seconds, pitch, tags):
    path.parent.mkdir(parents=True, exist_ok=True)
    meta = [x for k, v in tags.items() for x in ("-metadata", f"{k}={v}")]
    run("ffmpeg", "-v", "error", "-y", "-f", "lavfi", "-i", f"sine=frequency={pitch}:sample_rate=44100:duration={seconds}", "-ac", "2",
        "-sample_fmt", "s16", *meta, path)


def cover(path, one, two, end):
    from PIL import Image
    im = Image.new("RGB", (600, 600))
    px = im.load()
    for y in range(600):
        for x in range(600):
            t = min(1, max(0, (y + x * -.25 + 150) / 750) / end)
            px[x, y] = tuple(round(a + (b - a) * t) for a, b in zip(one, two))
    im.save(path, quality=88)


def songs(to):
    for artist, album, genre, year, lengths, pitch, (one, two, end), titles in ALBUMS:
        d = to / artist / album
        for n, (title, seconds) in enumerate(zip(titles, lengths), 1):
            tone(d / f"{n:02} {title}.flac", seconds, pitch * (8 + n) / 8,
                 {"title": title, "artist": artist, "album": album, "track": n, "genre": genre, "date": year})
        cover(d / "cover.jpg", one, two, end)
    tone(to / "Cue Band/Live/live.flac", 60, 196, {})
    (to / "Cue Band/Live/live.cue").write_text(CUE)


def main():
    version = sys.argv[1]
    work = Path(os.environ.get("DISCO_WORK", "/var/tmp/disco")) / "sim-build"
    work.mkdir(parents=True, exist_ok=True)
    env = {**os.environ, "DEBIAN_FRONTEND": "noninteractive"}
    run("apt-get", "update", "-q", stdout=subprocess.DEVNULL)
    run("apt-get", "install", "-y", "-q", "--no-install-recommends", *PACKAGES, env=env, stdout=subprocess.DEVNULL)

    shutil.rmtree(SIM, ignore_errors=True)
    for d in ("bin", "alsa", "data", "mpd/playlists", "state/bl", "state/bat"):
        (SIM / d).mkdir(parents=True)

    discfw = source("https://github.com/olegantonyan/discfw", version, work / "discfw")
    run("sh", "scripts/host-build", "discsys", cwd=discfw, stdout=subprocess.DEVNULL)
    built = discfw / "output/host-discfw/src/discsys"
    for name in ("discsys", "discfw"):
        shutil.copy2(built / name, SIM / "bin" / name)
    files = discfw / "board/disc/rootfs-overlay/usr"
    shutil.copytree(files / "libexec/discfw", SIM / "lib")
    shutil.copytree(files / "share/discfw", SIM / "share")
    for ours in ("libexec/discfw", "share/discfw"):
        if (TOP / "discfw/overlay/usr" / ours).is_dir():
            shutil.copytree(TOP / "discfw/overlay/usr" / ours, SIM / {"l": "lib", "s": "share"}[ours[0]], dirs_exist_ok=True)
    (SIM / "release").write_text(f"discfw 2026-01-01T00:00:00Z 0000000 {version}\nversion {version}\n")

    mpd = source(*MPD, work / "mpd")
    for p in sorted((discfw / "patches/packages/mpd").glob("*.patch")):
        run("patch", "-s", "-p1", "-i", p, cwd=mpd)
    run("meson", "setup", "--buildtype=release", "--wrap-mode=nofallback", "--auto-features=disabled", *(f"-D{x}=enabled" for x in MPD_WITH),
        "-Ddsd=false", "build", cwd=mpd, stdout=subprocess.DEVNULL)
    run("ninja", "-C", "build", "mpd", cwd=mpd, stdout=subprocess.DEVNULL)
    run("strip", "-o", SIM / "bin/mpd", mpd / "build/mpd")
    (SIM / "bin/mpd.sh").write_text('#!/bin/sh\nexec env LD_PRELOAD=/tmp/sim/cond.so /tmp/sim/bin/mpd "$@"\n')

    cc = ("gcc", "-O2", "-shared", "-fPIC")
    run(*cc, "-o", SIM / "shim.so", HERE / "shim.c", "-ldl")
    run(*cc, "-o", SIM / "cond.so", HERE / "cond.c")
    run(*cc, "-DPIC", "-o", SIM / "alsa/libasound_module_pcm_discsim.so", HERE / "pcm_discsim.c", "-lasound", "-lm")
    for name in ("mpd.conf", "asound.conf", "diskos.conf"):
        shutil.copy2(HERE / name, SIM / name)
    for name, value in {"mounts": "/dev/mmcblk0p1 /tmp/sdcard exfat rw 0 0", "bl/bl_power": 0, "bl/brightness": 16, "bat/capacity": 87,
                        "bat/current_now": 0, "bat/temp": 250}.items():
        (SIM / "state" / name).write_text(f"{value}\n")
    songs(SIM / "music")


if __name__ == "__main__":
    main()
