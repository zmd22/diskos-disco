#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""How much the themes draw: every step of a scrolled list changes the picture, the same step always gives the same picture,
Null's menu repaints no more than it has to, and no timer stays behind. What the themes look like isn't compared here:
that is shown to the maintainer with every visible change (tools/disco shots). Build the host renderer first."""
from pathlib import Path
import os, subprocess, tempfile
from artdec_test import png

app = Path(__file__).resolve().parents[1]
THEMES = [6, 8, 9, 10, 11, 12, 13, 15, 16, 17, 18, 19]
NULL = 11
STEPS = 21                       # of a list, in each of its three motions
MENU_STYLES, MENU_COLOURS = 265, 84      # Null's menu, once through: as of 2026-12-28 (287 colours before it was made lighter)


def run(theme, palette, art, **more):
    (app / "tests/host_build/diskos.conf").unlink(missing_ok=True)
    env = {**os.environ, "ZNP_PATH": str(art), "CFG_INT": "disco_hints=2", "NULL_PALETTE": str(palette), **more}
    r = subprocess.run([str(app / "tests/host_build/host-render"), str(theme), "0", "preview-home", "0", str(art.with_suffix(".ppm"))],
                       env=env, capture_output=True, text=True, timeout=45)
    assert r.returncode == 0, r.stdout + r.stderr
    return [x.split() for x in r.stdout.splitlines()]


def number(lines, name):
    return next(int(x[1]) for x in lines if x and x[0] == name)


with tempfile.TemporaryDirectory(prefix="theme-efficiency-") as tmp:
    art = Path(tmp) / "track.png"
    art.write_bytes(png(64, 64, (209, 57, 12)))
    for theme in THEMES:
        for palette in range(3 if theme == NULL else 1):
            lines = run(theme, palette, art, REVIEW_THEME_SCROLL="1")
            for motion in "012":
                frames = [x[3] for x in lines if x[:2] == ["THEME_FRAME", motion]]
                assert len(frames) == STEPS, (theme, motion, len(frames))
                still = [i for i, (a, b) in enumerate(zip(frames, frames[1:])) if a == b]
                assert not still, (theme, motion, "nothing moved at step", still)
            again = run(theme, palette, art, REVIEW_THEME_SCROLL="1")
            assert [x for x in lines if x[0].endswith("_FRAME")] == [x for x in again if x[0].endswith("_FRAME")], (theme, "the same step looks different")
            if theme == NULL:
                styles, colours = number(lines, "NULL_MENU_STYLES"), number(lines, "NULL_MENU_COLORS")
                assert styles <= MENU_STYLES and colours <= MENU_COLOURS, (palette, styles, colours)
            print(f"PASS theme {theme}, palette {palette}: {3 * STEPS} steps")
    print(*[" ".join(x) for x in run(THEMES[-1], 0, art, REVIEW_THEME_STABILITY="1") if x[0].startswith("PASS")], sep="\n")
print("PASS")
