#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The year tag: read from every kind of file, kept in SONG_PRODUCTION_YEAR, and filled in by the next quiet scan of a library made before
Disco read it.

Real scanner.c on a tmpfs as the card, in a private mount namespace (`unshare -rm`)."""
import os, sqlite3, struct, subprocess, sys, tempfile

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) == 1:
    sys.exit(subprocess.call(["unshare", "-rm", sys.executable, os.path.abspath(__file__), "inside"]))

T = tempfile.mkdtemp(prefix="scan_year_")
CARD, DB, BIN = T + "/card", T + "/song.db", T + "/scan"
os.mkdir(CARD)
subprocess.check_call(["gcc", "-O1", "-w", "-fsanitize=address", "-I" + UI, "-DSCANNER_TEST", "-DSQLITE_THREADSAFE=1",
    f'-DDB_PATH="{DB}"', f'-DSCAN_ROOT="{CARD}"', "-Wl,--wrap=lstat", UI + "/scanner.c", UI + "/sqlite3.c",
    UI + "/tests/scan_prune_test.c", "-o", BIN, "-lpthread", "-lm", "-ldl"])
subprocess.check_call(["mount", "-t", "tmpfs", "card", CARD])

le, be = lambda n: struct.pack("<I", n), lambda n: struct.pack(">I", n)
def id3(ver, *frames):
    t = b"".join(k.encode() + ((len(v) + 1).to_bytes(3, "big") if ver == 2 else be(len(v) + 1) + b"\0\0") + b"\0" + v.encode() for k, v in frames)
    n = len(t)
    return b"ID3" + bytes([ver, 0, 0, n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127]) + t
AUDIO = b"\xff\xfb\x90\0" + bytes(413)
def comment(*kv): return le(4) + b"test" + le(len(kv)) + b"".join(le(len(x)) + x.encode() for x in kv)
def flac(*kv):
    c = comment(*kv)
    return b"fLaC" + b"\0\0\0\x22" + bytes(34) + b"\x84" + len(c).to_bytes(3, "big") + c
def ogg(*kv):
    def page(n, body):
        assert len(body) < 255
        return b"OggS\0" + bytes(9) + le(7) + le(n) + le(0) + bytes([1, len(body)]) + body
    return page(0, b"OpusHead" + bytes(11)) + page(1, b"OpusTags" + comment(*kv))
def atom(k, b): return be(len(b) + 8) + k + b
def m4a(day):
    return atom(b"ftyp", b"M4A ") + atom(b"moov", atom(b"udta", atom(b"meta", bytes(4) + atom(b"ilst", atom(b"\xa9day", atom(b"data", be(1) + be(0) + day))))))
def ape(year):
    item = le(len(year)) + le(0) + b"Year\0" + year
    return bytes(64) + item + b"APETAGEX" + le(2000) + le(len(item) + 32) + le(1) + le(0) + bytes(8)
def wma(year):
    n, v = ("WM/Year\0").encode("utf-16-le"), (year + "\0").encode("utf-16-le")
    d = struct.pack("<HH", 1, len(n)) + n + struct.pack("<HH", 0, len(v)) + v
    o = bytes.fromhex("40a4d0d207e3d21197f000a0c95ea850") + struct.pack("<Q", len(d) + 24) + d
    return bytes.fromhex("3026b2758e66cf11a6d900aa0062ce6c") + struct.pack("<Q", len(o) + 30) + le(1) + b"\1\2" + o
WAV = b"RIFF\xa4\x9c\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x40\x1f\0\0\1\0\x08\0data\x80\x9c\0\0" + bytes(40064)   # 5 s
FILES = {
    "v24.mp3": (id3(4, ("TDRC", "1997-05-21")) + AUDIO, "1997"),
    "v23.mp3": (id3(3, ("TYER", "1984")) + AUDIO, "1984"),
    "v22.mp3": (id3(2, ("TYE", "1975")) + AUDIO, "1975"),
    "v1.mp3": (AUDIO + b"TAG" + bytes(90) + b"1969" + bytes(31), "1969"),
    "v2 before v1.mp3": (id3(3, ("TYER", "2001")) + AUDIO + b"TAG" + bytes(90) + b"1969" + bytes(31), "2001"),
    "date.flac": (flac("ARTIST=x", "date=2011-11-11"), "2011"),
    "year.flac": (flac("YEAR=1988"), "1988"),
    "german.flac": (flac("DATE=21.05.1993"), "1993"),
    "compact.flac": (flac("DATE=19930521"), "1993"),
    "nonsense.flac": (flac("DATE=0000", "TITLE=x"), ""),
    "short.flac": (flac("DATE=84"), ""),
    "none.flac": (flac("TITLE=1999"), ""),
    "a.opus": (ogg("DATE=2020"), "2020"),
    "a.m4a": (m4a(b"2003-01-01T08:00:00Z"), "2003"),
    "a.ape": (ape(b"1991"), "1991"),
    "a.wma": (wma("1995"), "1995"),
    "sheet.wav": (WAV, "1973"),
}
for n, (data, _) in FILES.items():
    with open(f"{CARD}/{n}", "wb") as f: f.write(data)
with open(f"{CARD}/sheet.cue", "w") as f:
    f.write('REM DATE 1973\nTITLE "L"\nFILE "sheet.wav" WAVE\n  TRACK 01 AUDIO\n    INDEX 01 00:01:00\n  TRACK 02 AUDIO\n    INDEX 01 00:02:00\n')

def scan(*a):
    r = subprocess.run([BIN, *a], capture_output=True, text=True, timeout=300)
    assert r.returncode == 0, r.stderr
    assert r.stdout.split()[0] == "1", r.stdout
def sql(q, *a):
    d = sqlite3.connect(DB)
    try:
        r = d.execute(q, a).fetchall(); d.commit(); return r
    finally: d.close()
def years():
    out = {}
    for p, y in sql("SELECT PATH,IFNULL(SONG_PRODUCTION_YEAR,'') FROM SONG"): out.setdefault(os.path.basename(p), set()).add(y)
    return out
want = {n: {y} for n, (_, y) in FILES.items()}
fails = 0
def check(name):
    global fails
    got = years()
    bad = {n: (got.get(n), want[n]) for n in want if got.get(n) != want[n]}
    fails += bool(bad)
    print("FAIL  " + name + f"  (got, want) {bad}" if bad else "ok    " + name)

scan(); check("a new library")
assert len(sql("SELECT 1 FROM SONG WHERE PATH LIKE '%sheet.wav'")) == 2

def fnv(b):
    h = 1469598103934665603
    for c in b: h = (h ^ c) * 1099511628211 % 2**64
    return h - 2**64 if h >= 2**63 else h
def before_years():
    """the library as an older Disco left it: no years, and stamps made of size and date alone"""
    sql("UPDATE SONG SET SONG_PRODUCTION_YEAR=''")
    for n in [*FILES, "sheet.cue"]:
        st = os.stat(f"{CARD}/{n}")
        sql("UPDATE DISKOS_FILES SET STAMP=? WHERE KEY=?", fnv(struct.pack("<qq", st.st_size, int(st.st_mtime))), fnv(f"{CARD}/{n}".encode()))
before_years(); scan(); check("an older library after Rescan Library")
before_years(); scan("quiet"); check("an older library after Rescan When Charging")
sys.exit(1 if fails else 0)
