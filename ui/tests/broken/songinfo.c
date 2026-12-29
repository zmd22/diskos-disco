/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Song Info reads the format from the song's header. */
#include "../../songinfo.c"
#include "broken.h"
int mdb_song_genre(const char *path, int track, char *out, int cap) { (void)path; (void)track; if (cap) out[0] = 0; return 0; }
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)d;
    (void)n;
    si_tech_t t;
    si_probe(path, 0, &t);
}
