/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Lyrics: beside the song, inside it, and lrclib.net's answer. */
#include "broken.h"
static const uint8_t *answer;
static size_t answer_n;
static FILE *no_popen(const char *cmd, const char *mode) {
    (void)cmd;
    return answer_n ? fmemopen((void *)answer, answer_n, mode) : NULL;
}
#define popen no_popen
#define pclose fclose
#include "../../lyrics.c"
int sd_io_begin(void) { return 1; }
void sd_io_end(void) { }
static void feed(const char *path, const uint8_t *d, size_t n) {
    int json = strstr(path, ".json") != NULL, lrc = strstr(path, ".lrc") != NULL;
    answer = json ? d : NULL;
    answer_n = json ? n : 0;
    ly_job_t *j = calloc(1, sizeof *j);
    snprintf(j->path, sizeof j->path, "%s", path);
    if (json) j->path[0] = 0;
    if (lrc) strcpy(strrchr(j->path, '.'), ".mp3");
    snprintf(j->title, sizeof j->title, "t");
    j->online = json;
    lyrics_thread(j);
    lyr_line_t *l = malloc(64 * sizeof *l);
    timed_parse(g_lbuf, l, 64);
    if (!json) lyrics_timed_load(lrc ? "/f.mp3" : path, l, 64);
    free(l);
}
