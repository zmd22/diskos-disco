/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A Navidrome server's answers in Disc Shelf. */
#include "discshelf/json.c"
#include "broken.h"
atomic_int ds_stopping, ds_abort_job;
static int take(const item_t *i, void *ctx) {
    (void)ctx;
    return i->id[0] != 1;
}
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)d;
    (void)n;
    ds_parse_response(path, take, NULL);
}
