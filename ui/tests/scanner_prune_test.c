/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Deleted songs leave the library even when macOS has written .fseventsd to the card, and a stray
 * non-audio row (a "x.flac.asd" from an older scanner) is pruned too. Runs the real scanner on a temp dir.
 * Run: make -C tests scanner_prune_test && tests/scanner_prune_test */
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#define SCAN_ROOT "/tmp/diskos-prune-test/card"
#define DB_PATH   "/tmp/diskos-prune-test/song.db"
int sd_io_begin(void){ return 1; }
void sd_io_end(void){}
#include "../scanner.c"

static void touch(const char *path){ FILE *f = fopen(path, "w"); assert(f); fputs("x", f); fclose(f); }
static int count(sqlite3 *d, const char *sql){
    sqlite3_stmt *s; assert(sqlite3_prepare_v2(d, sql, -1, &s, NULL) == SQLITE_OK);
    assert(sqlite3_step(s) == SQLITE_ROW); int n = sqlite3_column_int(s, 0); sqlite3_finalize(s); return n;
}
static void scan(void){
    assert(scanner_start() == 0);
    while(scanner_active()) usleep(10000);
    assert(scanner_outcome() == SCAN_OUT_COMMITTED);
}
int main(void){
    assert(system("rm -rf /tmp/diskos-prune-test && mkdir -p " SCAN_ROOT "/.fseventsd " SCAN_ROOT "/A") == 0);
    touch(SCAN_ROOT "/.fseventsd/fseventsd-uuid");
    touch(SCAN_ROOT "/A/keep.flac");
    touch(SCAN_ROOT "/A/gone.flac");
    scan();
    sqlite3 *d; assert(sqlite3_open(DB_PATH, &d) == SQLITE_OK);
    assert(count(d, "SELECT COUNT(*) FROM SONG;") == 2);
    /* a .wv the scanner skips but an older firmware listed: still on the card, so its row stays */
    touch(SCAN_ROOT "/A/live.wv");
    assert(sqlite3_exec(d, "INSERT INTO SONG(PATH,TITLE) VALUES('" SCAN_ROOT "/A/live.wv','kept');", 0, 0, 0) == SQLITE_OK);
    /* a row an older scanner wrote for a non-audio file, plus a playlist row that must survive */
    assert(sqlite3_exec(d, "INSERT INTO SONG(PATH,TITLE) VALUES('" SCAN_ROOT "/A/track.flac.asd','stale');"
                           "CREATE TABLE IF NOT EXISTS CUSTOM_PLAYLIST(ID INTEGER, PATH TEXT);"
                           "INSERT INTO CUSTOM_PLAYLIST VALUES(1,'" SCAN_ROOT "/A/keep.flac');", 0, 0, 0) == SQLITE_OK);
    assert(unlink(SCAN_ROOT "/A/gone.flac") == 0);
    scan();
    assert(count(d, "SELECT COUNT(*) FROM SONG WHERE PATH LIKE '%keep.flac';") == 1);
    assert(count(d, "SELECT COUNT(*) FROM SONG WHERE PATH LIKE '%gone.flac';") == 0);
    assert(count(d, "SELECT COUNT(*) FROM SONG WHERE PATH LIKE '%.asd';") == 0);
    assert(count(d, "SELECT COUNT(*) FROM SONG WHERE PATH LIKE '%live.wv';") == 1);
    assert(count(d, "SELECT COUNT(*) FROM CUSTOM_PLAYLIST;") == 1);
    sqlite3_close(d);
    puts("PASS: deleted song and stray .asd row pruned with .fseventsd on the card; present .wv row and playlists kept");
    return 0;
}
