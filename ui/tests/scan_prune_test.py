#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""A rescan drops songs that are gone from the card, and only those.

Runs the real scanner.c on a tmpfs that stands in for the card (its own mount, as on the Disc), inside a private mount
namespace: `unshare -rm` must work. SONGS=28000 in the environment sets the size of the big library (default 3000)."""
import os, shutil, sqlite3, subprocess, sys, tempfile, time

UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if len(sys.argv) == 1:
    sys.exit(subprocess.call(["unshare", "-rm", sys.executable, os.path.abspath(__file__), "inside"]))

T = tempfile.mkdtemp(prefix="scan_prune_")
CARD, DB, BIN = T + "/card", T + "/song.db", T + "/scan"
os.mkdir(CARD)
subprocess.check_call(["gcc", "-O1", "-w", "-I" + UI, "-DDISCFW=1", "-DSCANNER_TEST", "-DSQLITE_THREADSAFE=1",
    f'-DDB_PATH="{DB}"', f'-DSCAN_ROOT="{CARD}"', "-Wl,--wrap=lstat", UI + "/scanner.c", UI + "/sqlite3.c",
    UI + "/tests/scan_prune_test.c", "-o", BIN, "-lpthread", "-lm", "-ldl"])

WAV = b"RIFF\x2c\0\0\0WAVEfmt \x10\0\0\0\1\0\2\0\x44\xac\0\0\x10\xb1\2\0\4\0\x10\0data\x08\0\0\0" + bytes(8)
def put(path, data=WAV):
    p = f"{CARD}/{path}"
    os.makedirs(os.path.dirname(p), exist_ok=True)
    with open(p, "wb") as f: f.write(data)
def rm(path):
    p = f"{CARD}/{path}"
    shutil.rmtree(p) if os.path.isdir(p) else os.unlink(p)
def scan():
    r = subprocess.run([BIN], capture_output=True, text=True, timeout=300)
    assert r.returncode == 0, r.stderr
    return r.stderr
def sql(q, *a):
    d = sqlite3.connect(DB)
    try:
        r = d.execute(q, a).fetchall()
        d.commit()
        return r
    finally: d.close()
def songs(): return sorted(p[len(CARD) + 1:] for p, in sql("SELECT PATH FROM SONG"))
def mount(): subprocess.check_call(["mount", "-t", "tmpfs", "card", CARD])
def fresh():
    if os.path.ismount(CARD): subprocess.check_call(["umount", CARD])
    mount()
    if os.path.exists(DB): os.unlink(DB)
    for n in ("A/1.wav", "A/2.wav", "B/3.wav", "B/sub/4.wav", "Top.wav"): put(n)
    scan()
    assert len(songs()) == 5
fails = 0
def check(name, got, want):
    global fails
    ok = got == want
    fails += not ok
    print(("ok    " if ok else "FAIL  ") + name + ("" if ok else f"\n      got  {got}\n      want {want}"))

LEFT = ["A/2.wav", "Top.wav"]                              # after deleting one file and one folder
def delete_some():
    rm("A/1.wav")
    rm("B")

fresh(); delete_some(); scan()
check("a deleted file and a deleted folder", songs(), LEFT)

for hidden in (".Trashes", ".Spotlight-V100", ".fseventsd", ".Trash-1000", ".thumbnails", ".diskos", "$RECYCLE.BIN", "System Volume Information"):
    fresh(); os.mkdir(f"{CARD}/{hidden}"); delete_some(); scan()
    check(f"the same with a {hidden} folder", songs(), LEFT)
fresh(); os.mkdir(CARD + "/A/.hidden"); delete_some(); scan()
check("the same with a hidden folder deeper down", songs(), LEFT)
fresh(); put("odd GHOST folder/x.wav"); delete_some(); scan()
check("the same with a folder that can't be resolved", songs(), LEFT)
fresh(); put("GHOST.cue", b""); delete_some(); scan()
check("the same with a CUE sheet that can't be resolved", songs(), LEFT)

fresh()
deep = CARD
fd = os.open(CARD, os.O_RDONLY)
for i in range(5):                                         # longer than the scanner's 1024 bytes
    os.mkdir("d" * 250, dir_fd=fd)
    n = os.open("d" * 250, os.O_RDONLY, dir_fd=fd); os.close(fd); fd = n
os.close(fd); delete_some(); scan()
check("the same with a path that is too long", songs(), LEFT)

fresh(); put("$RECYCLE.BIN/S-1-5-21/$R1.wav"); put(".Trashes/501/1.wav"); scan()
check("songs in a computer's trash are not music", len(songs()), 5)

fresh()
for n in ("A/.old/9.wav", "GHOST dir/8.wav", "GHOST.wav", "gone/7.wav"):
    sql("INSERT INTO SONG(PATH,TITLE) VALUES(?,'x')", f"{CARD}/{n}")
sql("INSERT INTO SONG(PATH,TITLE) VALUES('/mnt/other/6.wav','x')")
put("A/.old/9.wav"); put("GHOST dir/8.wav"); put("GHOST.wav"); scan()
have = [p for p, in sql("SELECT PATH FROM SONG")]
check("songs under skipped folders and of other places stay", [f"{CARD}/{n}" in have for n in
      ("A/.old/9.wav", "GHOST dir/8.wav", "GHOST.wav", "gone/7.wav")] + ["/mnt/other/6.wav" in have], [True, True, True, False, True])

fresh(); ids = dict(sql("SELECT PATH,ID FROM SONG")); os.rename(CARD + "/A/1.wav", CARD + "/A/one.wav"); os.rename(CARD + "/B", CARD + "/C"); scan()
check("renamed files and folders appear once", songs(), ["A/2.wav", "A/one.wav", "C/3.wav", "C/sub/4.wav", "Top.wav"])
check("the others keep their numbers", dict(sql("SELECT PATH,ID FROM SONG"))[CARD + "/A/2.wav"], ids[CARD + "/A/2.wav"])

# nothing may be lost when the card can't be read
fresh(); subprocess.check_call(["umount", CARD]); scan()
check("no card: the library stays", len(songs()), 5); mount(); scan()
check("an empty card: the library stays", len(songs()), 5)
fresh(); delete_some(); put("BROKEN.wav"); scan()
check("a read error during the scan: the library stays", len(songs()), 5)

# other tables are not the scanner's business
fresh()
for t in ("MY_LOVE", "CUSTOM_PLAYLIST", "PLAY_STATS", "PLAY_LOG"):
    sql(f"CREATE TABLE {t}(PATH TEXT)"); sql(f"INSERT INTO {t} SELECT PATH FROM SONG")
os.mkdir(CARD + "/.Trashes"); delete_some(); scan()
check("favourites, playlists, play counts and history stay", [sql(f"SELECT COUNT(*) FROM {t}")[0][0] for t in
      ("MY_LOVE", "CUSTOM_PLAYLIST", "PLAY_STATS", "PLAY_LOG")], [5] * 4)

# CUE sheets
CUE = b'PERFORMER "P"\nTITLE "L"\nFILE "live.wav" WAVE\n' + b"".join(
    b'  TRACK %02d AUDIO\n    TITLE "T%d"\n    INDEX 01 00:%02d:00\n' % (i, i, i) for i in (1, 2, 3))
LONG = b"RIFF\xa4\x9c\0\0WAVEfmt \x10\0\0\0\1\0\1\0\x40\x1f\0\0\x40\x1f\0\0\1\0\x08\0data\x80\x9c\0\0" + bytes(40064)   # 5 s
def cue_card():
    fresh(); os.mkdir(CARD + "/.Trashes"); put("Cue/live.wav", LONG); put("Cue/live.cue", CUE); scan()
    assert songs().count("Cue/live.wav") == 3, songs()
cue_card(); rm("Cue"); scan()
check("a deleted CUE album", len(songs()), 5)
cue_card(); rm("Cue/live.wav"); scan()
check("a CUE sheet whose audio is deleted", len(songs()), 5)
cue_card(); rm("Cue/live.cue"); scan()
check("a deleted CUE sheet leaves the one file", songs().count("Cue/live.wav"), 1)
cue_card(); os.rename(CARD + "/Cue/live.cue", CARD + "/Cue/GHOST.cue"); rm("A"); scan()
check("a CUE sheet that can't be read keeps its tracks, others go", [songs().count("Cue/live.wav"), "A/1.wav" in songs()], [3, False])

n = int(os.environ.get("SONGS", 3000))
fresh(); os.mkdir(CARD + "/.Spotlight-V100")
for i in range(n): put(f"Big/{i // 140}/{i // 14 % 10}/{i}.wav")
t = time.time(); scan(); a = time.time() - t
assert len(songs()) == n + 5
for i in range(0, n // 140, 2): rm(f"Big/{i}")
left = sum(len(f) for _, _, f in os.walk(CARD))
t = time.time(); scan(); b = time.time() - t
check(f"{n} songs, {n + 5 - left} deleted ({a:.1f} s, then {b:.1f} s)", len(songs()), left)

subprocess.call(["umount", CARD]); shutil.rmtree(T)
print("FAILED" if fails else "all passed")
sys.exit(1 if fails else 0)
