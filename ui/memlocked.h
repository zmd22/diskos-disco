/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MEMLOCKED_H
#define MEMLOCKED_H
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifndef PAGETYPE_PATH
#define PAGETYPE_PATH "/proc/pagetypeinfo"
#endif
/* kB that MemFree and MemAvailable count but no program can get. The Disc's kernel (4.4) manages memory in blocks of
 * 16 MB; once a driver has asked for several pages at a bad moment it holds one block back for such requests, until the
 * next restart. Everything else then runs out of memory with 18 MB "free": seen on the Disc as endless re-reading of
 * program code, and as the UI being killed while it decoded a cover. 0 when nothing is held back or it can't be told. */
static inline unsigned long long mem_locked_kb(void) {
    FILE *f = fopen(PAGETYPE_PATH, "r");
    if (!f) return 0;
    char line[512];
    unsigned long long per_block = 0, blocks = 0;
    int col = -1;                                          /* HighAtomic's place among the migrate types */
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "Pages per block: %llu", &per_block) == 1) continue;
        if (!strncmp(line, "Number of blocks type", 21)) {
            int i = 0;
            char *save = NULL;
            for (char *t = strtok_r(line + 21, " \n", &save); t; t = strtok_r(NULL, " \n", &save), i++) if (!strcmp(t, "HighAtomic")) col = i;
            continue;
        }
        char *z = col >= 0 ? strstr(line, "zone") : NULL;
        if (!z) continue;
        char *save = NULL, *t = strtok_r(z + 4, " \n", &save);   /* the zone's name */
        for (int i = 0; t && i <= col; i++) t = strtok_r(NULL, " \n", &save);
        if (t) blocks += strtoull(t, NULL, 10);
    }
    fclose(f);
    return blocks * per_block * 4;
}
#endif
