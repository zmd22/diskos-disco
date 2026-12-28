/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* System rows. See system.h for the stock facts. The top half is pure/OS-only (host-tested with
 * SYSTEM_CORE_ONLY); the bottom half is the LVGL flow. */
#include "system.h"
#include "discfw.h"
#include "version.h"
#include "config.h"
#include "settings.h"
#include "zune_dial.h"
#include "textutil.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <stdarg.h>
#include "screens.h"
#include "theme.h"
#include "theme_kit.h"
#include "scanner.h"
#include "controls.h"
#include "sdio.h"
#include "i18n.h"
#include <pthread.h>
#include <stdatomic.h>

const sys_paths_t SYS_DEV_PATHS = {
    "/etc/product_version/version.in", "/sys/class/net/wlan0/address", "/sys/class/bluetooth/hci0/address",
    "/sys/class/power_supply/cw221X-bat", "/tmp/sdcard", "/usr/data", "/proc/mounts",
    "/etc/discfw-release", "/usr/data/.recovery/recovery_version"
};

/* ---------------------------------------------------------------- small helpers */
static int read_small(const char *path, char *buf, size_t n) {   /* whole small text file, NUL-terminated, trimmed; 0 ok */
    if (!buf || n < 2) return -1;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t r = read(fd, buf, n - 1);
    close(fd);
    if (r < 0) return -1;
    buf[r] = 0;
    while (r > 0 && (buf[r-1] == '\n' || buf[r-1] == '\r' || buf[r-1] == ' ')) buf[--r] = 0;
    return 0;
}

int sys_kv(const char *text, const char *key, char *out, size_t n) {
    size_t kl = strlen(key);
    for (const char *l = text; l && *l; ) {
        const char *nl = strchr(l, '\n');
        size_t len = nl ? (size_t)(nl - l) : strlen(l);
        if (len > kl && !strncmp(l, key, kl) && l[kl] == '=') {
            size_t vl = len - kl - 1;
            while (vl && (l[kl+1+vl-1] == '\r' || l[kl+1+vl-1] == ' ')) vl--;
            if (vl >= n) vl = n - 1;
            memcpy(out, l + kl + 1, vl);
            out[vl] = 0;
            return 0;
        }
        l = nl ? nl + 1 : NULL;
    }
    return -1;
}
void sys_fw_label(int ver, char *buf, size_t n) {
    if (ver <= 0) snprintf(buf, n, "--");
    else snprintf(buf, n, "V%d.%02d", ver / 100, ver % 100);
}
void sys_fmt_bytes(unsigned long long b, char *buf, size_t n) {
    if (b >= (1ULL << 30)) snprintf(buf, n, "%.1f GB", (double)b / (double)(1ULL << 30));
    else if (b >= (1ULL << 20)) snprintf(buf, n, "%.0f MB", (double)b / (double)(1ULL << 20));
    else snprintf(buf, n, "%llu KB", b >> 10);
}

/* ---------------------------------------------------------------- About */
int sys_read_battery(const sys_paths_t *pp) {
    const sys_paths_t *p = pp ? pp : &SYS_DEV_PATHS;
    char path[200], b[16];
    snprintf(path, sizeof path, "%s/capacity", p->batt_dir);
    if (read_small(path, b, sizeof b) != 0 || !b[0]) return -1;
    char *e;
    long v = strtol(b, &e, 10);
    if (*e || v < 0 || v > 100) return -1;
    return (int)v;
}
static void add_row(sys_about_row_t *rows, int *n, int max, const char *label, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
static void add_row(sys_about_row_t *rows, int *n, int max, const char *label, const char *fmt, ...) {
    if (*n >= max) return;
    snprintf(rows[*n].label, sizeof rows[*n].label, "%s", label);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(rows[*n].value, sizeof rows[*n].value, fmt, ap);
    va_end(ap);
    (*n)++;
}
int sys_is_mounted(const char *mounts, const char *dir) {   /* 1 = dir is a mount point listed in mounts (/proc/mounts) */
    FILE *f = fopen(mounts, "r");
    if (!f) return 0;
    char line[512];
    int found = 0;
    while (!found && fgets(line, sizeof line, f)) {
        char dev[256], mp[256];
        if (sscanf(line, "%255s %255s", dev, mp) == 2 && !strcmp(mp, dir)) found = 1;
    }
    fclose(f);
    return found;
}
void sys_fiio_kernel(const char *build, const char *release, char *buf, size_t n) {
    static const struct { int build, ver; } KNOWN[] = { { 236, 257 }, { 263, 273 } };   /* read from FiiO's update files */
    int b = 0;
    if (build && build[0] == '#') b = atoi(build + 1);
    for (size_t i = 0; b > 0 && i < sizeof KNOWN / sizeof KNOWN[0]; i++) {
        if (KNOWN[i].build != b) continue;
        sys_fw_label(KNOWN[i].ver, buf, n);
        return;
    }
    if (b > 0) snprintf(buf, n, "Linux %s #%d", release, b);
    else       snprintf(buf, n, "Linux %s", release);
}
/* discfw has no version.in: the system comes from discfw's own release file, FiiO's version from the running kernel */
static void add_discfw_rows(const sys_paths_t *p, sys_about_row_t *rows, int *n, int max) {
    add_row(rows, n, max, "Model", "FiiO Snowsky Disc");      /* nothing on the player names it; discfw runs on no other */
    char txt[512] = "", ver[32] = "";
    read_small(p->discfw_release, txt, sizeof txt);
    for (const char *l = txt; l; l = strchr(l, '\n')) {
        if (*l == '\n') l++;
        if (sscanf(l, "version %31s", ver) == 1) break;
    }
    if (ver[0]) add_row(rows, n, max, "Firmware", "discfw %s", ver);
    else        add_row(rows, n, max, "Firmware", "discfw");
    struct utsname u;
    if (uname(&u) != 0) return;
    char k[48], rec[16] = "";
    sys_fiio_kernel(u.version, u.release, k, sizeof k);
    txt[0] = 0;
    read_small(p->fiio_recovery, txt, sizeof txt);            /* written by FiiO's updater; not on every player */
    int rv = sys_kv(txt, "recovery_version", rec, sizeof rec) == 0 ? atoi(rec) : 0;
    if (rv > 0) add_row(rows, n, max, "FiiO base", "%s (recovery %d)", k, rv);
    else        add_row(rows, n, max, "FiiO base", "%s", k);
}
int sys_about_collect(const sys_paths_t *pp, const char *diskos_id, sys_about_row_t *rows, int max) {
    const sys_paths_t *p = pp ? pp : &SYS_DEV_PATHS;
    int n = 0;
    char mac[32], path[200], b[64];
    add_discfw_rows(p, rows, &n, max);
    add_row(rows, &n, max, "diskOS", "%s", diskos_id && *diskos_id ? diskos_id : "--");
    add_row(rows, &n, max, "Wi-Fi MAC", "%s", read_small(p->wlan_mac, mac, sizeof mac) == 0 && mac[0] ? mac : "--");
    add_row(rows, &n, max, "Bluetooth MAC", "%s", read_small(p->bt_mac, mac, sizeof mac) == 0 && mac[0] ? mac : "unavailable");
    struct statvfs sv;
    if (sys_is_mounted(p->mounts, p->sd_root) && statvfs(p->sd_root, &sv) == 0 && sv.f_blocks) {
        unsigned long long tot = (unsigned long long)sv.f_blocks * sv.f_frsize, fr = (unsigned long long)sv.f_bavail * sv.f_frsize;
        char a[16], c[16];
        sys_fmt_bytes(tot - (unsigned long long)sv.f_bfree * sv.f_frsize, a, sizeof a);
        sys_fmt_bytes(fr, c, sizeof c);
        char t[16];
        sys_fmt_bytes(tot, t, sizeof t);
        add_row(rows, &n, max, "SD card", "%s used, %s free of %s", a, c, t);
    } else add_row(rows, &n, max, "SD card", "unavailable");
    if (statvfs(p->data_root, &sv) == 0) {
        char c[16];
        sys_fmt_bytes((unsigned long long)sv.f_bavail * sv.f_frsize, c, sizeof c);
        add_row(rows, &n, max, "Internal", "%s free", c);
    }
    int pct = sys_read_battery(p);
    char hl[24] = "", cy[16] = "";
    snprintf(path, sizeof path, "%s/health", p->batt_dir);
    if (read_small(path, hl, sizeof hl) != 0) hl[0] = 0;
    snprintf(path, sizeof path, "%s/cycle_count", p->batt_dir);
    if (read_small(path, cy, sizeof cy) != 0) cy[0] = 0;
    if (pct >= 0) snprintf(b, sizeof b, "%d%%", pct);
    else snprintf(b, sizeof b, "--");
    if (hl[0]) {
        size_t l = strlen(b);
        snprintf(b + l, sizeof b - l, ", %s", hl);
    }
    if (cy[0]) {
        size_t l = strlen(b);
        snprintf(b + l, sizeof b - l, ", %s cycles", cy);
    }
    add_row(rows, &n, max, "Battery", "%s", b);
    return n;
}

/* ---------------------------------------------------------------- reset diskOS settings */
/* Only the diskOS UI's own look-and-behaviour keys. Deliberately not here: keys that mirror the stock player's state
 * (audio_*, eq_*, eqN_*, work_mode, volume, max_vol, balance, replay_gain, artist_class,
 * charge_*, auto_time, tz_idx, memory_play, language, screen_rot), radio intents (wifi_on, bt_on), Last.fm accounts
 * (lastfm_*), Sendspin's (ma_*) and stock_power_save (the user's stock idle value that diskOS parked). Resetting those would change the
 * config without changing the player, or drop an account. Wi-Fi/Bluetooth pairings and the SD card are outside
 * diskos.conf entirely. */
static const char *const RESET_KEYS[] = {
    "brightness", "swipe_thresh", "saver_idx", "saver_look", "saver_style", "saver_gif", "saver_gif_clock", "screenoff_idx", "lock_on_timeout",
    "anim", "time_24h", "disc_colour", "accent_mode", "accent_color", "squash_accent", "np_style", "np_font", "font_size", "qs_style",
    "theme_preset", "theme_variant", "outdoor", "weather_on", "weather_loc", "artcache", "sleep_idx", "sleep_action",
    "idle_off_idx", "qs_transport", "track_numbers", "hide_dups", "library_seeking", "rescan_charging", "album_view", "songsphere", "ss_hint",
    "smart_on", "smart_charging", "smart_speed", "smart_len", "smart_count", "smart_follow", "smart_pause", "online_art", "online_lyrics", "autotag",
    "lyrics_progressive", "lyrics_estimate_words", "up_next", "ui_theme", "theme_auto", "key_single", "key_double", "key_long",
    "np_poster_v1", "saver_ring_v1", "accent_red_v1", "fork_theme_migrated", NULL
};
/* Whole families: each theme's own settings, first-use hints and menu order, the apps those menus name, the shortcuts */
static const char *const RESET_FAMILIES[] = {
    "blink_", "braun_", "braun2_", "classic_", "disco_", "dunkel_", "null_", "peek_", "ring_", "simple_", "tide_", "zune_",
    "clock_", "imm_", "zlock_", "hint_", "apps_p", "bk_app", "dk_app", "dm_app", "nm_app", "pk_app", "rg_app", "sm_app", "td_app", NULL
};
int sys_reset_match(const char *key) {
    if (!key) return 0;
    for (int i = 0; RESET_KEYS[i]; i++) if (!strcmp(key, RESET_KEYS[i])) return 1;
    for (int i = 0; RESET_FAMILIES[i]; i++) if (!strncmp(key, RESET_FAMILIES[i], strlen(RESET_FAMILIES[i]))) return 1;
    return !strncmp(key, "sc", 2) && key[2] >= '1' && key[2] <= '9';                     /* sc1.. = the Shortcuts slots */
}
int sys_reset_settings(void) {
    return cfg_remove_if(sys_reset_match);
}

#ifndef SYSTEM_CORE_ONLY
/* ================================================================ LVGL flow */

static lv_obj_t *g_m;                          /* the one open modal (top layer) */
static void modal_close(void) {
    if (g_m) {
        lv_obj_delete_async(g_m);
        g_m = NULL;
    }
}
static void cb_close(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) {
        modal_close();
    }
}

/* Zune: these dialogs take the whole glass (black, the title in Light, lower case) and their buttons become the
 * split cap along the bottom, as in the confirm screen (Figma 07): left grey, right (or a lone one) in the accent */
LV_FONT_DECLARE(font_zune_light_24) LV_FONT_DECLARE(font_zune_light_28) LV_FONT_DECLARE(font_zune_light_32) LV_FONT_DECLARE(font_zune_regular_16) LV_FONT_DECLARE(font_zune_regular_17)
static lv_obj_t *modal_card(const char *title, int h) {
    modal_close();
    if (th_zune()) {
        (void)h;
        g_m = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(g_m);
        lv_obj_set_size(g_m, 360, 360);
        lv_obj_center(g_m);
        lv_obj_set_style_bg_color(g_m, TC(CANVAS), 0);
        lv_obj_set_style_bg_opa(g_m, LV_OPA_COVER, 0);
        lv_obj_clear_flag(g_m, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(g_m, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_t *card = lv_obj_create(g_m);
        lv_obj_remove_style_all(card);
        kit_keep(card);
        lv_obj_set_size(card, 360, 360);
        lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
        char lt[80];
        text_lower(lt, sizeof lt, tr(title));
        lv_obj_t *t = lv_label_create(card);
        kit_keep(t);
        lv_label_set_text(t, lt);
        const lv_font_t *faces[] = {&font_zune_light_32, &font_zune_light_28, &font_zune_light_24};
        const lv_font_t *f = zune_font(faces[2]);
        for (int i = 0; i < 3; i++) {
            lv_point_t sz;
            lv_text_get_size(&sz, lt, zune_font(faces[i]), 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            if (sz.x <= 280) {
                f = zune_font(faces[i]);
                break;
            }
        }
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_size(t, 280, lv_font_get_line_height(f));
        lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(t, f, 0);
        lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 62);
        return card;
    }
    g_m = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_m);
    lv_obj_set_size(g_m, 360, 360);
    lv_obj_center(g_m);
    lv_obj_set_style_bg_color(g_m, TC(SCRIM), 0);
    lv_obj_set_style_bg_opa(g_m, LV_OPA_70, 0);
    lv_obj_clear_flag(g_m, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_m, LV_OBJ_FLAG_CLICKABLE);        /* absorb taps */
    lv_obj_t *card = lv_obj_create(g_m);
    lv_obj_remove_style_all(card);
    lv_obj_set_size(card, 296, h);
    lv_obj_center(card);
    lv_obj_set_style_radius(card, 18, 0);
    lv_obj_set_style_bg_color(card, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *t = lv_label_create(card);
    lv_label_set_text(t, title);
    lv_obj_set_style_text_font(t, TF(UI_16), 0);
    lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 16);
    return card;
}
static lv_obj_t *modal_text(lv_obj_t *card, const char *txt, int y, theme_color_role_t col) {
    if (th_zune()) {
        /* Title, readable body viewport, and footer own disjoint vertical bands. */
        lv_obj_t *title = lv_obj_get_child(card, 0);
        lv_obj_update_layout(title);
        int top = lv_obj_get_y(title)+lv_obj_get_height(title)+12;
        lv_obj_t *area = lv_obj_create(card);
        lv_obj_remove_style_all(area);
        kit_keep(area);
        lv_obj_set_pos(area, 46, top);
        lv_obj_set_size(area, 268, y == 40 ? 48 : 244-top);
        lv_obj_set_scroll_dir(area, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(area, LV_SCROLLBAR_MODE_AUTO);
        lv_obj_t *s = lv_label_create(area);
        kit_keep(s);
        lv_label_set_text(s, txt);
        lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(s, 260);
        lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_text_font(s, zune_font(&font_zune_regular_16), 0);
        lv_obj_set_style_text_color(s, col == THEME_CLR_TEXT_MUTED ? TC(TEXT_MUTED) : theme_color(col), 0);
        lv_obj_align(s, LV_ALIGN_TOP_MID, 0, 0);
        return s;
    }
    lv_obj_t *s = lv_label_create(card);
    lv_label_set_text(s, txt);
    lv_label_set_long_mode(s, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(s, 256);
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(s, TF(UI_14), 0);
    lv_obj_set_style_text_color(s, theme_color(col), 0);
    lv_obj_align(s, LV_ALIGN_TOP_MID, 0, y);
    return s;
}
static void modal_pill(lv_obj_t *card, int x, const char *txt, theme_color_role_t col, lv_event_cb_t cb, const char *action) {
    if (th_zune()) {
        int accent = x >= 0;                                      /* the right half, or a lone button: the accent */
        lv_obj_t *b = lv_obj_create(card);
        lv_obj_remove_style_all(b);
        kit_keep(b);
        lv_obj_set_size(b, x == 0 ? 360 : 179, 104);
        lv_obj_set_pos(b, x > 0 ? 181 : 0, 256);
        lv_obj_set_style_bg_color(b, accent ? TC(ACCENT_PRIMARY) : TC(SURFACE), 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_opa(b, LV_OPA_80, LV_STATE_PRESSED);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        ui_on(b, cb, LV_EVENT_CLICKED, NULL, action, UI_CORE);
        char lt[40];
        text_lower(lt, sizeof lt, tr(txt));
        lv_obj_t *l = lv_label_create(b);
        kit_keep(l);
        lv_label_set_text(l, lt);
        lv_obj_set_style_text_font(l, zune_font(&font_zune_regular_17), 0);
        lv_obj_set_style_text_color(l, accent ? TC(ON_ACCENT) : TC(TEXT_PRIMARY), 0);
        lv_obj_align(l, LV_ALIGN_TOP_MID, x < 0 ? 20 : x > 0 ? -20 : 0, 22);
        return;
    }
    lv_obj_t *b = lv_button_create(card);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 108, 40);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, x, -14);
    lv_obj_set_ext_click_area(b, 4);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    ui_on(b, cb, LV_EVENT_CLICKED, NULL, action, UI_CORE);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, TF(UI_16), 0);
    lv_obj_set_style_text_color(l, theme_color(col), 0);
    lv_obj_center(l);
}
static void modal_simple(const char *title, const char *body) {          /* one "OK" */
    lv_obj_t *c = modal_card(title, 190);
    lv_obj_t *s = modal_text(c, body, 46, THEME_CLR_TEXT_MUTED);
    /* grow the card to fit the wrapped text above the pill (46 top + text + 12 gap + 40 pill + 14 margin), so a
     * long or translated message (up to ~10 lines) clears OK; capped at 300 like About so it stays on the round screen */
    lv_obj_update_layout(s);
    int32_t h = 46 + lv_obj_get_height(s) + 12 + 40 + 14;
    if (h > 190 && !th_zune()) {
        lv_obj_set_height(c, h > 300 ? 300 : h);
        lv_obj_center(c);
    }
    modal_pill(c, 0, "OK", THEME_CLR_ACCENT_EMPHASIS, cb_close, "system.ok");
}

/* ---- About ---- */
void system_about_open(int v) {
    (void)v;
    sys_about_row_t rows[12];
    char id[40];
    settings_diskos_id(id, sizeof id);
    int n = sys_about_collect(NULL, id, rows, 12);
    lv_obj_t *card = modal_card("About", 300);
    lv_obj_t *list = lv_obj_create(card);
    lv_obj_remove_style_all(list);
    lv_obj_set_size(list, 272, 190);
    lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 44);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(list, 6, 0);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    if (th_zune()) {
        lv_obj_set_size(list, 260, 136);
        lv_obj_align(list, LV_ALIGN_TOP_MID, 0, 112);
        lv_obj_set_style_pad_row(list, 2, 0);
    }
    for (int i = 0; i < n; i++) {
        if (th_zune()) {                                            /* Figma 58: the value large, its name small under it */
            lv_obj_t *v = lv_label_create(list);
            kit_keep(v);
            lv_label_set_text(v, rows[i].value);
            lv_label_set_long_mode(v, LV_LABEL_LONG_WRAP);
            lv_obj_set_width(v, 256);
            lv_obj_set_style_text_font(v, zune_font(&font_zune_regular_17), 0);
            lv_obj_set_style_text_color(v, TC(TEXT_PRIMARY), 0);
            char lb[48];
            text_lower(lb, sizeof lb, rows[i].label);
            lv_obj_t *l = lv_label_create(list);
            kit_keep(l);
            lv_label_set_text(l, lb);
            lv_obj_set_style_text_font(l, zune_font(&font_zune_regular_16), 0);
            lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
            lv_obj_set_style_pad_bottom(l, 8, 0);
            continue;
        }
        lv_obj_t *l = lv_label_create(list);
        lv_label_set_text(l, rows[i].label);
        lv_obj_set_style_text_font(l, TF(UI_12), 0);
        lv_obj_set_style_text_color(l, TC(TEXT_MUTED), 0);
        lv_obj_t *v = lv_label_create(list);
        lv_label_set_text(v, rows[i].value);
        lv_label_set_long_mode(v, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(v, 268);
        lv_obj_set_style_text_font(v, TF(UI_14), 0);
        lv_obj_set_style_text_color(v, TC(TEXT_PRIMARY), 0);
    }
    modal_pill(card, 0, "Close", THEME_CLR_ACCENT_EMPHASIS, cb_close, "system.about_close");
}

/* ---- Update over Wi-Fi: discfw downloads the image, starts it once as a trial and only then writes it (or goes back) ---- */
/* The timer runs only while there is something to follow; g_m is the one open dialog of this file. */
static lv_obj_t *g_up_card, *g_up_lbl;
static lv_timer_t *g_up_tm;
static char g_up_st[12];                       /* the step the open card is for */
static uint32_t g_up_t0;

static const char *up_error(const discfw_state_t *d, char *buf, size_t n) {
    const char *e = d->ota.err;
    if (!strcmp(e, "nolink")) return "Wi-Fi is not connected. Connect to Wi-Fi and try again.";
    if (!strcmp(e, "notyet")) return "There is no update to download yet.";
    if (!strcmp(e, "clock")) return "The clock is wrong, so the download can't be checked. Set the time and try again.";
    if (!strcmp(e, "changed")) return "A newer version came out just now. Check again.";
    if (!strcmp(e, "sha") || !strcmp(e, "image") || !strcmp(e, "old")) return "The download is damaged or not for this Disc. Nothing has changed.";
    if (!strcmp(e, "write")) return "The new version runs, but couldn't be written to the Disc. Restart and try again, or use the installer.";
    if (!strcmp(e, "space")) {
        snprintf(buf, n, "Not enough space on the Disc: the update needs %s MB free.", d->ota.need);
        return buf;
    }
    return "Couldn't reach the update server. Check the Wi-Fi connection and try again.";
}
static void cb_up_stop(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    discfw_ota("cancel");
    modal_close();
}
static void cb_up_go(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    modal_close();
    if (discfw_ota("install") != 0) ui_toast("Couldn't start the update");
    else {
        snprintf(g_up_st, sizeof g_up_st, "go");
        g_up_t0 = lv_tick_get();
        lv_timer_resume(g_up_tm);
    }
}
static void up_progress(const discfw_state_t *d) {
    char t[120];
    if (!strcmp(d->ota.st, "checking")) snprintf(t, sizeof t, "Looking for a new version...");
    else if (!strcmp(d->ota.st, "downloading")) snprintf(t, sizeof t, "Downloading... %d%%", d->ota.pct);
    else if (!strcmp(d->ota.st, "verifying")) snprintf(t, sizeof t, "Checking the download...");
    else if (!strcmp(d->ota.st, "ready")) snprintf(t, sizeof t, "Restarting into the new version...");
    else if (!strcmp(d->ota.phase, "test")) snprintf(t, sizeof t, "Trying the new version for half a minute. Don't switch the Disc off.");
    else if (d->ota.blocks && d->ota.done) snprintf(t, sizeof t, "Writing... %d%%\nDon't switch the Disc off.", d->ota.done * 100 / d->ota.blocks);
    else if (!strcmp(d->ota.phase, "restart")) snprintf(t, sizeof t, "Restarting...");
    else snprintf(t, sizeof t, "Installing. Don't switch the Disc off.");
    if (strcmp(t, lv_label_get_text(g_up_lbl))) lv_label_set_text(g_up_lbl, t);
}
static void up_tick(lv_timer_t *t) {
    discfw_state_t d;
    discfw_get_state(&d);
    const char *st = d.ota.st;
    int busy = !strcmp(st, "checking") || !strcmp(st, "downloading") || !strcmp(st, "verifying") || !strcmp(st, "ready") || !strcmp(st, "installing");
    int go = !strcmp(g_up_st, "go");
    if (go || !strcmp(g_up_st, "look")) {      /* until discsys answers */
        if (!busy && lv_tick_elaps(g_up_t0) < 1000) return;
        if (!busy && go && !strcmp(st, "available")) goto done;   /* refused: the reason arrives as a toast */
    } else if (g_m && g_m != g_up_card) goto done;          /* the user opened something else */
    else if (!g_m) {                                        /* closed by hand */
        if (strcmp(st, "installing")) goto done;
    }
    if (busy) {
        if (strcmp(g_up_st, st) || !g_m) {
            snprintf(g_up_st, sizeof g_up_st, "%s", st);
            lv_obj_t *c = modal_card("Update Disco", 190);
            g_up_card = g_m;
            g_up_lbl = modal_text(c, "", 60, THEME_CLR_TEXT_MUTED);
            if (strcmp(st, "ready") && strcmp(st, "installing")) modal_pill(c, 0, "Cancel", THEME_CLR_TEXT_SECONDARY, cb_up_stop, "system.up_cancel");
        }
        up_progress(&d);
        return;
    }
    if (!strcmp(g_up_st, "installing")) {      /* over: discsys says how it went, as a toast */
        modal_close();
        goto done;
    }
    char body[260];
    if (!strcmp(st, "available")) {
        snprintf(body, sizeof body, "Version %s, %ld MB. Download and install it? The Disc restarts twice and is busy for a few minutes.",
                 d.ota.label, (d.ota.size + 500000) / 1000000);
        lv_obj_t *c = modal_card("Update available", 230);
        modal_text(c, body, 46, THEME_CLR_TEXT_MUTED);
        modal_pill(c, -58, "Later", THEME_CLR_TEXT_SECONDARY, cb_close, "system.up_later");
        modal_pill(c,  58, "Update", THEME_CLR_ACCENT_EMPHASIS, cb_up_go, "system.up_go");
        g_up_card = g_m;
        g_up_st[0] = 0;
        lv_timer_pause(t);
        return;
    }
    if (!strcmp(st, "current")) modal_simple("Update Disco", "You have the newest version.");
    else if (!strcmp(st, "error")) modal_simple("Update Disco", up_error(&d, body, sizeof body));
    else modal_simple("Update Disco", !strcmp(st, "off") ? "This build has no updates over Wi-Fi." : "The Disc's system service didn't answer. Try again.");
done:
    g_up_st[0] = 0;
    lv_timer_pause(t);
}
static void up_start(void) {
    if (!g_up_tm) g_up_tm = lv_timer_create(up_tick, 250, NULL);
    lv_timer_resume(g_up_tm);
}
void system_discfw_update_show(void) {
    if (g_m) return;
    up_start();
}
void system_discfw_update_open(int v) {
    (void)v;
    discfw_state_t d;
    discfw_get_state(&d);
    modal_close();
    if (strcmp(d.ota.st, "installing") && strcmp(d.ota.st, "ready") && strcmp(d.ota.st, "downloading") && strcmp(d.ota.st, "verifying") &&
        strcmp(d.ota.st, "off")) discfw_ota("check");
    snprintf(g_up_st, sizeof g_up_st, "look");
    g_up_t0 = lv_tick_get();
    up_start();
}

/* ---- Reset diskOS settings ---- */
static void reset_go(void);
static void cb_reset_go(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) reset_go();
}
static void reset_go(void) {
    modal_close();
    int rc = sys_reset_settings();
    if (rc == -1) {
        ui_toast("Couldn't reset - nothing changed");
        return;
    }
    for (int k = 0; k < CTL_KEY_N; k++) ui_set_volume_key(k, CTL_ACT_VOLUME);     /* kept by the player, not only here */
    settings_restart_prompt(rc == -2 ? "Settings reset, but may not be saved. Restart to check." : NULL);
}
void system_reset_open(int v) {
    (void)v;
    if (th_zune()) {
        zune_confirm("reset settings?", "look and behaviour go back to defaults, then diskos restarts. music, wi-fi, bluetooth, eq and audio are kept.", "cancel", "reset", reset_go);
        return;
    }
    lv_obj_t *c = modal_card("Reset Disco settings?", 250);
    modal_text(c, "Look and behaviour settings go back to defaults, then diskOS restarts. Music, Wi-Fi, Bluetooth, Last.fm, EQ and audio settings are kept.", 46, THEME_CLR_TEXT_MUTED);
    modal_pill(c, -58, "Cancel", THEME_CLR_TEXT_SECONDARY, cb_close, "system.reset_cancel");
    modal_pill(c,  58, "Reset", THEME_CLR_STATUS_DANGER, cb_reset_go, "system.reset_go");
}
#endif
