#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Every theme in ui/themes can be taken out: Disco still builds, doesn't offer it, and starts in another theme if it was chosen.
Nothing outside its folder names it."""
from pathlib import Path
import os, re, subprocess, sys
ui = Path(__file__).resolve().parents[1]
bad = []
themes = {f.parent.name: f.read_text() for f in sorted((ui / "themes").glob("*/theme.c"))}
assert themes
ids = {n: int(re.search(r"\.id = (\d+)", t).group(1)) for n, t in themes.items()}
if len(set(ids.values())) != len(ids): bad.append(f"two themes with one number: {ids}")
# its functions (from its header), its faces, its settings; the bare word can mean something else ("Ring" is also a screensaver).
# The screens of these are shared code, for the themes built on them too, and so are the names their choices are saved under.
SHARED = {"disco", "squash", "dunkel"}
def words(n):
    own = [rf"\bth_{n}\b", rf"\bTHEME_PRESET_{n.upper()}\b", rf"\btheme_(own_)?{n}\b", rf"themes/{n}/"]
    own += [rf"\b{f.stem}\b" for f in (ui / f"themes/{n}").glob("font_*.c")]
    own += [rf"\b{w}\b" for w in re.findall(rf"\b{n}_\w+", "".join(h.read_text() for h in (ui / f"themes/{n}").glob("*.h")))]
    return re.compile("|".join(own if n in SHARED else own + [rf"\"{n}_"]))
names = {n: words(n) for n in themes}
sources = [f for g in ("*.c", "*.h", "discshelf/*.c", "discshelf/*.h", "songsphere/*.h", "themes/*/*.c", "themes/*/*.h") for f in ui.glob(g) if not f.name.startswith(("font_", "sqlite3"))]
for f in sources:
    if f.name == "system.c": continue                    # its reset list also clears what a removed theme left behind
    code = re.sub(r"/\*.*?\*/|//[^\n]*", "", f.read_text(errors="replace"), flags=re.S)
    for n in themes:
        if f.parent.name != n and (m := names[n].search(code)): bad.append(f"{f.relative_to(ui)} names {n}: {m.group(0)}")
def render(left_out):
    r = subprocess.run(["make", "-C", str(ui), "CROSS=", f"WITHOUT={left_out}", f"-j{os.cpu_count()}", "host-render"], capture_output=True, text=True)
    if r.returncode: bad.append(f"without {left_out or 'none'} it doesn't build:\n" + (r.stdout + r.stderr)[-1500:])
    return not r.returncode
for n in themes:
    if not render(n): continue
    r = subprocess.run([str(ui / "tests/host_build/host-render"), str(ids[n]), "0", "theme-retirement", "0", "/tmp/out.ppm"], capture_output=True, text=True, timeout=60, cwd=ui)   # it checks: another runs instead
    if r.returncode: bad.append(f"chosen but left out, {n}: ends with {r.returncode}: {r.stderr[-300:]}")
    symbols = subprocess.run(["nm", str(ui / "tests/host_build/host-render")], capture_output=True, text=True).stdout
    if left := re.findall("|".join([rf"\btheme_{n}\b", rf"\b{n}_own\b"] + [rf"\b{f.stem}\b" for f in (ui / f"themes/{n}").glob("font_*.c")]), symbols): bad.append(f"{n} left out, but still in the program: {left[:5]}")
print("\n".join(bad) or f"theme_folders: {len(themes)} left out one at a time, Disco builds and starts without each")
sys.exit(bool(bad))
