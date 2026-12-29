/* SPDX-License-Identifier: GPL-3.0-or-later */
/* broken_files_test.py: a reader gets good files that were damaged at random, always the same way for one seed.
 * Each reader has a file here with feed(); the damage is done in this one. Built with -DLIBFUZZER and clang's
 * -fsanitize=fuzzer the same feed() can be searched for hours (EXT=mp3 ./reader corpus/). */
#ifndef BROKEN_H
#define BROKEN_H
#include <dirent.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
/* the damaged bytes, also in the file `path` with the good one's extension; d[n] is 0 */
static void feed(const char *path, const uint8_t *d, size_t n);

static char br_dir[64];
static void br_dir_make(void) {
    if (br_dir[0]) return;
    snprintf(br_dir, sizeof br_dir, "%s/broken-XXXXXX", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp");
    if (!mkdtemp(br_dir) || chdir(br_dir)) abort();
}
static void br_one(const char *ext, const uint8_t *d, size_t n) {
    char path[128];
    br_dir_make();
    snprintf(path, sizeof path, "%s/f.%s", br_dir, ext);
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(d, 1, n, f) != n || fclose(f)) abort();
    uint8_t *own = malloc(n + 1);                      /* its own block: one byte too far is seen */
    memcpy(own, d, n);
    own[n] = 0;
    feed(path, own, n);
    free(own);
}
#ifdef LIBFUZZER
int LLVMFuzzerTestOneInput(const uint8_t *d, size_t n) {
    br_one(getenv("EXT") ? getenv("EXT") : "bin", d, n);
    return 0;
}
#else
static uint64_t br_s;
static uint32_t br_rnd(uint32_t below) {               /* xorshift: the same on every machine */
    br_s ^= br_s << 13;
    br_s ^= br_s >> 7;
    br_s ^= br_s << 17;
    return below ? (uint32_t)((br_s >> 16) % below) : 0;
}
static size_t br_damage(uint8_t *b, size_t n, size_t cap) {
    static const uint8_t edge[] = { 0, 1, 0x7F, 0x80, 0xFF, 0xFE, '"', '\\', '[', '{', '\n', '%', '/', '<' };
    int times = 1 + (int)br_rnd(6);
    while (times-- && n) {
        /* half of it near the start, where the headers are */
        size_t at = br_rnd((uint32_t)(br_rnd(2) && n > 200 ? 200 : n)), len;
        switch (br_rnd(9)) {
        case 0: b[at] ^= (uint8_t)(1u << br_rnd(8)); break;
        case 1: b[at] = edge[br_rnd(sizeof edge)]; break;
        case 2: b[at] = (uint8_t)br_rnd(256); break;
        case 3:                                                        /* a length: huge, tiny, just wrong */
            for (len = 1 + br_rnd(4); len && at < n; len--, at++) b[at] = br_rnd(2) ? 0xFF : (uint8_t)br_rnd(3);
            break;
        case 4: if (br_rnd(3) == 0) n = at; break;                     /* cut off */
        case 5:                                                        /* a piece is missing */
            len = 1 + br_rnd(32);
            if (at + len < n) {
                memmove(b + at, b + at + len, n - at - len);
                n -= len;
            }
            break;
        case 6:                                                        /* a piece twice, or many times */
            len = 1 + br_rnd(64);
            for (int k = br_rnd(8) ? 1 : 200; k && at + len <= n && n + len <= cap; k--) {
                memmove(b + at + len, b + at, n - at);
                n += len;
            }
            break;
        case 8:                                                        /* a length: a little too long, either byte order */
            if (at + 4 > n) break;
            len = br_rnd(2) ? 0 : 3;
            for (uint32_t more = 1 + br_rnd(br_rnd(2) ? 16 : 5000), k = 0; more && k < 4; k++) {
                more += b[at + (len ? 3 - k : k)];
                b[at + (len ? 3 - k : k)] = (uint8_t)more;
                more >>= 8;
            }
            break;
        case 7: {                                                      /* a piece from elsewhere */
            size_t from = br_rnd((uint32_t)n);
            len = 1 + br_rnd(32);
            if (from + len <= n && at + len <= n) memmove(b + at, b + from, len);
            break;
        }
        }
    }
    return n;
}
static char br_what[512];
static void br_say(int sig) {                          /* a hang: name what hung */
    ssize_t r = write(2, br_what, strlen(br_what));
    (void)r;
    (void)sig;
    _exit(3);
}
int main(int argc, char **argv) {                      /* rounds seed file... */
    enum { CAP = 1 << 20 };
    static uint8_t good[CAP], b[CAP];
    if (argc < 4) return 2;
    int rounds = atoi(argv[1]), first = atoi(argv[2]);
    signal(SIGALRM, br_say);
    for (int a = 3; a < argc; a++) {
        const char *ext = strrchr(argv[a], '.');
        FILE *f = fopen(argv[a], "rb");
        size_t n = f ? fread(good, 1, CAP, f) : 0;
        if (!f || !ext) return 2;
        fclose(f);
        for (int r = 0; r <= rounds; r++) {
            br_s = 0x9E3779B97F4A7C15ull * (uint64_t)(first + r + 1) ^ (uint64_t)(a - 2) << 40;
            memcpy(b, good, n);
            size_t m = r ? br_damage(b, n, CAP) : n;               /* round 0: the good one */
            snprintf(br_what, sizeof br_what, "STUCK %s seed %d\n", argv[a], first + r);
            alarm(20);
            if (getenv("ONE")) fprintf(stderr, "%s seed %d\n", argv[a], first + r);
            br_one(ext + 1, b, m);
        }
    }
    return 0;
}
#endif
#endif
