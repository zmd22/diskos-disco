#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""The equalizer's presets (eqstore.c): taking over the old ones, both modes, saving, a damaged file.
With DISCFW_SRC=<discfw's src folder> the text and the curve are also checked against discfw's own equalizer."""
import os, pathlib, subprocess, tempfile
ui = pathlib.Path(__file__).resolve().parent.parent
with tempfile.TemporaryDirectory() as t:
    exe, store = t + '/test', pathlib.Path(t, 'eq.txt')
    cmd = ['cc', '-std=gnu11', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined', f'-DEQ_FILE="{store}"',
           str(ui / 'tests/eqstore_test.c'), str(ui / 'eqstore.c')]
    src = os.environ.get('DISCFW_SRC')
    if src:
        cmd += ['-DWITH_DISCFW', '-ffunction-sections', '-Wl,--gc-sections', '-I' + src + '/common/include', src + '/common/eq.c']
    subprocess.run(cmd + ['-o', exe, '-lpthread', '-lm'], check=True)
    subprocess.run([exe, 'busy'], check=True)
    assert not store.exists()
    subprocess.run([exe, 'move'], check=True)
    subprocess.run([exe, 'again'], check=True)
    store.write_text(store.read_text()[:60])               # cut off: the old presets come back, the file is kept
    out = subprocess.run([exe, 'again'], capture_output=True, text=True).stdout
    assert 'ok   loaded again' in out and pathlib.Path(str(store) + '.bad').exists(), out
print('OK' + ('' if src else ' (without discfw\'s equalizer: set DISCFW_SRC)'))
