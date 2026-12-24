/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Listening Stats' recorder: what counts as one play, and for how long.
 * gcc -DSTATS_RECORDER_ONLY -I. tests/stats_record_test.c -o /tmp/t && /tmp/t   (in ui/) */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static long long fake_ms = 1000;
static long long fake_mono(void) {
    return fake_ms;
}
#define mono_ms real_mono_ms
#include "../monotime.h"
#undef mono_ms
#define mono_ms fake_mono
#include "../stats.c"
static struct {
    char title[160];
    int ms;
} L[32];
static int n;
void mdb_log_play(const char *path, const char *title, const char *artist, const char *album, long long at, int ms) {
    (void)path;
    (void)artist;
    (void)album;
    assert(at > 1600000000LL);
    snprintf(L[n].title, sizeof L[n].title, "%s", title);
    L[n++].ms = ms;
}
int mdb_is_book_path(const char *p) {
    return strstr(p, ".m4b") != NULL;
}
static track_state_t st;
static void song(const char *path, const char *title, long dur) {
    snprintf(st.path, sizeof st.path, "%s", path);
    snprintf(st.title, sizeof st.title, "%s", title);
    st.have_track = 1;
    st.duration_ms = dur;
    st.position_ms = 0;
}
static void run(int ms, int playing) {                 /* the main loop, every 100 ms */
    for (int t = 0; t < ms; t += 100) {
        stats_tick(&st, playing);
        fake_ms += 100;
        if (playing) st.position_ms += 100;
    }
    stats_tick(&st, playing);
}
static void none(void) {
    st.have_track = 0;
    stats_tick(&st, 0);
}
static void expect(int count, const char *title, int ms) {
    assert(n == count);
    if (count) {
        assert(!strcmp(L[count - 1].title, title));
        assert(L[count - 1].ms > ms - 400 && L[count - 1].ms < ms + 400);
    }
}
int main(void) {
    song("/a.flac", "A", 200000);
    run(29000, 1);
    none();
    expect(0, "", 0);                                  /* under 30 s */
    song("/a.flac", "A", 200000);
    run(40000, 1);
    run(60000, 0);                                     /* a pause adds nothing */
    st.position_ms = 150000;                           /* nor does a jump, playing or paused */
    run(10000, 1);
    song("/b.flac", "B", 20000);
    run(100, 1);
    expect(1, "A", 50000);
    run(19000, 1);                                     /* most of a short one */
    song("/b.flac", "B", 20000);                       /* Repeat One: the same song from its start */
    run(19900, 1);
    expect(2, "B", 19000);
    none();
    expect(3, "B", 19900);
    /* a CUE sheet: one file, the position starts again with each track; MPD's position may lag behind the title */
    song("/album.flac", "One", 100000);
    run(60000, 1);
    snprintf(st.title, sizeof st.title, "Two");
    run(200, 1);
    expect(3, "B", 19900);
    song("/album.flac", "Two", 100000);
    run(70000, 1);
    expect(4, "One", 60200);
    song("/album.flac", "Three", 100000);
    run(1000, 1);
    expect(5, "Two", 70000);
    none();
    /* tags corrected while it plays: still one play */
    song("/c.flac", "c.flac", 100000);
    run(40000, 1);
    snprintf(st.title, sizeof st.title, "C");
    run(40000, 1);
    none();
    expect(6, "c.flac", 80000);
    /* the power key held and let go: logged once */
    song("/d.flac", "D", 100000);
    run(40000, 1);
    stats_flush();
    expect(7, "D", 40000);
    run(40000, 1);
    stats_flush();
    none();
    expect(7, "D", 40000);
    song("/d.flac", "D", 100000);                      /* flushed too early to count: it goes on counting */
    run(20000, 1);
    stats_flush();
    run(20000, 1);
    none();
    expect(8, "D", 40000);
    /* the loop stood still (an app had the screen) while the song went on */
    song("/e.flac", "E", 300000);
    run(1000, 1);
    fake_ms += 90000;
    st.position_ms += 90000;
    run(1000, 1);
    none();
    expect(9, "E", 92000);
    song("/book.m4b", "Book", 300000);
    run(60000, 1);
    none();
    expect(9, "E", 92000);
    puts("PASS: Listening Stats recorder: 30 s rule, pauses, seeks, repeats, CUE tracks, tag fixes, early flush, stalled loop, audiobooks");
    return 0;
}
