/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screenmgr.h"
#include "command_spawn.h"
#include <fcntl.h>
#include "screens.h"
#include "theme.h"
#include "theme_module.h"
#include "simple_theme.h"
#include "caps.h"
#include "theme_kit.h"
#include "config.h"       /* cfg_get_int/cfg_set_int: persist the BT on/off intent */
#include "discfw.h"
#include "ipc.h"
#include "ma.h"
#include "textutil.h"
#include "main.h"
#include "anim.h"
#include <sys/statvfs.h>
#include <stdio.h>
#include <spawn.h>
#include <dirent.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <time.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>

/* Bluetooth settings (SCR_BT) + a details screen (SCR_BT_INFO). discsys owns the radio, pairing, reconnecting and the
 * codec (bt_discfw.h); this is what the screen shows and asks for. Laid out like the Wi-Fi page. */

static lv_obj_t *g_sw, *g_list, *g_info_list;
static caps_t g_caps, g_info;                              /* the bands of the screen / of the details (caps.h) */
static lv_timer_t *g_scan_timer;
static char g_sel_mac[20];     /* device selected for the details screen */

static void start_scan(void);             /* fwd */
static void scan_timer_cb(lv_timer_t *t);  /* fwd */
static void scan_abort(void);             /* fwd */
static void scan_kick(void);              /* fwd - off-thread re-enumerate (no discovery window) */
static void bt_remember_last(const char *mac);   /* fwd */
static char g_disc_mac[20];
static uint32_t g_disc_until;   /* just disconnected: don't auto-route back to it */
static void scan_stop(void) {
    caps_busy(&g_caps, 0);
}

static void hdr_set(int state, const char *sub) {        /* the top cap says on or off and is the switch */
    if (!g_sw) return;
    caps_state(&g_caps, state == BT_OFF ? CAPS_OFF : state == BT_TURNING_ON ? CAPS_TURNING : CAPS_ON,
               state == BT_OFF ? "Bluetooth is off" : state == BT_TURNING_ON ? "Turning on..." : "Bluetooth on", sub);
}

/* a single status message (Scanning / off / empty) - centered in the list area */
static void list_msg(const char *m) {
    if (!g_list) return;
    scan_stop();
    caps_message(&g_caps, m);
}
/* "Scanning" in the middle, a line running along the bottom cap */
static void list_msg_scanning(void) {
    if (!g_list) return;
    caps_message(&g_caps, "Scanning...");
    caps_busy(&g_caps, 1);
}

/* BT_OFF / BT_TURNING_ON / BT_ON - what every surface shows (Home icon, Quick Settings, the BT screen). */
static int dfw_state(void);                                  /* bt_discfw.h: all of this on discfw */
static void dfw_set_power(int on);
static void dfw_scan(void);
static void dfw_connect(const char *mac);
static void dfw_list_soon(void);
static void dfw_info(void);
static void dfw_start(void);
static void dfw_open(void);
int bt_state(void) {
    return dfw_state();
}

/* powered = bluetoothd up AND adapter Powered: yes */
static int bt_on(void) {
    return bt_state() == BT_ON;
}

int bt_radio_on(void) {
    return bt_state() == BT_ON;
}
static int bt_mac_valid(const char *mac);
/* BlueALSA's codec word -> the name people know. Unknown words pass through; "" stays "". */
const char *bt_codec_display(const char *sel) {
    static const struct {
        const char *k, *v;
    } m[] = { {"SBC", "SBC"}, {"AAC", "AAC"}, {"LDAC", "LDAC"},
        {"APTX", "aptX"}, {"APTX-HD", "aptX HD"}, {"APTXHD", "aptX HD"}, {"APTX-LL", "aptX LL"}, {"FASTSTREAM", "FastStream"} };
    if (!sel) return "";
    for (size_t i = 0; i < sizeof m / sizeof *m; i++) if (!strcasecmp(sel, m[i].k)) return m[i].v;
    return sel;
}
/* UI thread. Fills out with the live codec's display name and returns 1 when routed to Bluetooth and it is known;
 * returns 0 otherwise (local output, or not known). */
int ui_bt_live_codec(char *out, int cap) {
    const char *mac = ui_route_mac();
    if (cap > 0) out[0] = 0;
    if (!bt_mac_valid(mac)) return 0;
    discfw_bt_t b;
    discfw_bt_get(&b);
    snprintf(out, cap, "%s", bt_codec_display(b.codec));
    return b.codec[0] != 0;
}
static void bt_enable(void) {
    dfw_set_power(1);
}
static void bt_disable(void) {
    scan_abort();
    dfw_set_power(0);
}

/* A Bluetooth MAC must be exactly AA:BB:CC:DD:EE:FF (hex + colons) before it is ever
 * put into a line to discsys, whose fields are separated by spaces. */
static int bt_mac_valid(const char *mac) {
    if (!mac) return 0;
    for (int i = 0; i < 17; i++) {
        char c = mac[i];
        if ((i % 3) == 2) {
            if (c != ':') return 0;
        }
        else if (!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return mac[17] == 0;
}

/* ---- pair + connect ----------------------------------------------------- */
static char        g_bt_conn_mac[32];
static void bt_remember_last(const char *mac) {
    if (bt_mac_valid(mac) && strcmp(cfg_get_str("bt_last", ""), mac)) cfg_set_str("bt_last", mac);
}

static void bt_connect(const char *mac) {
    if (!bt_mac_valid(mac)) {
        ui_toast("Bad device address");
        return;
    }
    g_disc_mac[0] = 0;
    snprintf(g_bt_conn_mac, sizeof g_bt_conn_mac, "%s", mac);
    ui_toast("Connecting...");
    dfw_connect(mac);
}
static void bt_disconnect(const char *mac) {
    if (!bt_mac_valid(mac)) return;
    if (!strcmp(mac, g_bt_conn_mac)) g_bt_conn_mac[0] = 0;   /* the attempt to connect is over too */
    snprintf(g_disc_mac, sizeof g_disc_mac, "%s", mac);
    g_disc_until = lv_tick_get() + 8000;
    ui_route_analog();          /* return audio to the DAC before dropping the A2DP link */
    discfw_send("bt disconnect %s", mac);
    ui_toast("Disconnecting...");
}

int bt_peer_name(char *out, int cap) {
    if (cap > 0) out[0] = 0;
    discfw_bt_t b;
    discfw_bt_get(&b);
    if (cap > 0) snprintf(out, (size_t)cap, "%s", b.name);
    return b.mac[0] != 0;
}
void bt_peer_codec(char *out, int cap) {
    discfw_bt_t b;
    discfw_bt_get(&b);
    snprintf(out, (size_t)cap, "%s", bt_codec_display(b.codec));
}
int bt_peer_song(bt_track_t *t) {
    /* discfw doesn't report where the phone is in the song */
    discfw_bt_t b;
    discfw_bt_get(&b);
    *t = (bt_track_t){ .have = b.mac[0] && b.title[0], .playing = !strcmp(b.status, "playing"), .pos_ms = -1 };
    snprintf(t->title, sizeof t->title, "%s", b.title);
    snprintf(t->artist, sizeof t->artist, "%s", b.artist);
    return t->have;
}

/* ---- details screen (SCR_BT_INFO) --------------------------------------- */
static void info_row(const char *key, const char *val) {
    caps_pair(&g_info, key, val);
}
static void info_title(const char *name) {
    caps_state(&g_info, CAPS_ON, name && name[0] ? name : "Device", "");
}
/* Forget (unpair + untrust) the selected device, then return to the list + rescan (C13). */
static void info_forget_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    if (!strcmp(cfg_get_str("bt_last", ""), g_sel_mac)) cfg_set_str("bt_last", "");
    ui_route_analog();
    if (discfw_send("bt forget %s", g_sel_mac) != 0) ui_toast("Couldn't forget device");   /* else discsys says how it went */
    screen_back();
}
static void info_disc_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    bt_disconnect(g_sel_mac);
    screen_back();
    /* re-list shortly so the now-disconnected device loses its ✓ / blue styling
     * (disconnecting takes a moment). */
    if (g_scan_timer) lv_timer_del(g_scan_timer);
    g_scan_timer = lv_timer_create(scan_timer_cb, 4000, NULL);
    lv_timer_set_repeat_count(g_scan_timer, 1);
}
static void info_back_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) screen_back();
}

void bt_info_create(lv_obj_t *root) {
    caps_create(&g_info, root, LV_SYMBOL_BLUETOOTH, "Device", 0, info_back_cb, "nav.back");
    caps_foot(&g_info, 0, NULL, "Disconnect", TC(TEXT_PRIMARY), info_disc_cb, "bt.info_disc");
    caps_foot(&g_info, 1, NULL, "Forget", TC(STATUS_DANGER), info_forget_cb, "bt.cb");
    g_info_list = g_info.list;
}

void bt_info_open(void) {
    screen_need(SCR_BT_INFO);
    if (!g_info_list || !bt_mac_valid(g_sel_mac)) return;
    caps_clear(&g_info);
    dfw_info();
    caps_place(&g_info);
    screen_show(SCR_BT_INFO);
}

/* ---- device list -------------------------------------------------------- */
/* A row's data rides in its event callbacks, not in lv_obj user data (the curved-list helper owns that slot). */
typedef struct {
    int connected;
    char mac[20];
} devrow_t;
static void row_free_cb(lv_event_t *e) {
    free(lv_event_get_user_data(e));
}
static void dev_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    const devrow_t *dr = lv_event_get_user_data(e);
    if (!dr) return;
    const char *mac = dr->mac;
    int connected = dr->connected;
    if (!mac[0]) return;
    if (connected) {
        snprintf(g_sel_mac, sizeof g_sel_mac, "%s", mac);
        ui_route_bt(mac);        /* tapping a connected audio device routes playback to it (no-op if already) */
        bt_info_open();
    } else {
        bt_connect(mac);
        list_msg("Connecting...");
        caps_busy(&g_caps, 1);
        /* re-list shortly so the new connection picks up its ✓ */
        if (g_scan_timer) lv_timer_del(g_scan_timer);
        g_scan_timer = lv_timer_create(scan_timer_cb, 4000, NULL);
        lv_timer_set_repeat_count(g_scan_timer, 1);
    }
}

typedef struct {
    char mac[20];
    char name[128];
    int connected;
    char codec[16];
    int saved, battery;            /* paired before; percent, 0 = unknown */
} bt_scan_dev_t;
static void add_dev_row(const bt_scan_dev_t *d) {
    char st[64];                                           /* "LDAC - 70% battery"; the tint and the place say connected */
    snprintf(st, sizeof st, "%s", d->codec[0] ? d->codec : "Connected");
    if (d->battery > 0) snprintf(st + strlen(st), sizeof st - strlen(st), " - %d%%%s", d->battery, blocks() ? "" : " battery");
    lv_obj_t *r = caps_row(&g_caps, LV_SYMBOL_AUDIO, d->name, d->connected ? st : NULL, d->connected, -1, 0, !d->connected && d->saved ? "Saved" : NULL);
    devrow_t *dr = malloc(sizeof *dr);
    if (dr) {
        dr->connected = d->connected;
        snprintf(dr->mac, sizeof dr->mac, "%s", d->mac);
    }
    lv_obj_add_event_cb(r, dev_cb, LV_EVENT_CLICKED, dr);
    lv_obj_add_event_cb(r, row_free_cb, LV_EVENT_DELETE, dr);
}

/* The list to draw, filled by bt_discfw.h */
static pthread_mutex_t g_scan_mu = PTHREAD_MUTEX_INITIALIZER;
static bt_scan_dev_t   g_scan_res[40];
static int             g_scan_n = 0;         /* [g_scan_mu] result count */
static void scan_render(void) {
    if (!g_list) return;
    scan_stop();
    caps_clear(&g_caps);
    static bt_scan_dev_t local[40];
    int n;
    pthread_mutex_lock(&g_scan_mu);
    n = g_scan_n;
    if (n > 40) n = 40;
    memcpy(local, g_scan_res, (size_t)n * sizeof(bt_scan_dev_t));
    pthread_mutex_unlock(&g_scan_mu);
    for (int i = 0; i < n; i++) if (local[i].connected)  add_dev_row(&local[i]);  /* connected first */
    for (int i = 0; i < n; i++) if (!local[i].connected) add_dev_row(&local[i]);
    if (n == 0) list_msg("No audio devices found");
    else caps_place(&g_caps);
    hdr_set(BT_ON, "");
}

static void scan_kick(void) {
    dfw_list_soon();
}

static void scan_timer_cb(lv_timer_t *t) {
    (void)t;
    if (g_scan_timer) {
        lv_timer_del(g_scan_timer);
        g_scan_timer = NULL;
    }
    scan_kick();
}
/* Bluetooth goes off: no late list over the "Bluetooth is off" message */
static void scan_abort(void) {
    if (g_scan_timer) {
        lv_timer_del(g_scan_timer);
        g_scan_timer = NULL;
    }
    pthread_mutex_lock(&g_scan_mu);
    g_scan_n = 0;
    pthread_mutex_unlock(&g_scan_mu);
}
static void start_scan(void) {
    if (!bt_on()) {
        list_msg("Bluetooth is off");
        return;
    }
    list_msg_scanning();
    dfw_scan();
}

/* ---- radio toggle ------------------------------------------------------- */
static void sw_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_VALUE_CHANGED) return;
    int on = lv_obj_has_state(g_sw, LV_STATE_CHECKED);
    if (on) {
        cfg_set_int("bt_on", 1);   /* persist intent so boot restores it (mirror WiFi) */
        bt_enable();
        return;     /* the screen follows discsys (bt_discfw.h) */
    } else {
        cfg_set_int("bt_on", 0);   /* OFF before teardown so boot-restore won't resurrect it */
        scan_abort();          /* cancel any pending/active scan so it can't render over "off" */
        ui_route_analog();     /* return audio to the DAC before Bluetooth goes off */
        bt_disable();
        list_msg("Switch it on to find devices");
        hdr_set(BT_OFF, "");
    }
}

/* Quick Settings tile short-press: flip BT + persist intent, no screen-specific UI.
 * Mirrors sw_cb's actions (bt_boot_restore/keepalive enforce the intent). Returns new state. */
int bt_toggle(void) {
    int on = (bt_state() == BT_OFF);   /* on or mid-bring-up -> turn off; off -> turn on */
    cfg_set_int("bt_on", on);
    if (on) {
        bt_enable();
    } else {
        scan_abort();          /* cancel any pending/active scan */
        ui_route_analog();     /* return audio to the DAC before Bluetooth goes off */
        bt_disable();
    }
    if (g_sw) {
        if (on) hdr_set(BT_TURNING_ON, "");
        else hdr_set(BT_OFF, "");
    }
    /* keep the BT screen's switch in sync so it reflects reality when opened later */
    if (g_sw) {
        if (on) lv_obj_add_state(g_sw, LV_STATE_CHECKED);
        else lv_obj_clear_state(g_sw, LV_STATE_CHECKED);
    }
    ui_status_refresh();   /* update the home BT icon immediately (don't wait for the next status poll) */
    return on;
}

void bt_boot_restore(void) {
    dfw_start();
}

static void rescan_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && g_caps.state == CAPS_ON) start_scan();
}
/* the top cap or "Turn on": flips the switch, which carries the state for everything else */
static void power_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
    if (lv_obj_has_state(g_sw, LV_STATE_CHECKED)) lv_obj_remove_state(g_sw, LV_STATE_CHECKED);
    else lv_obj_add_state(g_sw, LV_STATE_CHECKED);
    lv_obj_send_event(g_sw, LV_EVENT_VALUE_CHANGED, NULL);
}
void bt_create(lv_obj_t *root) {
    caps_create(&g_caps, root, LV_SYMBOL_BLUETOOTH, "Bluetooth on", 1, power_cb, "bt.power");
    caps_foot(&g_caps, -1, LV_SYMBOL_REFRESH, "Scan again", ui_current_accent(), rescan_cb, "bt.scan");
    g_list = g_caps.list;
    g_sw = lv_switch_create(g_caps.root);                  /* never seen: the state */
    lv_obj_add_flag(g_sw, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g_sw, sw_cb, LV_EVENT_VALUE_CHANGED, NULL);
    hdr_set(BT_OFF, "");
}

void bt_open(void) {
    screen_need(SCR_BT);
    int want = cfg_get_int("bt_on", 0) || bt_radio_on();
    if (g_sw) {
        if (want) lv_obj_add_state(g_sw, LV_STATE_CHECKED);
        else     lv_obj_clear_state(g_sw, LV_STATE_CHECKED);
    }
    screen_show(SCR_BT);
    dfw_open();
}

#include "bt_discfw.h"

/* Host preview fixture: not called by device code. */
void bt_preview_null(void) {
    if (getenv("BT_PREVIEW_OFF")) {
        hdr_set(BT_OFF, "");
        return;
    }
    hdr_set(BT_ON, "");
    lv_obj_add_state(g_sw, LV_STATE_CHECKED);
    if (getenv("BT_PREVIEW_SCAN")) {
        list_msg_scanning();
        return;
    }
    static const bt_scan_dev_t d[] = {
        { "00:11:22:33:44:55", "FiiO EH11", 1, "LDAC", 1, 70 }, { "00:11:22:33:44:66", "Living room", 0, "", 1, 0 },
        { "00:11:22:33:44:77", "Studio headphones", 0, "", 0, 0 }, { "00:11:22:33:44:88", "JBL Flip 6", 0, "", 0, 0 } };
    caps_clear(&g_caps);
    for (size_t i = 0; i < sizeof d / sizeof *d; i++) add_dev_row(&d[i]);
    caps_place(&g_caps);
}
