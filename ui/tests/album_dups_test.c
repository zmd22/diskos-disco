/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Hide Duplicates (musicdb.c): which copies are hidden, and that lists, counts and play plans agree. */
#include <assert.h>
#include <stdio.h>
#include <time.h>
static const char *test_db;
#define DB_PATH test_db
#include "../musicdb.c"
#include "../sysconfig.c"
/* the tables as ui/discfw.c makes them */
#define COLS "PATH TEXT, NAME TEXT, TITLE TEXT, ALBUM TEXT, ARTIST TEXT, GENRE TEXT, DISC INT, TRACK INT, IS_CUE INT, " \
             "IS_ISO INT,IS_DSD INT, OFFSET BIGINT, DURATION BIGINT, NAME_CODE INT, TITLE_CODE INT, ALBUM_CODE INT, " \
             "ARTIST_CODE INT, GENRE_CODE INT,ADD_TIME INT8, SAMPLE_RATE INT, BIT_PER_SAMPLE INT, CHANNELS INT, BIT_RATE INT, " \
             "SONG_MIMETYPE TEXT, SONG_PRODUCTION_YEAR TEXT,IS_SELECT INT, ALBUM_ARTIST TEXT, ALBUM_ARTIST_CODE INT, " \
             "IS_M3U INT DEFAULT 0, M3U_PATH TEXT DEFAULT ''"
static sqlite3 *x;
static void run(const char *sql) {
    char *e = NULL;
    if (sqlite3_exec(x, sql, NULL, NULL, &e) != SQLITE_OK) {
        fprintf(stderr, "%s\n%s\n", e, sql);
        abort();
    }
}
static void song(const char *dir, const char *title, const char *artist, const char *album, int disc, int track, int ms, const char *group, const char *genre) {
    char *q = sqlite3_mprintf("INSERT INTO SONG(PATH,NAME,TITLE,ARTIST,ALBUM,DISC,TRACK,DURATION,ALBUM_ARTIST,GENRE,IS_CUE,IS_ISO,TITLE_CODE,NAME_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ALBUM_ARTIST_CODE)"
                              " VALUES('/m/%q/'||(SELECT COUNT(*) FROM SONG)||'.flac',%Q,%Q,%Q,%Q,%d,%d,%d,%Q,%Q,0,0,0,0,0,0,0,0)", dir, title, title, artist, album, disc, track, ms, group, genre);
    run(q);
    sqlite3_free(q);
}
static int in_dir(int id, const char *dir) {
    char p[300], want[80];
    assert(mdb_song_path(id, p, sizeof p));
    snprintf(want, sizeof want, "/m/%s/", dir);
    return !strncmp(p, want, strlen(want));
}
static int listed(const char *album) {                 /* the count the Albums list shows */
    static char nm[50][MDB_STR], ar[50][MDB_STR];
    int ct[50], n = mdb_albums(nm, ar, ct, 50);
    for (int i = 0; i < n; i++) if (!strcmp(nm[i], album)) return ct[i];
    return 0;
}
static int cb_n;
static void count_cb(void *ud, const char *path) {
    (void)ud;
    (void)path;
    cb_n++;
}
/* the list count, the list and what plays are the same songs in the same order */
static int check(const char *album, const mdb_row_t **v) {
    int n = mdb_album_songs(album, v, 100);
    assert(n == listed(album));
    mdb_plan_t p;
    if (mdb_album_shown_plan(album, &p)) {
        assert(p.list_type == 5 && p.count == n);
        for (int i = 0; i < n; i++) assert(p.ids[i] == v[i]->id);
        assert(mdb_plan_materialize(&p) && p.count == n);
        for (int i = 0; i < n; i++) assert(p.ids[i] == v[i]->id);
        mdb_plan_free(&p);
    }
    cb_n = 0;
    mdb_group_paths("ALBUM", album, count_cb, NULL);
    assert(cb_n == n);
    return n;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    test_db = argv[1];
    assert(sqlite3_open(test_db, &x) == SQLITE_OK);
    run("CREATE TABLE SONG (ID INTEGER PRIMARY KEY AUTOINCREMENT, " COLS ");"
        "CREATE TABLE CUSTOM_PLAYLIST_INDEX (LIST_ID INTEGER PRIMARY KEY, LIST_NAME TEXT, M3U_PATH TEXT);"
        "CREATE TABLE CUSTOM_PLAYLIST (ID INTEGER PRIMARY KEY AUTOINCREMENT, PLAYLIST_ID INTEGER, " COLS ", UNIQUE(PATH,TRACK,PLAYLIST_ID));"
        "CREATE INDEX DISCO_PLAYLIST_ID ON CUSTOM_PLAYLIST(PLAYLIST_ID);");
    char t[40];
    /* A: the copies come first, in two playlist folders; track 7 is only in a playlist folder */
    for (int i = 1; i <= 3; i++) {
        snprintf(t, sizeof t, "a%d", i);
        song("zz party", t, "X", "A", 0, i, 200000 + i, "", "rock");
        if (i < 3) song("aa run", t, "X", "A", 1, i, 201500, "", "rock");
    }
    song("zz party", "a7", "X", "A", 1, 7, 200000, "", "rock");
    for (int i = 6; i >= 1; i--) {
        snprintf(t, sizeof t, "A%d", i);
        song("mm album", t, "X", "A", 1, i, 200000, "", "rock");
    }
    /* B: only in playlist folders, one song in both */
    song("zz party", "b1", "X", "B", 1, 1, 100000, "", "rock");
    song("aa run", "b1", "X", "B", 1, 1, 100000, "", "rock");
    song("aa run", "b2", "X", "B", 1, 2, 100000, "", "rock");
    /* C: nothing here is a copy: live, other length, other disc, other artist, same folder, no numbers and no length */
    song("c", "c1", "X", "C", 1, 1, 100000, "", "rock");
    song("d", "c1 (Live)", "X", "C", 1, 1, 100000, "", "rock");
    song("d", "c1", "X", "C", 1, 1, 104000, "", "rock");
    song("d", "c1", "X", "C", 2, 1, 100000, "", "rock");
    song("d", "c1", "Y", "C", 1, 1, 100000, "", "rock");
    song("c", "c1", "X", "C", 1, 1, 100000, "", "rock");
    song("c", "c9", "X", "C", 0, 0, 0, "", "rock");
    song("d", "c9", "X", "C", 0, 0, 0, "", "rock");
    /* D: the copy is filed under another genre and album artist */
    song("dd", "d1", "X", "D", 1, 1, 100000, "Band", "jazz");
    song("dd", "d2", "X", "D", 1, 2, 100000, "Band", "jazz");
    song("aa run", "d1", "X", "D", 1, 1, 100000, "", "rock");
    assert(mdb_load() == 26);
    const mdb_row_t *v[100];
    int n = check("A", v);
    assert(n == 7);
    for (int i = 0; i < 6; i++) assert(v[i]->track == i + 1 && in_dir(v[i]->id, "mm album"));
    assert(v[6]->track == 7 && in_dir(v[6]->id, "zz party"));
    assert(mdb_album_files("A", v, 100) == 12);
    assert(check("B", v) == 2 && in_dir(v[0]->id, "aa run"));
    assert(check("C", v) == 8);
    assert(check("D", v) == 2);
    /* a hidden copy points to the one shown */
    int copy = mdb_song_id_by_path("/m/zz party/0.flac"), shown = mdb_album_shown_id(copy);
    assert(copy && shown != copy && in_dir(shown, "mm album") && mdb_album_shown_id(shown) == shown);
    /* Artist > album and genre > album; a copy that is alone in its genre or album artist stays */
    char nm[10][MDB_STR];
    int ct[10];
    assert(mdb_scope_albums(MDB_SCOPE_ARTIST, "X", nm, NULL, ct, 10) == 4 && ct[0] == 7 && ct[1] == 2 && ct[2] == 7 && ct[3] == 2);
    assert(mdb_scope_album_songs(MDB_SCOPE_ARTIST, "X", "A", v, 100) == 7 && v[0]->track == 1 && v[6]->track == 7);
    assert(mdb_scope_albums(MDB_SCOPE_GENRE, "rock", nm, NULL, ct, 10) == 4 && ct[3] == 1);
    n = mdb_artist_songs("X", v, 100);
    int rep[10];
    assert(mdb_artist_albums("X", v, n, nm, ct, rep, 10) == 4 && !strcmp(nm[0], "A") && ct[0] == 7 && ct[1] == 2 && ct[2] == 7 && ct[3] == 2);
    /* the artist's albums by year: most songs decide, then the latest; no year or nonsense last, by name; one spelling */
    run("INSERT INTO SONG(PATH,TITLE,ARTIST,ALBUM,TRACK,GENRE,SONG_PRODUCTION_YEAR) VALUES"
        "('/y/1','1','Q','Zulu',1,'y','1971'),('/y/2','2','Q','zulu',2,'y','1971-03-02'),('/y/3','3','Q','Zulu',3,'y','1999'),"
        "('/y/4','4','Q','Mike',1,'y','1984'),('/y/5','5','Q','Lima',1,'y','1984'),"
        "('/y/6','6','Q','Best Of',1,'y','1969'),('/y/7','7','Q','Best Of',2,'y','2005'),"
        "('/y/8','8','Q','Kilo',1,'y',''),('/y/9','9','Q','Alpha',1,'y',NULL),('/y/10','10','Q','Bravo',1,'y','84'),('/y/11','11','Q','',1,'y','1950');");
    assert(mdb_load() == 37);
    n = mdb_artist_songs("Q", v, 100);
    assert(n == 11 && mdb_artist_albums("Q", v, n, nm, ct, rep, 10) == 7);
    static const char *const want[] = { "zulu", "Lima", "Mike", "Best Of", "Alpha", "Bravo", "Kilo" };
    for (int i = 0; i < 7; i++) assert(!strcasecmp(nm[i], want[i]) && mdb_song_by_id(rep[i]) && !strcasecmp(mdb_song_by_id(rep[i])->album, want[i]));
    assert(ct[0] == 3 && ct[3] == 2 && ct[6] == 1);
    assert(mdb_artist_albums("Q", v, n, nm, ct, NULL, 2) == 2);
    run("DELETE FROM SONG WHERE PATH LIKE '/y/%'");
    assert(mdb_load() == 26);
    mdb_set_artist_mode(1);
    assert(mdb_scope_album_songs(MDB_SCOPE_ARTIST, "X", "D", v, 100) == 1 && mdb_scope_album_songs(MDB_SCOPE_ARTIST, "Band", "D", v, 100) == 2);
    mdb_set_artist_mode(0);
    mdb_plan_t p;
    assert(mdb_scope_album_plan(MDB_SCOPE_ARTIST, "X", "A", &p) && p.list_type == 5 && p.count == 7);
    mdb_plan_free(&p);
    /* everything else keeps every file */
    assert(mdb_song_count() == 26 && mdb_artist_songs("X", v, 100) == 25);
    long pid = mdb_playlist_create("t");
    assert(pid > 0 && mdb_playlist_add_group(pid, "ALBUM", "A") == 7);
    /* off, and on again */
    mdb_set_hide_dups(0);
    assert(check("A", v) == 12 && check("B", v) == 3 && !mdb_album_shown_plan("A", &p) && mdb_album_shown_id(copy) == copy);
    mdb_set_hide_dups(1);
    assert(check("A", v) == 7);
    /* after a rescan without the album's folder the copies are back */
    run("DELETE FROM SONG WHERE PATH LIKE '/m/mm album/%';");
    assert(mdb_load() == 20 && check("A", v) == 4);
    /* a big library: 28,000 songs, 3,000 of them copies, and one folder of 3,000 untitled files */
    run("DELETE FROM SONG;"
        "WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<21999) INSERT INTO SONG(PATH,NAME,TITLE,ARTIST,ALBUM,DISC,TRACK,DURATION,GENRE,IS_CUE,IS_ISO)"
        " SELECT '/m/al'||(i/10)||'/'||i,'n','song '||i,'ar'||(i/40),'album '||(i/10),1,i%10+1,180000+i,'g',0,0 FROM c;"
        "INSERT INTO SONG(PATH,NAME,TITLE,ARTIST,ALBUM,DISC,TRACK,DURATION,GENRE,IS_CUE,IS_ISO) SELECT '/m/pl'||(ID%30)||'/'||ID,'n',TITLE,ARTIST,ALBUM,DISC,TRACK,DURATION,'g',0,0"
        " FROM SONG WHERE ID%7=0 LIMIT 3000;"
        "WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<2999) INSERT INTO SONG(PATH,NAME,TITLE,ARTIST,ALBUM,DISC,TRACK,DURATION,GENRE,IS_CUE,IS_ISO)"
        " SELECT '/m/u'||i%9||'/'||i,'n','Untitled','','Unknown',0,0,180000,'g',0,0 FROM c;");
    assert(mdb_load() == 28000);
    assert(g_ndup == 3000);
    for (int i = 0; i < g_ndup; i++) assert(!strcmp(g_songs[g_dup[i].idx].title, g_songs[g_dup[i].keep].title));
    unsigned *dir = malloc(sizeof *dir * 28000);
    for (int i = 0; i < g_n; i++) {
        char path[100];
        assert(mdb_song_path(g_songs[i].id, path, sizeof path));
        dir[i] = dir_hash(path);
    }
    songset_t s = { .v = g_songs, .n = g_n };
    clock_t c = clock();
    dups_find(&s, dir);
    fprintf(stderr, "finding them: %.0f ms, kept in memory: %zu bytes\n", (double)(clock() - c) * 1000 / CLOCKS_PER_SEC, (size_t)s.ndup * sizeof *s.dup);
    assert(s.ndup == 3000);
    free(s.dup);
    free(dir);
    assert(mdb_album_songs("Unknown", v, 100) == 100 && mdb_album_songs("album 0", v, 100) == 10);
    sqlite3_close(x);
    puts("PASS: copies in other folders are hidden in albums, and lists, counts and play plans agree");
    return 0;
}
