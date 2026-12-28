/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A theme file. */
#include "theme_model.h"
#include "broken.h"
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)path;
    theme_model_t m;
    char err[64];
    if (n && theme_model_parse((const char *)d, (int)n, &m, err, sizeof err) == THEME_OK) theme_model_validate(&m, err, sizeof err);
}
