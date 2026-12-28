#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Import Playlists (musicdb.c): which songs the lines of an .m3u find, and that no step holds the interface up. SONGS=28000 in
the environment sets the size of the library (default 6000)."""
from pathlib import Path
import os, re, sqlite3, subprocess, tempfile
app = Path(__file__).resolve().parents[1]
fails = 0
def check(what, ok, detail=""):
    global fails
    fails += not ok
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f": {detail}"))
with tempfile.TemporaryDirectory(prefix="disco-import-") as td:
    T = Path(td)
    card, db = T / "card", T / "song.db"
    (T / "m.c").write_text(r'''
#include "musicdb.c"
#include "sysconfig.c"
#include <time.h>
int sd_io_begin(void){return 1;} void sd_io_end(void){} void ui_loop_wake(void){}
static double ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1e3+t.tv_nsec/1e6;}
int main(int c,char**v){double worst=0;int n=0;
 if(mdb_import_start(v[1])) return 1;
 for(;;){double a=ms();int more=mdb_import_step(&n);if(ms()-a>worst)worst=ms()-a;if(!more)break;usleep(1000);}
 printf("%d %.0f\n",n,worst);return 0;}''')
    subprocess.run(["cc", "-w", "-g", "-O1", "-std=gnu11", "-D_GNU_SOURCE", "-DLV_CONF_INCLUDE_SIMPLE", f"-I{app}", f"-I{app}/lvgl",
                    f'-DDB_PATH="{db}"', "-fsanitize=address,undefined", "-ffunction-sections", "-Wl,--gc-sections", str(T / "m.c"), str(app / "sqlite3.c"),
                    "-o", str(T / "m"), "-lpthread", "-lm", "-ldl"], check=True)
    d = sqlite3.connect(db)
    cols = "".join(re.findall(r'"([^"]*)"', re.search(r"#define DISCFW_SONG_COLS (.*?[^\\\\])\n", (app / "discfw.h").read_text(), re.S)[1]))
    d.executescript(f"CREATE TABLE SONG(ID INTEGER PRIMARY KEY AUTOINCREMENT, {cols});"
                    f"CREATE TABLE CUSTOM_PLAYLIST(ID INTEGER PRIMARY KEY AUTOINCREMENT, PLAYLIST_ID INTEGER, {cols}, UNIQUE(PATH,TRACK,PLAYLIST_ID));"
                    "CREATE TABLE CUSTOM_PLAYLIST_INDEX(LIST_ID INTEGER PRIMARY KEY, LIST_NAME TEXT, M3U_PATH TEXT);"
                    "CREATE TABLE PLAYLIST_INFO(ID INTEGER PRIMARY KEY AUTOINCREMENT, NAME TEXT, ADD_TIME INT8);")
    def add(path, track=0, cue=0):
        d.execute("INSERT INTO SONG(PATH, NAME, TITLE, TRACK, IS_CUE) VALUES(?,?,'t',?,?)", (str(path), Path(path).name, track, cue))
        return str(path)
    songs = [add(card / f"Music/Artist {i // 48}/Album {i // 12}/{i % 12 + 1:02} - Söng {i}{'_%' if i % 5 == 0 else ''}.flac") for i in range(int(os.environ.get("SONGS", "6000")))]
    same = [add(card / f"Music/{x}/intro.flac") for x in ("A", "B")]
    for t in (1, 2, 3): add(card / "Music/live.wav", t, 1)
    d.commit()
    want = {}
    def m3u(rel, lines, found):
        p = card / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("#EXTM3U\n" + "\n".join(lines) + "\n")
        if found is not None: want[p.stem] = found
    rel = lambda p: p[len(str(card)) + 1:]
    pick = songs[7::701]
    m3u("full paths.m3u", pick, pick)
    m3u("Lists/from the card.m3u8", [rel(s) for s in pick], pick)
    m3u("Lists/from the list.m3u8", ["../" + rel(s) for s in pick], pick)
    m3u("Lists/Windows.m3u", ["D:\\" + rel(s).replace("/", "\\") for s in pick], pick)
    m3u("Lists/names only.m3u", [Path(s).name for s in pick], pick)
    m3u("Lists/two of a name.m3u", ["B/intro.flac", "intro.flac"], [same[1]])   # the bare name could be either: left out
    m3u("Lists/partly gone.m3u", [f"Music/x/none {i}.flac" for i in range(300)] + pick[:2], pick[:2])
    m3u("Lists/odd lines.m3u", ["/", "./", "..", "%", "_", "Music/", pick[0]], [pick[0]])
    m3u(".hidden/no.m3u", pick, None)
    live = str(card / "Music/live.wav")
    m3u("Music/parts.m3u", ["#DISKOS-TRACK:2", live, "#DISKOS-TRACK:3", live], [live, live])
    def run():
        r = subprocess.run([str(T / "m"), str(card)], capture_output=True, text=True, timeout=300, env=dict(os.environ, ASAN_OPTIONS="detect_leaks=0"))
        if r.returncode or "ERROR" in r.stderr or "runtime error" in r.stderr: check("runs cleanly", False, r.stderr[-2000:])
        return [int(x) for x in r.stdout.split()] or [0, 0]
    n, pause = run()
    got = {name: [p for p, in d.execute("SELECT PATH FROM CUSTOM_PLAYLIST WHERE PLAYLIST_ID=? ORDER BY ID", (i,))]
           for i, name in d.execute("SELECT ID, NAME FROM PLAYLIST_INFO")}
    for name, w in want.items(): check(name, got.get(name) == w, got.get(name))
    check("nothing from hidden folders", set(got) == set(want), set(got) - set(want))
    check("each of a CUE's tracks", [t for t, in d.execute("SELECT TRACK FROM CUSTOM_PLAYLIST WHERE PATH=? ORDER BY ID", (live,))] == [2, 3])
    check(f"longest pause {pause} ms", pause < 150)
    again, _ = run()
    check("a second time brings nothing new", again == 0, again)
print("playlist_import: " + (f"{fails} failed" if fails else "all passed"))
raise SystemExit(bool(fails))
