/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "applist.h"
#include "screens.h"
#include "discshelf.h"
#include <string.h>

static const app_def_t APPS[] = {   /* in the order All apps lists them */
    { "boomshine", "Boomshine", "One tap. A chain reaction.", "One spark. Catch them all.", "Play",
      APP_BUILTIN_BOOMSHINE, "@boom", NULL, NULL },
    { "songsphere", "SongSphere", "Find your mood.", "Place songs. Play a feeling.", "Open",
      APP_BUILTIN_SPHERE, "@sphere", sphere_ui_open, sphere_ui_enabled },
    { "album-roulette", "Album Roulette", "Let chance choose.", "Rediscover an album.", "I feel lucky!",
      APP_BUILTIN_ROULETTE, "@vinyl", roulette_spin_open, NULL },
    { "builtin:stats", "Listening Stats", "Your music, in numbers.", "See what moves you.", "Show me",
      APP_BUILTIN_STATS, "@stats", stats_open, NULL },
    { "cat-dash", "Cat Dash", "Run, cat, run!", "Tap to jump.\nSwipe down to duck.", "Play",
      APP_BUILTIN_RUNNER, "@cat", runner_open, NULL },
    { "disc-shelf", "Disc Shelf", "Your music, to go.", "From Navidrome or\na shared folder.", "Open",
      APP_BUILTIN_SHELF, "@shelf", discshelf_open, NULL },
};
#define NAPPS ((int)(sizeof APPS / sizeof APPS[0]))

int app_builtin_count(void) {
    return NAPPS;
}
const app_def_t *app_builtin_get(int i) {
    return i >= 0 && i < NAPPS ? &APPS[i] : NULL;
}
const app_def_t *app_builtin_find(const char *s) {
    for (int i = 0; s && i < NAPPS; i++) if (!strcmp(APPS[i].exec, s) || !strcmp(APPS[i].key, s)) return &APPS[i];
    return NULL;
}
int app_builtin_land(const char *exec) {
    const app_def_t *a = app_builtin_find(exec);
    if (!a) return 0;
    if (a->enabled && !a->enabled()) {
        ui_toast("SongSphere is off: Settings > Playback");
        return 1;
    }
    if (!strcmp(a->exec, APP_BUILTIN_ROULETTE)) screen_show(SCR_ROULETTE);   /* its landing screen can also be a menu section */
    else applanding_show(a->name, a->tagline, a->about, a->button, a->exec, a->icon);
    return 1;
}
/* the menus' entries */
void boomshine_landing(void) {
    app_builtin_land(APP_BUILTIN_BOOMSHINE);
}
void stats_landing(void) {
    app_builtin_land(APP_BUILTIN_STATS);
}
void sphere_ui_landing(void) {
    app_builtin_land(APP_BUILTIN_SPHERE);
}
void discshelf_landing(void) {
    app_builtin_land(APP_BUILTIN_SHELF);
}
