// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 diskOS contributors
/* simulated DAC: paced by the clock, one user at a time, log of opens; recorded to $DAC_REC if set */
#include <alsa/asoundlib.h>
#include <alsa/pcm_external.h>
#include <sys/timerfd.h>
#include <sys/file.h>
#include <time.h>
#include <math.h>
typedef struct {
    snd_pcm_ioplug_t io;
    int tfd, lock, rec;
    struct timespec t0;
    snd_pcm_uframes_t hw, app;
    int run;
    char name[64];
} S;
static double el(S *s) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec - s->t0.tv_sec + (t.tv_nsec - s->t0.tv_nsec) / 1e9;
}
static void lg(S *s, const char *w) {
    FILE *f = fopen("/tmp/sim/dac.log", "a");
    if (f) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        fprintf(f, "%ld.%03ld %d %s %s r=%u f=%s\n", (long)t.tv_sec, t.tv_nsec / 1000000, getpid(), s->name, w, s->io.rate,
                s->io.rate ? snd_pcm_format_name(s->io.format) : "-");
        fclose(f);
    }
}
static int start(snd_pcm_ioplug_t *io) {
    S *s = io->private_data;
    clock_gettime(CLOCK_MONOTONIC, &s->t0);
    s->hw = 0;
    s->run = 1;
    long ns = (long)(1e9 * io->period_size / io->rate);
    struct itimerspec it = {{ns / 1000000000, ns % 1000000000}, {ns / 1000000000, ns % 1000000000}};
    timerfd_settime(s->tfd, 0, &it, 0);
    lg(s, "start");
    return 0;
}
static int stop(snd_pcm_ioplug_t *io) {
    S *s = io->private_data;
    struct itimerspec it = {{0}, {0, 1}};
    timerfd_settime(s->tfd, 0, &it, 0);
    s->run = 0;
    lg(s, "stop");
    return 0;
}
static snd_pcm_sframes_t pointer(snd_pcm_ioplug_t *io) {
    S *s = io->private_data;
    if (!s->run) return 0;
    unsigned long p = (unsigned long)(el(s) * io->rate);
    if (io->state == SND_PCM_STATE_RUNNING && p > s->app) {
        lg(s, "xrun");
        return -EPIPE;
    }
    if (p > s->app) p = s->app;
    s->hw = p;
    return p % io->buffer_size;
}
static snd_pcm_sframes_t transfer(snd_pcm_ioplug_t *io, const snd_pcm_channel_area_t *a, snd_pcm_uframes_t o, snd_pcm_uframes_t n) {
    S *s = io->private_data;
    s->app += n;
    if (s->rec >= 0) {
        char *p = (char *)a->addr + (a->first + a->step * o) / 8;
        if (write(s->rec, p, n * a->step / 8) < 0) {
        }
    }
    return n;
}
static int prepare(snd_pcm_ioplug_t *io) {
    S *s = io->private_data;
    s->app = s->hw = 0;
    s->run = 0;
    struct itimerspec it = {{0}, {0, 1}};
    timerfd_settime(s->tfd, 0, &it, 0);
    lg(s, "prepare");
    return 0;
}
static int hwp(snd_pcm_ioplug_t *io, snd_pcm_hw_params_t *p) {
    S *s = io->private_data;
    (void)p;
    lg(s, "hw_params");
    return 0;
}
static int closef(snd_pcm_ioplug_t *io) {
    S *s = io->private_data;
    lg(s, "close");
    close(s->tfd);
    close(s->lock);
    if (s->rec >= 0) close(s->rec);
    free(s);
    return 0;
}
static int rev(snd_pcm_ioplug_t *io, struct pollfd *p, unsigned n, unsigned short *r) {
    S *s = io->private_data;
    unsigned long long x;
    (void)n;
    *r = 0;
    if (p[0].revents & POLLIN) {
        if (s->run) {
            if (read(s->tfd, &x, 8) < 0) {
            }
        }
        if (s->run) snd_pcm_avail_update(io->pcm);
        *r = POLLOUT;
        if (io->state == SND_PCM_STATE_SETUP || io->state == SND_PCM_STATE_XRUN) *r |= POLLERR;
    }
    return 0;
}
static const snd_pcm_ioplug_callback_t cb = {.start = start,
                                             .stop = stop,
                                             .pointer = pointer,
                                             .transfer = transfer,
                                             .prepare = prepare,
                                             .hw_params = hwp,
                                             .close = closef,
                                             .poll_revents = rev};
SND_PCM_PLUGIN_DEFINE_FUNC(discsim) {
    (void)root;
    snd_config_iterator_t i, n;
    const char *nm = "dac";
    int e;
    snd_config_for_each(i, n, conf) {
        snd_config_t *c = snd_config_iterator_entry(i);
        const char *id;
        if (snd_config_get_id(c, &id) < 0) continue;
        if (!strcmp(id, "name")) snd_config_get_string(c, &nm);
    }
    S *s = calloc(1, sizeof *s);
    snprintf(s->name, 64, "%s", nm);
    char l[100];
    snprintf(l, 100, "/tmp/sim/%s%s.lock", nm, getenv("SIM_DAC") ? getenv("SIM_DAC") : "");
    s->lock = open(l, O_CREAT | O_RDWR | O_CLOEXEC, 0666);
    if (flock(s->lock, LOCK_EX | LOCK_NB)) {
        lg(s, "BUSY");
        close(s->lock);
        free(s);
        return -EBUSY;
    }
    s->tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    s->rec = getenv("DAC_REC") ? open(getenv("DAC_REC"), O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0666) : -1;
    s->io.version = SND_PCM_IOPLUG_VERSION;
    s->io.name = "disc sim";
    s->io.callback = &cb;
    s->io.private_data = s;
    s->io.poll_fd = s->tfd;
    s->io.poll_events = POLLIN;
    s->io.mmap_rw = 0;
    if ((e = snd_pcm_ioplug_create(&s->io, name, stream, mode)) < 0) return e;
    unsigned fm[] = {SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_S24_LE, SND_PCM_FORMAT_S16_LE},
             ac[] = {SND_PCM_ACCESS_RW_INTERLEAVED, SND_PCM_ACCESS_MMAP_INTERLEAVED};
    snd_pcm_ioplug_set_param_list(&s->io, SND_PCM_IOPLUG_HW_ACCESS, 2, ac);
    snd_pcm_ioplug_set_param_list(&s->io, SND_PCM_IOPLUG_HW_FORMAT, 3, fm);
    snd_pcm_ioplug_set_param_minmax(&s->io, SND_PCM_IOPLUG_HW_CHANNELS, 2, 2);
    snd_pcm_ioplug_set_param_minmax(&s->io, SND_PCM_IOPLUG_HW_RATE, 8000, 384000);
    snd_pcm_ioplug_set_param_minmax(&s->io, SND_PCM_IOPLUG_HW_BUFFER_BYTES, 4096, 1 << 20);
    snd_pcm_ioplug_set_param_minmax(&s->io, SND_PCM_IOPLUG_HW_PERIOD_BYTES, 1024, 1 << 18);
    snd_pcm_ioplug_set_param_minmax(&s->io, SND_PCM_IOPLUG_HW_PERIODS, 2, 64);
    lg(s, "open");
    *pcmp = s->io.pcm;
    return 0;
}
SND_PCM_PLUGIN_SYMBOL(discsim);
