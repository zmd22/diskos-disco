/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Import Playlists, into a library of three songs. */
#include "musicdb.c"
#include "sysconfig.c"
#include "discfw.h"
#include "broken.h"
int sd_io_begin(void) { return 1; }
void sd_io_end(void) { }
void ui_loop_wake(void) { }
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)d;
    (void)n;
    static int made;
    if (!made++) {                          /* DB_PATH is "song.db", and the working folder is this run's own */
        sqlite3 *s;
        if (sqlite3_open(DB_PATH, &s)) abort();
        sqlite3_exec(s, "PRAGMA synchronous=OFF; PRAGMA journal_mode=MEMORY;"
            "CREATE TABLE SONG(ID INTEGER PRIMARY KEY AUTOINCREMENT, " DISCFW_SONG_COLS ");"
            "CREATE TABLE CUSTOM_PLAYLIST(ID INTEGER PRIMARY KEY AUTOINCREMENT, PLAYLIST_ID INTEGER, " DISCFW_SONG_COLS ", UNIQUE(PATH,TRACK,PLAYLIST_ID));"
            "CREATE TABLE CUSTOM_PLAYLIST_INDEX(LIST_ID INTEGER PRIMARY KEY, LIST_NAME TEXT, M3U_PATH TEXT);"
            "CREATE TABLE PLAYLIST_INFO(ID INTEGER PRIMARY KEY AUTOINCREMENT, NAME TEXT, ADD_TIME INT8);"
            "INSERT INTO SONG(PATH,NAME,TITLE,TRACK,IS_CUE) VALUES('/tmp/sdcard/Music/A/one.mp3','one.mp3','One',0,0),"
            "('/tmp/sdcard/Music/B/zw\xC3\xB6lf.flac','zw\xC3\xB6lf.flac','Zw\xC3\xB6lf',0,0),('/tmp/sdcard/Music/live.wav','live.wav','Live',2,1);", 0, 0, 0);
        if (sqlite3_errcode(s) != SQLITE_OK) abort();
        sqlite3_close(s);
    }
    sqlite3 *s = db();
    sqlite3_exec(s, "DELETE FROM PLAYLIST_INFO; DELETE FROM CUSTOM_PLAYLIST;", 0, 0, 0);
    for (int i = 0; i < 2; i++) {           /* the second time finds it already there */
        int total;
        if (mdb_import_start(br_dir)) abort();
        while (mdb_import_step(&total)) usleep(20);
    }
    pl_export_is_ours(path, "Mix");
    sqlite3_stmt *q;
    if (sqlite3_prepare_v2(s, "SELECT COUNT(*) FROM PLAYLIST_INFO", -1, &q, 0) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW && sqlite3_column_int(q, 0) > 1) abort();
    sqlite3_finalize(q);
}
