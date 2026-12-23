/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The discfw player link (ipc_mpd.c) against a real MPD; see ipc_mpd_test.py. */
#include "../discfw.h"
#include "../ipc.h"
#include "../sqlite3.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void ma_yield(void) {                                      /* Sendspin (ma.c) is not part of this */
}
void ma_send(const char *cmd) {
    (void)cmd;
}
void ui_loop_wake(void) {
}
int mdb_get_peq_readonly(int p, double *m, int *g, int *hz, int *ed, double *q) {
    (void)p, (void)m, (void)g, (void)hz, (void)ed, (void)q;
    return 0;
}
static int g_fail;
static sqlite3 *g_db;
static track_state_t st;

static void check(int ok, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    printf("%s ", ok ? "ok  " : "FAIL");
    vprintf(fmt, ap);
    va_end(ap);
    if (!ok) printf("   [now: '%s' id=%d pos=%ld/%ld %s fav=%d]", st.title, st.pos_id, st.position_ms, st.duration_ms, st.playing_num, st.is_favorite);
    printf("\n");
    fflush(stdout);
    g_fail += !ok;
}
/* wait until `title` plays (its position moves); 1 = yes */
static int plays(const char *title, int ms) {
    long last = -1;
    int moved = 0;
    for (; ms > 0; ms -= 50, usleep(50000)) {
        ipc_get_state(&st);
        if (strcmp(st.title, title)) {
            last = -1;
            moved = 0;
            continue;
        }
        if (last >= 0 && st.position_ms > last) moved++;
        last = st.position_ms;
        if (moved >= 1) return 1;
    }
    return 0;
}
static int still(int ms) {                                 /* nothing moves for a while */
    ipc_get_state(&st);
    long a = st.position_ms;
    usleep((unsigned)ms * 1000);
    ipc_get_state(&st);
    return st.position_ms == a;
}
static void play(int start, int type, const char *name) {
    char f[600];
    snprintf(f, sizeof f, "0100%04X%04X%04X%s", (unsigned)(16 + strlen(name)), (unsigned)start, (unsigned)type, name);
    ipc_send_cmd(f);
}
static int sql_int(const char *sql) {
    sqlite3_stmt *s = NULL;
    int v = -1;
    if (sqlite3_prepare_v2(g_db, sql, -1, &s, NULL) == SQLITE_OK && sqlite3_step(s) == SQLITE_ROW) v = sqlite3_column_int(s, 0);
    sqlite3_finalize(s);
    return v;
}

int main(int argc, char **argv) {
    int restarted = argc > 1 && !strcmp(argv[1], "restarted");
    discfw_databases();
    sqlite3_open(DISCFW_DATA "/fiio/db/song.db", &g_db);
    sqlite3_busy_timeout(g_db, 5000);
    if (argc > 1 && !strcmp(argv[1], "create")) return 0;
    ipc_start();
    for (int i = 0; i < 100 && !ipc_is_ready(); i++) usleep(50000);
    check(ipc_is_ready() && ipc_take_reconnected() && !ipc_take_reconnected() && ipc_generation() == 1, "connects to MPD");
    if (restarted) {
        check(plays("Shuffled", 1) || plays(argv[2], 3000), "after a restart the same song goes on: %s", argv[2]);
        ipc_send_cmd("0201000C0001");
        usleep(700000);
        ipc_get_state(&st);
        check(strcmp(st.title, argv[2]) != 0 && st.pos_id == sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=2"), "Next follows the saved shuffle order");
        return g_fail != 0;
    }
    play(1, 3, "Alpha");
    check(plays("A2", 4000) && st.pos_id == 2 && !strcmp(st.playing_num, "2/3") && st.duration_ms > 7000, "album from its second song, in disc and track order");
    ipc_send_cmd("0201000C0001");
    check(plays("A3", 3000), "Next");
    ipc_send_cmd("0201000C0002");
    ipc_send_cmd("0201000C0002");
    check(plays("A1", 3000), "Previous twice");
    ipc_send_cmd("0201000C0002");
    check(plays("A1", 3000) && st.position_ms < 1500, "Previous on the first song starts it again");
    ipc_send_cmd("0201000C0000");
    usleep(400000);
    check(still(800), "pause");
    ipc_send_cmd("0201000C0000");
    check(plays("A1", 2000), "resume");
    ipc_send_cmd("0201000C0000");
    ipc_send_cmd("0201000C0000");
    check(plays("A1", 2000) && !still(900), "two quick toggles end up playing");
    ipc_send_cmd("0103001000001B58");                      /* 7000 ms */
    usleep(300000);
    ipc_get_state(&st);
    check(st.position_ms >= 7000 && st.position_ms < 7900, "seek");
    check(plays("A2", 3000), "goes on to the next song by itself");
    ipc_send_cmd("0100001000020000");
    check(plays("A3", 3000), "jump inside the queue");
    ipc_send_cmd("0103001000001B58");
    sleep(2);
    check(still(800) && !strcmp(st.title, "A3"), "the album ends and stays on its last song");
    ipc_send_cmd("0201000C0000");
    check(plays("A3", 3000) && st.position_ms < 2500, "Play after the end starts the last song");
    ipc_send_cmd("0102000C0003");
    ipc_send_cmd("0103001000001B58");
    check(plays("A1", 3500), "repeat all wraps to the first song");
    ipc_send_cmd("0102000C0002");
    ipc_send_cmd("0103001000001B58");
    usleep(1800000);
    ipc_get_state(&st);
    check(!strcmp(st.title, "A1") && st.position_ms < 3000 && !still(700), "repeat one");
    ipc_send_cmd("0102000C0004");
    ipc_send_cmd("0103001000001B58");
    sleep(2);
    check(still(700) && !strcmp(st.title, "A1"), "single stops after the song");
    ipc_send_cmd("0102000C0000");

    play(0, 7, "{\"artist\":\"Bea\", \"album\":\"Alpha\"}");
    check(plays("A3", 3000) && !strcmp(st.playing_num, "1/1"), "one artist's songs on an album");
    play(0, 8, "{\"style\":\"Rock\", \"album\":\"Alpha\"}");
    check(plays("A1", 3000) && !strcmp(st.playing_num, "1/2"), "one genre's songs on an album");
    play(0, 2, "Nobody");
    usleep(500000);
    check(plays("A1", 2000), "a list with nothing in it leaves the music alone");
    play(1, 3, "Cue");
    check(plays("C2", 3000) && st.position_ms < 1500 && st.duration_ms > 2500 && st.duration_ms < 3500, "a CUE track: its own position and length");
    check(plays("C3", 4500), "CUE tracks follow each other");
    play(0, 5, "");
    check(plays("Many 0003", 3000), "a playlist keeps the order it was made in");
    ipc_send_cmd("0201000C0001");
    check(plays("A1", 3000), "its second song");

    ipc_send_cmd("0104000C0001");
    usleep(300000);
    ipc_get_state(&st);
    check(st.is_favorite && sql_int("SELECT COUNT(*) FROM MY_LOVE") == 1, "favourite");
    play(sql_int("SELECT ID FROM MY_LOVE"), 6, "");
    check(plays("A1", 3000) && !strcmp(st.playing_num, "1/1"), "favourites, started by the favourite's ID");
    ipc_send_cmd("0104000C0000");
    usleep(300000);
    ipc_get_state(&st);
    check(!st.is_favorite && sql_int("SELECT COUNT(*) FROM MY_LOVE") == 0, "favourite removed");

    play(1500, 2, "Many");
    check(plays("Many 1500", 5000) && !strcmp(st.playing_num, "1501/3000"), "a list of 3000 songs");
    for (int i = 0; i < 30; i++) ipc_send_cmd("0201000C0001");
    check(plays("Many 1530", 8000), "30 quick Nexts");
    ipc_send_cmd("0102000C0001");
    usleep(300000);
    check(plays("Many 1530", 2000), "shuffle on: the song goes on");
    check(sql_int("SELECT COUNT(DISTINCT POS_ID) FROM LIST_SONG_3") == 3000 && sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=1") == 1531,
          "the shuffle has every song once, the current one first");
    ipc_send_cmd("0201000C0001");
    usleep(600000);
    ipc_get_state(&st);
    check(st.pos_id == sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=2"), "Next plays the shuffle order");
    ipc_send_cmd("0201000C0002");
    check(plays("Many 1530", 3000), "and Previous goes back in it");
    ipc_send_cmd("0100001000050000");
    check(plays("Many 0005", 3000), "a jump by list position while shuffled");
    ipc_send_cmd("0102000C0000");
    ipc_send_cmd("0201000C0001");
    check(plays("Many 0006", 3000), "shuffle off: the list order goes on from here");
    play(4, 2, "Many");
    plays("Many 0004", 3000);
    ipc_send_cmd("0102000C0001");
    usleep(500000);
    ipc_get_state(&st);
    printf("RESTART %s\n", st.title);
    return g_fail != 0;
}
