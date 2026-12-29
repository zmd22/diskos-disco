/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* discfw.c: the link to discfw's system service (discsys).
 * discsys owns the buttons, the screen's power, the volume, the radios and power-off. */
#ifndef DISCFW_H
#define DISCFW_H

#include <stdint.h>

typedef struct {
    int volume_pct;            /* 0..100, -1 until discsys reports it */
    char mode[16];             /* "player", "storage", "usbdac", "btrx", "airplay", "rtp" */
    char out[8];               /* "dac", "bt", "usb" */
    int  uac_rate;             /* USB DAC: the computer's sample rate, 0 = nothing plays */
    int shutting_down;         /* 1 = switching off, 2 = restarting */
    int screen_off;            /* discsys has the screen off: panel and touch sleep, only a button or discfw_screen(1) wakes them */
    unsigned screen_offs;      /* how often it went off: off and on again can both have happened since the last look */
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
    int shared_volume;         /* they take their level from us and send us theirs (AVRCP absolute volume) */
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
    int cycles;                /* charge cycles as the gauge counts them, -1 = not known */
    char health[16];           /* the gauge's word, "" = not known */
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

void discfw_databases(void);                           /* creates Disco's library and settings databases on a new system */
void discfw_start(void);                               /* connects in the background and stays connected */
int  discfw_send(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   /* one command line; 0 = sent, -1 = no service */
int  discfw_set(const char *key, int value);           /* change a discfw setting */
int  discfw_brightness(int level);                     /* 1..40, what discsys lights the screen with; sent again when the link comes back */
int  discfw_screen(int on);                            /* 1: panel, touch and light on; 0: all off, as with the power button */
void discfw_get_state(discfw_state_t *out);
int  discfw_take_toast(char *out, int cap);            /* 1 if discsys has a message for the user */
void discfw_on_headphones(void (*cb)(void));           /* headphones connected and the sound is still on the wired output; like discfw_on_volume */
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
int  discfw_volup_held(void);                           /* 1 held down, 0 not, -1 can't tell */
const char *discfw_touch_dev(void);                    /* the touchscreen's /dev/input node, found by name */
void discfw_log_open(void);                            /* messages go to /run/disco.log instead of the serial console */
int  discfw_field(const char *line, const char *key, char *out, int cap);       /* key=value with %XX decoding; 1 = found */

#endif
