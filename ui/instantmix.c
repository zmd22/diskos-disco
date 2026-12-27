/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Instant Mix: a "Like This Song" list from the song in the player, in one tap from the song's menu. The song itself goes on;
 * the list takes the place of what would have come after it. Offered only while Smart Playlists are on. */
#include "ipc.h"
#include "musicdb.h"
#include "screens.h"
#include "sonic.h"
#include <stdio.h>
#include <stdlib.h>

static lv_timer_t *g_tm;                            /* while the songs are being found */

int instant_mix_shown(void) {
    return sonic_enabled();
}
int instant_mix_busy(void) {
    return g_tm != NULL;
}
static int now_playing(void) {                      /* SONG.ID, 0 = nothing, or not from the library */
    track_state_t st;
    ipc_get_state(&st);
    return st.have_track ? mdb_song_id_playing(st.path, st.pos_id) : 0;
}
static void start(const int *ids, int n) {          /* ids: the song the mix was made from first */
    int now = now_playing(), m = 1;
    if (now <= 0) now = ids[0];
    int seed = ids[0], *list = malloc((size_t)(n + 1) * sizeof *list);
    if (!list) {
        ui_toast(sonic_pick_error(PICK_FAILED));
        return;
    }
    list[0] = now;
    for (int i = 0; i < n; i++) if (ids[i] != now && ids[i] != seed) list[m++] = ids[i];   /* another song by now: the mix follows that one */
    mdb_plan_t plan = { .list_type = 5, .ids = list, .count = m };
    int mode = ui_play_mode_now();
    int ok = ui_follow_plan(&plan, now);            /* (says so itself when it can't) */
    mdb_plan_free(&plan);
    if (!ok) return;
    char t[80];
    if (mode == 2) snprintf(t, sizeof t, "Instant Mix is ready, but Repeat One is on");
    else if (mode == 4) snprintf(t, sizeof t, "Instant Mix is ready, but Single is on");
    else snprintf(t, sizeof t, "Instant Mix: %d songs up next", m - 1);
    ui_toast(t);
}
static void tick(lv_timer_t *t) {
    (void)t;
    int s = sonic_pick_state(), ids[128];
    if (s == PICK_BUSY) return;
    lv_timer_delete(g_tm);
    g_tm = NULL;
    int n = sonic_pick_take(ids, 128);
    if (s == PICK_READY && n > 1) start(ids, n);
    else ui_toast(sonic_pick_error(s == PICK_READY ? PICK_FEW : s));
}
void instant_mix(void) {
    int id = now_playing();
    if (g_tm) {
        ui_toast("Still finding songs");
        return;
    }
    if (id <= 0) {
        track_state_t st;
        ipc_get_state(&st);
        ui_toast(st.have_track ? sonic_pick_error(PICK_NO_SONG) : "Play a song first");
        return;
    }
    if (sonic_pick_state() != PICK_BUSY) (void)sonic_pick_take(NULL, 0);   /* a result nobody waited for */
    if (!sonic_pick_start(SONIC_LIKE, id, sonic_count())) {
        ui_toast("Still finding songs");
        return;
    }
    ui_toast("Finding songs...");
    g_tm = lv_timer_create(tick, 150, NULL);
}
