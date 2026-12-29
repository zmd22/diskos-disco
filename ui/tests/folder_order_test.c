/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Playing a folder (list type 4): the positions follow the order Browse Files shows, and only the folder's own files count. */
#include <assert.h>
#include <stdio.h>
#include <strings.h>
static const char *test_db;
#define DB_PATH test_db
#include "../musicdb.c"
#include "../sysconfig.c"
static sqlite3 *x;
static int add(const char *path, int track, int cue, int iso) {
    sqlite3_stmt *st;
    assert(sqlite3_prepare_v2(x, "INSERT INTO SONG(PATH,NAME,TITLE,TRACK,IS_CUE,IS_ISO,TITLE_CODE,NAME_CODE) VALUES(?,'n','t',?,?,?,0,0);", -1, &st, NULL) == SQLITE_OK);
    sqlite3_bind_text(st, 1, path, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 2, track);
    sqlite3_bind_int(st, 3, cue);
    sqlite3_bind_int(st, 4, iso);
    assert(sqlite3_step(st) == SQLITE_DONE);
    sqlite3_finalize(st);
    return (int)sqlite3_last_insert_rowid(x);
}
static int by_name(const void *a, const void *b) {         /* folderbrowser.c fb_cmp, for files */
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}
int main(int argc, char **argv) {
    assert(argc == 2);
    test_db = argv[1];
    assert(sqlite3_open(test_db, &x) == SQLITE_OK);
    assert(sqlite3_exec(x, "CREATE TABLE SONG (ID INTEGER PRIMARY KEY AUTOINCREMENT, PATH TEXT, NAME TEXT, TITLE TEXT, TRACK INT, IS_CUE INT, "
                           "IS_ISO INT, TITLE_CODE INT, NAME_CODE INT);", NULL, NULL, NULL) == SQLITE_OK);
    const char *dir = "/tmp/sdcard/50%_\xC3\x84 'x'";
    char *names[] = { "b.flac", "A 10.mp3", "a 2.mp3", "_z.wav", "\xC3\xA4.flac", "Z.flac", "\xE9\x9B\xA8.flac", "[1].flac", "a.flac", "A-1.flac", "a_1.flac", "10 x.flac", "9 x.flac" };
    int n = (int)(sizeof names / sizeof names[0]);
    char p[400];
    for (int i = 0; i < n; i++) {
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        add(p, n - i, 0, 0);
    }
    /* none of these is a song of the folder */
    static const char *const OTHER[] = { "/sub/a.flac", "/book.m4b", " 2/a.flac", "0/a.flac", ".flac" };
    int other[6];
    for (int i = 0; i < 5; i++) {
        snprintf(p, sizeof p, "%s%s", dir, OTHER[i]);
        other[i] = add(p, 1, 0, 0);
    }
    snprintf(p, sizeof p, "%s/disc.iso", dir);
    other[5] = add(p, 1, 0, 1);
    for (int i = 0; i < 6; i++) assert(mdb_play_pos(other[i], 4, dir) == 0);
    qsort(names, (size_t)n, sizeof names[0], by_name);
    for (int i = 0; i < n; i++) {
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        int id = mdb_song_id_by_path(p);
        assert(id > 0 && mdb_play_pos(id, 4, dir) == i + 1);
    }
    /* the tracks of a CUE file follow each other in its place; the card's own folder works too */
    int c2 = add("/tmp/sdcard/m.flac", 2, 1, 0), c1 = add("/tmp/sdcard/m.flac", 1, 1, 0);
    int a = add("/tmp/sdcard/L.flac", 9, 0, 0), z = add("/tmp/sdcard/n.flac", 1, 0, 0);
    assert(mdb_play_pos(other[4], 4, "/tmp/sdcard") == 1 && mdb_play_pos(a, 4, "/tmp/sdcard") == 2);
    assert(mdb_play_pos(c1, 4, "/tmp/sdcard") == 3 && mdb_play_pos(c2, 4, "/tmp/sdcard") == 4 && mdb_play_pos(z, 4, "/tmp/sdcard") == 5);
    puts("folder order: all passed");
    return 0;
}
