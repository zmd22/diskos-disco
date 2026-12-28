/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Covers, in songs and as pictures of their own. */
#define ARTDEC_INPROC 1
#include "tools/diskos_artdec.c"
#include "broken.h"
static void feed(const char *path, const uint8_t *d, size_t n) {
    static unsigned turn;
    char out[128];
    snprintf(out, sizeof out, "%s/v", br_dir);
    static const char *const made[] = { "v", "c.bmp", "t.bmp", "b.bmp", "v.bgra" };
    for (int i = 0; i < 5; i++) unlink(made[i]);                /* it never writes over a file */
    if (n && d[n - 1] & 1 && !(turn++ & 7)) artdec_inproc("all-soft", path, br_dir);
    else artdec_inproc("roulette", path, out);
}
