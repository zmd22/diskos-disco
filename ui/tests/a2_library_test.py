#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""V2.73 track frames (a2): built by a JSON library, so fields arrive escaped, in any order, a missing one as (null)."""
import json, os, subprocess, tempfile
from pathlib import Path
ui = Path(__file__).resolve().parents[1]; src = (ui / "ipc.c").read_text()
start = src.index("static int tok_eq(")
end = src.index("\n}\n", src.index("static void parse_a2_frame(const char *payload, int len) {")) + 3
def song(**kw):
    s = {"pos_id": 3, "id": 7, "song_name": "Shine", "song_artist_name": "Keys", "song_album_name": "Rock", "song_duration_time": 240000,
         "song_file_path": "/tmp/sdcard/a/01.flac", "song_sample_rate": 96000, "is_dsd": False, "dir_pos": 4, "m3u_file_path": ""}
    s.update(kw)
    return {k: v for k, v in s.items() if v is not None}
def frame(s, state=2, **top):
    f = {"playing_num": "1/12", "song": json.dumps(s).replace("/", "\\/") if s is not None else "", "work_mode": "8", "love": True, "playerflag": 0}
    f.update(top)
    if state is not None: f["state"] = state
    return json.dumps(f)
CASES = {
    "PLAIN": frame(song()),
    "QUOTED": frame(song(song_name='Say "Hi"\\', song_album_name="\"Let's Rock\"", song_file_path='/tmp/sdcard/a "b"/\u65e5\u672c.flac', song_artist_name="A\bB\fC")),
    "NEXT": frame(song(song_file_path="/tmp/sdcard/b/02.flac", song_duration_time=None, song_sample_rate=None, is_dsd=None)),
    "DSD": frame(song(is_dsd=True)),
    "NOPATH": frame(song(song_file_path="(null)")),
    "NULLTAGS": frame(song(song_artist_name="(null)", song_album_name="(null)")),
    "BADSTATE": frame(song(song_name="Wrong", song_file_path="/tmp/sdcard/wrong.flac"), state="playing"),
    "LOVE": json.dumps({"love": False}),
    "STOP": frame(None, state=0),
    "TORN": frame(song(song_name="Torn"))[:-40],
}
C = r"""
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ipc.h"
#include "jsmn.h"
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static track_state_t g_state;
int mdb_tag_title_by_path(const char *path, char *out, int cap){ (void)path; (void)out; (void)cap; return 0; }
""" + src[start:end] + r"""
#define S(a, b) assert(!strcmp(g_state.a, b))
static void feed(const char *f){ parse_a2(f, (int)strlen(f)); }
int main(void){
    ipc_set_a2_library(1);
    feed(PLAIN);
    assert(g_state.have_track && g_state.pos_id == 3 && g_state.state == 2 && g_state.is_favorite && g_state.sample_rate == 96000);
    S(title, "Shine"); S(path, "/tmp/sdcard/a/01.flac"); S(work_mode, "8");
    puts("PASS keys in the library's order, with dir_pos and the state last");
    feed(QUOTED);
    S(title, "Say \"Hi\"\\"); S(album, "\"Let's Rock\""); S(artist, "A\bB\fC"); S(path, "/tmp/sdcard/a \"b\"/\xe6\x97\xa5\xe6\x9c\xac.flac");
    puts("PASS quotes, backslashes, control characters and Unicode come back exactly");
    feed(DSD); assert(g_state.is_dsd);
    feed(NEXT); S(path, "/tmp/sdcard/b/02.flac");
    assert(!g_state.duration_ms && !g_state.sample_rate && !g_state.is_dsd);
    puts("PASS a new track never shows the previous track's length, rate or DSD mark");
    feed(NULLTAGS); assert(g_state.have_track); S(artist, ""); S(album, "");
    unsigned seq = g_state.seq;
    feed(BADSTATE); feed(TORN); assert(g_state.seq == seq); S(title, "Shine");
    puts("PASS a frame with an unusable state, or a cut-off one, changes nothing");
    feed(LOVE); assert(g_state.have_track && !g_state.is_favorite);
    feed(NOPATH); assert(!g_state.have_track && !g_state.path[0]);
    feed(PLAIN); feed(STOP); assert(!g_state.have_track && g_state.state == 0);
    puts("PASS a (null) path and an empty song mean no track");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as d:
    c = Path(d) / "t.c"; exe = Path(d) / "t"
    c.write_text("".join("#define %s %s\n" % (k, '"' + v.replace("\\", "\\\\").replace('"', '\\"') + '"') for k, v in CASES.items()) + C)
    subprocess.run([os.environ.get("CC", "cc"), "-std=gnu11", "-D_GNU_SOURCE", "-Wall", "-Wno-unused-function", "-g", "-fsanitize=address,undefined",
                    "-I" + str(ui), str(c), "-o", str(exe), "-pthread"], check=True)
    subprocess.run([str(exe)], check=True)
print("COMPLETE a2_library_test.py")
