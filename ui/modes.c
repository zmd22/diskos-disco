/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screenmgr.h"
#include "simple_theme.h"
#include "screens.h"
#include "braun.h"

#include <string.h>
#include "orbit.h"
#include "classic.h"
#include "theme.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <dirent.h>
#include "ipc.h"
#include "theme_kit.h"
#include "modes.h"
#include "config.h"
#include "discfw.h"
#include "ma.h"
#include "disco.h"
#include "anim.h"
#include <unistd.h>
#include <glob.h>
#include <math.h>
#include <ctype.h>
#include "zune_dial.h"

/* The working mode screen. discfw's modes are local (0), usbdac (1), btsink (2) and storage (3); it restarts the Disc to change between
 * them. The two Sendspin rows are Playback with Sendspin on, switched right here (ma.c). A USB DAC plugged into the Disc isn't a
 * mode: discfw moves the sound there by itself. */
#define ROW_SENDSPIN 6
#define ROW_SENDOUT 7
#define SLOT_SENDOUT 2
static const struct {
    const char *name, *glyph;
    int mode;
} MODES[] = {                                                          /* in the order every theme shows them */
    { "Playback",      LV_SYMBOL_SD_CARD,    0 },
    { "Sendspin In",   LV_SYMBOL_WIFI,       ROW_SENDSPIN },
    { "Sendspin Out",  LV_SYMBOL_VOLUME_MAX, ROW_SENDOUT },
    { "USB storage",   LV_SYMBOL_DRIVE,      3 },
    { "Bluetooth DAC", LV_SYMBOL_BLUETOOTH,  2 },
    { "USB DAC",       LV_SYMBOL_USB,        1 },
};
#define N_MODES ((int)(sizeof(MODES)/sizeof(MODES[0])))
/* the one icon per working mode, used by every theme's Working mode screen and the Quick Settings Mode toggle */
const char *modes_glyph(int mode) {
    for (int i = 0; i < N_MODES; i++) if (MODES[i].mode == mode) return MODES[i].glyph;
    return MODES[0].glyph;
}
/* Sendspin Out wears the sign that stands before the title while it is on (sendsign.c) */
static void sendout_icon(int slot, lv_obj_t *icon, int size) {
    if (slot == SLOT_SENDOUT) disco_vec_icon(icon, "@sendspin", size);
}
/* the working mode as this screen names it */
int modes_current(void) {
    int m = ui_get_source_mode();
    return m ? m : ma_is_on() ? ROW_SENDSPIN : ma_send_is_on() ? ROW_SENDOUT : 0;
}

static orbit_t g_orb;                /* six modes orbiting a hub; the hub's ring shows the state */
static int slot_of_mode(int m) {
    for (int i = 0; i < N_MODES; i++) if (MODES[i].mode == m) return i;
    return -1;
}

/* the rows shown, and the MODES[] slot of row k: Sendspin Out only where its sound tap is installed */
static int mode_count(void) {
    return N_MODES - !ma_send_supported();
}
static int mode_slot(int k) {
    return k + (k >= SLOT_SENDOUT && !ma_send_supported());
}
static lv_obj_t *g_drow[N_MODES];
/* while a mode changes: the turning-arrows icon spins (instead of a "Switching..." text) */
static void icon_spin(lv_obj_t *l, int on) {
    if (!l) return;
    if (!on) {
        lv_anim_delete(l, anim_obj_rotation_exec);
        lv_obj_set_style_transform_rotation(l, 0, 0);
        return;
    }
    if (lv_anim_get(l, anim_obj_rotation_exec)) return;                       /* already turning */
    lv_obj_update_layout(l);
    lv_obj_set_style_transform_pivot_x(l, lv_obj_get_width(l) / 2, 0);
    lv_obj_set_style_transform_pivot_y(l, lv_obj_get_height(l) / 2, 0);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, l);
    lv_anim_set_exec_cb(&a, anim_obj_rotation_exec);
    lv_anim_set_values(&a, 0, 3600);
    lv_anim_set_duration(&a, 1000);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_start(&a);
}
static void disco_paint(int slot, int pending) {
    if (th_classic()) {   /* Graphite: a tick (turning arrows while it switches) right of the active mode */
        for (int i = 0; i < N_MODES; i++) {
            lv_obj_t *r = g_drow[i];
            if (!r) continue;
            lv_obj_t *v = lv_obj_get_child(r, 1);
            int on = i == slot;
            lv_label_set_text(v, on ? (pending ? LV_SYMBOL_REFRESH : LV_SYMBOL_OK) : "");
            icon_spin(v, on && pending);
        }
        return;
    }
    lv_color_t acc = ui_current_accent();
    for (int i = 0; i < N_MODES; i++) {
        lv_obj_t *r = g_drow[i];
        if (!r) continue;
        int on = (i == slot);
        lv_obj_set_style_border_width(r, on ? 2 : 0, 0);
        lv_obj_set_style_border_color(r, acc, 0);
        lv_obj_set_style_text_color(lv_obj_get_child(r, 0), on ? acc : TC(TEXT_SECONDARY), 0);
        lv_obj_t *v = lv_obj_get_child(r, 2);
        lv_label_set_text(v, on ? (pending ? LV_SYMBOL_REFRESH : LV_SYMBOL_OK) : "");
        lv_obj_set_style_text_color(v, acc, 0);
        icon_spin(v, on && pending);                                    /* the arrows turn while it switches */
    }
}
static void zmodes_paint(int slot, int pending);
/* Braun: the modes as push keys with their names - a lamp on the active one, its icon turning while it switches. */
static lv_obj_t *g_b2key[N_MODES], *g_b2lamp[N_MODES], *g_b2ic[N_MODES];
static void b2modes_paint(int slot, int pending) {
    for (int i = 0; i < N_MODES; i++) {
        if (!g_b2key[i]) continue;
        int on = i == slot;
        br_key_on(g_b2key[i], g_b2ic[i], g_b2lamp[i], on);
        icon_spin(g_b2ic[i], on && pending);
        lv_obj_set_style_text_color(lv_obj_get_child(g_b2key[i], 2), on ? TC(CANVAS) : TC(TEXT_SECONDARY), 0);
    }
}
static void b2modes_tap(lv_event_t *e);
static void mark_selected(void);
static void b2modes_create(lv_obj_t *root) {
    br_face(root);
    ui_header(root, "Working mode");
    for (int k = 0; k < mode_count(); k++) {
        int i = mode_slot(k);
        int col = k % 3, x = 180 + (col - 1) * 96 - 44, y = k < 3 ? 78 : k < 6 ? 162 : 246;   /* the seventh: centred below */
        if (k == 6) x = 180 - 44;
        int wide = mode_count() < 7, six = mode_count() == 6;
        if (wide) {                                                    /* pairs (a fifth stands alone), as wide as the names */
            x = k == 4 && !six ? 180 - 60 : 180 + (k % 2 ? 4 : -124);
            y = six ? 68 + k / 2 * 78 : 72 + k / 2 * 86;
        }
        lv_obj_t *b = g_b2key[i] = lv_button_create(root);
        lv_obj_remove_style_all(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, wide ? 120 : 88, six ? 72 : 80);
        lv_obj_set_style_radius(b, 14, 0);
        br_key(b);
        g_b2ic[i] = br_label(b, MODES[i].glyph, TF(QS_ICON_28), BR_TXT);
        sendout_icon(i, g_b2ic[i], 28);
        lv_obj_align(g_b2ic[i], LV_ALIGN_CENTER, 0, -10);
        g_b2lamp[i] = br_disc(b, wide ? 106 : 74, 13, 3, BR_ACC);
        lv_obj_t *cap = br_label(b, MODES[i].name, br_font(14, 0), BR_TXT2);
        lv_obj_align(cap, LV_ALIGN_BOTTOM_MID, 0, -8);
        ui_on(b, b2modes_tap, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
        br_keep_tree(b);
    }
    mark_selected();
}
static int orbit_index(int slot) {
    for (int k = 0; k < mode_count(); k++) if (mode_slot(k) == slot) return k;
    return -1;
}
static void paint(int slot, const char *glyph) {
    if (th_braun()) {
        b2modes_paint(slot, glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
        return;
    }
    if (th_zune()) {
        zmodes_paint(slot, glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
        return;
    }   /* slot = orbit index, or -1 for none */
    if ((th_disco_family() || th_null() || th_classic())) {
        disco_paint(slot, glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
        return;
    }
    int pending = (glyph && !strcmp(glyph, LV_SYMBOL_REFRESH));
    lv_color_t acc = TC(ACCENT_PRIMARY);
    if (pending) {                                  /* the tapped mode gets a ring; the hub's ring spins */
        orbit_set_pending(&g_orb, orbit_index(slot), acc);
        orbit_hub_set(&g_orb, LV_SYMBOL_REFRESH, acc, "");                /* turning arrows, no text */
        icon_spin(g_orb.hub_icon, 1);
        orbit_hub_ring(&g_orb, ORBIT_RING_SPIN, acc, 0);
        return;
    }
    orbit_set_pending(&g_orb, -1, acc);
    icon_spin(g_orb.hub_icon, 0);
    for (int k = 0; k < mode_count(); k++) orbit_set_on(&g_orb, k, mode_slot(k) == slot, acc);   /* the active mode: filled */
    if (slot >= 0) {
        lv_obj_set_user_data(g_orb.hub_icon, NULL);                       /* no sign, unless this is the mode that has it */
        lv_obj_set_size(g_orb.hub_icon, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        orbit_hub_set(&g_orb, MODES[slot].glyph, acc, "Back");
        sendout_icon(slot, g_orb.hub_icon, 32);
        orbit_hub_ring(&g_orb, ORBIT_RING_FULL, acc, 0);
    }
    else {
        orbit_hub_set(&g_orb, LV_SYMBOL_SD_CARD, TC(TEXT_PRIMARY), "Back");
        orbit_hub_ring(&g_orb, ORBIT_RING_GREY, acc, 0);
    }
}
static void mark_selected_mode(int cur) {
    if (cur == 0) cur = modes_current();
    paint(slot_of_mode(cur), LV_SYMBOL_OK);
}
static void mark_selected(void) {
    mark_selected_mode(ui_get_source_mode());
}

static void hub_back_cb(lv_event_t *e) {
    (void)e;
    screen_back();
}
static int  cur_mode(void);
static void modeinfo_refresh_and_show(void);
static uint32_t g_last_switch = 0;   /* debounce: a switch takes a few seconds to apply in the player */

/* Pending state: the tapped row shows a "switching" glyph (not the confirmed checkmark) while the
 * gadget switch is in flight - there is no source-mode completion readback, so after the switch
 * window we settle to the selection best-effort (matches the "Switching..." toast). */
static void mark_pending(int m) {
    paint(slot_of_mode(m), LV_SYMBOL_REFRESH);
}

static lv_timer_t *g_settle = NULL;
static int g_pending_mode = -1;   /* the mode a switch is settling to (so reopening the screen keeps showing "switching") */
/* A mode change restarts the Disc, so still being here after 15 s means it didn't work. */
static void settle_cb(lv_timer_t *t) {
    (void)t;
    int intended = g_pending_mode;
    if (lv_tick_elaps(g_last_switch) < (intended == ui_get_source_mode() ? 3200 : 15000)) return;
    lv_timer_del(g_settle);
    g_settle = NULL;
    g_pending_mode = -1;
    if (intended >= 0 && intended != ui_get_source_mode()) ui_toast("Mode didn't switch");
    mark_selected();
}

static void row_cb(int slot) {                 /* a tap inside a slice (the wheel does the hit-testing) */
    if (slot < 0 || slot >= N_MODES) return;
    int m = MODES[slot].mode;
    /* Serialise: ignore taps while the previous switch is still applying (the player's gadget
     * state-machine is asynchronous). NB we do not early-return on "same mode" - re-issuing must
     * always be allowed so Local works as a recover even if our cached mode is stale. */
    if (g_last_switch && lv_tick_elaps(g_last_switch) < 3000) return;   /* still switching: the arrows are turning */
    g_last_switch = lv_tick_get();
    if (ui_get_source_mode() == 0 && (m == ROW_SENDSPIN || m == ROW_SENDOUT || (m == 0 && modes_current()))) {
        g_last_switch = 0;                                              /* no restart: Sendspin goes on or off right here */
        if (modes_current() != m) {
            if (m == ROW_SENDSPIN) ma_set_on(1);                        /* each ends the other */
            else if (m == ROW_SENDOUT) ma_send_set_on(1);
            else if (ma_is_on()) ma_set_on(0);
            else ma_send_set_on(0);
        }
        mark_selected();
        if (m) screen_show(SCR_MA);
        return;
    }
    if (m == ROW_SENDOUT) {
        ma_send_set_on(1);
        if (ui_set_source_mode(0) != 0) {
            ma_send_set_on(0);
            g_last_switch = 0;
        }
        return;
    }
    if (m == ROW_SENDSPIN) {                                            /* out of another mode: on once the Disc is back in Playback */
        cfg_set_int("ma_on", 1);
        if (ui_set_source_mode(0) != 0) {
            cfg_set_int("ma_on", 0);
            g_last_switch = 0;
        }
        return;
    }
    if (ui_set_source_mode(m) == 0) {
        g_pending_mode = m;
        mark_pending(m);      /* async switch in flight: show "switching", not a confirmed selection */
        if (g_settle) lv_timer_del(g_settle);
        g_settle = lv_timer_create(settle_cb, 500, NULL);   /* settle to the checkmark after the switch window */
        /* The frames are only queued: the switch completes a moment later. */
        static const char *msg[] = {
            "Switching to playback", "Switching to USB DAC",
            "Switching to Bluetooth receiving", "Switching to USB storage" };
        ui_toast(msg[m]);
    } else g_last_switch = 0;                                  /* refused (the reason was toasted, if any): tappable again */
}

void modes_open(void) {
    screen_need(SCR_WORKMODE);
    if (g_settle && g_pending_mode >= 0) mark_pending(g_pending_mode);  /* a switch is still settling - keep showing it */
    else {
        mark_selected();
        if (slot_of_mode(cur_mode()) > 0) {
            modeinfo_refresh_and_show();
            return;
        }       /* a mode is active: its screen first */
    }
    screen_show(SCR_WORKMODE);
}

static void orbit_row_cb(int k) {
    if (k >= 0 && k < mode_count()) row_cb(mode_slot(k));
}
static void disco_row_cb(lv_event_t *e) {
    row_cb((int)(intptr_t)lv_event_get_user_data(e));
}
static void b2modes_tap(lv_event_t *e) {
    row_cb((int)(intptr_t)lv_event_get_user_data(e));
}
/* Match Shortcuts: five fixed pill rows, with a larger shared header. */
static void squash_modes_create(lv_obj_t *root) {
    disco_title(root, "Working mode");
    memset(g_drow, 0, sizeof g_drow);
    for (int k = 0; k < mode_count(); k++) {
        int i = mode_slot(k);
        /* six rows: Dunkel (its straight column) and Null (its large face) scroll; Squash tightens to fit the panel */
        int roomy = th_dunkel() || th_null();
        int tight = mode_count() > 5;
        int y = roomy ? 60 + k * 54 : tight ? 58 + k * 44 : 60 + k * 48, h = roomy ? 50 : tight ? 41 : 44;
        lv_obj_t *r = squash_menu_row_at(root, y, h, MODES[i].glyph, TF(UI_24), MODES[i].name, NULL, NULL);
        g_drow[i] = r;
        sendout_icon(i, lv_obj_get_child(r, 0), 24);
        ui_on(r, disco_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
    }
    if (th_dunkel() || th_null()) {                                     /* the last row scrolls up into view */
        lv_obj_add_flag(root, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_scroll_dir(root, LV_DIR_VER);
        lv_obj_set_scrollbar_mode(root, LV_SCROLLBAR_MODE_OFF);
        lv_obj_set_style_pad_bottom(root, 40, 0);
    } else lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    mark_selected();
}
LV_FONT_DECLARE(font_zune_light_32) LV_FONT_DECLARE(font_zune_light_21) LV_FONT_DECLARE(font_zune_regular_14)
static const char *const ZM_NAME[N_MODES] = {"playback", "sendspin in", "sendspin out", "storage", "bt dac", "usb dac"};
static const char *const ZM_SUB[N_MODES] = {"local files", "from your server", "to other speakers", "SD card access", "phone audio", "computer audio"};
static lv_obj_t *g_zm_mark[N_MODES], *g_zm_label[N_MODES], *g_zm_sub[N_MODES];
static void zmodes_paint(int slot, int pending) {
    for (int k = 0; k < N_MODES; k++) {
        if (!g_zm_label[k]) continue;
        int active = slot == k;
        lv_color_t ink = active ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), mark = active ? TC(ACCENT_PRIMARY) : TC(CONTROL_TRACK);
        if (!lv_color_eq(lv_obj_get_style_text_color(g_zm_label[k], 0), ink)) lv_obj_set_style_text_color(g_zm_label[k], ink, 0);
        if (!lv_color_eq(lv_obj_get_style_bg_color(g_zm_mark[k], 0), mark)) lv_obj_set_style_bg_color(g_zm_mark[k], mark, 0);
        const char *sub = active ? (pending ? "switching..." : "active") : ZM_SUB[k];
        if (strcmp(lv_label_get_text(g_zm_sub[k]), sub)) lv_label_set_text(g_zm_sub[k], sub);
    }
}
static void zm_tap(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0 || k >= N_MODES) return;
    row_cb(k);
}
static void zmodes_create(lv_obj_t *root) {
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    zune_status(root, SCR_WORKMODE);
    lv_obj_t *title = lv_label_create(root);
    kit_keep(title);
    lv_label_set_text(title, "working modes");
    lv_obj_set_style_text_font(title, zune_font(&font_zune_light_32), 0);
    lv_obj_set_style_text_color(title, TC(TEXT_PRIMARY), 0);
    lv_obj_set_pos(title, 44, 49);
    lv_obj_set_size(title, 272, 57);
    lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
    lv_obj_t *line = lv_obj_create(root);
    lv_obj_remove_style_all(line);
    kit_keep(line);
    lv_obj_set_pos(line, 188, 116);
    lv_obj_set_size(line, 1, 166);
    lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(line, TC(CONTROL_TRACK), 0);
    lv_obj_remove_flag(line, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
    int at = 0;
    for (int k = 0; k < N_MODES; k++) {
        if (k == SLOT_SENDOUT && !ma_send_supported()) continue;
        int x = at%2 ? 196 : 34, y = 113+at/2*60;
        at++;
        lv_obj_t *b = lv_obj_create(root);
        lv_obj_remove_style_all(b);
        kit_keep(b);
        lv_obj_set_pos(b, x, y);
        lv_obj_set_size(b, 154, 56);
        lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        ui_on(b, zm_tap, LV_EVENT_CLICKED, (void *)(intptr_t)k, "modes.zune", UI_CORE);
        lv_obj_t *m = lv_obj_create(b);
        lv_obj_remove_style_all(m);
        kit_keep(m);
        lv_obj_set_pos(m, 0, 7);
        lv_obj_set_size(m, 3, 42);
        lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
        lv_obj_remove_flag(m, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        g_zm_mark[k] = m;
        for (int j = 0; j < 2; j++) {
            lv_obj_t *l = lv_label_create(b);
            kit_keep(l);
            lv_label_set_text(l, j ? ZM_SUB[k] : ZM_NAME[k]);
            lv_obj_set_style_text_font(l, zune_font(j ? &font_zune_regular_14 : &font_zune_light_21), 0);
            lv_obj_set_style_text_color(l, j ? TC(TEXT_MUTED) : TC(TEXT_PRIMARY), 0);
            lv_obj_set_pos(l, 11, j ? 31 : 0);
            if (!j) lv_obj_set_style_text_letter_space(l, -1, 0);          /* "sendspin out" fits */
            lv_obj_set_size(l, 143, lv_font_get_line_height(zune_font(j ? &font_zune_regular_14 : &font_zune_light_21)));
            lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
            if (j) g_zm_sub[k] = l;
            else g_zm_label[k] = l;
        }
    }
    mark_selected();
}

void modes_create(lv_obj_t *root) {
    if (th_zune()) {
        zmodes_create(root);
        return;
    }
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    /* back button (kept out of the clipped top-left corner) */
    /* no header: the wheel fills the panel and its hub is the way back */

    if (th_braun()) {
        b2modes_create(root);
        return;
    }
    if (th_simple() || th_null()) {
        squash_modes_create(root);
        return;
    }
    if (th_classic()) {   /* Graphite: its header and menu list */
            ui_header(root, "Working mode");
        lv_obj_t *list = classic_list(root, CLASSIC_LIST_Y, CLASSIC_LIST_H);
        memset(g_drow, 0, sizeof g_drow);
        for (int k = 0; k < mode_count(); k++) {
            int i = mode_slot(k);
            lv_obj_t *r = g_drow[i] = classic_row(list, MODES[i].name, 0);
            ui_on(r, disco_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
            lv_obj_t *v = lv_label_create(r);
            lv_label_set_text(v, "");
            lv_obj_set_style_text_font(v, TF(UI_16), 0);
            lv_obj_set_style_text_color(v, TC(TEXT_PRIMARY), 0);
            lv_obj_align(v, LV_ALIGN_RIGHT_MID, -10, 0);
        }
        mark_selected();
        return;
    }
    if ((th_disco_family() || th_null())) {
        disco_title(root, "Working mode");
            memset(g_drow, 0, sizeof g_drow);
        for (int k = 0; k < mode_count(); k++) {
            int i = mode_slot(k);
            int tight = mode_count() > 5, y = 54 + k * (tight ? 44 : 48), h = tight ? 42 : 46;   /* six rows inside the round panel */
            g_drow[i] = disco_row(root, y, h, MODES[i].glyph,
                                 MODES[i].mode == 1 ? TF(UI_20) : TF(UI_24), MODES[i].name, disco_row_cb, (void *)(intptr_t)i);
            lv_obj_remove_event_cb(g_drow[i], disco_row_cb);
            ui_on(g_drow[i], disco_row_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, "modes.select", UI_CORE);
            lv_obj_set_style_bg_opa(g_drow[i], LV_OPA_COVER, LV_STATE_PRESSED);
            lv_obj_set_style_border_width(g_drow[i], 2, LV_STATE_PRESSED);
            lv_obj_set_style_border_color(g_drow[i], ui_current_accent(), LV_STATE_PRESSED);
            lv_obj_set_style_border_opa(g_drow[i], LV_OPA_COVER, LV_STATE_PRESSED);
            /* Rounded caps fit the rim more closely than a rectangular bounding box.
             * Keep the final row readable while using the panel down to y=342. */
            int dy = y + h / 2 - 180, radius = h / 2;
            int half = (int)sqrtf((176 - radius) * (176 - radius) - dy * dy) + radius;
            int right = 180 + half;
            if (k > 0 && k < 4) {
                int clear_right = disco_mirror() ? 360-disco_clear_left(y, y+h) : disco_clear_right(y, y+h);
                if (!clear_right) clear_right = 360;
                if (right > clear_right) right = clear_right; /* leave the section picker clear */
            }
            /* Shorter caps and a real hit-target gutter beyond Back's 64px zone.
             * Mirror the protected edge with Side; source switching is unchanged. */
            int left = 180-half+12;
            /* Match QS's free-edge bow while retaining rounded-cap clearance
             * and a 4px gutter beyond Back's 64px strip. */
            int curve = (int)lroundf(0.6f*(180.0f-sqrtf((float)(180*180-dy*dy))));
            int safe_left = 68+curve;
            if (left < safe_left) left = safe_left;
            right -= 12;
            int width = right-left;
            if (width > 222) width = 222; /* middle caps bow away from the nav flyout */
            lv_obj_set_x(g_drow[i], disco_mx(left, width));
            lv_obj_set_width(g_drow[i], width);
            lv_obj_set_style_text_font(lv_obj_get_child(g_drow[i], 0), TF(UI_20), 0);
            sendout_icon(i, lv_obj_get_child(g_drow[i], 0), 22);
            lv_obj_align(lv_obj_get_child(g_drow[i], 0), LV_ALIGN_LEFT_MID, 8, 0);
            lv_obj_t *label = lv_obj_get_child(g_drow[i], 1);
            lv_obj_set_width(label, width-66);
            lv_obj_align(label, LV_ALIGN_LEFT_MID, 38, 0);   /* clear of the widest glyph (USB storage, USB DAC) */
            lv_obj_set_style_text_font(label, TF(UI_22), 0);
            lv_obj_set_style_text_letter_space(label, -1, 0);
            lv_obj_align(lv_obj_get_child(g_drow[i], 2), LV_ALIGN_RIGHT_MID, -8, 0);
            lv_obj_set_style_text_font(lv_obj_get_child(g_drow[i], 2), TF(UI_20), 0);
        }
        mark_selected();
        return;
    }
    /* orbit: six modes, clockwise from the upper right; the top stays open for the title */
    orbit_title(root, "Working mode");
    orbit_item_t it[N_MODES];
    for (int k = 0; k < mode_count(); k++) {
        int i = mode_slot(k);
        it[k].glyph = MODES[i].glyph;
        it[k].cap = MODES[i].name;
    }
    orbit_create(&g_orb, root, it, mode_count(), mode_count() == 5 ? -54 : -60, orbit_row_cb);
    orbit_hub_create(&g_orb, root, hub_back_cb, LV_SYMBOL_SD_CARD, "Back");
    for (int k = 0; k < mode_count(); k++) sendout_icon(mode_slot(k), g_orb.icon[k], 28);
    mark_selected();
}

/* ================================================================== the active mode's screen (SCR_MODEINFO)
 * One screen for USB DAC / USB storage / BT DAC: a big icon in a status ring (Ring) or
 * on a large key with its lamp (Braun), the mode name, one status line and one detail line, and two buttons:
 * Modes (the picker) and Local (back to normal playback). Everything shown is read from the system in
 * cheap, non-blocking ways once a second while the screen is up. */
static lv_obj_t *g_mi_ring, *g_mi_glyph, *g_mi_knob, *g_mi_lamp, *g_mi_title, *g_mi_status, *g_mi_detail1, *g_mi_detail2;
static lv_timer_t *g_mi_timer;
static int g_mi_mode = -1, g_mi_wait = -2;

static int cur_mode(void) {
    return ui_get_source_mode();
}
static int udc_host_connected(void) {                         /* the USB device controller reports "configured" once a host enumerated us */
    DIR *d = opendir("/sys/class/udc");
    if (!d) return 0;
    int ok = 0;
    struct dirent *e;
    while (!ok && (e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[128], b[32] = {0};
        snprintf(p, sizeof p, "/sys/class/udc/%.60s/state", e->d_name);
        FILE *f = fopen(p, "r");
        if (!f) continue;
        if (fgets(b, sizeof b, f)) ok = !strncmp(b, "configured", 10);
        fclose(f);
    }
    closedir(d);
    return ok;
}
static long card_gb(void) {                                   /* SD capacity from the block device, readable while it is exported */
    FILE *f = fopen("/sys/block/mmcblk0/size", "r");
    if (!f) return 0;
    long long sec = 0;
    if (fscanf(f, "%lld", &sec) != 1) sec = 0;
    fclose(f);
    return (long)((sec * 512LL + 500000000LL) / 1000000000LL);
}
#ifndef UAC_HWP_GLOB
#define UAC_HWP_GLOB "/proc/asound/card*/pcm*c/sub*/hw_params"
#endif
/* The host's rate: the song JSON keeps the last local track's rate, but the player reopens the gadget's
 * capture stream at each rate the host picks (the Disc has no other capture device). 0 = not open. */
static int uac_rate(void) {
    glob_t g = {0};
    int hz = 0;
    if (glob(UAC_HWP_GLOB, 0, NULL, &g) == 0)
        for (size_t i = 0; i < g.gl_pathc && hz <= 0; i++) {
            FILE *f = fopen(g.gl_pathv[i], "r");
            char l[64];
            if (!f) continue;
            while (fgets(l, sizeof l, f)) if (sscanf(l, "rate: %d", &hz) == 1) break;
            fclose(f);
        }
    globfree(&g);
    return hz > 0 ? hz : 0;
}
void modes_saver_lines(int m, char *l1, int c1, char *l2, int c2) {
    l2[0] = 0;
    if (m == 1) {
        snprintf(l1, c1, "USB DAC");
        int hz = udc_host_connected() ? uac_rate() : 0;
        if (hz > 0) snprintf(l2, c2, "%d.%d kHz", hz / 1000, (hz % 1000) / 100);
    } else if (m == 2) {                                       /* "BT AAC", then the phone's song */
        char nm[64], cd[16] = "";
        bt_track_t t;
        if (bt_peer_name(nm, sizeof nm)) bt_peer_codec(cd, sizeof cd);
        snprintf(l1, c1, "BT%s%s", cd[0] ? " " : " DAC", cd);
        if (bt_peer_song(&t)) snprintf(l2, c2, "%s%s%s", t.title, t.artist[0] ? " - " : "", t.artist);
    } else snprintf(l1, c1, "USB storage");
}
static void mi_spin_exec(void *var, int32_t v) {
    lv_arc_set_rotation((lv_obj_t *)var, v % 360);
}
static void mi_set_wait(int wait) {                           /* Ring: a turning arc while waiting, a full ring when connected */
    if (wait == g_mi_wait) return;
    g_mi_wait = wait;
    if (g_mi_knob) {
        br_key_on(g_mi_knob, g_mi_glyph, g_mi_lamp, !wait);
        return;
    }
    if (!g_mi_ring) return;
    lv_anim_delete(g_mi_ring, mi_spin_exec);
    lv_obj_set_style_arc_color(g_mi_ring, ui_current_accent(), LV_PART_INDICATOR);
    if (wait) {
        lv_arc_set_value(g_mi_ring, 260);
        lv_anim_t a;
        lv_anim_init(&a);
        lv_anim_set_var(&a, g_mi_ring);
        lv_anim_set_exec_cb(&a, mi_spin_exec);
        lv_anim_set_values(&a, 270, 270 + 360);
        lv_anim_set_duration(&a, 1400);
        lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
        lv_anim_start(&a);
    } else {
        lv_arc_set_rotation(g_mi_ring, 270);
        lv_arc_set_value(g_mi_ring, 1000);
    }
}
static void mi_text(lv_obj_t *l, const char *t) {
    if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t);
}

static void modeinfo_fill(int m);
static void mi_back_async(void *u) {
    (void)u;
    if (screen_current() == SCR_MODEINFO) screen_back();
}
void modeinfo_refresh(void) {
    int m = cur_mode();
    if (m == 0) {
        lv_async_call(mi_back_async, NULL);
        return;
    }   /* nothing active: leave, after the screen change in progress */
    modeinfo_fill(m);
}
void modes_test_pending(int m) {
    mark_pending(m);
}           /* host renders */
void modes_test_info(int m) {
    modeinfo_fill(m);
}
static void modeinfo_fill(int m) {
    if (m < 0 || m > 3) m = 1;
    int slot = slot_of_mode(m);
    if (slot < 0) slot = N_MODES - 1;       /* the same table the orbit menu is built from: identical icon + name */
    if (m != g_mi_mode) {
        g_mi_mode = m;
        g_mi_wait = -2;
        mi_text(g_mi_glyph, MODES[slot].glyph);
        mi_text(g_mi_title, m == 2 ? "BT DAC" : MODES[slot].name);
    }
    char st[64] = "", d1[200] = "", d2[200] = "";
    int wait = 1;
    track_state_t ts;
    ipc_get_state(&ts);
    switch (m) {
        case 1: {                                            /* USB DAC */
            int host = udc_host_connected();
            wait = !host;
            snprintf(st, sizeof st, host ? "Connected" : "Waiting for USB host");
            if (host) {
                snprintf(d1, sizeof d1, "Volume %d", ts.volume > 0 ? ts.volume : 0);
                int hz = uac_rate();
                if (hz > 0) snprintf(d2, sizeof d2, "%d.%d kHz", hz / 1000, (hz % 1000) / 100);
            } else snprintf(d1, sizeof d1, "Plug the Disc into a computer");
        }
            break;
        case 3: {                                            /* USB storage */
            int host = udc_host_connected();
            wait = !host;
            snprintf(st, sizeof st, host ? "Connected to computer" : "Waiting for USB host");
            long gb = card_gb();
            if (gb > 0) snprintf(d1, sizeof d1, "SD card %ld GB", gb);
            snprintf(d2, sizeof d2, "Eject on the computer first");
        }
            break;
        case 2: {                                            /* BT DAC: a phone / computer plays to the Disc */
            char nm[64];
            int c = bt_peer_name(nm, sizeof nm);
            wait = !c;
            snprintf(st, sizeof st, c ? "Connected" : "Waiting for a device");
            bt_track_t t;
            if (c && bt_peer_song(&t)) snprintf(d1, sizeof d1, "%s%s%s", t.title, t.artist[0] ? " - " : "", t.artist);
            else if (c) snprintf(d1, sizeof d1, "%s", nm);
            else snprintf(d1, sizeof d1, "Pair from the other device");
            char cd[16] = "";
            if (c) bt_peer_codec(cd, sizeof cd);
            snprintf(d2, sizeof d2, "%s%sVolume %d", cd, cd[0] ? " - " : "", ts.volume > 0 ? ts.volume : 0);
        }
            break;
    }
    mi_set_wait(wait);
    mi_text(g_mi_status, st);
    mi_text(g_mi_detail1, d1);
    mi_text(g_mi_detail2, d2);
}
static void modeinfo_refresh_and_show(void) {
    screen_show(SCR_MODEINFO);
}
static void mi_tick(lv_timer_t *t) {
    (void)t;
    if (screen_current() == SCR_MODEINFO) modeinfo_refresh();
}
static void mi_modes_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) screen_show(SCR_WORKMODE);
}
static lv_obj_t *mi_pill(lv_obj_t *root, const char *txt, int x, int primary, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 104, 40);
    lv_obj_align(b, LV_ALIGN_CENTER, x, 128);
    lv_obj_set_ext_click_area(b, 4);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    uint32_t bg = primary ? TH_ACCENT : TH_SURF1;
    lv_obj_set_style_bg_color(b, theme_color_from_rgb(bg), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, txt);
    lv_obj_set_style_text_font(l, th_braun() ? br_font(14, 0) : TH_F_DETAIL, 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
    return b;
}
static lv_obj_t *mi_label(lv_obj_t *root, const lv_font_t *font, uint32_t col, int y, int w) {
    lv_obj_t *l = lv_label_create(root);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, theme_color_from_rgb(col), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_width(l, w);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, y);
    return l;
}
void modeinfo_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    int br = th_braun();
    if (br) br_face(root);
    if (br) {
        g_mi_knob = br_button(root, 180, 108, 56, LV_SYMBOL_USB, TF(UI_48), 0);
        lv_obj_remove_flag(g_mi_knob, LV_OBJ_FLAG_CLICKABLE);
        br_key(g_mi_knob);
        g_mi_glyph = lv_obj_get_child(g_mi_knob, 0);
        g_mi_lamp = br_lamp(g_mi_knob, 14);
        br_keep_tree(g_mi_knob);
    } else {
        g_mi_ring = lv_arc_create(root);
        lv_obj_remove_style(g_mi_ring, NULL, LV_PART_KNOB);
        lv_obj_remove_flag(g_mi_ring, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_size(g_mi_ring, 132, 132);
        lv_obj_align(g_mi_ring, LV_ALIGN_CENTER, 0, -76);
        lv_arc_set_bg_angles(g_mi_ring, 0, 360);
        lv_arc_set_range(g_mi_ring, 0, 1000);
        lv_arc_set_rotation(g_mi_ring, 270);
        lv_obj_set_style_arc_width(g_mi_ring, 6, LV_PART_MAIN);
        lv_obj_set_style_arc_color(g_mi_ring, TC(CONTROL_TRACK), LV_PART_MAIN);
        lv_obj_set_style_arc_width(g_mi_ring, 6, LV_PART_INDICATOR);
        lv_obj_set_style_arc_rounded(g_mi_ring, true, LV_PART_INDICATOR);
        g_mi_glyph = lv_label_create(root);
        lv_label_set_text(g_mi_glyph, LV_SYMBOL_USB);
        lv_obj_set_style_text_font(g_mi_glyph, TF(UI_48), 0);
        lv_obj_set_style_text_color(g_mi_glyph, TC(TEXT_PRIMARY), 0);
        lv_obj_align(g_mi_glyph, LV_ALIGN_CENTER, 0, -76);
    }
    g_mi_title   = mi_label(root, br ? br_font(22, 1) : TH_F_TITLE,  br ? BR_TXT  : TH_TXT1, 6,  260);
    g_mi_status  = mi_label(root, br ? br_font(16, 0) : TF(UI_16), br ? BR_ACC : TH_ACCENT, 36, 260);
    g_mi_detail1 = mi_label(root, br ? br_font(14, 0) : TH_F_DETAIL, br ? BR_TXT2 : TH_TXT2, 64, 250);
    g_mi_detail2 = mi_label(root, br ? br_font(14, 0) : TH_F_DETAIL, br ? BR_TXT3 : TH_TXT3, 86, 250);
    mi_pill(root, "Modes", 0, 0, mi_modes_cb);                       /* back to Playback: from the Modes list */
    g_mi_timer = lv_timer_create(mi_tick, 1000, NULL);
}
