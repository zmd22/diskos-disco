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

typedef struct {
    callbacks_t cb;                                 /* first: what the plugin's callback pointer leads to */
    const callbacks_t *orig;
    u32 seen, idle, since;
    int div, n;
    s32 acc;
    ulong buffer;                                   /* frames the output holds */
} wrap_t;
static tap_t *g_tap;

static void tap_find(void) {
    u32 magic = 0;
    int fd = open(TAP_FILE, O_RDWR);
    if (fd < 0) return;
    if (read(fd, &magic, sizeof magic) == sizeof magic && magic == TAP_MAGIC) {   /* the interface gave it its size first */
        void *m = mmap(0, sizeof(tap_t), PROT_RW, MAP_SHARED, fd, 0);
        if (m != (void *)-1L) g_tap = m;
    }
    close(fd);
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
    if (done > 0 && e->channels && src && src[0].addr) copy(e, w, src, src_off, (ulong)done);
    return done;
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
        e->callback = &w->cb;
    }
    int err = real(e, name, root, slave, stream, mode);
    if (err < 0 && w) {
        e->callback = orig;
        free(w);
    }
    return err;
}
