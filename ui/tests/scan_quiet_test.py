#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Rescan When Charging: the quiet scan finds what is new, changed or gone and writes nothing otherwise, ends up with the same library
as Rescan Library, goes on where it was stopped, and lets the player write to song.db while it runs.

Real scanner.c on a tmpfs as the card, in a private mount namespace (`unshare -rm`). SONGS=28000 sets the big library (default 3000)."""
import os, shutil, signal, sqlite3, subprocess, sys, tempfile, time

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) == 1:
    sys.exit(subprocess.call(["unshare", "-rm", sys.executable, os.path.abspath(__file__), "inside"]))

T = tempfile.mkdtemp(prefix="scan_quiet_")
CARD, DB, BIN = T + "/card", T + "/song.db", T + "/scan"
os.mkdir(CARD)
subprocess.check_call(["gcc", "-O1", "-w", "-I" + UI, "-DDISCFW=1", "-DSCANNER_TEST", "-DSQLITE_THREADSAFE=1",
    f'-DDB_PATH="{DB}"', f'-DSCAN_ROOT="{CARD}"', "-Wl,--wrap=lstat", UI + "/scanner.c", UI + "/sqlite3.c",
    UI + "/tests/scan_prune_test.c", "-o", BIN, "-lpthread", "-lm", "-ldl"])
subprocess.check_call(["mount", "-t", "tmpfs", "card", CARD])
DONE, STOPPED = 1, 3                                       # SCAN_OUT_COMMITTED, SCAN_OUT_FAILED

def tag(k, v): return k.encode() + (len(v) + 1).to_bytes(4, "big") + b"\0\0\0" + v.encode()
def mp3(title, album="Album"):
    t = tag("TIT2", title) + tag("TPE1", "Artist") + tag("TALB", album)
    n = len(t); return b"ID3\3\0\0" + bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127]) + t + b"\xff\xfb\x90\0" + bytes(413)
clock = 1700000000
def put(path, data):
    global clock
    p = f"{CARD}/{path}"
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f: f.write(data)
    clock += 10
    os.utime(p, (clock, clock))
def scan(*a, **env):
    r = subprocess.run([BIN, *a], capture_output=True, text=True, timeout=300, env={**os.environ, **env})
    assert r.returncode == 0, r.stderr
    return tuple(map(int, r.stdout.split()))               # outcome, changes, songs added
def quiet(*a, **env): return scan("quiet", *a, **env)
def sql(q, *a):
    d = sqlite3.connect(DB)
    try:
        r = d.execute(q, a).fetchall(); d.commit(); return r
    finally: d.close()
def library(): return sql("SELECT PATH,TITLE,ARTIST,ALBUM,DURATION,TRACK,IS_CUE,OFFSET FROM SONG ORDER BY 1,6"), sql("SELECT PATH,TITLE,DURATION FROM BOOKS ORDER BY 1")
def titles(): return sorted(t for t, in sql("SELECT TITLE FROM SONG"))
fails = 0
def check(name, got, want):
    global fails
    fails += got != want
    print(("ok    " if got == want else "FAIL  ") + name + ("" if got == want else f"\n      got  {got}\n      want {want}"))
def untouched(name):
    """another quiet scan has nothing to do, and Rescan Library would come to the same library"""
    before, data = library(), open(DB, "rb").read()
    check(f"{name}: then nothing to do, not a byte written", (quiet(), open(DB, "rb").read() == data), ((DONE, 0, 0), True))
    scan(); check(f"{name}: the same as Rescan Library", library() == before, True)
    check(f"{name}: nor after Rescan Library", quiet(), (DONE, 0, 0))

for n in ("a", "b", "c"): put(f"Music/{n}.mp3", mp3(n))
put("Books/book.m4b", b"\0\0\0\x18ftypM4B \0\0\0\0M4B isom")
r = quiet(); check("a first quiet scan reads the whole card", (r[0], r[2], titles(), len(library()[1])), (DONE, 4, ["a", "b", "c"], 1))
ids = dict(sql("SELECT TITLE,ID FROM SONG")); untouched("first scan")

put("Music/new.mp3", mp3("new")); r = quiet()
check("a new song", (r[0], r[2], titles()), (DONE, 1, ["a", "b", "c", "new"])); untouched("new song")
put("Music/b.mp3", mp3("other")); r = quiet()
check("a changed song keeps its number", (r[0], r[2], titles(), dict(sql("SELECT TITLE,ID FROM SONG"))["other"]), (DONE, 0, ["a", "c", "new", "other"], ids["b"]))
untouched("changed song")
os.unlink(CARD + "/Music/a.mp3"); r = quiet()
check("a deleted song", (r[0], r[2], titles()), (DONE, 0, ["c", "new", "other"])); untouched("deleted song")
os.rename(CARD + "/Music", CARD + "/Songs"); quiet()
check("a renamed folder", titles(), ["c", "new", "other"]); untouched("renamed folder")
os.unlink(CARD + "/Books/book.m4b"); put("Books/two.m4b", b"\0\0\0\x18ftypM4B \0\0\0\0M4B isom"); quiet()
check("audiobooks come and go, never among the songs", ([p.split("/")[-1] for p, *_ in library()[1]], titles()), (["two.m4b"], ["c", "new", "other"]))
untouched("audiobooks")
sql("DELETE FROM SONG WHERE TITLE='c'"); quiet()
check("a song the library lost comes back", titles(), ["c", "new", "other"])

LONG = b"RIFF\xa4\x9c\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x40\x1f\0\0\1\0\x08\0data\x80\x9c\0\0" + bytes(40064)   # 5 s
def cue(names): return b'PERFORMER "P"\nTITLE "L"\nFILE "live.wav" WAVE\n' + b"".join(
    b'  TRACK %02d AUDIO\n    TITLE "%s"\n    INDEX 01 00:%02d:00\n' % (i + 1, n, i + 1) for i, n in enumerate(names))
put("Live/live.wav", LONG); quiet(); put("Live/live.cue", cue([b"x", b"y", b"z"])); quiet()
check("a new CUE sheet for a known file", titles(), ["c", "new", "other", "x", "y", "z"]); untouched("CUE sheet")
put("Live/live.cue", cue([b"x", b"w"])); quiet(); check("a changed CUE sheet", titles(), ["c", "new", "other", "w", "x"]); untouched("changed sheet")
os.unlink(CARD + "/Live/live.cue"); quiet(); check("a deleted CUE sheet", titles(), ["c", "live", "new", "other"]); untouched("deleted sheet")
shutil.rmtree(CARD + "/Live"); quiet()

put("GHOST.mp3", mp3("ghost")); os.mkdir(CARD + "/.Trashes"); put("Songs/.hidden/h.mp3", mp3("h"))
check("names that can't be read and hidden folders: still nothing to do", quiet(), (DONE, 0, 0))
os.unlink(CARD + "/GHOST.mp3")
put("BROKEN.mp3", mp3("broken")); keep = library(); os.rename(CARD + "/Songs/c.mp3", CARD + "/c.mp3.gone"); r = quiet()
check("a read error: nothing leaves the library", (r[0], library() == keep), (STOPPED, True))
os.unlink(CARD + "/BROKEN.mp3"); quiet(); check("and it does the next time", titles(), ["new", "other"])
shutil.rmtree(CARD + "/Books"); os.rename(CARD + "/Songs", CARD + "/.away"); r = quiet()
check("a card that suddenly looks empty: the library stays", (r[0], len(titles())), (STOPPED, 2))
os.rename(CARD + "/.away", CARD + "/Songs")

# the big library: stopped, cut off, and the player at work meanwhile
n = int(os.environ.get("SONGS", 3000))
for i in range(n): put(f"Big/{i // 140}/{i // 14 % 10}/{i}.mp3", mp3(f"song {i}", f"album {i // 14}"))
r = quiet(str(n // 4), SLOW_US="100"); a = len(titles())
check(f"stopped after a quarter: what it had read is there ({a})", (r[0], n // 4 - 40 < a < n - 100), (STOPPED, True))
p = subprocess.Popen([BIN, "quiet"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env={**os.environ, "SLOW_US": "300"})
while len(titles()) < n // 2: time.sleep(.01)
p.send_signal(signal.SIGKILL); p.wait(); b = len(titles())
check(f"cut off: likewise ({b})", (b >= n // 2, sql("PRAGMA integrity_check")), (True, [("ok",)]))
p = subprocess.Popen([BIN, "quiet"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, env={**os.environ, "SLOW_US": "300"}, text=True)
d = sqlite3.connect(DB, timeout=.5, isolation_level=None); d.execute("CREATE TABLE IF NOT EXISTS LIST_SONG_0(ID INTEGER)")
worst = k = 0
while p.poll() is None:
    t = time.time(); d.execute("BEGIN IMMEDIATE"); d.execute("INSERT INTO LIST_SONG_0 VALUES(1)"); d.execute("COMMIT"); d.execute("SELECT PATH FROM SONG WHERE ID=5").fetchall()
    worst = max(worst, time.time() - t); k += 1; time.sleep(.03)
d.close(); r = tuple(map(int, p.stdout.read().split()))
check(f"the player could write to song.db all along ({k} times, the slowest {worst * 1000:.0f} ms)", (k > 5, r[0], r[2], len(titles())), (True, DONE, n - b + 2, n + 2))
t = time.time(); r = quiet(); check(f"{n} songs, nothing new ({time.time() - t:.1f} s)", r, (DONE, 0, 0))

subprocess.call(["umount", CARD]); shutil.rmtree(T)
print("FAILED" if fails else "all passed")
sys.exit(1 if fails else 0)
