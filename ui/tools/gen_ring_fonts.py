#!/usr/bin/env python3
"""Ring's faces: Jost (OFL-1.1) Medium and SemiBold, Latin with the accented letters, and Cyrillic.

Usage: gen_ring_fonts.py --converter path/to/lv_font_conv.js
The giant faces (standby clock, volume) carry digits only. Every face gets a line of 1.24 times its size."""
from pathlib import Path
import argparse
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "fonts/ring"
LATIN = "0x20-0x7E,0xA0-0xFF,0x2013,0x2014,0x2018-0x201D,0x2022,0x2026"
EXTENDED = "0x100-0x17F,0x218-0x21B"
CYRILLIC = "0x401-0x45F"
DIGITS = "0x25,0x2D,0x30-0x3A"
FACES = [(15, 500), (17, 500), (19, 500), (21, 500), (23, 600), (27, 600), (31, 600), (36, 600), (104, 500), (152, 600)]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--converter", required=True)
    a = p.parse_args()
    for size, weight in FACES:
        name = f"font_ring_{size}"
        out = ROOT / f"{name}.c"
        cmd = ["node", a.converter, "--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
               "--force-fast-kern-format", "--lv-font-name", name, "-o", str(out),
               "--font", str(SRC / f"jost-latin-{weight}-normal.woff"), "--range", DIGITS if size > 80 else LATIN]
        if size <= 80:
            cmd += ["--font", str(SRC / f"jost-latin-ext-{weight}-normal.woff"), "--range", EXTENDED,
                    "--font", str(SRC / f"jost-cyrillic-{weight}-normal.woff"), "--range", CYRILLIC]
        subprocess.run(cmd, check=True)
        text = out.read_text().replace(str(SRC), "fonts/ring").replace(str(out), out.name)
        text = re.sub(r"\.line_height = \d+", f".line_height = {round(size * 1.24)}", text)
        text = re.sub(r"\.base_line = \d+", f".base_line = {round(size * 0.27)}", text)
        out.write_text(text.rstrip() + "\n")


if __name__ == "__main__":
    main()
