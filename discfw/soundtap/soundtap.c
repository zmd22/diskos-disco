/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* A small, low-rate copy of the music for the interface (ui/soundtap.h), for themes that move to it.
 *
 * discfw's equalizer is an ALSA plugin that all music passes (DAC, Bluetooth, USB, S/PDIF; MPD and Sendspin's aplay). It
 * hands its functions to snd_pcm_extplug_create(). This library, preloaded into MPD and aplay, stands in front of that one
 * function and passes the call on with one function replaced: the one that is given the samples. It lets the equalizer do its
 * work first and unchanged, then adds up a few samples at a time. discfw itself stays as it is.
 *
 * It copies only while the interface looks (soundtap_t.wanted moves); after two seconds without that it returns at once.
 *
 * With Sendspin as the output (ui/ss_source.h) there is a second copy: every sample as it came, before the equalizer. While
 * that is on, the Disc's own output plays silence, and keeps the music's pace.
 *
 * Whatever goes wrong here, the music plays on: every failure means "no copy".
 *
 * It must fit two C libraries: discfw's programs use uClibc, the compiler for the Disc comes with musl. So it includes none of
 * their headers and says itself what the few functions it needs look like; they are the same in both. */
typedef unsigned int u32;
typedef signed int s32;
typedef signed short s16;
typedef unsigned long ulong;

extern int open(const char *path, int flags, ...);
extern long read(int fd, void *buf, ulong n);
extern int close(int fd);
extern void *mmap(void *at, ulong n, int prot, int flags, int fd, long off);
extern void *calloc(ulong n, ulong size);
extern void free(void *p);
extern void *dlsym(void *lib, const char *name);
#define O_RDWR 2
#define PROT_RW 3
#define MAP_SHARED 1
#define NEXT ((void *)-1L)                          /* RTLD_NEXT */

/* ALSA: the start of these is all that is used (alsa/pcm_extplug.h, protocol version 1.0.2) */
typedef struct {
    void *addr;
    unsigned int first, step;                       /* bits */
} area_t;
typedef struct extplug extplug_t;
typedef struct {
    long (*transfer)(extplug_t *e, const area_t *dst, ulong dst_off, const area_t *src, ulong src_off, ulong size);
    int (*close)(extplug_t *e);
    int (*hw_params)(extplug_t *e, void *params);
    void *rest[12];                                 /* hw_free, dump, init, query_chmaps, get_chmap, set_chmap, and room */
} callbacks_t;
struct extplug {
    unsigned int version;
    const char *name;
    const callbacks_t *callback;
    void *private_data;
    void *pcm;
    int stream;                                     /* 0 = playback */
    int format, subformat;
    unsigned int channels, rate;
    int slave_format, slave_subformat;
    unsigned int slave_channels;
};
enum { S16_LE = 2, S24_LE = 6, S32_LE = 10, S24_3LE = 32 };
extern int snd_pcm_hw_params_get_buffer_size(const void *params, ulong *frames);
extern const char *snd_pcm_name(void *pcm);
#pragma weak snd_pcm_hw_params_get_buffer_size
#pragma weak snd_pcm_name

/* the shared copy: the same as soundtap_t in ui/soundtap.h */
#define TAP_FILE "/run/disco.tap"
#define TAP_MAGIC 0x50415444u
#define TAP_N 16384
typedef struct {
    volatile u32 magic, wanted, head, rate, delay, spare[3];
    s16 s[TAP_N];
} tap_t;

/* the music for Sendspin, in full: the same as sendtap_t in ui/soundtap.h */
#define SEND_FILE "/run/disco.send"
#define SEND_MAGIC 0x444e4553u
#define SEND_N 262144u
typedef struct {
    volatile u32 magic, on, head, rate, gen, from, delay, mask, spare[8];
    s32 s[SEND_N][2];
} send_t;

typedef struct {
    callbacks_t cb;                                 /* first: what the plugin's callback pointer leads to */
    const callbacks_t *orig;
    u32 seen, idle, since;
    int div, n;
    s32 acc;
    ulong buffer;                                   /* frames the output holds */
    u32 send_since;
    int fresh, loud;                                /* the next samples don't follow the last ones; how loud here, 0..256 */
} wrap_t;
static tap_t *g_tap;
static send_t *g_send;

static void *map_file(const char *path, u32 want, ulong size) {
    u32 magic = 0;
    void *m = 0;
    int fd = open(path, O_RDWR);
    if (fd < 0) return 0;
    if (read(fd, &magic, sizeof magic) == sizeof magic && magic == want) {   /* the interface gave it its size first */
        m = mmap(0, size, PROT_RW, MAP_SHARED, fd, 0);
        if (m == (void *)-1L) m = 0;
    }
    close(fd);
    return m;
}
static void tap_find(void) {
    g_tap = map_file(TAP_FILE, TAP_MAGIC, sizeof(tap_t));
}
static void send_find(void) {
    if (!g_send) g_send = map_file(SEND_FILE, SEND_MAGIC, sizeof(send_t));
}
static s32 full(const char *p, int format) {        /* a whole sample, its top bit at the top */
    const unsigned char *b = (const unsigned char *)p;
    switch (format) {
        case S16_LE: return (s32)((u32)*(const s16 *)(const void *)p << 16);
        case S24_LE: return (s32)(*(const u32 *)(const void *)p << 8);
        case S24_3LE: return (s32)((u32)b[0] << 8 | (u32)b[1] << 16 | (u32)b[2] << 24);
        default: return *(const s32 *)(const void *)p;
    }
}
static void put(char *p, int format, s32 v) {
    switch (format) {
        case S16_LE: *(s16 *)(void *)p = (s16)(v >> 16); break;
        case S24_LE: *(s32 *)(void *)p = v >> 8; break;
        case S24_3LE:
            p[0] = (char)(v >> 8);
            p[1] = (char)(v >> 16);
            p[2] = (char)(v >> 24);
            break;
        default: *(s32 *)(void *)p = v;
    }
}
static void send_copy(extplug_t *e, wrap_t *w, const area_t *src, ulong off, ulong size) {
    send_t *t = g_send;
    int two = e->channels > 1;
    ulong step0 = src[0].step / 8, step1 = two ? src[1].step / 8 : step0;
    const char *l = (const char *)src[0].addr + src[0].first / 8 + off * step0;
    const char *r = two ? (const char *)src[1].addr + src[1].first / 8 + off * step1 : l;
    u32 head = t->head, mask = e->rate <= 48000 ? 65535 : e->rate <= 96000 ? 131071 : SEND_N - 1;   /* 0.7 s or more */
    if (w->fresh || t->rate != e->rate) {
        w->fresh = 0;
        t->rate = e->rate;
        t->mask = mask;
        t->from = head;
        __sync_synchronize();
        t->gen++;
    }
    t->delay = (u32)w->buffer;
    for (ulong i = 0; i < size; i++, l += step0, r += step1) {
        s32 *to = t->s[head++ & mask];
        to[0] = full(l, e->format);
        to[1] = full(r, e->format);
    }
    __sync_synchronize();
    t->head = head;
}
/* the Disc's own output: silent while the music is sent; a short ramp, so that switching doesn't click */
static void hush(extplug_t *e, wrap_t *w, const area_t *dst, ulong off, ulong size, int to) {
    int at = w->loud, f = e->slave_format;
    if (at == to && to == 256) return;
    for (unsigned c = 0; c < e->slave_channels; c++) {
        ulong step = dst[c].step / 8;
        char *p = (char *)dst[c].addr + dst[c].first / 8 + off * step;
        at = w->loud;
        for (ulong i = 0; i < size; i++, p += step) {
            if (at != to && !(i & 3)) at += at < to ? 1 : -1;
            if (at < 256) put(p, f, at ? (s32)((long long)full(p, f) * at / 256) : 0);
        }
    }
    w->loud = at;
}
static s32 sample(const char *p, int format) {      /* the upper 14 bits */
    const unsigned char *b = (const unsigned char *)p;
    switch (format) {
        case S16_LE: return *(const s16 *)(const void *)p >> 2;
        case S24_LE: return (s32)(*(const u32 *)(const void *)p << 8) >> 18;
        case S24_3LE: return (s32)((u32)b[0] << 8 | (u32)b[1] << 16 | (u32)b[2] << 24) >> 18;
        default: return *(const s32 *)(const void *)p >> 18;
    }
}
static void copy(extplug_t *e, wrap_t *w, const area_t *src, ulong off, ulong size) {
    tap_t *t = g_tap;
    if (!t) {
        w->since += (u32)size;
        if (w->since < e->rate) return;             /* look for the file once a second */
        w->since = 0;
        tap_find();
        return;
    }
    if (t->wanted != w->seen) {
        w->seen = t->wanted;
        w->idle = 0;
    } else if (w->idle > 2 * e->rate) return;       /* nobody looks */
    else w->idle += (u32)size;
    if (!w->div) {
        w->div = (int)((e->rate + 5512) / 11025);
        if (w->div < 1) w->div = 1;
        w->n = w->acc = 0;
    }
    int two = e->channels > 1, div = w->div, n = w->n;
    ulong step0 = src[0].step / 8, step1 = two ? src[1].step / 8 : step0;
    const char *l = (const char *)src[0].addr + src[0].first / 8 + off * step0;
    const char *r = two ? (const char *)src[1].addr + src[1].first / 8 + off * step1 : l;
    u32 head = t->head;
    s32 acc = w->acc;
    for (ulong i = 0; i < size; i++, l += step0, r += step1) {
        acc += sample(l, e->format) + sample(r, e->format);   /* the mean of a few samples: enough for bars */
        if (++n < div) continue;
        t->s[head++ & (TAP_N - 1)] = (s16)(acc * 2 / div);
        acc = 0;
        n = 0;
    }
    w->n = n;
    w->acc = acc;
    t->rate = e->rate / (u32)div;
    t->delay = (u32)w->buffer / (u32)div;
    __sync_synchronize();
    t->head = head;
}
static long tapped(extplug_t *e, const area_t *dst, ulong dst_off, const area_t *src, ulong src_off, ulong size) {
    wrap_t *w = (wrap_t *)(void *)e->callback;
    long done = w->orig->transfer(e, dst, dst_off, src, src_off, size);
    if (done <= 0 || !e->channels || !src || !src[0].addr) return done;
    copy(e, w, src, src_off, (ulong)done);
    if (!g_send && (w->send_since += (u32)done) >= e->rate / 4) {
        w->send_since = 0;
        send_find();
    }
    int on = g_send && g_send->on;
    if (on) send_copy(e, w, src, src_off, (ulong)done);
    else w->fresh = 1;
    if (dst && dst[0].addr) hush(e, w, dst, dst_off, (ulong)done, on ? 0 : 256);
    return done;
}
static int started(extplug_t *e) {                  /* the output was emptied: a skip, a seek, a pause, another song */
    wrap_t *w = (wrap_t *)(void *)e->callback;
    int (*init)(extplug_t *);
    *(void **)(void *)&init = w->orig->rest[2];
    w->fresh = 1;
    return init ? init(e) : 0;
}
static int params(extplug_t *e, void *p) {
    wrap_t *w = (wrap_t *)(void *)e->callback;
    ulong frames = 0;
    if (snd_pcm_hw_params_get_buffer_size) snd_pcm_hw_params_get_buffer_size(p, &frames);
    const char *name = snd_pcm_name && e->pcm ? snd_pcm_name(e->pcm) : 0;
    /* Bluetooth: about 0.2 s more on the way to the headphones */
    for (const char *s = name; s && *s; s++) if (s[0] == '_' && s[1] == 'b' && s[2] == 't') {
        frames += e->rate / 5;
        break;
    }
    w->buffer = frames;
    w->div = 0;
    w->fresh = 1;
    send_find();                                    /* before the first sample: with Sendspin as the output nothing is heard here */
    w->loud = g_send && g_send->on ? 0 : 256;
    return w->orig->hw_params ? w->orig->hw_params(e, p) : 0;
}
static int closed(extplug_t *e) {
    wrap_t *w = (wrap_t *)(void *)e->callback;
    int r = w->orig->close ? w->orig->close(e) : 0;  /* e is gone after this */
    free(w);
    return r;
}
__attribute__((visibility("default"))) int snd_pcm_extplug_create(extplug_t *e, const char *name, void *root, void *slave, int stream, int mode) {
    static int (*real)(extplug_t *, const char *, void *, void *, int, int);
    if (!real) real = (int (*)(extplug_t *, const char *, void *, void *, int, int))dlsym(NEXT, "snd_pcm_extplug_create");
    if (!real) return -38;                          /* -ENOSYS: can't happen, whoever calls this has ALSA */
    const callbacks_t *orig = e->callback;
    wrap_t *w = stream == 0 && orig && orig->transfer ? calloc(1, sizeof *w) : 0;
    if (w) {
        const void *const *from = (const void *const *)(const void *)orig;
        /* transfer, close, hw_params, hw_free, dump, init are in every version; the chmap functions since 1.0.2 */
        int known = e->version >= 0x010002 ? 9 : 6;
        for (int i = 0; i < known; i++) ((const void **)(void *)&w->cb)[i] = from[i];
        w->orig = orig;
        w->cb.transfer = tapped;
        w->cb.hw_params = params;
        w->cb.close = closed;
        w->cb.rest[2] = (void *)started;
        e->callback = &w->cb;
    }
    int err = real(e, name, root, slave, stream, mode);
    if (err < 0 && w) {
        e->callback = orig;
        free(w);
    }
    return err;
}
