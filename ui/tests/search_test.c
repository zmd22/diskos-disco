/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Search (musicdb.c): accents, punctuation, words in any field, the order of the results, and the full count. */
#include <assert.h>
#include <stdio.h>
#include <time.h>
static const char *test_db;
#define DB_PATH test_db
#include "../musicdb.c"
#include "../sysconfig.c"
static sqlite3 *x;
static void run(const char *sql) {
    char *e = NULL;
    if (sqlite3_exec(x, sql, NULL, NULL, &e) != SQLITE_OK) {
        fprintf(stderr, "%s\n%s\n", e, sql);
        abort();
    }
}
static void song(const char *title, const char *artist, const char *album) {
    char *q = sqlite3_mprintf("INSERT INTO SONG(PATH,NAME,TITLE,ARTIST,ALBUM,IS_CUE,IS_ISO) VALUES('/m/'||(SELECT COUNT(*) FROM SONG),%Q,%Q,%Q,%Q,0,0)", title, title, artist, album);
    run(q);
    sqlite3_free(q);
}
static const mdb_row_t *v[200];
static int first(const char *q, const char *title) {   /* the best song for q, and how many there are */
    int n = mdb_search(q, v, 200);
    if (title && (!n || strcmp(v[0]->title, title))) {
        fprintf(stderr, "\"%s\": %d, first \"%s\", not \"%s\"\n", q, n, n ? v[0]->title : "", title);
        abort();
    }
    return n;
}
static double ms(clock_t c) {
    return (double)(clock() - c) * 1000 / CLOCKS_PER_SEC;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    test_db = argv[1];
    assert(sqlite3_open(test_db, &x) == SQLITE_OK);
    run("CREATE TABLE SONG (ID INTEGER PRIMARY KEY AUTOINCREMENT, PATH TEXT, NAME TEXT, TITLE TEXT, ALBUM TEXT, ARTIST TEXT, GENRE TEXT, DISC INT, TRACK INT, "
        "IS_CUE INT, IS_ISO INT, DURATION BIGINT, TITLE_CODE INT, NAME_CODE INT, ALBUM_CODE INT, ARTIST_CODE INT, GENRE_CODE INT, ALBUM_ARTIST TEXT, ALBUM_ARTIST_CODE INT);");
    song("Midnight City", "M83", "Hurry Up");
    song("Good Night Moon", "Shivaree", "Corner Store");
    song("Nights", "Frank Ocean", "Blonde");
    song("Night", "Zola Jesus", "Stridulum");
    song("Dusk", "The Night Shift", "Late");
    song("Dawn", "Someone", "Night Songs");
    song("Halo", "Beyonc\xC3\xA9", "I Am");
    song("Thunderstruck", "AC/DC", "The Razors Edge");
    song("Nothing Compares 2 U", "Sin\xC3\xA9" "ad O\xE2\x80\x99" "Connor", "I Do Not Want");
    song("Ce nu \xC8\x99tie nimeni", "Subcarpa\xC8\x9Bi", "Satele");
    song("Stra\xC3\x9F" "e", "Bjo\xCC\x88rk, The Night Shift", "\xC3\x86on");          /* the o and its dots as two characters */
    song("\xD0\x93\xD1\x80\xD1\x83\xD0\xBF\xD0\xBF\xD0\xB0", "\xD0\x9A\xD0\xB8\xD0\xBD\xD0\xBE", "x");
    song("\xE5\xAE\x87\xE5\xA4\x9A\xE7\x94\xB0", "Hikaru", "y");
    song("!!!", "What?", "z");
    song("Quiet", "Nightlife", "w");
    song("R.E.M.", "Ariana", "Sweetener");
    assert(mdb_load() == 16);
    /* the order: the word itself, starting with it, a word starting with it, inside a word, by artist, by album */
    assert(first("night", "Night") == 8);
    const char *want[] = { "Night", "Nights", "Good Night Moon", "Midnight City", "Dusk", "Stra\xC3\x9F" "e", "Quiet", "Dawn" };
    for (int i = 0; i < 8; i++) if (strcmp(v[i]->title, want[i])) {
        fprintf(stderr, "%d: %s, not %s\n", i, v[i]->title, want[i]);
        return 1;
    }
    /* what the keyboard can't type */
    assert(first("beyonce", "Halo") == 1);
    assert(first("acdc", "Thunderstruck") == 1 && first("ac dc", "Thunderstruck") == 1 && first("ac/dc", "Thunderstruck") == 1);
    assert(first("sinead oconnor", "Nothing Compares 2 U") == 1 && first("o'connor", "Nothing Compares 2 U") == 1);
    assert(first("subcarpati", NULL) == 1 && first("stie", NULL) == 1);
    assert(first("strasse", NULL) == 1 && first("bjork", NULL) == 1 && first("aeon", NULL) == 1);
    assert(first("\xD0\xBA\xD0\xB8\xD0\xBD\xD0\xBE", NULL) == 1 && first("\xE5\xA4\x9A", NULL) == 1);
    assert(first("rem", "R.E.M.") == 1);
    assert(first("!!!", "!!!") == 1 && first("?", "!!!") == 1);
    /* words from different fields, in any order; all of them are needed */
    assert(first("halo beyonce", "Halo") == 1 && first("blonde nights ocean", "Nights") == 1);
    assert(first("halo ocean", NULL) == 0 && first("zzz", NULL) == 0 && first("", NULL) == 0);
    /* fewer places than songs: the best ones and the full count */
    assert(mdb_search("night", v, 2) == 8 && !strcmp(v[1]->title, "Nights"));
    char a[5][MDB_STR];
    assert(mdb_search_artists("bjork", a, 5) == 1 && !strcmp(a[0], "Bjo\xCC\x88rk"));
    assert(mdb_search_artists("night shift", a, 5) == 1 && mdb_search_artists("shift the", a, 5) == 1);
    assert(mdb_search_artists("halo", a, 5) == 0);
    /* artists: the one with the most songs first, however well the name fits ("The Night Shift" has two, "Nightlife" one) */
    assert(mdb_search_artists("night", a, 5) == 2 && !strcmp(a[0], "The Night Shift") && !strcmp(a[1], "Nightlife"));
    /* a full-size library, and what every search found before is still found */
    run("WITH RECURSIVE c(i) AS (SELECT 0 UNION ALL SELECT i+1 FROM c WHERE i<27999) INSERT INTO SONG(PATH,NAME,TITLE,ARTIST,ALBUM,IS_CUE,IS_ISO)"
        " SELECT '/b/'||i,'n','Song number '||i||' of the long night','Artist '||(i/11),'Album '||(i/7),0,0 FROM c;");
    unsigned rev = mdb_songs_rev();
    assert(mdb_load() == 28016 && mdb_songs_rev() != rev);
    static const char *const Q[] = { "night", "n", "artist 12", "album 3", "number 27", "g n", "-" };
    double worst = 0;
    for (unsigned k = 0; k < sizeof Q / sizeof *Q; k++) {
        int old = 0;
        for (int i = 0; i < g_n; i++) if (strcasestr(g_songs[i].title, Q[k]) || strcasestr(g_songs[i].artist, Q[k]) || strcasestr(g_songs[i].album, Q[k])) old++;
        clock_t c = clock();
        int n = mdb_search(Q[k], v, 80);
        double t = ms(c);
        if (t > worst) worst = t;
        assert(n >= old);
    }
    fprintf(stderr, "28,000 songs: %.0f ms at most\n", worst);
    sqlite3_close(x);
    puts("PASS: search ignores accents and punctuation, finds words in any field and puts the best fits first");
    return 0;
}
