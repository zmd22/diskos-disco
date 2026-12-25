#!/usr/bin/env python3
"""The Disco theme's faces: Outfit (OFL-1.1) Medium and SemiBold, Latin with the accented letters.

Usage: gen_disco_fonts.py --converter path/to/lv_font_conv.js     (needs fontTools)
The small sizes and the scrubbing time use Outfit's own figures of equal width, so a running time doesn't shake.
The standby clock's face carries digits only, the 52 px one (Music's clock, big numbers) plain letters."""
from pathlib import Path
import argparse
import subprocess
import tempfile

from fontTools.ttLib import TTFont

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / "fonts/disco"
LATIN = "0x20-0x7E,0xA0-0xFF,0x2013,0x2014,0x2018-0x201D,0x2022,0x2026"
EXTENDED = "0x100-0x17F,0x218-0x21B"
PLAIN = "0x20-0x7E,0xB0"
DIGITS = "0x2D,0x30-0x3A"
# size, weight, figures of equal width
FACES = [(13, 500, 1), (15, 500, 1), (17, 500, 1), (19, 500, 0), (21, 500, 0), (23, 500, 0), (25, 600, 0),
         (30, 600, 0), (35, 600, 1), (40, 600, 0), (52, 600, 0), (76, 600, 0)]


def source(folder, subset, weight, tabular):
    font = TTFont(SRC / f"outfit-{subset}-{weight}-normal.woff")
    font.flavor = None
    if tabular and subset == "latin":
        gsub = font["GSUB"].table
        swap = {}
        for record in gsub.FeatureList.FeatureRecord:
            if record.FeatureTag == "tnum":
                for index in record.Feature.LookupListIndex:
                    for sub in gsub.LookupList.Lookup[index].SubTable:
                        swap.update(getattr(sub, "ExtSubTable", sub).mapping)
        for table in font["cmap"].tables:
            for code in range(0x30, 0x3A):
                if code in table.cmap:
                    table.cmap[code] = swap.get(table.cmap[code], table.cmap[code])
    out = Path(folder) / f"{subset}-{weight}-{tabular}.ttf"
    font.save(out)
    return out


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--converter", required=True)
    a = p.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        for size, weight, tabular in FACES:
            name = f"font_disco_{size}"
            out = ROOT / f"{name}.c"
            cmd = ["node", a.converter, "--size", str(size), "--bpp", "4", "--format", "lvgl", "--no-compress",
                   "--force-fast-kern-format", "--lv-font-name", name, "-o", str(out),
                   "--font", str(source(folder, "latin", weight, tabular)), "--range", DIGITS if size > 60 else PLAIN if size > 45 else LATIN]
            if size <= 45:
                cmd += ["--font", str(source(folder, "latin-ext", weight, tabular)), "--range", EXTENDED]
            subprocess.run(cmd, check=True)
            text = out.read_text().replace(folder, "fonts/disco").replace(str(out), out.name)
            out.write_text(text.rstrip() + "\n")


if __name__ == "__main__":
    main()
