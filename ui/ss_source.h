/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Sendspin as the output (source@v1, roles/source/v1.md in the spec): the Disc's own music goes to the server, which plays it
 * on whichever speaker it was picked for. Part of sendspin.c, discfw only.
 *
 * MPD plays as always, into a silent output, so that all of Disco stays in charge; its samples come from the shared copy in
 * soundtap.h. This side reads them at the pace of the clock, and sends them as 24-bit PCM at 44.1 or 48 kHz: on Wi-Fi the third
 * that FLAC would save costs more in the processor than in the radio.
 *
 * The server decides when it listens ('start', 'stop'); all the Disc can do is report a signal. So:
 *  - playing without a listener: after a few seconds the music is paused and waits; the next 'start' lets it go on
 *  - what was played before the server listened is played again, so that a song isn't missing its beginning
 *  - paused: the stream stays open for five minutes, and Play is heard at once */

#define SRC_CHUNK_MS 120                                   /* few, larger packets let the radio sleep in between; 150 at most */
#define SRC_CHUNK_US (SRC_CHUNK_MS * 1000LL)
#define SRC_AHEAD_MS 60                                    /* MPD writes 40 ms at a time */
#define SRC_KEEP_US 300000000LL                            /* paused: how long the stream stays open */
#define SRC_ALIVE_US 10000000LL                            /* ... with a little silence this often: the server gives up after 60 s */
#define SRC_WAIT_US 10000000LL                             /* playing, and nobody listens */
#define SRC_MOVE_US 3000000LL                              /* stopped by the server: a move to another speaker starts again at once */
#define SRC_LOST_US 15000000LL                             /* the connection went */
#define SRC_BACK_US 120000000LL                            /* ... and came back: that soon the music goes on by itself */
#define SRC_JOIN 6                                         /* tries to find the group that plays this, 1.5 s each */
#define SRC_AGAIN_S 25                                     /* at most this much is played again */
#define SRC_QUEUE 131072                                   /* bytes waiting in the socket: Wi-Fi is stuck, leave some out */

enum { MP_STOP, MP_PLAY, MP_PAUSE };
enum { HELD_NOT, HELD_NOBODY, HELD_LOST };                 /* why we paused the music */

/* ---------------------------------------------------------------- other sample rates: a polyphase filter */
typedef struct {
    int in, out;                                           /* the rates it is made for */
    int up, down, taps;
    int at;                                                /* the phase of the next output frame, in 1/up input frames */
    float *h, *x;                                          /* up * taps coefficients; the last taps - 1 frames and the new ones */
    size_t cap;
} resamp_t;
static double bessel0(double x) {
    double s = 1, t = 1;
    for (int k = 1; k < 40; k++) s += t *= (x / 2 / k) * (x / 2 / k);
    return s;
}
static void rs_free(resamp_t *r) {
    free(r->h);
    free(r->x);
    memset(r, 0, sizeof *r);
}
static int rs_setup(resamp_t *r, int in, int out) {
    if (r->in == in && r->out == out) {                    /* the same filter; what went through before is forgotten */
        if (r->x) memset(r->x, 0, (size_t)(r->taps - 1) * 2 * sizeof(float));
        r->at = 0;
        return 0;
    }
    rs_free(r);
    int a = in, b = out;
    while (b) {
        int t = a % b;
        a = b;
        b = t;
    }
    r->up = out / a;
    r->down = in / a;
    r->taps = in > out ? (int)(48LL * in / out) : 48;
    int n = r->up * r->taps;
    double fc = .5 * (in > out ? (double)out / in : 1) / r->up, mid = (n - 1) / 2.0, i0 = bessel0(9);
    r->h = malloc((size_t)n * sizeof(float));
    r->x = calloc((size_t)r->taps * 2, sizeof(float));
    r->cap = (size_t)r->taps;
    if (!r->h || !r->x) {
        rs_free(r);
        return -1;
    }
    for (int p = 0; p < r->up; p++) {
        double sum = 0;
        for (int pass = 0; pass < 2; pass++) for (int k = 0; k < r->taps; k++) {
            int i = p + (r->taps - 1 - k) * r->up;         /* backwards, so that the sum below runs forwards */
            double t = i - mid, w = t / (mid + .5), v = 2 * fc * (t == 0 ? 1 : sin(2 * M_PI * fc * t) / (2 * M_PI * fc * t)) * bessel0(9 * sqrt(1 - w * w)) / i0;
            if (!pass) sum += v;
            else r->h[p * r->taps + k] = (float)(v / sum); /* every phase lets a constant through unchanged */
        }
    }
    r->in = in;
    r->out = out;
    return 0;
}
/* room for n new frames; they go to the address returned */
static float *rs_room(resamp_t *r, int n) {
    size_t need = (size_t)(r->taps - 1 + n);
    if (need > r->cap) {
        float *x = realloc(r->x, need * 2 * sizeof(float));
        if (!x) return NULL;
        r->x = x;
        r->cap = need;
    }
    return r->x + (r->taps - 1) * 2;
}
static int rs_run(resamp_t *r, int n, float *out, int max) {
    int made = 0, at = r->at;
    for (; at / r->up < n && made < max; at += r->down, made++) {
        const float *h = r->h + (at % r->up) * r->taps, *x = r->x + (at / r->up) * 2;
        float a = 0, b = 0;
        for (int k = 0; k < r->taps; k++) {
            a += h[k] * x[2 * k];
            b += h[k] * x[2 * k + 1];
        }
        out[2 * made] = a;
        out[2 * made + 1] = b;
    }
    r->at = at - n * r->up;
    memmove(r->x, r->x + n * 2, (size_t)(r->taps - 1) * 2 * sizeof(float));
    return made;
}

/* ---------------------------------------------------------------- state */
static struct {
    int on;                                                /* the helper was started to send */
    int open;                                              /* the server listens */
    int out;                                               /* the announced sample rate */
    int told, present;                                     /* the signal the server knows */
    /* MPD */
    int state, song, dirty;
    double elapsed;
    long long mpd_retry, quiet_at;                         /* since when it is not playing */
    int held;
    long long held_at;
    int unheard, limit_moved, was_live;                    /* playing without a listener: since when, from where */
    long long unheard_at;
    double unheard_from;
    int unheard_song;
    /* the samples */
    sendtap_t *tap;
    uint32_t gen, pos;
    int waiting, n, rate;
    long long next, fresh_until, silence_at;
    double lag, lag_set;
    int gain;
    resamp_t rs;
    long long sent, left_out;
    /* the speakers' volume */
    int was;                                               /* it was the speakers' volume that the Disc showed last */
    int joined, tries, pinned, level;                      /* in the group that plays this; the last level that counted, -1 = none */
    uint32_t asked;
    long long join_at, soft_at, level_at, full_until;
} S;

static long long tf_to_server(const tfilt_t *f, long long t) {
    double d = f->use_drift ? f->drift : 0;
    return t + rnd(f->offset + d * (double)(t - f->last));
}

/* ---------------------------------------------------------------- MPD */
static int src_mpd(cl_t *c, const char *cmd, char *r, size_t cap) {
    airplay_t *a = &c->ap;
    if (a->mpd >= 0 && a->mpd_idle) {
        a->mpd_idle = 0;
        S.dirty = 1;
        if (ao_mpd(a, "noidle\n", r, cap) != 0) return -1;
    }
    return ao_mpd(a, cmd, r, cap);
}
static void src_status(cl_t *c) {
    char r[4096], *v;
    if (src_mpd(c, "status\n", r, sizeof r) != 0) return;
    int was = S.state;
    S.dirty = 0;
    S.state = strstr(r, "state: play") ? MP_PLAY : strstr(r, "state: pause") ? MP_PAUSE : MP_STOP;
    S.song = (v = strstr(r, "\nsongid: ")) ? atoi(v + 9) : -1;
    S.elapsed = (v = strstr(r, "\nelapsed: ")) ? atof(v + 10) : 0;
    if (S.state == MP_PLAY) S.held = HELD_NOT;             /* Play was pressed */
    else if (was == MP_PLAY) S.quiet_at = now_us();
}
static void src_play_from(cl_t *c, double from, int pause) {
    char m[64], r[512];
    if (from >= 0) {
        snprintf(m, sizeof m, "seekcur %.3f\n", from);
        src_mpd(c, m, r, sizeof r);
    }
    if (pause >= 0) src_mpd(c, pause ? "pause 1\n" : "pause 0\n", r, sizeof r);
    S.dirty = 1;
}
/* follow MPD: what it plays, which output, how loud */
static void src_watch(cl_t *c, long long now) {
    static const char IDLE[] = "idle player mixer output\n";
    airplay_t *a = &c->ap;
    char r[4096];
    if (a->mpd < 0) {
        if (now < S.mpd_retry) return;
        S.mpd_retry = now + 1000000;
        if (ao_mpd_connect(a) != 0) {
            S.state = MP_STOP;
            return;
        }
        S.dirty = 1;
    }
    struct pollfd p = { a->mpd, POLLIN, 0 };
    if (a->mpd_idle && poll(&p, 1, 0) > 0) {
        a->mpd_idle = 0;
        if (ao_mpd(a, NULL, r, sizeof r) != 0) return;
        S.dirty = 1;
    }
    for (int i = 0; S.dirty && a->mpd >= 0 && i < 3; i++) {
        ao_look(a);
        src_status(c);
    }
    if (a->mpd >= 0 && !a->mpd_idle) {
        if (send(a->mpd, IDLE, sizeof IDLE - 1, MSG_NOSIGNAL) != sizeof IDLE - 1) ao_mpd_close(a);
        else a->mpd_idle = 1;
    }
}

/* ---------------------------------------------------------------- the stream */
static int src_may(cl_t *c) {                        /* the server may ask for the sound */
    return can_send(c) && c->r_src && c->act_playback;
}
static void src_format(cl_t *c, int rate) {
    char m[200];
    S.out = rate;
    snprintf(m, sizeof m, "{\"type\":\"client-stream/start\",\"payload\":{\"source\":{\"codec\":\"pcm\",\"channels\":2,\"sample_rate\":%d,\"bit_depth\":24}}}", rate);
    send_json(c, m);
}
/* n frames, 24 bits each, whose first one was "recorded" at `at` */
static void src_chunk(cl_t *c, const uint8_t *pcm, int n, long long at) {
    size_t len = 9 + (size_t)n * 6;
    int queued = 0;
    if (ioctl(c->ws.fd, SIOCOUTQ, &queued) == 0 && queued > SRC_QUEUE) {
        if (!(S.left_out++ % 50)) logf_("source: Wi-Fi is slow, leaving sound out");
        return;
    }
    if (grow(&c->ptbuf, &c->ptcap, len) || grow(&c->ctbuf, &c->ctcap, len + 16)) return;
    long long ts = tf_to_server(&c->tf, at);
    c->ptbuf[0] = 12;
    for (int i = 0; i < 8; i++) c->ptbuf[1 + i] = (uint8_t)(ts >> (56 - 8 * i));
    if (pcm) memcpy(c->ptbuf + 9, pcm, len - 9);
    else memset(c->ptbuf + 9, 0, len - 9);
    if (ssc_cipher_seal(&c->tx, c->ptbuf, len, c->ctbuf) || ws_send_frame(&c->ws, 2, c->ctbuf, (int)(len + 16)) != 0) c->ws.dead = 1;
    S.sent++;
}
static void src_silence(cl_t *c, long long now) {
    src_chunk(c, NULL, S.out / 10, now - 100000);
    S.silence_at = now;
}
static void src_unheard(long long now, int moved) {        /* from here on nobody hears it */
    S.unheard = 1;
    S.unheard_at = now;
    S.unheard_from = S.elapsed;
    S.unheard_song = S.song;
    S.limit_moved = moved;
}
static void src_end(cl_t *c, const char *why) {
    if (!S.open) return;
    if (can_send(c)) send_json(c, "{\"type\":\"client-stream/end\",\"payload\":{\"roles\":[\"source\"]}}");
    logf_("source: %s (%lld packets, %lld left out)", why, S.sent, S.left_out);
    S.open = 0;
    if (S.joined && can_send(c)) send_json(c, "{\"type\":\"client/leave\",\"payload\":{}}");
    S.joined = 0;
    if (S.tap) S.tap->speaker = 0;
    c->status_dirty = 1;
    if (S.state != MP_PLAY || g_stop) return;
    src_status(c);
    src_unheard(now_us(), 1);
}
static void src_start(cl_t *c) {
    long long now = now_us();
    if (S.open || !src_may(c)) return;
    src_status(c);
    S.open = 1;
    S.joined = S.tries = 0;
    S.join_at = now + 1000000;
    S.sent = S.left_out = 0;
    S.waiting = 1;
    S.gen = S.tap ? S.tap->gen : 0;                        /* nothing from before */
    if (S.tap) S.pos = S.tap->head;
    S.fresh_until = 0;
    src_format(c, S.tap && S.tap->rate && S.tap->rate % 11025 ? 48000 : 44100);
    src_silence(c, now);
    logf_("source: the server listens");
    if (S.held && S.state == MP_PAUSE) {
        S.held = HELD_NOT;
        src_play_from(c, -1, 0);
    } else if (S.state == MP_PLAY && S.unheard) {
        double from = S.song == S.unheard_song ? S.unheard_from : 0;
        if (S.elapsed - from > .3 && S.elapsed - from < SRC_AGAIN_S) {
            src_play_from(c, from, -1);
            S.fresh_until = now + 1500000;                 /* wait for the sound from there */
        }
    }
    S.unheard = 0;
    c->msg[0] = 0;
    c->status_dirty = 1;
}
static void src_command(cl_t *c, const char *src) {
    char cmd[16] = "";
    int bad = 0;
    if (!js_str(js_get(src, "command"), cmd, sizeof cmd, 0)) return;
    if (!strcmp(cmd, "start")) src_start(c);
    else if (!strcmp(cmd, "stop")) {
        if (js_bool(js_get(src, "unsupported_format"), &bad) && bad) logf_("source: the server doesn't take this format");
        src_end(c, "stopped by the server");
    }
}
static void src_lost(cl_t *c) {                            /* the connection is gone */
    src_end(c, "disconnected");
    S.told = S.present = 0;
    S.limit_moved = 0;
}

/* ---------------------------------------------------------------- the samples */
static void src_map(void) {
    static long long retry;
    if (S.tap || now_us() < retry) return;
    retry = now_us() + 1000000;
    const char *path = getenv("SS_SEND_TAP");
    int fd = open(path ? path : SENDTAP_FILE, O_RDWR | O_CLOEXEC);   /* ma_send.c makes it */
    struct stat st;
    void *m = MAP_FAILED;
    if (fd >= 0 && fstat(fd, &st) == 0 && st.st_size >= (off_t)sizeof *S.tap) m = mmap(NULL, sizeof *S.tap, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (fd >= 0) close(fd);
    if (m != MAP_FAILED) S.tap = m;
}
static void src_put(uint8_t *to, int32_t v) {
    to[0] = (uint8_t)(v >> 8);
    to[1] = (uint8_t)(v >> 16);
    to[2] = (uint8_t)(v >> 24);
}
/* the next n frames of the copy, at the volume of the Disc; returns 24-bit frames in *made */
static const uint8_t *src_take(int n, int gain, int *made) {
    static uint8_t *out;
    static float *f;
    static size_t cap;
    const sendtap_t *t = S.tap;
    uint32_t mask = t->mask;
    size_t max = (size_t)((long long)n * S.out / S.rate) + 2;
    if (max > cap) {
        free(out);
        free(f);
        out = malloc(max * 6);
        f = malloc(max * 2 * sizeof *f);
        cap = out && f ? max : 0;
        if (!cap) return NULL;
    }
    int from = S.gain, step = gain - from;
    S.gain = gain;
    if (S.rate == S.out) {
        for (int i = 0; i < n; i++) {
            int64_t g = from + (int64_t)step * (i + 1) / n;
            const int32_t *s = t->s[(S.pos + (uint32_t)i) & mask];
            src_put(out + 6 * i, (int32_t)(s[0] * g >> 15));
            src_put(out + 6 * i + 3, (int32_t)(s[1] * g >> 15));
        }
        *made = n;
        return out;
    }
    float *x = rs_room(&S.rs, n);
    if (!x) return NULL;
    for (int i = 0; i < n; i++) {
        const int32_t *s = t->s[(S.pos + (uint32_t)i) & mask];
        x[2 * i] = (float)s[0];
        x[2 * i + 1] = (float)s[1];
    }
    int k = rs_run(&S.rs, n, f, (int)max);
    for (int i = 0; i < k * 2; i++) {
        float v = f[i] * ((float)from + (float)step * (float)(i / 2 + 1) / (float)k) / 32768;
        src_put(out + 3 * i, v >= 2147483520.f ? 2147483520 : v <= -2147483648.f ? INT32_MIN : (int32_t)v);
    }
    *made = k;
    return out;
}

/* ---------------------------------------------------------------- the volume
 * A source has no say in how loud the speakers are. A controller has, for the group it is in: so the Disc is one too, and joins
 * the group that plays its sound, which it knows by the metadata: a source's sound has a name and nothing else. Without such a
 * group (speakers that aren't Sendspin's, a volume that can't be set) the sound itself is sent louder or quieter. */
static int src_level(cl_t *c) {
    int l = S.tap ? (int)S.tap->level - 1 : -1;
    return l < 0 ? c->ap.vol : l > 100 ? 100 : l;
}
static int src_scaled(cl_t *c) {                           /* Bluetooth and USB without a volume of their own: MPD has done it */
    return c->ap.soft && !S.pinned;
}
static int src_direct(cl_t *c) {
    return S.joined && !src_scaled(c) && ctl_allows(c, "volume");
}
static int src_ours(cl_t *c) {
    return c->ctl_playing && c->title[0] && !c->album[0] && (!c->artist[0] || !strcmp(c->artist, c->title));
}
static void src_ask(void) {                                /* Disco should show the speakers' volume */
    if (S.level >= 0) S.asked++;
    S.level = -1;
}
static void src_volume(cl_t *c, long long now) {
    int level = src_level(c);
    if (!c->ap.soft || c->ap.vol < 100) S.pinned = 0;
    if (!c->ap.soft || c->ap.vol < 100 || level == 100) S.soft_at = now;
    else if (now - S.soft_at > 700000) S.pinned = 1;       /* the device does it itself */
    if (!S.open || !c->r_ctl || !c->r_meta) return;
    if (!S.joined && S.state == MP_PLAY) {
        if (src_ours(c)) {
            S.joined = 1;
            src_ask();
            logf_("source: controls the speakers");
        } else if (now > S.join_at && S.tries < SRC_JOIN) {
            S.tries++;
            S.join_at = now + 1500000;
            c->title[0] = c->ctl_cmds[0] = 0;
            send_json(c, "{\"type\":\"client/command\",\"payload\":{\"controller\":{\"command\":\"switch\"}}}");
        }
    }
    if (!S.tap || !src_direct(c) || c->ctl_volume < 0) {
        src_ask();
        if (S.was && (S.joined || S.tries >= SRC_JOIN) && now > S.join_at) {   /* not these speakers: back to the sound as it is */
            S.was = 0;
            S.full_until = now + 1000000;
        }
        if (S.tap) S.tap->speaker = now < S.full_until ? S.asked << 8 | 101 : 0;
        return;
    }
    /* First the Disc takes over what the speakers have, and nothing it shows before that counts: full on the Disc is no reason
     * for full in the room. */
    if (S.level < 0) {
        S.tap->speaker = S.asked << 8 | (uint32_t)(c->ctl_volume + 1);
        if (abs(level - c->ctl_volume) > 1) return;
        S.level = level;
        S.was = 1;
    }
    if (level != S.level) {
        if (now - S.level_at < 100000) return;             /* a finger on the slider */
        S.level = level;
        S.level_at = now;
        if (level == c->ctl_volume) return;
        char m[128];
        snprintf(m, sizeof m, "{\"type\":\"client/command\",\"payload\":{\"controller\":{\"command\":\"volume\",\"volume\":%d}}}", level);
        send_json(c, m);
        logf_("source: speakers to %d", level);
    } else if (abs(level - c->ctl_volume) > 1 && now - S.level_at > 1500000) src_ask();   /* set in Music Assistant */
}
static void src_pump(cl_t *c, long long now) {
    const sendtap_t *t = S.tap;
    /* paused by hand: quiet at once. At the end of the last song the rest is still sent */
    int run = S.state == MP_PLAY || (S.state == MP_STOP && now - S.quiet_at < 1000000);
    if (!run || !t || !t->rate) {
        S.waiting = 1;
        if (now - S.silence_at > SRC_ALIVE_US) src_silence(c, now);
        return;
    }
    if (t->gen != S.gen) {                                 /* a skip, a seek, another song's rate */
        S.gen = t->gen;
        __sync_synchronize();
        S.pos = t->from;
        S.waiting = 1;
        S.fresh_until = 0;
        S.rate = (int)t->rate;
        int out = S.rate % 11025 ? 48000 : 44100;
        if (out != S.out) src_format(c, out);
        if (S.rate != out && rs_setup(&S.rs, S.rate, out) != 0) S.rate = 0;
    }
    if (!S.rate) S.rate = (int)t->rate;
    if (now < S.fresh_until) return;
    int n = (int)((long long)S.rate * SRC_CHUNK_MS / 1000);
    int gain = src_direct(c) || src_scaled(c) || (S.was && !S.joined) ? 32768 : vol_gain(src_level(c), 0);
    if (S.waiting) {
        int32_t have = (int32_t)(t->head - S.pos);
        if (have > (int32_t)(t->mask + 1) / 2) S.pos = t->head - (uint32_t)(n * 2);
        if (have < n + S.rate * SRC_AHEAD_MS / 1000) return;
        S.waiting = S.n = 0;
        S.next = now;
        S.gain = gain;
    }
    while (now >= S.next) {
        if (now - S.next > 500000) {                       /* held up: go on with what is played now */
            long long skip = (now - S.next) / SRC_CHUNK_US;
            S.pos += (uint32_t)(skip * n);
            S.next += skip * SRC_CHUNK_US;
        }
        int32_t have = (int32_t)(t->head - S.pos);
        if (have < n) {
            if (now - S.next < 200000) return;             /* late: the next round */
            if (have > S.rate / 50) n = have;              /* the end */
            else {
                S.waiting = 1;
                return;
            }
        }
        if (have > (int32_t)t->mask - n) {
            S.waiting = 1;
            return;
        }
        int made = 0;
        const uint8_t *pcm = src_take(n, gain, &made);
        if (pcm && made) src_chunk(c, pcm, made, S.next - (long long)n * 1000000 / S.rate);
        S.silence_at = now;
        S.pos += (uint32_t)n;
        /* the output has a clock of its own: keep the distance to it as it was in the beginning */
        double lag = (double)have / S.rate;
        S.lag = S.n ? S.lag + (lag - S.lag) / (S.n < 50 ? S.n + 1 : 50) : lag;
        if (++S.n == 25) S.lag_set = S.lag;
        double e = S.n > 25 ? (S.lag - S.lag_set) / 20 : 0;
        if (e > 1e-3) e = 1e-3;
        if (e < -1e-3) e = -1e-3;
        S.next += (long long)((double)n * 1000000 / S.rate * (1 - e));
    }
}

/* ---------------------------------------------------------------- once a round, connected or not */
static void src_note(cl_t *c, const char *text) {
    snprintf(c->pair_note, sizeof c->pair_note, "%s", text);
    c->pair_note_until = now_us() + 6000000;
    c->status_dirty = 1;
}
static void src_tick(cl_t *c) {
    if (!S.on) return;
    long long now = now_us();
    int live = can_send(c);
    src_map();
    int song = S.song;
    src_watch(c, now);
    src_volume(c, now);
    if (S.open) {
        src_pump(c, now);
        if (S.state != MP_PLAY && now - S.quiet_at > SRC_KEEP_US + 90000000) src_end(c, "nothing played for long");
    } else if (S.state != MP_PLAY) S.unheard = 0;
    else {
        double due = S.unheard_from + (double)(now - S.unheard_at) / 1e6;
        if (!S.unheard || (song != S.song && S.unheard_song != S.song)) src_unheard(now, 0);
        else if (S.elapsed && S.elapsed > due + 3) src_unheard(now, 0);   /* moved on by hand */
        if (live != S.was_live) S.unheard_at = now - (now - S.unheard_at) / 2;   /* just connected: some more time */
        if (now - S.unheard_at > (S.limit_moved ? SRC_MOVE_US : live ? SRC_WAIT_US : SRC_LOST_US)) {
            int moved = S.limit_moved;
            src_play_from(c, S.song == S.unheard_song ? S.unheard_from : -1, 1);
            src_status(c);
            S.held = live ? HELD_NOBODY : HELD_LOST;
            S.held_at = now;
            S.unheard = 0;
            logf_("source: nobody listens, paused");
            if (!live) src_note(c, "Can't reach Music Assistant");
            else if (!c->r_src) src_note(c, "Allow the Disc in Music Assistant");
            else if (!moved) src_note(c, "Pick a speaker in Music Assistant");
        }
    }
    S.was_live = live;
    /* the signal: the first one a server hears after a connect only sets the scene, a change makes it listen */
    if (!live || !c->r_src || !c->state_sent) return;
    int want = S.state == MP_PLAY || (S.open && now - S.quiet_at < SRC_KEEP_US) || (S.held == HELD_LOST && now - S.held_at < SRC_BACK_US);
    if (S.told && want != S.present) {
        S.present = want;
        logf_("source: signal %s", want ? "present" : "absent");
        send_state(c);
    }
    S.told = 1;
}
static int src_wait(int ms) {                              /* how long the loop may sleep */
    if (!S.on || !S.open || S.state != MP_PLAY) return ms;
    if (S.waiting) return 20;
    long long left = (S.next - now_us()) / 1000 + 1;
    return left < 5 ? 5 : left < ms || ms < SRC_CHUNK_MS ? (int)left : ms;
}
