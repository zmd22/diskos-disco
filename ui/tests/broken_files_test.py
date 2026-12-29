#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Everything in Disco that reads files or answers from outside gets good ones that were damaged: it may refuse them, but not
crash, reach past its memory or hang. The readers are in tests/broken/, the good files are made by tests/broken/seeds.py.

    broken_files_test.py [ROUNDS [FIRST_SEED]]        more rounds than here before a release; a failure names file and seed
"""
import json
import os
import re
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

app = Path(__file__).resolve().parents[1]
sys.dont_write_bytecode = True
sys.path.insert(0, str(app / "tests/broken"))
import seeds                                                     # noqa: E402

ROUNDS, FIRST = (int(x) for x in (sys.argv[1:] + ["4000", "1"][len(sys.argv) - 1:])[:2])
SLOW = {"covers": 20, "playlists": 20, "songs": 4}               # these get fewer: the readers that draw or use a database
MORE = {                                                         # what a reader needs besides its own file
    "playlists": ["-DDB_PATH=\"song.db\"", "sqlite3.o", "-ldl"],
    "songs": ["-DSQLITE_THREADSAFE=1", "sqlite3.o", "-ldl"],
    "tagfix": ["lyrics.c"],
    "theme": ["theme_store.c", "theme_validate.c"],
    "sendspin": ["-DSS_STANDALONE", "sendspin_crypto.c", "sendspin_flac.c", "vendor/monocypher/monocypher.c",
                 "vendor/monocypher/monocypher-ed25519.c", "-fno-sanitize=signed-integer-overflow"],   # dr_flac: broken sound wraps
    "covers": ["-fno-sanitize=nonnull-attribute,pointer-overflow"],   # stb_image, empty PNG data: memcpy(NULL, x, 0), NULL + 0
}
FLAGS = ("-w -g -O1 -std=gnu11 -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -ffunction-sections -fdata-sections "
         "-fsanitize=address,undefined -fno-sanitize-recover=all -I. -Ilvgl").split()


def palettes():
    """a theme file with every colour, from the palette the theme tests use"""
    roles = re.findall(r"^\s*THEME_CLR_(\w+)\s*,", (app / "theme_roles.h").read_text(), re.M)
    keys = dict(re.findall(r'\[THEME_CLR_(\w+)\]\s*=\s*"([a-z_0-9]+)"', (app / "theme_validate.c").read_text()))
    assert set(roles) >= set(keys) and len(keys) > 10
    p = json.loads((app / "tests/custom_palette.json").read_text())
    return {"theme.json": json.dumps({
        "schema": 1, "revision": 1, "id": "custom", "name": "Zwölf", "accent_policy": "allow_album",
        "traits": {"background": "solid", "now_playing": "standard", "quick_settings": "fill"},
        **{v: {k: p[v][r] for r, k in keys.items() if r in p[v]} for v in ("dark", "light")}})}


def build(name, to):
    more = [str(to / x) if x == "sqlite3.o" else x for x in MORE.get(name, [])]
    cmd = ["gcc", *FLAGS, f"tests/broken/{name}.c", *more, "-Wl,--gc-sections", "-lpthread", "-lm", "-o", str(to / name)]
    subprocess.run(cmd, cwd=app, check=True)


def run(name, seed, to):
    env = dict(os.environ, SS_KEYS=str(to / "keys"), TMPDIR=str(to), ASAN_OPTIONS="detect_leaks=0:allocator_may_return_null=1")
    r = subprocess.run([to / name, str(max(ROUNDS // SLOW.get(name, 1), 1)), str(FIRST), seed], env=dict(env, ONE="1"), stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    if not r.returncode:
        return None
    said = r.stderr.decode(errors="replace").splitlines()
    at = [l for l in said if re.search(r" seed \d+$", l)][-1:]
    why = [l for l in said if re.search(r"ERROR: |runtime error|STUCK|^\s+#[0-4] ", l)][:6]
    return f"{name}: {Path(seed).name}, {at and at[0].split()[-1]}, exit {r.returncode}\n  " + "\n  ".join(why)


MEM = "/dev/shm" if os.access("/dev/shm", os.W_OK) else None      # every round writes a file
with tempfile.TemporaryDirectory(prefix="broken-", dir=MEM) as t, ThreadPoolExecutor(os.cpu_count()) as pool:
    to = Path(t)
    names = sorted(p.stem for p in (app / "tests/broken").glob("*.c"))
    seeds.seeds(to / "seeds", palettes())
    assert names == sorted(p.name for p in (to / "seeds").iterdir()), "a reader without files, or the other way round"
    subprocess.run(["gcc", "-w", "-O1", "-DSQLITE_THREADSAFE=1", "-c", "sqlite3.c", "-o", to / "sqlite3.o"], cwd=app, check=True)
    list(pool.map(lambda n: build(n, to), names))
    files = [(n, str(f)) for n in names for f in sorted((to / "seeds" / n).iterdir())]
    bad = [b for b in pool.map(lambda x: run(*x, to), files) if b]
if bad:
    sys.exit("\n".join(bad))
print(f"broken_files_test: ok ({len(names)} readers, {len(files)} files, damaged up to {ROUNDS} times each)")
