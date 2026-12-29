/* SPDX-License-Identifier: GPL-3.0-or-later */
/* "Add lyrics & artwork": it writes into songs, so a damaged one must stay as it is or keep its sound. */
#define TAGFIX_HOST_TEST 1
#include "../../tagfix.c"
#include "broken.h"
int sd_io_begin(void) { return 1; }
void sd_io_end(void) { }
int sd_write_begin(void) { return 1; }
void sd_write_end(void) { }
static void feed(const char *path, const uint8_t *d, size_t n) {
    static const uint8_t jpg[] = { 0xFF, 0xD8, 0xFF, 0xC0, 0, 11, 8, 2, 88, 2, 88, 1, 1, 0x11, 0, 0xFF, 0xD9 };
    if (strstr(path, ".json")) {
        char *out = malloc(4096);
        tf_json_str((const char *)d, "syncedLyrics", out, 4096);
        tf_json_str((const char *)d, "artworkUrl100", out, 64);
        free(out);
        return;
    }
    if (strstr(path, ".jpg")) {
        int w, h;
        jpeg_dims(d, n, &w, &h);
        return;
    }
    unlink("f.lrc");                                    /* the lyrics it wrote for the last one: they'd keep it from touching this one */
    int rc = tagfix_apply(path, "[00:01.00]one\n[00:02.00]two\n", jpg, sizeof jpg);
    uint8_t *now = NULL;
    size_t len = 0;
    if (rc < 0 && (read_file(path, &now, &len, 1 << 21) || len != n || memcmp(now, d, n))) abort();   /* refused, yet changed */
    free(now);
    if (rc > 0 && tagfix_apply(path, "[00:01.00]one\n[00:02.00]two\n", jpg, sizeof jpg) > 0) abort();   /* what it wrote, it must read */
}
