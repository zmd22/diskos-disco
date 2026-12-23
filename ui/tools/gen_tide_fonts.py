#!/usr/bin/env python3
"""Tide's faces: Gabarito (OFL-1.1) Medium, SemiBold and ExtraBold, Latin with the accented letters.

Usage: gen_tide_fonts.py --converter path/to/lv_font_conv.js
The two giant faces (standby clock, volume) carry digits only."""
from pathlib import Path
import argparse
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "fonts/tide"
LATIN = "0x20-0x7E,0xA0-0xFF,0x2013,0x2014,0x2018-0x201D,0x2022,0x2026"
EXTENDED = "0x100-0x17F,0x218-0x21B"
DIGITS = "0x25,0x2D,0x30-0x3A"
FACES = [(14, 500), (16, 500), (18, 500), (20, 500), (22, 600), (27, 600), (30, 800), (40, 800), (52, 800), (112, 800), (170, 800)]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--converter", required=True)
    a = p.parse_args()
    for size, weight in FACES:
        name = f"font_tide_{size}"
        out = ROOT / f"{name}.c"
        cmd = ["node", a.converter, "--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
               "--force-fast-kern-format", "--lv-font-name", name, "-o", str(out),
               "--font", str(SRC / f"gabarito-latin-{weight}-normal.woff"), "--range", DIGITS if size > 100 else LATIN]
        if size <= 100:
            cmd += ["--font", str(SRC / f"gabarito-latin-ext-{weight}-normal.woff"), "--range", EXTENDED]
        subprocess.run(cmd, check=True)
        text = out.read_text().replace(str(SRC), "fonts/tide").replace(str(out), out.name)
        out.write_text(text.rstrip() + "\n")


if __name__ == "__main__":
    main()
