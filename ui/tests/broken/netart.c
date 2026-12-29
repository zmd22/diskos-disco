/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The iTunes search's answer: whatever it says, only a harmless address may reach the shell. */
#include "broken.h"
static const uint8_t *answer;
static size_t answer_n;
static FILE *no_popen(const char *cmd, const char *mode) {
    (void)cmd;
    return answer_n ? fmemopen((void *)answer, answer_n, mode) : NULL;
}
#define popen no_popen
#define pclose fclose
#include "../../netart.c"
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)path;
    answer = d;
    answer_n = n;
    na_job_t j;
    memset(&j, 0, sizeof j);
    strcpy(j.artist, "Artist");
    strcpy(j.album, "Album");
    strcpy(j.title, "Song");
    char *url = malloc(600);
    if (search(&j, 1, "US", url, 600) > 0 && strpbrk(url, "'\"`$;|<> \\")) abort();
    search(&j, 0, "US", url, 600);
    free(url);
}
