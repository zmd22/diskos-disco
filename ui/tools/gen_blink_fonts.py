#!/usr/bin/env python3
"""Blink's faces: Baloo 2 (OFL-1.1) SemiBold, Bold and ExtraBold, Latin with the accented letters.

Usage: gen_blink_fonts.py --converter path/to/lv_font_conv.js
The two giant faces (standby clock, volume) carry digits only. Baloo's own line is 1.6 times its size, too tall for rows
made for other faces, so every face gets a line of 1.24 times its size, which still holds accents and descenders."""
from pathlib import Path
import argparse
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "fonts/blink"
LATIN = "0x20-0x7E,0xA0-0xFF,0x2013,0x2014,0x2018-0x201D,0x2022,0x2026"
EXTENDED = "0x100-0x17F,0x218-0x21B"
DIGITS = "0x25,0x2D,0x30-0x3A"
FACES = [(15, 700), (16, 600), (17, 600), (19, 600), (21, 600), (23, 700), (28, 700), (33, 700), (40, 700), (84, 700), (92, 800)]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--converter", required=True)
    a = p.parse_args()
    for size, weight in FACES:
        name = f"font_blink_{size}"
        out = ROOT / f"{name}.c"
        cmd = ["node", a.converter, "--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
               "--force-fast-kern-format", "--lv-font-name", name, "-o", str(out),
               "--font", str(SRC / f"baloo-2-latin-{weight}-normal.woff"), "--range", DIGITS if size > 80 else LATIN]
        if size <= 80:
            cmd += ["--font", str(SRC / f"baloo-2-latin-ext-{weight}-normal.woff"), "--range", EXTENDED]
        subprocess.run(cmd, check=True)
        text = out.read_text().replace(str(SRC), "fonts/blink").replace(str(out), out.name)
        text = re.sub(r"\.line_height = \d+", f".line_height = {round(size * 1.24)}", text)
        text = re.sub(r"\.base_line = \d+", f".base_line = {round(size * 0.27)}", text)
        out.write_text(text.rstrip() + "\n")


if __name__ == "__main__":
    main()
