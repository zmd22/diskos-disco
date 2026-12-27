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
int ma_send_unlimited(void) {                              /* nor is Sendspin Out (ma_send.c) */
    return 0;
}
void ma_send_volume_seen(void) {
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

static int g_uid;
/* hand over up to three waiting songs by title ("Cue" = the second track of the CUE file, a path = that file) */
static void qset(const char *a, const char *b, const char *c) {
    const char *t[3] = { a, b, c };
    ipc_qsong_t q[3];
    int n = 0;
    for (int i = 0; i < 3; i++) if (t[i]) {
        sqlite3_stmt *s = NULL;
        int cue = !strcmp(t[i], "Cue");
        memset(&q[n], 0, sizeof q[n]);
        sqlite3_prepare_v2(g_db, "SELECT PATH,TRACK,IS_CUE FROM SONG WHERE TITLE=?;", -1, &s, NULL);
        sqlite3_bind_text(s, 1, cue ? "C2" : t[i], -1, SQLITE_STATIC);
        if (sqlite3_step(s) == SQLITE_ROW) {
            snprintf(q[n].path, sizeof q[n].path, "%s", (const char *)sqlite3_column_text(s, 0));
            q[n].track = sqlite3_column_int(s, 1);
            q[n].cue = sqlite3_column_int(s, 2);
        } else snprintf(q[n].path, sizeof q[n].path, "%s", t[i]);
        sqlite3_finalize(s);
        q[n++].uid = ++g_uid;
    }
    ipc_queue_set(q, n);
}
static void seek_end(void) {
    usleep(300000);
    ipc_send_cmd("0103001000001B58");
}

int main(int argc, char **argv) {
    char dir[300];
    int restarted = argc > 1 && !strcmp(argv[1], "restarted");
    discfw_databases();
    sqlite3_open(DISCFW_DATA "/fiio/db/song.db", &g_db);
    sqlite3_busy_timeout(g_db, 5000);
    if (argc > 1 && !strcmp(argv[1], "create")) return 0;
    ipc_start();
    for (int i = 0; i < 100 && !ipc_is_ready(); i++) usleep(50000);
    check(ipc_is_ready() && ipc_take_reconnected() && !ipc_take_reconnected() && ipc_generation() == 1, "connects to MPD");
    if (argc > 1 && !strcmp(argv[1], "requeued")) {          /* restarted while a queued song played */
        check(plays("Many 0009", 3000) && st.queued, "after a restart the queued song goes on");
        qset("Many 0011", NULL, NULL);
        ipc_send_cmd("0201000C0001");
        check(plays("Many 0011", 3000), "then what was still waiting");
        ipc_send_cmd("0201000C0001");
        check(plays("A2", 3000) && st.pos_id == 2, "then the list");
        return g_fail != 0;
    }
    if (argc > 1 && !strcmp(argv[1], "queued")) {
        ipc_send_cmd("0102000C0000");
        play(0, 3, "Alpha");
        plays("A1", 3000);
        qset("Many 0009", "Many 0011", NULL);
        ipc_send_cmd("0201000C0001");
        check(plays("Many 0009", 3000), "a queued song plays");
        usleep(300000);
        return g_fail != 0;
    }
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
    ipc_send_cmd("0103001000001F40");                      /* 8000 ms, its whole length */
    usleep(300000);
    ipc_get_state(&st);
    check(!strcmp(st.title, "A1") && st.position_ms >= 7000 && st.position_ms < 7900, "a seek to the end plays the last second");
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

    snprintf(dir, sizeof dir, "%s/card/It's_1%%", DISCFW_DATA);
    play(1, 4, dir);
    check(plays("F2", 3000) && !strcmp(st.playing_num, "2/3"), "a folder from its second file, in file name order, without the folders in it");
    ipc_send_cmd("0201000C0001");
    check(plays("F3", 3000), "Next stays in the folder");
    ipc_send_cmd("0102000C0003");
    ipc_send_cmd("0201000C0001");
    check(plays("F1", 3000), "Repeat All starts the folder again");
    ipc_send_cmd("0102000C0000");
    play(0, 5, "");
    plays("Many 0003", 3000);
    ipc_send_cmd("0201000C0001");
    plays("A1", 3000);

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
    /* ---- the user's queue */
    ipc_send_cmd("0102000C0000");
    play(0, 3, "Alpha");
    check(plays("A1", 3000), "queue: an album plays");
    qset("Many 0007", "Many 0009", NULL);
    seek_end();
    check(plays("Many 0007", 3500) && st.queued == 1 && st.pos_id == 0 && st.list_id == 1, "queue: the first queued song follows the current one");
    check(ipc_queue_took() == 1, "queue: and is reported as started");
    seek_end();
    check(plays("Many 0009", 3500) && st.queued == 2, "queue: then the second");
    seek_end();
    check(plays("A2", 3500) && !st.queued && st.pos_id == 2, "queue: then the album goes on where it was");
    qset("Many 0007", "Many 0007", NULL);
    ipc_send_cmd("0201000C0001");
    check(plays("Many 0007", 3000), "queue: Next plays it");
    ipc_send_cmd("0201000C0001");
    check(plays("Many 0007", 3000) && st.queued == 4 && st.position_ms < 1500, "queue: the same song twice plays twice");
    ipc_send_cmd("0201000C0002");
    check(plays("A2", 3000), "queue: Previous goes back to the album's song");
    qset("Many 0007", "Many 0008", "Many 0009");
    for (int i = 0; i < 4; i++) ipc_send_cmd("0201000C0001");
    check(plays("A3", 3000), "queue: four quick Nexts pass three queued songs");
    qset("Many 0007", NULL, NULL);
    seek_end();
    check(plays("Many 0007", 3500), "queue: it also plays after the album's last song");
    seek_end();
    sleep(2);
    check(still(700) && !strcmp(st.title, "A3"), "queue: and then playback ends");
    ipc_send_cmd("0100001000000000");
    plays("A1", 3000);
    ipc_send_cmd("0102000C0002");
    qset("Many 0008", NULL, NULL);
    seek_end();
    check(plays("Many 0008", 3500), "queue: with Repeat One it still gets its turn");
    seek_end();
    check(plays("A1", 3500) && !st.queued, "queue: then the repeated song comes back");
    seek_end();
    usleep(1800000);
    check(plays("A1", 2000) && st.position_ms < 4000, "queue: and repeats again");
    ipc_send_cmd("0102000C0004");
    qset("Many 0008", NULL, NULL);
    seek_end();
    check(plays("Many 0008", 3500), "queue: with Single it plays after the song");
    seek_end();
    sleep(2);
    check(still(700), "queue: and then it stops");
    ipc_send_cmd("0102000C0003");
    play(2, 3, "Alpha");
    plays("A3", 3000);
    qset("Many 0008", NULL, NULL);
    seek_end();
    plays("Many 0008", 3500);
    seek_end();
    check(plays("A1", 3500), "queue: Repeat All starts the album again after it");
    ipc_send_cmd("0102000C0001");
    play(0, 2, "Many");
    plays("Many 0000", 5000);
    int second = sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=2"), sum = sql_int("SELECT SUM(ID*(POS_ID%97)) FROM LIST_SONG_3");
    qset("A1", "/nowhere/gone.wav", "A2");
    seek_end();
    check(plays("A1", 3500), "queue: with Shuffle it plays next");
    seek_end();
    check(plays("A2", 3500) && ipc_queue_took() == g_uid, "queue: a missing file is passed over");
    qset("Cue", NULL, NULL);
    seek_end();
    check(plays("C2", 3500) && st.duration_ms > 2500 && st.duration_ms < 3500, "queue: one track of a CUE file");
    for (int i = 0; i < 80 && st.queued; i++, usleep(50000)) ipc_get_state(&st);
    check(st.pos_id == second && sum == sql_int("SELECT SUM(ID*(POS_ID%97)) FROM LIST_SONG_3"), "queue: the same shuffle goes on with its next song");
    ipc_send_cmd("0102000C0000");
    play(0, 3, "Alpha");
    plays("A1", 3000);
    qset("Many 0001", "Many 0002", "Many 0003");
    usleep(200000);
    qset("Many 0004", NULL, NULL);
    seek_end();
    check(plays("Many 0004", 3500), "queue: a changed queue replaces the old one");
    ipc_send_cmd("0104000C0001");
    usleep(300000);
    ipc_get_state(&st);
    check(st.is_favorite && sql_int("SELECT COUNT(*) FROM MY_LOVE WHERE TITLE='Many 0004'") == 1, "queue: a queued song as a favourite");
    ipc_send_cmd("0104000C0000");
    qset("Many 0001", "Many 0002", "Many 0003");
    ipc_queue_play(g_uid - 1);
    check(plays("Many 0002", 3000), "queue: a tap plays that one");
    ipc_send_cmd("0201000C0001");
    check(plays("Many 0003", 3000), "queue: the rest follows it");
    qset(NULL, NULL, NULL);
    ipc_send_cmd("0201000C0001");
    check(plays("A2", 3000), "queue: and then the album");

    /* ---- Mix: a new list goes on behind the song that plays (the reserved slot holds Many 0003, A1, Many 0001) */
    unsigned rev = ipc_list_rev();
    play(2, 3, "Alpha");
    plays("A3", 3000);
    ipc_send_cmd("0201000C0002");
    ipc_send_cmd("0201000C0002");
    plays("A1", 3000);
    sleep(2);
    ipc_get_state(&st);
    long at = st.position_ms;
    unsigned seq = st.path_seq;
    ipc_list_follow(1);
    usleep(500000);
    ipc_get_state(&st);
    check(!strcmp(st.title, "A1") && st.position_ms >= at && st.position_ms < at + 1500 && st.path_seq == seq, "mix: the song goes on untouched");
    check(st.pos_id == 2 && !strcmp(st.playing_num, "2/3") && ipc_list_rev() == rev + 1, "mix: and is part of the new list");
    ipc_send_cmd("0201000C0001");
    check(plays("Many 0001", 3000), "mix: Next plays its next song");
    ipc_send_cmd("0201000C0002");
    check(plays("A1", 3000), "mix: and Previous goes back");
    play(0, 3, "Alpha");
    plays("A1", 3000);
    qset("Many 0007", NULL, NULL);
    ipc_list_follow(1);
    seek_end();
    check(plays("Many 0007", 3500), "mix: a waiting song still plays first");
    seek_end();
    check(plays("Many 0001", 3500), "mix: then the mix, by itself");
    qset("Many 0003", NULL, NULL);
    ipc_send_cmd("0201000C0001");
    check(plays("Many 0003", 3000) && st.queued, "mix: from a queued song");
    seq = st.path_seq;
    ipc_list_follow(0);
    usleep(500000);
    check(plays("Many 0003", 1000) && !st.queued && st.pos_id == 1 && st.path_seq == seq, "mix: that song goes on as the list's own");
    ipc_send_cmd("0102000C0001");
    play(5, 2, "Many");
    plays("Many 0005", 3000);
    ipc_list_follow(0);
    check(plays("Many 0003", 3000) && sql_int("SELECT COUNT(*) FROM LIST_SONG_3") == 3 && sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=1") == 1,
          "mix: another song has started since: the list starts with its own, shuffled");
    int then = sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=2");
    ipc_list_follow(0);
    usleep(300000);
    then = sql_int("SELECT POS_ID FROM LIST_SONG_3 WHERE ID=2");
    seek_end();
    check(plays(then == 2 ? "A1" : "Many 0001", 3500), "mix: with Shuffle the next song is the new shuffle's");
    ipc_send_cmd("0102000C0000");
    play(0, 3, "Alpha");
    plays("A1", 3000);
    ipc_send_cmd("0201000C0000");
    usleep(300000);
    ipc_list_follow(1);
    usleep(300000);
    check(still(700) && !strcmp(st.title, "A1") && st.pos_id == 2, "mix: a paused song stays paused");
    ipc_send_cmd("0201000C0000");
    check(plays("A1", 2000), "mix: and goes on");
    ipc_send_cmd("0201000C0001");
    plays("Many 0001", 3000);
    seek_end();
    sleep(2);
    check(still(500), "mix: the list ends");
    ipc_list_follow(2);
    usleep(300000);
    ipc_send_cmd("0201000C0000");
    check(plays("Many 0001", 3000) && st.position_ms < 2500, "mix: after the end Play starts it");

    play(4, 2, "Many");
    plays("Many 0004", 3000);
    ipc_send_cmd("0102000C0001");
    usleep(500000);
    ipc_get_state(&st);
    printf("RESTART %s\n", st.title);
    return g_fail != 0;
}
