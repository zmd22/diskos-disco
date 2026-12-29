/* SPDX-License-Identifier: GPL-3.0-or-later */
/* wttr.in's answers. */
#include "broken.h"
static const uint8_t *answer;
static size_t answer_n;
static FILE *no_popen(const char *cmd, const char *mode) {
    (void)cmd;
    return answer_n ? fmemopen((void *)answer, answer_n, mode) : NULL;
}
#define popen no_popen
#define pclose fclose
#include "../../weather.c"
static void feed(const char *path, const uint8_t *d, size_t n) {
    answer = d;
    answer_n = n;
    if (strstr(path, ".json")) forecast_thread(NULL);
    else weather_thread(NULL);
}
