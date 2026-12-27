#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Titles from ID3v2 tags, "unsynchronised" ones included (a zero after every FF: they used to come out as rubbish), and tags
that only claim to be. Runs the real scanner.c on a tmpfs that stands in for the card, like scan_prune_test.py."""
import os, shutil, sqlite3, struct, subprocess, sys, tempfile

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) == 1:
    sys.exit(subprocess.call(["unshare", "-rm", sys.executable, os.path.abspath(__file__), "inside"]))

T = tempfile.mkdtemp(prefix="id3_tags_")
CARD, DB, BIN = T + "/card", T + "/song.db", T + "/scan"
os.mkdir(CARD)
subprocess.check_call(["gcc", "-O1", "-g", "-w", "-fsanitize=address,undefined", "-I" + UI, "-DDISCFW=1", "-DSCANNER_TEST", "-DSQLITE_THREADSAFE=1",
    f'-DDB_PATH="{DB}"', f'-DSCAN_ROOT="{CARD}"', "-Wl,--wrap=lstat", UI + "/scanner.c", UI + "/sqlite3.c",
    UI + "/tests/scan_prune_test.c", "-o", BIN, "-lpthread", "-lm", "-ldl"])
subprocess.check_call(["mount", "-t", "tmpfs", "card", CARD])

AUDIO = b"\xff\xfb\x90\0" + bytes(413)
WHOLE, V4_UNSYNC, V4_LENGTH = 0x80, 2, 1                   # the tag's unsync flag; a v2.4 frame's own flags
def safe(n): return bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127])
def u16(s): return b"\1" + s.encode("utf-16")
def unsync(b):
    out = bytearray()
    for i, c in enumerate(b):
        out.append(c)
        if c == 0xFF and (i + 1 == len(b) or b[i + 1] >= 0xE0 or b[i + 1] == 0): out.append(0)
    return bytes(out)
def frame(v, name, body, flags=0):
    return name.encode() + (safe(len(body)) if v == 4 else struct.pack(">I", len(body))) + bytes([0, flags]) + body
def put(name, v, frames, flags=0):
    with open(f"{CARD}/{name}.mp3", "wb") as f: f.write(b"ID3" + bytes([v, 0, flags]) + safe(len(frames)) + frames + AUDIO)

TEXT = {"TIT2": "Tïtel Ж", "TPE1": "Künstler", "TALB": "Album Ä"}
def tags(v): return b"".join(frame(v, k, u16(s)) for k, s in TEXT.items())
FULL = tuple(TEXT.values())
want = {}
put("v3", 3, tags(3)); want["v3"] = FULL
put("v4", 4, tags(4)); want["v4"] = FULL
put("v3 unsync", 3, unsync(tags(3)), WHOLE); want["v3 unsync"] = FULL
put("v4 unsync", 4, b"".join(frame(4, k, unsync(u16(s)), V4_UNSYNC) for k, s in TEXT.items()), WHOLE); want["v4 unsync"] = FULL
cover = b"\0image/jpeg\0\3\0" + b"\xff\xd8\xff\xe0" + os.urandom(30000)
put("v3 unsync, cover first", 3, unsync(frame(3, "APIC", cover) + tags(3)), WHOLE); want["v3 unsync, cover first"] = FULL
put("v4, cover first", 4, frame(4, "APIC", cover) + tags(4)); want["v4, cover first"] = FULL
one = u16("Flagge ohne Änderung")
for v in (3, 4):                                           # the flag is set, but nothing was changed
    put(f"v{v}, flag only", v, frame(v, "TIT2", one), WHOLE); want[f"v{v}, flag only"] = ("Flagge ohne Änderung",)
put("v4 with length", 4, frame(4, "TIT2", safe(len(one)) + unsync(one), V4_UNSYNC | V4_LENGTH)); want["v4 with length"] = ("Flagge ohne Änderung",)
put("ends in FF", 4, frame(4, "TIT2", b"\0Name\xff"), WHOLE); want["ends in FF"] = ("Nameÿ",)
put("compressed", 4, frame(4, "TIT2", b"\1xxxxxxx", 8)); want["compressed"] = None                 # can't be read: the file's name
put("too short", 4, frame(4, "TIT2", b"\1\2", V4_LENGTH)); want["too short"] = None

r = subprocess.run([BIN], capture_output=True, text=True, timeout=120, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
fails = 0 if r.returncode == 0 and "ERROR" not in r.stderr and "runtime error" not in r.stderr else 1
if fails: print("FAIL the scanner itself\n" + r.stderr[-2000:])
got = {n[:-4]: v for n, *v in sqlite3.connect(DB).execute("SELECT NAME, TITLE, ARTIST, ALBUM FROM SONG")}
for name, w in want.items():
    g = got.get(name)
    ok = g is not None and (g[0] in (name, name + ".mp3", "") if w is None else tuple(g[:len(w)]) == w)
    fails += not ok
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f": {g}"))
subprocess.call(["umount", CARD])
shutil.rmtree(T)
print("id3_tags: " + (f"{fails} failed" if fails else "all passed"))
sys.exit(bool(fails))
