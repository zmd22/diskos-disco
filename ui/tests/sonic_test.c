/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Smart Playlists (sonic.c) with a library and a stand-in for diskos-sonic: see sonic_test.py.
 * Built twice: with -DFAKE_HELPER it is the helper (a song file holds its 23 numbers, or "crash", "bad", "slow"). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#ifdef FAKE_HELPER
int main(int argc, char **argv) {
    char line[2000];
    FILE *log = fopen(LOG, "a");
    fprintf(log, "start");
    for (int i = 1; i < argc; i++) fprintf(log, " %s", argv[i]);
    fprintf(log, "\n");
    fflush(log);
    setvbuf(stdout, NULL, _IOLBF, 0);
    while (fgets(line, sizeof line, stdin)) {
        int id, at = 0;
        sscanf(line, "%d\t%*d\t%*d\t%n", &id, &at);
        line[strcspn(line, "\n")] = 0;
        fprintf(log, "song %d\n", id);
        fflush(log);
        char buf[600] = "";
        FILE *f = fopen(line + at, "r");
        if (f) {
            (void)!fread(buf, 1, sizeof buf - 1, f);
            fclose(f);
        }
        if (!strncmp(buf, "crash", 5)) abort();
        if (!strncmp(buf, "slow", 4)) sleep(30);
        if (!f || !strncmp(buf, "bad", 3)) {
            printf("no\t%d\tunreadable\n", id);
            continue;
        }
        usleep(2000);
        printf("ok\t%d\t30\t5\t", id);
        char *p = buf;
        for (int i = 0; i < 23; i++) {
            float v = strtof(p, &p);
            unsigned char b[4];
            memcpy(b, &v, 4);
            printf("%02x%02x%02x%02x", b[0], b[1], b[2], b[3]);
        }
        printf("\n");
    }
    return 0;
}
#else
#include "../sonic.h"
#include "../monotime.h"
static int g_cfg[8] = { 1, 0, 0, 0, 0 };          /* on, paused, charging only, speed, length, follow */
int cfg_get_int(const char *k, int d) {
    return !strcmp(k, "smart_on") ? g_cfg[0] : !strcmp(k, "smart_pause") ? g_cfg[1] : !strcmp(k, "smart_charging") ? g_cfg[2] :
           !strcmp(k, "smart_speed") ? g_cfg[3] : !strcmp(k, "smart_len") ? g_cfg[4] : !strcmp(k, "smart_follow") ? g_cfg[5] : d;
}
int cfg_set_int(const char *k, int v) {
    if (!strcmp(k, "smart_pause")) g_cfg[1] = v;
    return 0;
}
static int g_scanning;
int scanner_active(void) {
    return g_scanning;
}
int mdb_load_busy(void) {
    return 0;
}
int mdb_song_multi(const char *p) {
    (void)p;
    return 0;
}
const char *tr(const char *s) {
    return s;
}
static void show(const char *what) {
    sonic_status_t s;
    char a[80], b[120];
    sonic_status(&s);
    sonic_status_text(a, sizeof a, b, sizeof b);
    printf("%s|%d|%d|%d|%d|%s|%s\n", what, s.state, s.done, s.total, s.unreadable, a, b);
    fflush(stdout);
}
/* commands: "cfg I V", "tick CARD PLUGGED OTHER", "until STATE MS", "atleast DONE MS", "scan V", "stop", "show", "pick KIND ID WANT", "sleep MS" */
int main(void) {
    char c[100];
    while (fgets(c, sizeof c, stdin)) {
        int a = 0, b = 0, d = 0;
        char w[20] = "";
        sscanf(c, "%19s %d %d %d", w, &a, &b, &d);
        if (!strcmp(w, "cfg")) g_cfg[a] = b;
        else if (!strcmp(w, "tick")) sonic_tick(a, b, d);
        else if (!strcmp(w, "scan")) g_scanning = a;
        else if (!strcmp(w, "stop")) sonic_stop();
        else if (!strcmp(w, "sleep")) usleep((unsigned)a * 1000);
        else if (!strcmp(w, "show")) show("show");
        else if (!strcmp(w, "until") || !strcmp(w, "atleast")) {
            sonic_status_t s;
            long long t = mono_ms();
            do {
                usleep(1000);
                sonic_status(&s);
            } while ((w[0] == 'u' ? s.state != a : s.done < a) && mono_ms() - t < b);
            show(w);
        } else if (!strcmp(w, "pick")) {
            int ids[128], ends[128];
            printf("pick|%d", sonic_pick_start(a, b, d));
            while (sonic_pick_state() == PICK_BUSY) usleep(1000);
            printf("|%d|", sonic_pick_state());
            int *songs = sonic_pick_songs(ends), n = sonic_pick_take(ids, 128);
            for (int i = 0; i < n; i++) printf("%d ", ids[i]);
            printf("|");
            for (int i = 0, k = 0; songs && i < n; i++) for (; k < ends[i]; k++) printf("%d%s", songs[k], k + 1 < ends[i] ? "," : " ");
            free(songs);
            printf("\n");
            fflush(stdout);
        }
    }
    return 0;
}
#endif
