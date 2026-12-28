/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Listing playlists only writes when something changed (a write holds the interface up while the flash is busy), and a
 * playlist deleted on the stock side still goes. */
#include <assert.h>
#include <stdio.h>
static char test_database[256];
#define DB_PATH test_database
#include "../musicdb.c"
#include "../sysconfig.c"
static sqlite3 *other;                                     /* a second connection: sees every write to the file */
static int number(const char *sql) {
    sqlite3_stmt *s;
    assert(sqlite3_prepare_v2(other, sql, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW);
    int v = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
    return v;
}
static void run(const char *sql) {
    assert(sqlite3_exec(other, sql, NULL, NULL, NULL) == SQLITE_OK);
}
int main(int argc, char **argv) {
    assert(argc > 1);
    snprintf(test_database, sizeof test_database, "%s", argv[1]);
    assert(sqlite3_open(DB_PATH, &other) == SQLITE_OK);
    run("CREATE TABLE SONG(ID INTEGER PRIMARY KEY, PATH TEXT);"
        "CREATE TABLE CUSTOM_PLAYLIST_INDEX(LIST_ID INTEGER PRIMARY KEY, LIST_NAME TEXT, M3U_PATH TEXT);"
        "CREATE TABLE CUSTOM_PLAYLIST(ID INTEGER PRIMARY KEY, PLAYLIST_ID INT, PATH TEXT);");
    assert(mdb_library_empty());
    assert(mdb_playlist_create("Evening") == 1 && mdb_playlist_sync_registry() == 2);
    int version = number("PRAGMA data_version;");
    for (int i = 0; i < 5; i++) assert(mdb_playlist_num() == 1);
    assert(number("PRAGMA data_version;") == version);
    run("INSERT INTO SONG(PATH) VALUES('/a.flac'); INSERT INTO CUSTOM_PLAYLIST(PLAYLIST_ID, PATH) VALUES(1, '/a.flac');");
    assert(!mdb_library_empty());
    assert(mdb_playlist_num() == 1 && number("SELECT MEMBERS FROM DISKOS_PL_SYNCED WHERE PID=1;") == 1);
    run("DELETE FROM CUSTOM_PLAYLIST; DELETE FROM CUSTOM_PLAYLIST_INDEX;");
    assert(mdb_playlist_num() == 0);
    puts("playlist sync: ok");
    return 0;
}
