/* SPDX-License-Identifier: GPL-3.0-or-later */
/* An app's icon. */
#include "../../appicon.c"
#include "broken.h"
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)d;
    (void)n;
    free(bmp_load(path, 44));
}
