/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "discfw.h"
#include "sysconfig.h"
#include "screens.h"
#include "sqlite3.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define SONG_DB      DISCFW_DATA "/fiio/db/song.db"

/* Disco times the screen, locks it and powers off by itself, and orders the queue, so the matching discfw functions
 * are turned off. The rest of discfw's settings stay as the user has them. */
static const char *const OWNED[] = {
    "set lock.enabled 0",
    "set lib.scan manual",                                    /* MPD's own library isn't used, so don't read every file for it */
    "set play.order noloop",
    /* the Play button comes to Disco as an event, which knows about its queue, audiobooks and Sendspin */
    "set keys.play.short.on none", "set keys.play.short.off none", "set keys.play.double.on none", "set keys.play.double.off none",
    "set keys.play.long.on none", "set keys.play.long.off none",
    "set play.through_folders 0",
    "set play.crossfade 0",
    "set power.saver.dim_s 0", "set power.saver.off_s 0", "set power.saver.idle_off_min 0", "set power.saver.wifi_idle_min 0", "set power.saver.bt_idle_min 0",
    "set power.balanced.dim_s 0", "set power.balanced.off_s 0", "set power.balanced.idle_off_min 0", "set power.balanced.wifi_idle_min 0", "set power.balanced.bt_idle_min 0",
    "set power.performance.dim_s 0", "set power.performance.off_s 0",
    "set power.custom.dim_s 0", "set power.custom.off_s 0", "set power.custom.idle_off_min 0", "set power.custom.wifi_idle_min 0", "set power.custom.bt_idle_min 0",
};

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_fd = -1;
static discfw_state_t g_st = { .volume_pct = -1, .mode = "player" };
static discfw_bt_t g_bt = { .enabled = -1, .battery = -1 }, g_btl;   /* what is known; the list being received */
static int g_bt_result;
static int g_wifi = -1;                                    /* wifi.enabled as last reported and not taken yet */
static _Atomic int g_mpd_net;                              /* MPD Remote Control, for the link thread */
static _Atomic int g_level;                                /* the screen's brightness, for the link thread */
static char g_toast[160];
static discfw_charge_t g_charge = { .limit = -1, .gentle = -1, .temp_max = -1 };   /* -1 = not reported yet */
static int g_charge_new;
static int g_keys[8], g_key_n;
static time_t g_ota_asked;
static void (*g_vol_cb)(int);

int discfw_field(const char *line, const char *key, char *out, int cap) {
    size_t kl = strlen(key);
    out[0] = 0;
    for (const char *p = strchr(line, ' '); p; p = strchr(p, ' ')) {
        while (*p == ' ') p++;
        if (strncmp(p, key, kl) || p[kl] != '=') continue;
        int n = 0;
        for (p += kl + 1; *p && *p != ' ' && n < cap - 1; p++) {
            unsigned v;
            if (*p == '%' && sscanf(p + 1, "%2x", &v) == 1) {
                out[n++] = (char)v;
                p += 2;
            } else out[n++] = *p;
        }
        out[n] = 0;
        return 1;
    }
    return 0;
}

static int write_line(const char *line) {                  /* caller holds g_mu */
    size_t len = strlen(line);
    if (g_fd < 0) return -1;
    if (send(g_fd, line, len, MSG_NOSIGNAL) == (ssize_t)len) return 0;
    shutdown(g_fd, SHUT_RDWR);                             /* the reader sees the end and reconnects */
    return -1;
}
int discfw_send(const char *fmt, ...) {
    char line[2048];                                       /* the longest: an equalizer curve */
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof line - 1, fmt, ap);
    va_end(ap);
    if (n < 0 || n >= (int)sizeof line - 1) return -1;
    strcpy(line + n, "\n");
    pthread_mutex_lock(&g_mu);
    int rc = write_line(line);
    pthread_mutex_unlock(&g_mu);
    return rc;
}
int discfw_set(const char *key, int value) {
    return discfw_send("set %s %d", key, value);
}
int discfw_brightness(int level) {
    g_level = level;
    return discfw_set("ui.brightness", level);
}
int discfw_screen(int on) {
    return discfw_send("screen %s", on ? "on" : "off");
}
void discfw_get_state(discfw_state_t *out) {
    pthread_mutex_lock(&g_mu);
    *out = g_st;
    pthread_mutex_unlock(&g_mu);
}
int discfw_take_toast(char *out, int cap) {
    pthread_mutex_lock(&g_mu);
    int have = g_toast[0] != 0;
    snprintf(out, (size_t)cap, "%s", g_toast);
    g_toast[0] = 0;
    pthread_mutex_unlock(&g_mu);
    return have;
}
int discfw_take_charge(discfw_charge_t *out) {
    pthread_mutex_lock(&g_mu);
    int have = g_charge_new && g_charge.limit >= 0 && g_charge.gentle >= 0 && g_charge.temp_max >= 0;
    if (have) {
        *out = g_charge;
        g_charge_new = 0;
    }
    pthread_mutex_unlock(&g_mu);
    return have;
}
int discfw_ota(const char *verb) {
    pthread_mutex_lock(&g_mu);
    g_ota_asked = time(NULL);
    pthread_mutex_unlock(&g_mu);
    return discfw_send("ota %s", verb);
}
int discfw_take_key(void) {
    pthread_mutex_lock(&g_mu);
    int k = g_key_n ? g_keys[0] : 0;
    if (k) memmove(g_keys, g_keys + 1, (size_t)--g_key_n * sizeof *g_keys);
    pthread_mutex_unlock(&g_mu);
    return k;
}
static void (*g_headphones_cb)(void);
void discfw_on_headphones(void (*cb)(void)) {
    g_headphones_cb = cb;
}
void discfw_on_volume(void (*cb)(int pct)) {
    g_vol_cb = cb;
}

void discfw_bt_get(discfw_bt_t *out) {
    pthread_mutex_lock(&g_mu);
    *out = g_bt;
    out->on_air = g_bt.mac[0] && !strcmp(g_st.out, "bt");
    pthread_mutex_unlock(&g_mu);
}
int discfw_bt_take_result(void) {
    pthread_mutex_lock(&g_mu);
    int r = g_bt_result;
    g_bt_result = 0;
    pthread_mutex_unlock(&g_mu);
    return r;
}

int discfw_take_wifi(void) {
    pthread_mutex_lock(&g_mu);
    int w = g_wifi;
    g_wifi = -1;
    pthread_mutex_unlock(&g_mu);
    return w;
}

static int field_int(const char *line, const char *key, int missing) {
    char v[16];
    return discfw_field(line, key, v, sizeof v) && v[0] ? atoi(v) : missing;
}
static void bt_line(const char *tag, const char *line) {   /* caller holds g_mu */
    char v[64];
    if (!strcmp(tag, "!state")) {
        discfw_field(line, "btdev", g_bt.mac, sizeof g_bt.mac);
        discfw_field(line, "btname", g_bt.name, sizeof g_bt.name);
        discfw_field(line, "btcodec", g_bt.codec, sizeof g_bt.codec);
        g_bt.battery = field_int(line, "btbat", -1);
        discfw_field(line, "rxstatus", g_bt.status, sizeof g_bt.status);
        discfw_field(line, "rxtitle", g_bt.title, sizeof g_bt.title);
        discfw_field(line, "rxartist", g_bt.artist, sizeof g_bt.artist);
    } else if (!strcmp(tag, "!bt")) {
        discfw_field(line, "dev", g_bt.mac, sizeof g_bt.mac);
        discfw_field(line, "name", g_bt.name, sizeof g_bt.name);
        discfw_field(line, "codec", g_bt.codec, sizeof g_bt.codec);
        g_bt.battery = field_int(line, "battery", -1);
    } else if (!strcmp(tag, "!btrx")) {
        discfw_field(line, "status", g_bt.status, sizeof g_bt.status);
        discfw_field(line, "title", g_bt.title, sizeof g_bt.title);
        discfw_field(line, "artist", g_bt.artist, sizeof g_bt.artist);
    } else if (!strcmp(tag, "!set")) {
        if (discfw_field(line, "key", v, sizeof v) && !strcmp(v, "bt.enabled")) g_bt.enabled = field_int(line, "val", 0);
    } else if (!strncmp(line, "= adapter ", 10)) {         /* the answer to "bt list": this line, one per device, then ok */
        memset(&g_btl, 0, sizeof g_btl);
        g_btl.enabled = field_int(line, "enabled", 0);
        g_btl.present = field_int(line, "present", 0);
        g_btl.powered = field_int(line, "powered", 0);
        g_btl.lists = 1;
    } else if (!strncmp(line, "= device ", 9)) {
        if (!g_btl.lists || g_btl.n >= (int)(sizeof g_btl.dev / sizeof *g_btl.dev)) return;
        discfw_btdev_t *d = &g_btl.dev[g_btl.n++];
        discfw_field(line, "mac", d->mac, sizeof d->mac);
        discfw_field(line, "name", d->name, sizeof d->name);
        discfw_field(line, "codec", d->codec, sizeof d->codec);
        discfw_field(line, "codec_pref", d->pref, sizeof d->pref);
        d->paired = field_int(line, "paired", 0);
        d->connected = field_int(line, "connected", 0);
        d->audio = field_int(line, "audio", 0);
        d->battery = field_int(line, "battery", -1);
        d->shared_volume = discfw_field(line, "absvol", v, sizeof v) && !strcmp(v, "on");
    } else if (g_btl.lists && !strcmp(tag, "ok")) {
        g_bt.enabled = g_btl.enabled;
        g_bt.present = g_btl.present;
        g_bt.powered = g_btl.powered;
        g_bt.n = g_btl.n;
        memcpy(g_bt.dev, g_btl.dev, sizeof g_bt.dev);
        if (!++g_bt.lists) g_bt.lists = 1;
        g_btl.lists = 0;
    }
}
/* discsys words the end of a request as a message. Disco has its own, so those are dropped or become a result. */
static int bt_toast(const char *text) {                    /* caller holds g_mu; 1 = not for the user */
    static const char NO_VOLUME[] = ": no absolute volume";   /* on every connection of such headphones; Bluetooth's details say it */
    size_t len = strlen(text);
    if (len >= sizeof NO_VOLUME - 1 && !strcmp(text + len - (sizeof NO_VOLUME - 1), NO_VOLUME)) return 1;
    static const struct {
        const char *starts;
        int result;
    } M[] = {
        { "Connect: done", 0 }, { "Disconnect: done", 0 }, { "Paired, connecting", 0 }, { "Bluetooth codec: ", 0 },
        { "Disconnect failed", 0 }, { "Connect failed", DISCFW_BT_CONNECT_FAILED }, { "Pairing failed", DISCFW_BT_PAIR_FAILED },
        { "Clock set", 0 }, { "Forget: done", DISCFW_BT_FORGOTTEN }, { "Forget failed", DISCFW_BT_FORGET_FAILED },
    };
    for (size_t i = 0; i < sizeof M / sizeof *M; i++) if (!strncmp(text, M[i].starts, strlen(M[i].starts))) {
        if (M[i].result) g_bt_result = M[i].result;
        fprintf(stderr, "discsys: %s\n", text);
        return 1;
    }
    return 0;
}

static void ota_line(const char *line) {                   /* caller holds g_mu */
    char v[16];
    if (!discfw_field(line, "ota", g_st.ota.st, sizeof g_st.ota.st)) return;
    discfw_field(line, "otalabel", g_st.ota.label, sizeof g_st.ota.label);
    discfw_field(line, "otaerr", g_st.ota.err, sizeof g_st.ota.err);
    discfw_field(line, "otaneed", g_st.ota.need, sizeof g_st.ota.need);
    discfw_field(line, "otaphase", g_st.ota.phase, sizeof g_st.ota.phase);
    g_st.ota.size = discfw_field(line, "otasize", v, sizeof v) ? atol(v) : 0;
    g_st.ota.pct = discfw_field(line, "otapct", v, sizeof v) ? atoi(v) : 0;
    g_st.ota.done = discfw_field(line, "otadone", v, sizeof v) ? atoi(v) : 0;
    g_st.ota.blocks = discfw_field(line, "otablocks", v, sizeof v) ? atoi(v) : 0;
}
static void charge_line(const char *line) {                /* caller holds g_mu; one setting, asked for or changed by anyone */
    char k[32], v[16];
    if (!discfw_field(line, "key", k, sizeof k) || strncmp(k, "battery.", 8) || !discfw_field(line, "val", v, sizeof v)) return;
    if (!strcmp(k, "battery.limit")) g_charge.limit = atoi(v);
    else if (!strcmp(k, "battery.current")) g_charge.gentle = !strcmp(v, "reduced");
    else if (!strcmp(k, "battery.temp_max")) g_charge.temp_max = atoi(v);
    else return;
    g_charge_new = 1;
}
static void on_line(const char *line) {
    char tag[16] = "", v[160];
    sscanf(line, "%15s", tag);
    if (!strcmp(tag, "!ping")) {
        discfw_field(line, "n", v, sizeof v);
        discfw_send("pong %s", v);
        return;
    }
    int is_state = !strcmp(tag, "!state"), is_vol = !strcmp(tag, "!vol");
    int screen = -1;                                       /* off or not, if this line says it */
    if (discfw_field(line, is_state ? "screen" : "state", v, sizeof v) && (is_state || !strcmp(tag, "!screen"))) screen = !strcmp(v, "off");
    if (screen == 0) discfw_send("drawn");                 /* discsys holds the backlight back until the picture is ready */
    int vol = -1, key = 0;
    if (!strcmp(tag, "!key") && discfw_field(line, "action", v, sizeof v) && !strcmp(v, "none")) {   /* one that discsys leaves to us */
        char press[8];
        discfw_field(line, "press", press, sizeof press);
        discfw_field(line, "key", v, sizeof v);
        if (!strcmp(v, "play")) key = !strcmp(press, "short") ? DISCFW_KEY_PLAY : !strcmp(press, "double") ? DISCFW_KEY_NEXT : DISCFW_KEY_PREV;
        else key = !strcmp(v, "volup") ? DISCFW_KEY_NEXT : !strcmp(v, "voldown") ? DISCFW_KEY_PREV : 0;
    }
    pthread_mutex_lock(&g_mu);
    if (!strcmp(tag, "!screen") || !strcmp(tag, "!key")) g_st.button_seq++;
    if (screen >= 0) {
        if (screen && !g_st.screen_off) g_st.screen_offs++;
        g_st.screen_off = screen;
    }
    if (key && g_key_n < (int)(sizeof g_keys / sizeof *g_keys)) g_keys[g_key_n++] = key;
    if (is_state || is_vol) {
        if (discfw_field(line, is_vol ? "pct" : "vol", v, sizeof v)) vol = g_st.volume_pct = atoi(v);
        if (discfw_field(line, "out", v, sizeof v)) snprintf(g_st.out, sizeof g_st.out, "%.7s", v);
    }
    if (is_state && discfw_field(line, "mode", v, sizeof v)) snprintf(g_st.mode, sizeof g_st.mode, "%.15s", v);
    if (is_state || !strcmp(tag, "!uac")) g_st.uac_rate = field_int(line, is_state ? "uacrate" : "rate", 0);
    if (is_state || !strcmp(tag, "!ota")) ota_line(line);
    char mac[sizeof g_bt.mac];
    snprintf(mac, sizeof mac, "%s", g_bt.mac);
    bt_line(tag, line);
    int headphones = !strcmp(tag, "!bt") && g_bt.mac[0] && strcmp(mac, g_bt.mac) && !g_bt.codec[0] && !strcmp(g_st.mode, "player") && !strcmp(g_st.out, "dac");
    if ((!strcmp(tag, "!set") || !strcmp(tag, "ok")) && discfw_field(line, "key", v, sizeof v) && !strcmp(v, "wifi.enabled"))
        g_wifi = field_int(line, "val", -1);
    if (!strcmp(tag, "!set") || !strcmp(tag, "ok")) charge_line(line);
    if (!strcmp(tag, "!power")) g_st.lowbat_s = field_int(line, "lowbat", 0);
    if (!strcmp(tag, "!shutdown")) g_st.shutting_down = field_int(line, "reboot", 0) ? 2 : 1;
    if (!strcmp(tag, "!toast") && discfw_field(line, "text", v, sizeof v) && !bt_toast(v)) snprintf(g_toast, sizeof g_toast, "%s", v);
    if (!strcmp(tag, "err") && discfw_field(line, "msg", v, sizeof v)) {
        fprintf(stderr, "discsys: %s\n", v);
        g_btl.lists = 0;
        if (!strcmp(v, "unknown device") || !strcmp(v, "Bluetooth is off")) g_bt_result = DISCFW_BT_CONNECT_FAILED;
        if (g_ota_asked && time(NULL) - g_ota_asked < 3) snprintf(g_toast, sizeof g_toast, "%s", v);
        g_ota_asked = 0;
    }
    pthread_mutex_unlock(&g_mu);
    if (vol >= 0 && g_vol_cb) g_vol_cb(vol);
    if (headphones && g_headphones_cb) g_headphones_cb();
    ui_loop_wake();
}

static void ntp_send(void) {                               /* Automatic Time: Disco's own setting wins */
    int on = sysconfig_get("AUTO_TIME");
    if (on >= 0) discfw_set("time.ntp", on != 0);
}
void discfw_keys_send(void) {
    static const char *const PRESS[3] = { "short", "double", "long" };
    static const char *const COLUMN[3] = { "KEY_SINGLE_CLICK_SLE", "KEY_DOUBLE_CLICK_SLE", "KEY_LONG_PRESS_SLE" };
    for (int i = 0; i < 3; i++) {
        int act = sysconfig_get(COLUMN[i]), vol = act == 1 || act < 0;   /* 1 volume, 0 track, as FiiO stores it; unreadable: volume */
        for (int off = 0; off < 2; off++) {
            discfw_send("set keys.volup.%s.%s %s", PRESS[i], off ? "off" : "on", vol ? "vol_up" : "none");
            discfw_send("set keys.voldown.%s.%s %s", PRESS[i], off ? "off" : "on", vol ? "vol_down" : "none");
        }
    }
}

/* An input device by the start of its name; -1 = not there. */
static int input_find(const char *want) {
    for (int i = 0; i < 8; i++) {
        char p[64], name[64] = "";
        snprintf(p, sizeof p, "/sys/class/input/event%d/device/name", i);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        int hit = fgets(name, sizeof name, f) && !strncmp(name, want, strlen(want));
        fclose(f);
        if (hit) return i;
    }
    return -1;
}
const char *discfw_touch_dev(void) {
    static char dev[32] = "";
    if (!dev[0]) {
        int i = input_find("cst816t");
        snprintf(dev, sizeof dev, "/dev/input/event%d", i < 0 ? 1 : i);   /* 1: where it is on FiiO's kernel */
    }
    return dev;
}
/* discsys tells about a long press when it starts, never when it ends, so the kernel is asked, as discsys itself does for
 * the power button. FiiO's kernel sends 263 from the moment it sees a hold until the button is let go (discfw,
 * docs/STOCK_KERNEL.md). */
int discfw_volup_held(void) {
    static int fd = -2;
    if (fd == -2) {
        char p[32];
        int i = input_find("x2000_key");
        snprintf(p, sizeof p, "/dev/input/event%d", i);
        fd = i < 0 ? -1 : open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    }
    enum { HOLD = 263, BITS = 8 * sizeof(long) };
    unsigned long down[KEY_MAX / BITS + 1] = { 0 };
    if (fd < 0 || ioctl(fd, EVIOCGKEY(sizeof down), down) < 0) return -1;
    return (int)(down[HOLD / BITS] >> (HOLD % BITS)) & 1;
}
void discfw_log_open(void) {
    struct stat st;
    if (fstat(2, &st) != 0 || !S_ISCHR(st.st_mode)) return;   /* somebody already collects them */
    rename("/run/disco.log", "/run/disco.log.1");             /* the one before a crash */
    if (freopen("/run/disco.log", "a", stderr)) setvbuf(stderr, NULL, _IOLBF, 0);
}

static int link_open(const char *name) {
    const char *dir = getenv("DISC_RUN_DIR");
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s/%s", dir ? dir : "/run", name);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd >= 0 && connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        close(fd);
        fd = -1;
    }
    return fd;
}
static void *link_thread(void *arg) {
    (void)arg;
    char buf[8192];
    int tries = 0;
    for (;;) {
        int fd = link_open("discsys.sock");
        if (fd < 0) {
            if (tries < 100) tries++;                      /* at startup it comes up at the same time as Disco */
            usleep(tries < 100 ? 100000 : 1000000);
            continue;
        }
        pthread_mutex_lock(&g_mu);
        g_fd = fd;
        pthread_mutex_unlock(&g_mu);
        for (unsigned i = 0; i < sizeof OWNED / sizeof *OWNED; i++) discfw_send("%s", OWNED[i]);
        discfw_keys_send();
        ntp_send();
        if (g_level) discfw_brightness(g_level);
        discfw_set("net.mpd", g_mpd_net);                  /* discfw has it on; only a change restarts MPD */
        discfw_send("hello ui");
        discfw_send("get wifi.enabled");
        discfw_send("get battery.limit");
        discfw_send("get battery.current");
        discfw_send("get battery.temp_max");
        discfw_send("bt list");
        size_t n = 0;
        ssize_t r;
        while ((r = read(fd, buf + n, sizeof buf - 1 - n)) > 0 || (r < 0 && errno == EINTR)) {
            if (r < 0) continue;
            n += (size_t)r;
            buf[n] = 0;
            char *s = buf, *e;
            while ((e = strchr(s, '\n'))) {
                *e = 0;
                on_line(s);
                s = e + 1;
            }
            n = strlen(s);
            memmove(buf, s, n + 1);
            if (n == sizeof buf - 1) n = 0;                /* a line longer than the buffer: not one of ours */
        }
        pthread_mutex_lock(&g_mu);
        g_st.lowbat_s = 0;
        g_fd = -1;
        pthread_mutex_unlock(&g_mu);
        close(fd);
        fprintf(stderr, "discsys: connection lost, reconnecting\n");
        sleep(1);
    }
    return NULL;
}
void discfw_mpd_net(int on) {
    g_mpd_net = on != 0;
    discfw_set("net.mpd", g_mpd_net);
}

/* The battery comes from discd directly: discsys passes on changes only, and the current is worth a look more often. */
#ifndef BATTERY_EVERY_MS
#define BATTERY_EVERY_MS 15000
#endif
#define BATTERY_STALE_MS 60000
static discfw_battery_t g_bat = { .pct = -1, .limit = 100, .cycles = -1 };
static uint32_t mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u);
}
/* "ok cap=..." or "!bat cap=...". 1 = the answer to our question has news that discsys may never hear: discd looks at the
 * charger before it answers, and then finds nothing new to announce when it looks by itself the next time (discfw 1.0.2). */
static int battery_line(const char *line) {
    static char vbus_last[12], stage_last[12];
    char vbus[12], stage[12];
    discfw_battery_t b = { .pct = field_int(line, "cap", -1) };
    if (b.pct < 0 || b.pct > 100 || !discfw_field(line, "state", b.state, sizeof b.state) || !strcmp(b.state, "unknown")) return 0;
    b.mv = field_int(line, "mv", 0);
    b.ma = field_int(line, "ma", 0);
    b.temp = field_int(line, "temp", 0);
    b.skip = field_int(line, "skip", 0) != 0;
    b.limit = b.skip ? 100 : field_int(line, "limit", 100);
    discfw_field(line, "vbus", vbus, sizeof vbus);
    discfw_field(line, "stage", stage, sizeof stage);
    b.powered = strcmp(b.state, "battery") != 0;
    b.ms = mono_ms();
    pthread_mutex_lock(&g_mu);
    b.cycles = field_int(line, "cycles", g_bat.cycles);    /* only in answers, not in announcements */
    if (!discfw_field(line, "health", b.health, sizeof b.health)) memcpy(b.health, g_bat.health, sizeof b.health);
    int changed = b.pct != g_bat.pct || strcmp(b.state, g_bat.state);
    b.seq = g_bat.seq + 1;
    g_bat = b;
    pthread_mutex_unlock(&g_mu);
    if (changed) ui_loop_wake();
    if (strcmp(vbus, vbus_last) || strcmp(stage, stage_last)) changed = 1;
    strcpy(vbus_last, vbus);
    strcpy(stage_last, stage);
    return changed && !strncmp(line, "ok ", 3);
}
int discfw_charge_once(int on) {
    if (discfw_send("charge %s", on ? "full" : "limit") != 0) return -1;
    pthread_mutex_lock(&g_mu);
    g_bat.skip = on != 0;                                  /* until the next reading says it */
    pthread_mutex_unlock(&g_mu);
    return 0;
}
int discfw_battery(discfw_battery_t *out) {
    pthread_mutex_lock(&g_mu);
    *out = g_bat;
    pthread_mutex_unlock(&g_mu);
    return out->seq && mono_ms() - out->ms < BATTERY_STALE_MS;
}
static void *battery_thread(void *arg) {
    (void)arg;
    char buf[1024];
    for (;;) {
        int fd = link_open("discd.sock");
        if (fd < 0) {
            sleep(5);
            continue;
        }
        size_t n = 0;
        int ok = send(fd, "watch\n", 6, MSG_NOSIGNAL) == 6;   /* a cable shows at once */
        uint32_t asked = mono_ms() - BATTERY_EVERY_MS;
        while (ok) {
            uint32_t age = mono_ms() - asked;
            if (age >= BATTERY_EVERY_MS) {
                if (send(fd, "battery\n", 8, MSG_NOSIGNAL) != 8) break;
                asked = mono_ms();
                age = 0;
            }
            struct pollfd p = { .fd = fd, .events = POLLIN };
            int k = poll(&p, 1, (int)(BATTERY_EVERY_MS - age));
            if (k == 0 || (k < 0 && errno == EINTR)) continue;
            ssize_t r = k < 0 ? -1 : read(fd, buf + n, sizeof buf - 1 - n);
            if (r <= 0) break;
            n += (size_t)r;
            buf[n] = 0;
            char *s = buf, *e;
            while ((e = strchr(s, '\n'))) {
                *e = 0;
                if (battery_line(s)) {                     /* says what is so already, and makes discd tell everyone */
                    const char *again = g_bat.skip ? "charge full\n" : "charge limit\n";
                    if (send(fd, again, strlen(again), MSG_NOSIGNAL) < 0) ok = 0;
                }
                s = e + 1;
            }
            n = strlen(s);
            memmove(buf, s, n + 1);
            if (n == sizeof buf - 1) n = 0;
        }
        close(fd);
        fprintf(stderr, "discd: connection lost, reconnecting\n");
        sleep(2);
    }
    return NULL;
}
void discfw_start(void) {
    pthread_t t;
    if (pthread_create(&t, NULL, battery_thread, NULL) == 0) pthread_detach(t);
    if (pthread_create(&t, NULL, link_thread, NULL) == 0) pthread_detach(t);
    else fprintf(stderr, "discsys: couldn't start the link\n");
}

static void db_run(sqlite3 *c, const char *sql) {
    char *e = NULL;
    if (sqlite3_exec(c, sql, NULL, NULL, &e) != SQLITE_OK) fprintf(stderr, "databases: %s\n", e ? e : "failed");
    sqlite3_free(e);
}
/* The ten built-in equalizer presets. On stock FiiO's player puts its own in this table, and a library that came from
 * stock keeps those; these are Disco's, in the same format, for a system that never had it. */
static void presets_seed(sqlite3 *c) {
    static const struct {
        const char *name;
        signed char db[10];                                /* 32 Hz to 16 kHz */
    } P[] = {
        { "Jazz", { 3, 2, 1, 2, -1, -1, 0, 1, 2, 3 } },          { "Rock", { 4, 3, 2, 0, -1, -1, 1, 2, 3, 4 } },
        { "R&B", { 3, 5, 4, 1, -2, -1, 1, 2, 2, 2 } },           { "Hip-Hop", { 5, 4, 2, 2, -1, -1, 1, 0, 1, 2 } },
        { "Pop", { -1, 0, 1, 2, 3, 3, 2, 1, 0, -1 } },           { "Dance", { 5, 4, 2, 0, 0, -1, 0, 2, 3, 3 } },
        { "Classical", { 3, 2, 1, 0, 0, 0, -1, 0, 2, 3 } },      { "Retro", { -3, -1, 1, 2, 3, 3, 2, 0, -2, -4 } },
        { "Sibilance 1", { 0, 0, 0, 0, 0, 0, 0, -1, -3, -1 } },  { "Sibilance 2", { 0, 0, 0, 0, 0, 0, 0, -2, -6, -2 } },
    };
    static const int HZ[10] = { 32, 64, 125, 250, 500, 1000, 2000, 4000, 8000, 16000 };
    for (int p = 0; p < 10; p++) {
        char js[1200], *sql;
        int n = 0;
        for (int b = 0; b < 10; b++)
            n += snprintf(js + n, sizeof js - (size_t)n, "%s{\"filterType\":0,\"frequency\":%d,\"gain\":\"%d.0\",\"position\":%d,\"qValue\":\"0.7\"}",
                          b ? "," : "[", HZ[b], P[p].db[b], b);
        sql = sqlite3_mprintf("INSERT INTO PEQ (STYLE_NAME,MASTER_GAIN,PARAMS_JSON,STYLE_PRESET) SELECT %Q,0,'%q]',%d "
                              "WHERE NOT EXISTS(SELECT 1 FROM PEQ WHERE STYLE_PRESET=%d);", P[p].name, js, p + 1, p + 1);
        if (sql) db_run(c, sql);
        sqlite3_free(sql);
    }
}
static int db_answer(sqlite3 *c, const char *sql) {        /* a query with one number as its answer; -1 = failed */
    sqlite3_stmt *st;
    int n = -1;
    if (sqlite3_prepare_v2(c, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}
static void song_tables(sqlite3 *c) {
    db_run(c, "CREATE TABLE IF NOT EXISTS SONG (ID INTEGER PRIMARY KEY AUTOINCREMENT, " DISCFW_SONG_COLS ", ACCENT INTEGER DEFAULT 0);"
            "CREATE TABLE IF NOT EXISTS MY_LOVE (ID INTEGER PRIMARY KEY AUTOINCREMENT, " DISCFW_SONG_COLS ", UNIQUE(PATH,TRACK));"
            "CREATE TABLE IF NOT EXISTS CUSTOM_PLAYLIST_INDEX (LIST_ID INTEGER PRIMARY KEY, LIST_NAME TEXT, M3U_PATH TEXT);"
            /* the unique key starts with PATH so that a playlist read by PLAYLIST_ID comes back in the order added */
            "CREATE TABLE IF NOT EXISTS CUSTOM_PLAYLIST (ID INTEGER PRIMARY KEY AUTOINCREMENT, PLAYLIST_ID INTEGER, " DISCFW_SONG_COLS
            ", UNIQUE(PATH,TRACK,PLAYLIST_ID));"
            "CREATE INDEX IF NOT EXISTS DISCO_PLAYLIST_ID ON CUSTOM_PLAYLIST(PLAYLIST_ID);"
            "CREATE TABLE IF NOT EXISTS PLAYLIST_INFO (ID INTEGER PRIMARY KEY AUTOINCREMENT, NAME TEXT, ADD_TIME INT8);"
            "CREATE TABLE IF NOT EXISTS PEQ (ID INTEGER PRIMARY KEY AUTOINCREMENT, STYLE_NAME TEXT, MASTER_GAIN REAL, PARAMS_JSON TEXT, STYLE_PRESET INT);"
            "CREATE TABLE IF NOT EXISTS LIST_SONG_0 (ID INTEGER PRIMARY KEY, " DISCFW_SONG_COLS ");"
            "CREATE TABLE IF NOT EXISTS LIST_SONG_3 (ID INTEGER PRIMARY KEY, POS_ID INT);");
    presets_seed(c);
}
static void sysconfig_table(sqlite3 *c) {
    db_run(c, "CREATE TABLE IF NOT EXISTS SYSCONFIG (ID INTEGER PRIMARY KEY, WORK_MODE INT DEFAULT 0, PLAY_MODE INT DEFAULT 0,"
                    "ARTIST_CLASS_TYPE INT DEFAULT 0, FOLDER_JUMP INT DEFAULT 0, LANGUAGE INT DEFAULT 0, AUTO_TIME INT DEFAULT 1,"
                    "POWER_SAVE INT DEFAULT 0, CHARGE_PROTECT INT DEFAULT 0,"
                    "SCREEN_ROT INT DEFAULT 0, KEY_SINGLE_CLICK_SLE INT DEFAULT 1, KEY_DOUBLE_CLICK_SLE INT DEFAULT 1, KEY_LONG_PRESS_SLE INT DEFAULT 1);"
                    "INSERT OR IGNORE INTO SYSCONFIG (ID) VALUES (1);");
    static const char *const NEWER[] = { "SCREEN_ROT INT DEFAULT 0", "KEY_SINGLE_CLICK_SLE INT DEFAULT 1", "KEY_DOUBLE_CLICK_SLE INT DEFAULT 1",
                                         "KEY_LONG_PRESS_SLE INT DEFAULT 1" };
    for (int i = 0; i < 4; i++) {                      /* a table from FiiO's older firmware; fails where they exist */
        char sql[96];
        snprintf(sql, sizeof sql, "ALTER TABLE SYSCONFIG ADD COLUMN %s;", NEWER[i]);
        sqlite3_exec(c, sql, NULL, NULL, NULL);
    }
}
/* On stock, FiiO's player creates these on first boot; here nobody else does. Every later start only checks, with one
 * query for each file, that all of it is there. */
void discfw_databases(void) {
    mkdir(DISCFW_DATA "/fiio", 0755);
    mkdir(DISCFW_DATA "/fiio/db", 0755);
    sqlite3 *c = NULL;
    if (sqlite3_open(SONG_DB, &c) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 8000);
        if (db_answer(c, "SELECT (SELECT COUNT(*) FROM sqlite_master WHERE name IN ('SONG','MY_LOVE','CUSTOM_PLAYLIST_INDEX','CUSTOM_PLAYLIST',"
                         "'DISCO_PLAYLIST_ID','PLAYLIST_INFO','PEQ','LIST_SONG_0','LIST_SONG_3'))=9 AND "
                         "(SELECT COUNT(DISTINCT STYLE_PRESET) FROM PEQ WHERE STYLE_PRESET BETWEEN 1 AND 10)=10;") != 1)
            song_tables(c);
    }
    sqlite3_close(c);
    c = NULL;
    if (sqlite3_open(SYSCONFIG_DB, &c) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 3000);
        /* fails when a column is missing, and counts 0 without the row */
        if (db_answer(c, "SELECT COUNT(*) FROM (SELECT SCREEN_ROT,KEY_SINGLE_CLICK_SLE,KEY_DOUBLE_CLICK_SLE,KEY_LONG_PRESS_SLE FROM SYSCONFIG WHERE ID=1);") != 1)
            sysconfig_table(c);
    }
    sqlite3_close(c);
}
