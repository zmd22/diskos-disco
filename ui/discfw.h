/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* discfw.c: the link to discfw's system service (discsys), used only by the discfw build (make DISCFW=1).
 * discsys owns the buttons, the screen's power, the volume, the radios and power-off. */
#ifndef DISCFW_H
#define DISCFW_H

#include <stdint.h>

#ifdef DISKOS_DISCFW
#define ON_DISCFW 1
#else
#define ON_DISCFW 0
#endif

typedef struct {
    int volume_pct;            /* 0..100, -1 until discsys reports it */
    char mode[16];             /* "player", "storage", "usbdac", "btrx", "airplay", "rtp" */
    char out[8];               /* "dac", "bt", "usb" */
    int shutting_down;
    unsigned button_seq;       /* goes up with every button press and every change of the screen that discsys reports */
    int lowbat_s;              /* the battery is empty: seconds until discfw switches off, 0 = no */
    struct {                   /* update over Wi-Fi, as discsys reports it */
        char st[12];           /* "off", "idle", "checking", "current", "available", "downloading", "verifying", "ready", "installing", "error" */
        char label[64];        /* the offered version */
        char err[12];          /* why it failed */
        char need[8];          /* MB that must be free, when they aren't */
        char phase[12];        /* while installing: "start", "test", "write", ... */
        long size;
        int pct, done, blocks;
    } ota;
} discfw_state_t;
/* Bluetooth as discsys sees it: it owns the radio, pairing, reconnecting and the codec. Disco shows it and asks. */
typedef struct {
    char mac[18], name[64];
    char codec[12];            /* in use, "" when not playing to it */
    char pref[12];             /* the codec asked for: "auto", "SBC", "AAC", "aptX", "aptX-HD", "LDAC", "Opus" */
    int paired, connected, audio, battery;                 /* battery: -1 unknown */
} discfw_btdev_t;
enum { DISCFW_BT_CONNECT_FAILED = 1, DISCFW_BT_PAIR_FAILED, DISCFW_BT_FORGOTTEN, DISCFW_BT_FORGET_FAILED };
typedef struct {
    int enabled;               /* the setting: 1/0, -1 until discsys reports it */
    int present, powered;      /* the adapter */
    unsigned lists;            /* counts finished device lists, 0 = none yet */
    int n;
    discfw_btdev_t dev[32];
    char mac[18], name[64], codec[12];                     /* the headphones the sound can go to, "" = none */
    int battery;
    int on_air;                /* discfw plays through them */
    char title[128], artist[128], status[16];              /* receiving from a phone */
} discfw_bt_t;
/* The battery as discfw's hardware service (discd) reads it from the gauge and the charger chips */
typedef struct {
    int pct, mv, ma;           /* ma: into the battery, negative while it drains; 0 = not read */
    int temp;                  /* 0.1 degrees C */
    int limit;                 /* charging stops here, 100 = no limit (also while it is skipped once) */
    int skip;                  /* the limit is skipped until the cable comes out */
    char state[12];            /* "battery", "charging", "full", "held" (at the limit), "hot", "idle" */
    int powered;               /* on external power */
    uint32_t seq;              /* counts the readings */
    uint32_t ms;               /* when this one was taken (CLOCK_MONOTONIC) */
} discfw_battery_t;
/* discfw's own charging settings. It saves and applies them; Disco shows what it has. */
typedef struct {
    int limit;                 /* 50..100 % */
    int gentle;                /* 0.6 A instead of 1.3 A */
    int temp_max;              /* no charging above this battery temperature in degrees C, 0 = no limit */
} discfw_charge_t;
enum { DISCFW_KEY_PLAY = 1, DISCFW_KEY_NEXT, DISCFW_KEY_PREV };

/* The columns every list table shares with FiiO's own schema, so a library made by stock Disco keeps working. */
#define DISCFW_SONG_COLS "PATH TEXT, NAME TEXT, TITLE TEXT, ALBUM TEXT, ARTIST TEXT, GENRE TEXT, DISC INT, TRACK INT, IS_CUE INT, IS_ISO INT," \
    "IS_DSD INT, OFFSET BIGINT, DURATION BIGINT, NAME_CODE INT, TITLE_CODE INT, ALBUM_CODE INT, ARTIST_CODE INT, GENRE_CODE INT," \
    "ADD_TIME INT8, SAMPLE_RATE INT, BIT_PER_SAMPLE INT, CHANNELS INT, BIT_RATE INT, SONG_MIMETYPE TEXT, SONG_PRODUCTION_YEAR TEXT," \
    "IS_SELECT INT, ALBUM_ARTIST TEXT, ALBUM_ARTIST_CODE INT, IS_M3U INT DEFAULT 0, M3U_PATH TEXT DEFAULT ''"

#define DISCFW_CFG_MPD_NET "mpd_net"                   /* Settings > Connectivity > MPD Remote Control */

#ifdef DISKOS_DISCFW
void discfw_databases(void);                           /* creates Disco's library and settings databases on a new system */
void discfw_start(void);                               /* connects in the background and stays connected */
int  discfw_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* one command line; 0 = sent, -1 = no service */
int  discfw_set(const char *key, int value);           /* change a discfw setting */
void discfw_get_state(discfw_state_t *out);
int  discfw_take_toast(char *out, int cap);            /* 1 if discsys has a message for the user */
void discfw_on_volume(void (*cb)(int pct));            /* called on the link's thread; set before discfw_start */
int  discfw_ota(const char *verb);                     /* "check", "install" or "cancel"; a refusal comes back as a toast */
int  discfw_battery(discfw_battery_t *out);            /* the latest reading; 0 = none in the last minute */
int  discfw_take_charge(discfw_charge_t *out);         /* 1 = the charging settings were read or changed since the last call */
int  discfw_charge_once(int on);                       /* charge to 100 % this time, whatever the limit; 0 = sent */
int  discfw_take_key(void);                            /* a transport button: DISCFW_KEY_*, 0 = none */
void discfw_bt_get(discfw_bt_t *out);
int  discfw_bt_take_result(void);                      /* how the last request ended: DISCFW_BT_*, 0 = nothing new */
int  discfw_take_wifi(void);                           /* Wi-Fi was switched, here or elsewhere: 1/0, -1 = nothing new */
void discfw_keys_send(void);                           /* tell discsys what the volume keys do, from the settings table */
void discfw_mpd_net(int on);                           /* open or close MPD's network port (it has no password) */
const char *discfw_touch_dev(void);                    /* the touchscreen's /dev/input node, found by name */
void discfw_log_open(void);                            /* messages go to /run/disco.log instead of the serial console */
int  discfw_field(const char *line, const char *key, char *out, int cap);       /* key=value with %XX decoding; 1 = found */
#else
/* Stock firmware: nothing to talk to. `if (ON_DISCFW)` keeps the callers readable and the compiler drops the branch. */
static inline void discfw_databases(void) {
}
static inline void discfw_start(void) {
}
static inline void discfw_mpd_net(int on) {
    (void)on;
}
static inline int discfw_send(const char *fmt, ...) {
    (void)fmt;
    return -1;
}
static inline int discfw_set(const char *key, int value) {
    (void)key;
    (void)value;
    return -1;
}
static inline void discfw_get_state(discfw_state_t *out) {
    *out = (discfw_state_t){ .volume_pct = -1, .mode = "player" };
}
static inline int discfw_take_charge(discfw_charge_t *out) {
    (void)out;
    return 0;
}
static inline int discfw_charge_once(int on) {
    (void)on;
    return -1;
}
static inline int discfw_ota(const char *verb) {
    (void)verb;
    return -1;
}
static inline const char *discfw_touch_dev(void) {
    return "/dev/input/event1";
}
static inline void discfw_bt_get(discfw_bt_t *out) {
    *out = (discfw_bt_t){ .enabled = -1, .battery = -1 };
}
static inline int discfw_bt_take_result(void) {
    return 0;
}
static inline void discfw_log_open(void) {
}
static inline int discfw_battery(discfw_battery_t *out) {
    *out = (discfw_battery_t){ .pct = -1, .limit = 100 };
    return 0;
}
static inline int discfw_take_key(void) {
    return 0;
}
static inline int discfw_take_toast(char *out, int cap) {
    (void)out;
    (void)cap;
    return 0;
}
#endif

#endif
