/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The library's readers: tags and lengths, chapters and narrators, CUE sheets, SACD images. */
#include "scanner.c"
#include "broken.h"
int sd_io_begin(void) { return 1; }
void sd_io_end(void) { }
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)d;
    (void)n;
    const char *ext = strrchr(path, '.');
    if (!strcmp(ext, ".cue")) {
        cue_sheet_t *cs = malloc(sizeof *cs);
        size_t got;
        if (cs) cue_read_sheet(path, cs, &got);
        free(cs);
        return;
    }
    if (!strcmp(ext, ".iso")) {
        iso_disc_t *disc = malloc(sizeof *disc);
        if (disc) iso_parse(path, disc);
        free(disc);
        return;
    }
    char *t = malloc(5 * TAGLEN);
    int track, no, year;
    long long ms;
    tags_from_file(path, strrchr(path, '/') + 1, t, t + TAGLEN, t + 2 * TAGLEN, t + 3 * TAGLEN, t + 4 * TAGLEN, &track, &no, &year, &ms);
    free(t);
    chapter_t *c = malloc(64 * sizeof *c);
    char *who = malloc(64);
    scan_read_chapters(path, c, 64);
    scan_read_narrator(path, who, 64);
    free(c);
    free(who);
}
