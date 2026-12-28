#!/usr/bin/env python3
"""Real LVGL pointers: leaving, hiding and stopping a download, four themes."""
import os
from pathlib import Path
import subprocess

ui = Path(__file__).resolve().parents[2]
subprocess.run(["make", "-C", str(ui), "CROSS=", "DISCFW=1", "-j4", "host-render"], check=True)
for preset, variants in ((10, (0, 1)), (11, (0, 1, 2)), (12, (0, 1)), (13, (0,))):
    for variant in variants:
        (ui / "tests/host_build/diskos.conf").unlink(missing_ok=True)
        subprocess.run([str(ui / "tests/host_build/host-render"), str(preset), str(variant),
                        "shelf-smb-download", "0", "/dev/null"], check=True,
                       env={**os.environ, "REVIEW_SHELF_BACKGROUND": "1"})
print("PASS: a Shelf download goes on while the app is left, in all eight theme palettes")
