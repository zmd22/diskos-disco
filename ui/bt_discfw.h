/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Bluetooth on discfw, included by bt.c. discsys owns the radio, pairing, reconnecting, the codec and where the sound
 * goes; Disco sends requests and shows what discsys reports. None of bt.c's own handling for FiiO's firmware (bringing
 * the radio up, bluetoothctl, routing, codec switches, restarting BlueALSA) may run next to it: both would steer the same
 * link. One timer does everything here, on the UI thread, and nothing in it waits. */
#define DFW_TICK        500
#define DFW_START_MAX   45000      /* the radio's firmware is loaded twice when the first try fails: about 20 s */
#define DFW_STOP_MAX    10000
#define DFW_RESTART     4000       /* off for this long before a radio that didn't start is tried again */
#define DFW_CONNECT_MAX 65000      /* pairing and connecting may each take 30 s */
#define DFW_SCAN        60000

static const char *const DFW_CODEC[BT_DFW_CODEC_N] = { "auto", "SBC", "AAC", "aptX", "aptX-HD", "LDAC" };
const char *const BT_DFW_CODEC_LABEL[BT_DFW_CODEC_N] = { "Best available", "SBC", "AAC", "aptX", "aptX HD", "LDAC" };

static struct {
    int want;                  /* the state asked for and not yet passed on: 1/0, -1 none */
    int failed, restart, moved;
    uint32_t start_at, stop_at, sent_at, asked_at;         /* 0 = not running */
    unsigned lists;            /* the device list last handled */
    char mac[18];              /* the headphones' link last handled */
    uint32_t link_at, up_at, mute_at, sound_at;            /* connected without sound since, with the same codec since */
    char sound_codec[12];
    int heard, resumes;        /* this link has had a sound channel; how often music went on by itself on it */
    int hold_heard;            /* there was one since the music waits */
    char first_codec[12];
    int announced, calls, sound_calls;
    int connecting;
    uint32_t connect_at, fail_at;
    int fail;
    uint32_t scan_at;          /* searching since, 0 = not */
    int volume_sent;           /* discfw's bt.abs_volume as last set, -1 = not yet */
    int shown;                 /* the state the Bluetooth screen shows, -1 = draw it */
    unsigned drawn;            /* checksum of the rows shown, 0 = draw them */
} D = { .want = -1, .volume_sent = -1, .shown = -1 };

const char *bt_dfw_codec_hint(int v) {
    return v <= 0 ? "aptX HD, aptX, AAC or SBC: the best one the headphones have."
         : v == 5 ? "Headphones without LDAC use the best one they have. Needs a strong connection."
         : "Headphones without it use the best one they have.";
}
static uint32_t dfw_now(void) {                            /* 0 means "not running" */
    uint32_t t = lv_tick_get();
    return t ? t : 1;
}
static int dfw_state(void) {
    if (D.want >= 0) return D.want ? BT_TURNING_ON : BT_OFF;
    discfw_bt_t b;
    discfw_bt_get(&b);
    if (b.enabled < 0) return cfg_get_int("bt_on", 0) ? BT_TURNING_ON : BT_OFF;
    if (!b.enabled || D.failed) return BT_OFF;
    return b.powered ? BT_ON : BT_TURNING_ON;
}
static void dfw_list_soon(void) {
    D.asked_at = 0;
}
/* Requests to turn the radio on or off are passed on one at a time: discfw runs a script for each, and two at once leave
 * the chip half started. So the next one waits until the last has finished. */
static void dfw_power(const discfw_bt_t *b) {
    int en = b->enabled == 1;
    if (en && !b->powered) {
        if (!D.start_at) D.start_at = dfw_now();
        if (!D.failed && lv_tick_elaps(D.start_at) > DFW_START_MAX) {
            D.failed = 1;
            fprintf(stderr, "bt: the radio didn't start\n");
            if (screen_current() == SCR_BT) ui_toast("Couldn't turn on Bluetooth");
        }
    } else {
        D.start_at = 0;
        D.failed = 0;
    }
    if (en || !b->powered) D.stop_at = 0;
    else if (!D.stop_at) D.stop_at = dfw_now();
    int settled = en ? b->powered || D.failed : !b->powered || lv_tick_elaps(D.stop_at) > DFW_STOP_MAX;

    if (D.restart) {
        if (D.want != 1) D.restart = 0;
        else if (!en && lv_tick_elaps(D.sent_at) > DFW_RESTART && discfw_set("bt.enabled", 1) == 0) {
            D.restart = 0;
            D.sent_at = lv_tick_get();
        }
    } else if (D.want == en) {
        if (D.want && D.failed) {                          /* on, but it never came up: off and on again */
            if (discfw_set("bt.enabled", 0) == 0) {
                D.restart = 1;
                D.sent_at = lv_tick_get();
            }
        } else D.want = -1;
    } else if (D.want >= 0 && settled && (!D.sent_at || lv_tick_elaps(D.sent_at) > 1500) && discfw_set("bt.enabled", D.want) == 0)
        D.sent_at = dfw_now();
    if (D.want < 0 && cfg_get_int("bt_on", 0) != en) cfg_set_int("bt_on", en);   /* it can also be changed elsewhere */
}
static const discfw_btdev_t *dfw_dev(const discfw_bt_t *b, const char *mac) {
    for (int i = 0; i < b->n; i++) if (!strcasecmp(b->dev[i].mac, mac)) return &b->dev[i];
    return NULL;
}
/* discfw keeps a codec for each headphone; Disco has one setting for all of them */
static void dfw_codecs(const discfw_bt_t *b) {
    int c = cfg_get_int("bt_codec_dfw", 0);
    if (c < 0 || c >= BT_DFW_CODEC_N) c = 0;
    for (int i = 0; i < b->n; i++)
        if (b->dev[i].paired && b->dev[i].audio && strcasecmp(b->dev[i].pref, DFW_CODEC[c]))
            discfw_send("bt codec %s %s", b->dev[i].mac, DFW_CODEC[c]);
}
void bt_dfw_codec_changed(void) {
    discfw_bt_t b;
    discfw_bt_get(&b);
    dfw_codecs(&b);
    dfw_list_soon();
}
static void dfw_scan_stop(void) {
    if (D.scan_at) discfw_send("bt scan 1");               /* there is no stop: one more second */
    D.scan_at = 0;
}
static void dfw_scan(void) {
    discfw_send("bt scan %d", DFW_SCAN / 1000);
    D.scan_at = dfw_now();
    D.drawn = 0;
    dfw_list_soon();
}
static void dfw_connect(const char *mac) {                 /* "pair" only connects when they are paired already */
    discfw_bt_take_result();
    D.connecting = 1;
    D.fail = 0;
    D.connect_at = lv_tick_get();
    D.scan_at = 0;                                         /* discsys ends the search itself */
    if (discfw_send("bt pair %s", mac) != 0) D.fail = DISCFW_BT_CONNECT_FAILED;
}
static void dfw_connect_end(void) {
    D.connecting = 0;
    D.drawn = 0;
    dfw_list_soon();
}
static void dfw_requests(const discfw_bt_t *b) {
    int r = discfw_bt_take_result();
    if (r == DISCFW_BT_FORGOTTEN || r == DISCFW_BT_FORGET_FAILED) {
        ui_toast(r == DISCFW_BT_FORGOTTEN ? "Device forgotten" : "Couldn't forget device");
        D.drawn = 0;
        dfw_list_soon();
    }
    if (!D.connecting) return;
    if (r == DISCFW_BT_CONNECT_FAILED || r == DISCFW_BT_PAIR_FAILED) {
        D.fail = r;
        D.fail_at = dfw_now();
    }
    if (!strcasecmp(b->mac, g_bt_conn_mac)) dfw_connect_end();
    else if ((D.fail && lv_tick_elaps(D.fail_at) > 2000)   /* one service can fail while the sound connects */
             || lv_tick_elaps(D.connect_at) > DFW_CONNECT_MAX) {
        ui_toast(D.fail == DISCFW_BT_PAIR_FAILED ? "Couldn't pair" : "Couldn't connect");
        dfw_connect_end();
    }
}
/* The headphones' link: discsys has already moved the sound, Disco only notes it. */
static void dfw_link(const discfw_bt_t *b) {
    if (strcmp(b->mac, D.mac)) {
        snprintf(D.mac, sizeof D.mac, "%s", b->mac);
        D.link_at = lv_tick_get();
        D.announced = 0;
        D.first_codec[0] = 0;
        D.sound_calls = 0;
        D.mute_at = 0;
        D.heard = D.resumes = 0;
        dfw_list_soon();
    }
    if (!b->mac[0] || !b->on_air) {
        if (ui_route_mac()[0]) ui_route_forget("link gone");
        return;
    }
    if (g_disc_mac[0] && !strcasecmp(b->mac, g_disc_mac) && (int32_t)(lv_tick_get() - g_disc_until) < 0) return;
    if (strcasecmp(ui_route_mac(), b->mac) && ui_route_bt(b->mac) == 0) bt_remember_last(b->mac);
    if (D.announced || !b->codec[0]) return;
    if (!D.first_codec[0]) snprintf(D.first_codec, sizeof D.first_codec, "%s", b->codec);
    if (strcmp(D.first_codec, b->codec) || lv_tick_elaps(D.link_at) > 5000) {   /* they start on one codec and change to the best */
        D.announced = 1;
        char msg[160];
        snprintf(msg, sizeof msg, b->name[0] ? "Connected: %s\n%s" : "Connected%s\n%s", b->name, bt_codec_display(b->codec));
        ui_toast(msg);
    }
}
/* discfw calls the paired headphones once when Bluetooth starts. They are often switched on a moment later. */
static void dfw_call_last(const discfw_bt_t *b) {
    if (!b->powered) {
        D.up_at = 0;
        return;
    }
    if (!D.up_at) {
        D.up_at = dfw_now();
        D.calls = 0;
    }
    const char *mac = cfg_get_str("bt_last", "");
    const discfw_btdev_t *d = mac[0] ? dfw_dev(b, mac) : NULL;
    if (b->mac[0] || g_disc_mac[0]) D.calls = 2;           /* there, or just disconnected on purpose */
    if (D.calls >= 2 || D.connecting || D.scan_at || !d || !d->paired) return;
    if (lv_tick_elaps(D.up_at) < (D.calls ? 50000u : 25000u)) return;
    D.calls++;
    discfw_send("bt connect %s", d->mac);
}
/* Headphones that connect by themselves while music plays: discfw 1.0.2 moves the sound over the moment their channel appears,
 * while they are still setting it up. So the music waits from their connecting (dfw_start) until the channel has stood still for
 * a moment, and goes on by itself. Made when their channel broke down every time; the cause was another (docs/WHY.md,
 * fix-bt-connect.py), so the wait can go once that is proven on a Disc while music plays. */
#define DFW_SETTLE    4000
#define DFW_HOLD_MAX 20000
static void dfw_hold(const discfw_bt_t *b) {
    if (strcmp(D.sound_codec, b->mac[0] ? b->codec : "")) {
        snprintf(D.sound_codec, sizeof D.sound_codec, "%s", b->mac[0] ? b->codec : "");
        D.sound_at = dfw_now();
        if (D.sound_codec[0]) D.heard = 1;
    }
    uint32_t ms;
    int held = ipc_held(&ms);
    if (!held) {
        D.hold_heard = 0;
        return;
    }
    if (D.sound_codec[0] || held == IPC_HELD_ERROR) D.hold_heard = 1;
    if (D.sound_codec[0] && b->on_air && lv_tick_elaps(D.sound_at) >= DFW_SETTLE && ms >= DFW_SETTLE && D.resumes < 3) {
        if (ipc_hold_end(1) == 0) D.resumes++;
    } else if (!D.hold_heard && (!b->mac[0] ? ms > 1000 : ms > DFW_HOLD_MAX)) {
        ipc_hold_end(1);                                   /* they never took the sound: on where it was, on the wired output */
    } else if (!b->mac[0] ? ms > 1000 : ms > 3 * DFW_HOLD_MAX) {
        ipc_hold_end(0);                                   /* they had it and lost it: never out loud on the wired output */
    }
}
/* If they are connected without a channel all the same, "connect" on a link that is up opens what is missing. discfw also
 * turns their sound service down when they aren't marked as trusted (read, not seen). At most twice per connection. */
static void dfw_call_sound(const discfw_bt_t *b) {
    const discfw_btdev_t *d = b->mac[0] && !b->codec[0] ? dfw_dev(b, b->mac) : NULL;
    int leaving = g_disc_mac[0] && !strcasecmp(b->mac, g_disc_mac);               /* disconnected by the user */
    if (!d || !d->paired || !d->connected || leaving || D.connecting || ui_get_source_mode() != 0) {
        D.mute_at = 0;
        return;
    }
    if (!D.mute_at) D.mute_at = dfw_now();
    if (D.sound_calls >= 2 || lv_tick_elaps(D.mute_at) < (D.sound_calls ? 15000u : D.heard ? 4000u : 8000u)) return;
    D.sound_calls++;
    D.mute_at = dfw_now();
    fprintf(stderr, "bt: %s connected without sound, asking for it (%d)\n", b->mac, D.sound_calls);
    discfw_send("bt connect %s", b->mac);
}
/* One volume for the Disc and the headphones: discsys then sends the level to them (AVRCP) and leaves the sound as it is, and their
 * buttons move ours. The same number is louder that way, so headphones start at DFW_FIRST_VOL at most the first time, and discsys
 * may only begin after that. */
#define DFW_FIRST_VOL 30
#define DFW_VOL_KEY   "bt_vol_"                            /* + address = 1: had their quiet start */
static int dfw_volume_key(const char *key) {
    return !strncmp(key, DFW_VOL_KEY, sizeof DFW_VOL_KEY - 1);
}
void bt_dfw_volume_changed(void) {
    if (!cfg_get_int("bt_volume", 1)) cfg_remove_if(dfw_volume_key);     /* what they are set to until it's on again is meant for the other way */
}
static void dfw_volume(const discfw_bt_t *b) {
    int on = cfg_get_int("bt_volume", 1);
    char key[sizeof DFW_VOL_KEY + sizeof b->mac];
    snprintf(key, sizeof key, DFW_VOL_KEY "%s", b->mac);
    if (on && b->mac[0] && !cfg_get_int(key, 0)) {
        discfw_state_t s;
        discfw_get_state(&s);
        on = b->on_air && s.volume_pct >= 0 && !ma_send_is_on() &&       /* else it's the level of another output, or Sendspin's */
             (s.volume_pct <= DFW_FIRST_VOL || discfw_send("vol %d", DFW_FIRST_VOL) == 0);
        if (on) cfg_set_int(key, 1);
    }
    if (on != D.volume_sent && discfw_set("bt.abs_volume", on) == 0) D.volume_sent = on;
}
static int dfw_listed(const discfw_btdev_t *d) {
    return d->audio && (d->paired || d->connected || d->name[0]);
}
static void dfw_draw_list(const discfw_bt_t *b) {
    static const struct {
        int connected, paired;
    } ORDER[] = { { 1, 1 }, { 1, 0 }, { 0, 1 }, { 0, 0 } };
    unsigned sum = 5381;
    int n = 0;
    pthread_mutex_lock(&g_scan_mu);
    for (size_t o = 0; o < sizeof ORDER / sizeof *ORDER; o++) for (int i = 0; i < b->n; i++) {
        const discfw_btdev_t *d = &b->dev[i];
        if (!dfw_listed(d) || d->connected != ORDER[o].connected || d->paired != ORDER[o].paired) continue;
        bt_scan_dev_t *r = &g_scan_res[n++];
        snprintf(r->mac, sizeof r->mac, "%s", d->mac);
        snprintf(r->name, sizeof r->name, "%s", d->name[0] ? d->name : d->mac);
        snprintf(r->codec, sizeof r->codec, "%s", bt_codec_display(d->codec));
        r->connected = d->connected;
        r->saved = d->paired;
        r->battery = d->battery > 0 ? d->battery / 10 * 10 : 0;   /* tens: no redraw for every percent */
        for (const char *p = r->mac; *p; p++) sum = sum * 33 + (unsigned char)*p;
        for (const char *p = r->name; *p; p++) sum = sum * 33 + (unsigned char)*p;
        for (const char *p = r->codec; *p; p++) sum = sum * 33 + (unsigned char)*p;
        sum = sum * 33 + (unsigned)d->connected;
        sum = sum * 33 + (unsigned)(r->battery * 2 + r->saved);
    }
    g_scan_n = n;
    pthread_mutex_unlock(&g_scan_mu);
    if (!sum) sum = 1;
    if (sum == D.drawn || (!n && D.scan_at)) return;       /* nothing new, or nothing found yet: "Scanning" stays */
    D.drawn = sum;
    int32_t y = lv_obj_get_scroll_y(g_list);
    scan_render();
    if (n && y > 0) lv_obj_scroll_to_y(g_list, y, LV_ANIM_OFF);
}
static void dfw_draw(const discfw_bt_t *b) {
    if (screen_current() != SCR_BT || !g_list) {
        if (screen_current() != SCR_BT_INFO) D.shown = -1;     /* opened again later: draw it afresh */
        return;
    }
    int st = dfw_state();
    if (st != D.shown) {
        D.shown = st;
        if (g_sw && st != BT_OFF) lv_obj_add_state(g_sw, LV_STATE_CHECKED);
        else if (g_sw) lv_obj_clear_state(g_sw, LV_STATE_CHECKED);
        if (st == BT_ON) {
            hdr_set(BT_ON, "");
            if (b->mac[0]) D.drawn = 0;                    /* no search while they play: it would interrupt the sound */
            else start_scan();
        } else {
            list_msg(st == BT_OFF ? "Switch it on to find devices" : "Please wait...");
            hdr_set(st, st == BT_OFF && D.failed ? "Couldn't turn it on" : "");
        }
    }
    if (st == BT_ON && b->lists && !D.connecting) dfw_draw_list(b);
}
static void dfw_tick(lv_timer_t *t) {
    (void)t;
    discfw_bt_t b;
    discfw_bt_get(&b);
    if (b.lists) {
        if (!D.moved) {                                    /* the first start on discfw: as it was on FiiO's firmware */
            D.moved = 1;
            if (!cfg_get_int("bt_dfw", 0)) {
                if (cfg_get_int("bt_on", 0) == 1 && !b.enabled) D.want = 1;
                cfg_set_int("bt_dfw", 1);
            }
        }
        dfw_power(&b);
        dfw_requests(&b);
        dfw_link(&b);
        dfw_call_last(&b);
        dfw_call_sound(&b);
        dfw_hold(&b);
        dfw_volume(&b);
        if (b.lists != D.lists) {
            D.lists = b.lists;
            dfw_codecs(&b);
        }
    }
    int here = screen_current() == SCR_BT || screen_current() == SCR_BT_INFO;
    if (D.scan_at && lv_tick_elaps(D.scan_at) > DFW_SCAN) {
        D.scan_at = 0;
        D.drawn = 0;
    }
    if (D.scan_at && (!here || b.mac[0])) dfw_scan_stop();
    dfw_draw(&b);
    uint32_t every = D.want >= 0 || D.connecting || D.scan_at || (b.enabled == 1) != b.powered ? 1000 : here ? 2000 : 10000;
    if (!D.asked_at || lv_tick_elaps(D.asked_at) >= every) {
        if (discfw_send("bt list") == 0) D.asked_at = dfw_now();
    }
}
static void dfw_set_power(int on) {
    D.want = on;
    if (!on) D.connecting = 0;
    if (D.scan_at) dfw_scan_stop();
    dfw_tick(NULL);
}
static void dfw_open(void) {                               /* the Bluetooth screen has just been shown */
    D.shown = -1;
    D.drawn = 0;
    dfw_tick(NULL);
}
static void dfw_headphones(void) {                         /* on the link's thread, so that it is in time with a dark screen too */
    ipc_hold();
}
static void dfw_start(void) {
    static lv_timer_t *timer;
    if (!timer) timer = lv_timer_create(dfw_tick, DFW_TICK, NULL);
    discfw_on_headphones(dfw_headphones);
}
static void dfw_info(void) {                               /* the rows of the details screen */
    discfw_bt_t b;
    discfw_bt_get(&b);
    const discfw_btdev_t *d = dfw_dev(&b, g_sel_mac);
    info_title(d ? d->name : "");
    info_row("Address", g_sel_mac);
    if (!d) return;
    info_row("Connected", d->connected ? "Yes" : "No");
    info_row("Paired", d->paired ? "Yes" : "No");
    if (d->codec[0]) info_row("Codec", bt_codec_display(d->codec));
    if (d->codec[0]) info_row("Volume", d->shared_volume ? "Shared" : "Separate");
    if (d->battery >= 0) {
        char v[16];
        snprintf(v, sizeof v, "%d%%", d->battery);
        info_row("Battery", v);
    }
}
