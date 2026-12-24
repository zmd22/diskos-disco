#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Builds and runs folder_order_test.c."""
from pathlib import Path
import subprocess, tempfile

app = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix="disco-folder-") as td:
    exe = Path(td) / "t"
    subprocess.run(["cc", "-O1", "-g", "-fsanitize=address", "-D_GNU_SOURCE", "-DLV_CONF_INCLUDE_SIMPLE", "-ffunction-sections", "-fdata-sections", "-I" + str(app),
                    "-Wl,--gc-sections", "-pthread", str(app / "tests/folder_order_test.c"), str(app / "sqlite3.c"), "-lm", "-o", str(exe)], check=True)
    subprocess.run([str(exe), str(Path(td) / "song.db")], check=True, timeout=120)
