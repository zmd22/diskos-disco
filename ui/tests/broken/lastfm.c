/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Last.fm's answers. */
#include "../../lastfm.c"
#include "broken.h"
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)path;
    lfm_api_response_t r;
    lfm_parse_response((const char *)d, n, &r);
}
