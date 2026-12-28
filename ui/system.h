/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* System rows: About device, updates over Wi-Fi (discfw does them), Disco settings reset. */
#ifndef DISKOS_SYSTEM_H
#define DISKOS_SYSTEM_H
#include <stddef.h>
#include <sys/types.h>

/* ---- device info (About): every source is read-only ---- */
typedef struct {
    const char *version_in;   /* /etc/product_version/version.in */
    const char *wlan_mac;     /* /sys/class/net/wlan0/address */
    const char *bt_mac;       /* /sys/class/bluetooth/hci0/address (absent while Bluetooth is off) */
    const char *batt_dir;     /* /sys/class/power_supply/cw221X-bat */
    const char *sd_root;      /* /tmp/sdcard */
    const char *data_root;    /* /usr/data */
    const char *mounts;       /* /proc/mounts */
    const char *discfw_release;   /* /etc/discfw-release */
    const char *fiio_recovery;    /* /usr/data/.recovery/recovery_version, "recovery_version=18" */
} sys_paths_t;
extern const sys_paths_t SYS_DEV_PATHS;

typedef struct {
    char label[20];
    char value[64];
} sys_about_row_t;
/* Fills up to `max` rows; returns the count. `diskos_id` is the diskOS version+build text (settings.c read_about). */
int  sys_about_collect(const sys_paths_t *p, const char *diskos_id, sys_about_row_t *rows, int max);
int  sys_is_mounted(const char *mounts, const char *dir);   /* 1 = dir is a mount point in mounts */
int  sys_kv(const char *text, const char *key, char *out, size_t n);   /* KEY=value line lookup; 0 found */
void sys_fw_label(int ver, char *buf, size_t n);                        /* 257 -> "V2.57", <= 0 -> "--" */
void sys_fiio_kernel(const char *build, const char *release, char *buf, size_t n);   /* uname's "#236 SMP ..." -> "V2.57"; an unknown one -> "Linux 4.4.94 #99" */
void sys_fmt_bytes(unsigned long long b, char *buf, size_t n);          /* "1.5 GB" */

int  sys_read_battery(const sys_paths_t *p);      /* percent or -1 */

/* ---- reset diskOS settings ---- */
int  sys_reset_match(const char *key);   /* 1 = a diskOS UI setting that "Reset diskOS settings" clears */
int  sys_reset_settings(void);           /* 0 ok, -1 nothing changed, -2 file changed but durability unconfirmed (memory reloaded from disk) */

#ifndef SYSTEM_CORE_ONLY
/* Settings rows (settings.c). Each takes the row's (unused) value argument. */
void system_about_open(int v);
void system_discfw_update_open(int v); /* the discfw build: look for, download and install a new image over Wi-Fi */
void system_discfw_update_show(void);  /* its progress, when an update is already being installed at startup */
void system_reset_open(int v);
#endif


#endif
