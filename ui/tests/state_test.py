#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The shared state (state.c, docs/STATE.md): watchers are told once per change, a late one at once, a deleted one never."""
from pathlib import Path
import subprocess
import tempfile

ui = Path(__file__).resolve().parents[1]
lvgl = sorted((ui / "lvgl/src").rglob("*.o"))
assert lvgl, "build the interface for this computer first (make CROSS=)"
with tempfile.TemporaryDirectory() as d:
    subprocess.run(["gcc", "-g", "-std=gnu11", "-Wall", "-Werror", "-fsanitize=address", "-DLV_CONF_INCLUDE_SIMPLE", f"-I{ui}",
                    str(ui / "tests/state_test.c"), str(ui / "state.c"), *map(str, lvgl), "-Wl,--gc-sections", "-lm", "-lpthread", "-o", f"{d}/t"], check=True)
    subprocess.run([f"{d}/t"], check=True, timeout=30)
