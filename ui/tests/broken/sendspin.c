/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Sendspin: frames and messages from the other side. "ws" is the raw stream, "json" the messages (one a line),
 * "bin" a binary message as it is after decryption, "flac" a chunk of sound behind its header. */
#define main program_main
#include "../../sendspin.c"
#undef main
#include "broken.h"
static void nowhere(void *ctx, const short *pcm, int frames) {
    long s = 0;
    for (int i = 0; i < 2 * frames; i++) s += pcm[i];
    *(long *)ctx += s;
}
static cl_t *client(void) {
    cl_t *c = calloc(1, sizeof *c);
    c->ws.fd = -1;
    c->art_fly = -1;
    c->phase = PH_LIVE;
    c->r_player = c->r_art = c->r_meta = c->r_ctl = 1;
    c->synced = 1;
    c->psk_kind = PSK_LT;
    return c;
}
static void done(cl_t *c) {
    art_clear(c, 0);
    free(c->ptbuf);
    free(c->ctbuf);
    free(c->frag);
    free(c);
}
static void feed(const char *path, const uint8_t *d, size_t n) {
    snprintf(g_dir, sizeof g_dir, "%s", br_dir);
    const char *ext = strrchr(path, '.');
    if (!strcmp(ext, ".ws")) {
        int s[2];
        if (socketpair(AF_UNIX, SOCK_STREAM, 0, s)) abort();
        ws_t w;
        memset(&w, 0, sizeof w);
        ws_ready(&w, s[0]);
        ssize_t r = write(s[1], d, n > 60000 ? 60000 : n);
        (void)r;
        while (ws_poll_msg(&w) == 1) if (w.msg[w.msgn]) abort();
        close(s[0]);
        close(s[1]);
        free(w.rx);
        free(w.msg);
    } else if (!strcmp(ext, ".flacs")) {
        long sum = 0;
        size_t h = n < 42 ? n : 42;
        ssf_decode(d, h, d + h, n - h, nowhere, &sum);
    } else if (!strcmp(ext, ".bin")) {
        cl_t *c = client();
        on_binary(c, d, n, now_us());
        done(c);
    } else {
        cl_t *c = client();
        for (char *l = strtok((char *)d, "\n"); l; l = strtok(NULL, "\n")) if (on_json(c, l, now_us()) < 0) break;
        done(c);
    }
}
