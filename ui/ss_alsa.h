/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Sendspin's sound on discfw: straight to the output discfw uses now (headphones, S/PDIF, Bluetooth, USB DAC), through
 * aplay and discfw's own ALSA devices, so the equalizer and the volume keep working. No AirPlay in between.
 * Only one program can have the DAC, so MPD is paused first; its connection also tells which output is on, and the
 * volume where that is done in software. Everything runs from the Sendspin loop; nothing here waits long. */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
/* sockets for the Sendspin side of the program */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <linux/sockios.h>
#include "sendspin_crypto.h"
#include "soundtap.h"

#define AP_FRAMES 352
#define AP_RATE   44100
#define AO_BUFFER_MS 200                                   /* what aplay is asked to keep in ALSA */
#define AO_PERIOD_MS 20
#define AO_PIPE   16384                                    /* 93 ms more, in the pipe */
#define AO_SETTLE_MS 600                                   /* silence first, until the buffers are full and their delay is known */

typedef struct {
    int open;
    int fd;                      /* the pipe to aplay, -1 none */
    pid_t pid;
    int fails;
    long long retry_at, settled_at;
    int mpd, mpd_idle;           /* connection; waiting in "idle" */
    long long mpd_retry;
    char dev[24];
    int gain;                    /* Q15: the volume of an output that has none of its own */
    int soft, vol;               /* that is such an output; the volume, 0..100 */
    char flag[128];              /* exists while the sound output is ours (ma.c waits for it to go) */
    int err_n;                   /* sync: smoothed distance from the wanted play time */
    double err_us;
    uint8_t part[AP_FRAMES * 4 + 8];
    int part_n;                  /* a packet the pipe took only part of */
} airplay_t;

static void ap_rnd(uint8_t *b, int n) {
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(b, 1, (size_t)n, f) != (size_t)n) {
        for (int i = 0; i < n; i++) b[i] = (uint8_t)rand();
    }
    if (f) fclose(f);
}
static void b64_enc(const uint8_t *in, int len, char *out) {   /* the standard alphabet, without '=' padding */
    ssc_b64url_enc(in, (size_t)len, out);
    for (; *out; out++) *out = *out == '-' ? '+' : *out == '_' ? '/' : *out;
}
static long long ao_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ---------------------------------------------------------------- MPD: paused while Sendspin plays; output and volume */
static void ao_mpd_close(airplay_t *a) {
    if (a->mpd >= 0) close(a->mpd);
    a->mpd = -1;
    a->mpd_idle = 0;
}
/* send a command (NULL: only read) and collect the answer up to OK; -1 = no connection */
static int ao_mpd(airplay_t *a, const char *cmd, char *out, size_t cap) {
    size_t n = 0;
    out[0] = 0;
    if (a->mpd < 0) return -1;
    if (cmd && send(a->mpd, cmd, strlen(cmd), MSG_NOSIGNAL) != (ssize_t)strlen(cmd)) {
        ao_mpd_close(a);
        return -1;
    }
    while (n < cap - 1) {
        ssize_t r = read(a->mpd, out + n, cap - 1 - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += (size_t)r;
        out[n] = 0;
        char *last = n >= 2 ? out + n - 2 : out;           /* the start of the last line */
        while (last > out && last[-1] != '\n') last--;
        if (out[n - 1] == '\n' && (!strncmp(last, "OK", 2) || !strncmp(last, "ACK ", 4))) return 0;
    }
    ao_mpd_close(a);
    return -1;
}
static int ao_spdif(void) {                                /* discfw writes the S/PDIF choice into MPD's configuration */
    FILE *f = fopen("/run/mpd.conf", "r");
    char l[160];
    int on = 0;
    while (f && fgets(l, sizeof l, f)) if (strstr(l, "\"disc_spdif\"")) on = 1;
    if (f) fclose(f);
    return on;
}
static void ao_stop(airplay_t *a);
static void ao_look(airplay_t *a) {                        /* which output is on, and how loud */
    char r[4096], name[32] = "", dev[24];
    int vol = 100;
    if (ao_mpd(a, "outputs\n", r, sizeof r) != 0) return;
    for (char *l = strtok(r, "\n"); l; l = strtok(NULL, "\n")) {
        static char cur[32];
        if (!strncmp(l, "outputname: ", 12)) snprintf(cur, sizeof cur, "%.31s", l + 12);
        else if (!strcmp(l, "outputenabled: 1")) snprintf(name, sizeof name, "%s", cur);
    }
    if (ao_mpd(a, "status\n", r, sizeof r) != 0) return;
    char *v = strstr(r, "volume: ");
    if (v) vol = atoi(v + 8);
    int soft = !strcmp(name, "BT") || !strcmp(name, "USB");    /* the DAC has its own volume */
    snprintf(dev, sizeof dev, "%s", !strcmp(name, "BT") ? "plug:disc_bt" : !strcmp(name, "USB") ? "plug:disc_usb" : ao_spdif() ? "disc_spdif24" : "default");
    if (vol < 0 || vol > 100) vol = 100;
    a->soft = soft;
    a->vol = vol;
    a->gain = !soft || vol == 100 ? 32768 : (int)(32768 * (exp(vol / 25.0) - 1) / (exp(4.0) - 1));   /* MPD's own curve */
    if (strcmp(dev, a->dev)) {
        if (a->dev[0]) ao_stop(a);
        snprintf(a->dev, sizeof a->dev, "%s", dev);
        a->fails = 0;
        fprintf(stderr, "output: %s\n", dev);
    }
}
static int ao_mpd_connect(airplay_t *a) {
    const char *path = getenv("DISCO_MPD_SOCK");
    struct sockaddr_un s = { .sun_family = AF_UNIX };
    struct timeval tv = { 1, 0 };
    char r[4096];
    snprintf(s.sun_path, sizeof s.sun_path, "%s", path ? path : "/run/mpd.sock");
    a->mpd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (a->mpd < 0) return -1;
    setsockopt(a->mpd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(a->mpd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (connect(a->mpd, (struct sockaddr *)&s, sizeof s) != 0) ao_mpd_close(a);
    return ao_mpd(a, NULL, r, sizeof r);
}
static int ao_mpd_open(airplay_t *a) {
    char r[512];
    if (ao_mpd_connect(a) != 0 || ao_mpd(a, "pause 1\n", r, sizeof r) != 0) return -1;
    ao_look(a);
    return a->mpd >= 0 ? 0 : -1;
}
static void ao_mpd_watch(airplay_t *a) {                   /* follow the output and the volume while playing */
    static const char IDLE[] = "idle output mixer\n";
    char r[4096];
    if (a->mpd < 0) {                                      /* MPD restarts when S/PDIF is switched */
        if (ao_ms() < a->mpd_retry) return;
        a->mpd_retry = ao_ms() + 1000;
        if (ao_mpd_open(a) != 0) return;
    }
    if (!a->mpd_idle) {
        if (send(a->mpd, IDLE, sizeof IDLE - 1, MSG_NOSIGNAL) != sizeof IDLE - 1) ao_mpd_close(a);
        else a->mpd_idle = 1;
        return;
    }
    struct pollfd p = { a->mpd, POLLIN, 0 };
    if (poll(&p, 1, 0) <= 0) return;
    a->mpd_idle = 0;
    if (ao_mpd(a, NULL, r, sizeof r) == 0) ao_look(a);
}

/* ---------------------------------------------------------------- aplay */
static void ao_stop(airplay_t *a) {
    if (a->fd >= 0) close(a->fd);
    a->fd = -1;
    a->part_n = 0;
    if (a->pid <= 0) return;
    kill(a->pid, SIGTERM);
    for (int i = 0; i < 40 && waitpid(a->pid, NULL, WNOHANG) == 0; i++) {
        if (i == 30) kill(a->pid, SIGKILL);
        usleep(10000);
    }
    a->pid = 0;
}
static int ao_start(airplay_t *a) {
    const char *prog = getenv("SS_APLAY");                 /* the tests use their own */
    char buf[16], per[16];
    int p[2];
    snprintf(buf, sizeof buf, "%d", AO_BUFFER_MS * 1000);
    snprintf(per, sizeof per, "%d", AO_PERIOD_MS * 1000);
    char *argv[] = { "aplay", "-q", "-D", a->dev, "-t", "raw", "-f", "S16_LE", "-r", "44100", "-c", "2", "-B", buf, "-F", per, "-", NULL };
    if (pipe2(p, O_CLOEXEC) != 0) return -1;
    fcntl(p[1], F_SETPIPE_SZ, AO_PIPE);
    fcntl(p[1], F_SETFL, O_NONBLOCK);
    posix_spawn_file_actions_t fa;
    posix_spawnattr_t at;
    sigset_t def;
    sigemptyset(&def);
    sigaddset(&def, SIGPIPE);
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, p[0], 0);
    posix_spawnattr_init(&at);
    posix_spawnattr_setsigdefault(&at, &def);
    posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSIGDEF);
    extern char **environ;
    char tap[] = "LD_PRELOAD=" SOUNDTAP_LIB, **env = NULL; /* themes that move to the music hear this too (soundtap.h) */
    if (!getenv("LD_PRELOAD") && access(SOUNDTAP_LIB, R_OK) == 0) {
        size_t n = 0;
        while (environ[n]) n++;
        if ((env = malloc((n + 2) * sizeof *env))) {
            memcpy(env, environ, n * sizeof *env);
            env[n] = tap;
            env[n + 1] = NULL;
        }
    }
    int rc = posix_spawnp(&a->pid, prog ? prog : "aplay", &fa, &at, argv, env ? env : environ);
    free(env);
    posix_spawnattr_destroy(&at);
    posix_spawn_file_actions_destroy(&fa);
    close(p[0]);
    if (rc != 0) {
        close(p[1]);
        a->pid = 0;
        return -1;
    }
    a->fd = p[1];
    a->settled_at = ao_ms() + AO_SETTLE_MS;
    a->err_n = 0;
    a->err_us = 0;
    return 0;
}

/* ---------------------------------------------------------------- what sendspin.c calls */
static void ap_init(airplay_t *a) {
    a->fd = a->mpd = -1;
    a->gain = 32768;
}
static void ap_close(airplay_t *a) {
    ao_stop(a);
    ao_mpd_close(a);
    a->open = 0;
    a->dev[0] = 0;
    a->fails = 0;
    if (a->flag[0]) unlink(a->flag);
}
static int ap_open(airplay_t *a) {
    if (a->flag[0]) {
        int fd = open(a->flag, O_WRONLY | O_CREAT, 0600);
        if (fd >= 0) close(fd);
    }
    if (ao_mpd_open(a) != 0) {                             /* no MPD: the Disc is in another working mode */
        ap_close(a);
        return -1;
    }
    a->open = 1;
    a->retry_at = 0;
    return 0;
}
/* keep aplay running; it ends when its output goes away, or when the DAC was still in use */
static void ap_service(airplay_t *a) {
    ao_mpd_watch(a);
    if (a->pid > 0 && waitpid(a->pid, NULL, WNOHANG) == a->pid) {
        a->pid = 0;
        ao_stop(a);
        a->fails++;
        a->retry_at = ao_ms() + (a->fails < 10 ? 200 : 2000);
        fprintf(stderr, "output: %s ended (%d)\n", a->dev, a->fails);
    }
    if (a->pid <= 0 && ao_ms() >= a->retry_at && a->dev[0] && ao_start(a) != 0) a->retry_at = ao_ms() + 2000;
    if (a->pid > 0 && a->fails && ao_ms() > a->settled_at + 5000) a->fails = 0;
}
/* 1 when the next packet fits */
static int ap_ready(airplay_t *a) {
    if (a->fd < 0) return 0;
    if (a->part_n > 0) {
        ssize_t w = write(a->fd, a->part, (size_t)a->part_n);
        if (w <= 0) return 0;
        a->part_n -= (int)w;
        memmove(a->part, a->part + w, (size_t)a->part_n);
        if (a->part_n) return 0;
    }
    struct pollfd p = { a->fd, POLLOUT, 0 };
    return poll(&p, 1, 0) > 0 && (p.revents & POLLOUT) && !(p.revents & POLLERR);
}
/* how long until a frame written now is heard, us; -1 while that isn't known yet */
static long long ap_delay_us(airplay_t *a) {
    int queued = 0;
    if (a->fd < 0 || ao_ms() < a->settled_at || ioctl(a->fd, FIONREAD, &queued) != 0) return -1;
    return (long long)(queued + a->part_n) / 4 * 1000000 / AP_RATE + (AO_BUFFER_MS + AO_PERIOD_MS / 2) * 1000;
}
static void ap_send(airplay_t *a, const int16_t *pcm, int frames) {   /* pcm NULL: silence; at most AP_FRAMES + 1 */
    int16_t s[(AP_FRAMES + 1) * 2];
    int n = frames * 4;
    if (a->fd < 0 || a->part_n) return;
    for (int i = 0; i < frames * 2; i++) s[i] = !pcm ? 0 : (int16_t)((pcm[i] * a->gain) >> 15);
    ssize_t w = write(a->fd, s, (size_t)n);
    if (w < 0) w = errno == EAGAIN ? 0 : n;                /* aplay is gone: ap_service sees it */
    a->part_n = n - (int)w;
    memcpy(a->part, (uint8_t *)s + w, (size_t)a->part_n);
}
