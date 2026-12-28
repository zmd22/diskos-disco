/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Graphite's screens: a monochrome-LCD list theme in ChicagoFLF. Title bar (play state or back, title, battery) over one rule;
 * menus are a fixed column whose pressed row inverts to ink with backlight text. */
#include "themes/graphite/graphite.h"
#include "screens.h"
#include "state.h"
#include "ipc.h"
#include "theme.h"
#include "theme_kit.h"
#include "config.h"
#include "own_theme.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define CL_TITLE_Y 52          /* title bar centre line */
#define CL_RULE_Y 70           /* the rule under the title bar */
#define CL_ROW_H 34
#define CL_LIST_Y 78
#define CL_LIST_END 316        /* menus end on a whole row here, clear of the round bottom */
#define CL_COL_W 260           /* the menu column, fixed for every row */
#define CL_COL_X (180 - CL_COL_W / 2)

/* ---- battery glyph: outline, nub and a fill sized to the level ---- */
static void batt_show(lv_obj_t *b) {
    int pct = state_status()->batt < 0 ? 100 : state_status()->batt;
    lv_obj_t *fill = lv_obj_get_child(b, 1);
    lv_obj_set_width(fill, pct * 20 / 100 > 1 ? pct * 20 / 100 : 2);
    lv_obj_set_style_bg_opa(fill, state_status()->charging ? LV_OPA_50 : LV_OPA_COVER, 0);   /* charging: a lighter fill */
}
static lv_obj_t *plain(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    kit_keep(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return o;
}
static lv_obj_t *battery(lv_obj_t *parent, int x, int y) {
    lv_obj_t *b = plain(parent);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, 30, 14);
    lv_obj_t *body = plain(b);
    lv_obj_set_size(body, 26, 14);
    lv_obj_set_style_border_width(body, 2, 0);
    lv_obj_set_style_border_color(body, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_radius(body, 2, 0);
    lv_obj_t *fill = plain(b);
    lv_obj_set_pos(fill, 3, 3);
    lv_obj_set_size(fill, 20, 8);
    lv_obj_set_style_bg_color(fill, TC(TEXT_PRIMARY), 0);
    lv_obj_t *nub = plain(b);
    lv_obj_set_pos(nub, 26, 4);
    lv_obj_set_size(nub, 3, 6);
    lv_obj_set_style_bg_opa(nub, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(nub, TC(TEXT_PRIMARY), 0);
    state_watch_status(b, batt_show);
    return b;
}

/* ---- title bar ---- */
static lv_obj_t *rule(lv_obj_t *parent, int y) {
    int hw = (int)sqrtf(180.0f * 180 - (float)(y - 180) * (y - 180)) - 22;
    lv_obj_t *r = plain(parent);
    lv_obj_set_pos(r, 180 - hw, y);
    lv_obj_set_size(r, 2 * hw, 2);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, TC(TEXT_PRIMARY), 0);
    return r;
}
static lv_obj_t *title_label(lv_obj_t *parent, const char *text) {
    lv_obj_t *t = lv_label_create(parent);
    lv_obj_set_user_data(t, (void *)&theme_title_tag);
    lv_obj_set_style_text_font(t, TF(HEADER), 0);
    lv_obj_set_style_text_color(t, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(t, 150, lv_font_get_line_height(TF(HEADER)));
    lv_obj_set_pos(t, 105, CL_TITLE_Y - lv_font_get_line_height(TF(HEADER)) / 2);
    lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
    theme_title_text(t, text);   /* after the box is fixed: dots are picked against the final width */
    return t;
}
static void back_home_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED && screen_press_was_long()) screen_home();
}
static void back_cb_default(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED) screen_back();
}
/* kit header: back chevron, title, battery, rule. The back button stays the title's previous sibling. */
static lv_obj_t *header(lv_obj_t *root, const char *title, lv_event_cb_t back_cb) {
    lv_obj_t *back = lv_button_create(root);
    lv_obj_remove_style_all(back);
    kit_keep(back);
    lv_obj_set_pos(back, 56, CL_TITLE_Y - 20);
    lv_obj_set_size(back, 44, 40);
    lv_obj_set_ext_click_area(back, 10);
    lv_obj_set_style_radius(back, 4, 0);
    lv_obj_set_style_bg_color(back, TC(TEXT_PRIMARY), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(back, LV_OPA_COVER, LV_STATE_PRESSED);
    ui_on(back, back_cb ? back_cb : back_cb_default, LV_EVENT_CLICKED, NULL, "nav.back", UI_CORE);
    lv_obj_add_event_cb(back, back_home_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *ic = lv_label_create(back);
    lv_label_set_text(ic, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(ic, TF(UI_16), 0);
    lv_obj_set_style_text_color(ic, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_text_color(ic, TC(CANVAS), LV_STATE_PRESSED);
    lv_obj_add_flag(ic, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_center(ic);
    lv_obj_t *t = title_label(root, title);
    battery(root, 258, CL_TITLE_Y - 7);
    rule(root, CL_RULE_Y);
    return t;
}

/* ---- styling pass: flat rows that invert while pressed (labels follow through their own PRESSED state) ---- */
static void label_states(lv_obj_t *o, int on) {
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *ch = lv_obj_get_child(o, (int32_t)i);
        if (lv_obj_check_type(ch, &lv_label_class)) {
            lv_obj_set_style_text_color(ch, TC(CANVAS), LV_STATE_PRESSED);
            if (on) lv_obj_add_state(ch, LV_STATE_PRESSED);
            else lv_obj_remove_state(ch, LV_STATE_PRESSED);
        } else label_states(ch, on);
    }
}
/* a scroll takes PRESSED off the row without an event: watch the inverted row and give its labels back */
static lv_obj_t *g_inv;
static lv_timer_t *g_inv_t;
static void inv_watch(lv_timer_t *t) {
    if (g_inv && lv_obj_has_state(g_inv, LV_STATE_PRESSED)) return;
    if (g_inv) label_states(g_inv, 0);
    g_inv = NULL;
    lv_timer_pause(t);
}
static void invert_cb(lv_event_t *e) {
    lv_event_code_t c = lv_event_get_code(e);
    lv_obj_t *o = lv_event_get_current_target(e);
    if (c == LV_EVENT_DELETE) {
        if (g_inv == o) g_inv = NULL;
        return;
    }
    label_states(o, c == LV_EVENT_PRESSED);
    if (c == LV_EVENT_PRESSED) {
        if (g_inv && g_inv != o) label_states(g_inv, 0);
        g_inv = o;
        if (!g_inv_t) g_inv_t = lv_timer_create(inv_watch, 40, NULL);
        else lv_timer_resume(g_inv_t);
    } else if (g_inv == o) g_inv = NULL;
}
static void invert_on_press(lv_obj_t *o) {
    lv_obj_set_style_bg_color(o, TC(TEXT_PRIMARY), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_add_event_cb(o, invert_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(o, invert_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(o, invert_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_add_event_cb(o, invert_cb, LV_EVENT_DELETE, NULL);
}
/* a shared list's row in this theme: straight, frameless, inverted while pressed (rows are reused: styled once) */
static void row_style(lv_obj_t *r) {
    for (uint32_t i = 0; i < lv_obj_get_event_count(r); i++)
        if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(r, i)) == invert_cb) return;
    lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(r, 0, 0);
    lv_obj_set_style_shadow_width(r, 0, 0);
    lv_obj_set_style_radius(r, 4, 0);
    invert_on_press(r);
}
static void style(lv_obj_t *o, kit_role_t role) {
    if (role == KIT_TITLE) {
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_outline_width(o, 0, 0);
        return;
    }
    if (role == KIT_ROW) {
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(o, 0, 0);
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_radius(o, 4, 0);
        invert_on_press(o);
        return;
    }
    if (role == KIT_ROW_CHEVRON) {
        lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), 0);
        return;
    }
    if (!lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return;
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_outline_width(o, 0, LV_STATE_ANY);
    if (role == KIT_BUTTON && lv_obj_get_style_bg_opa(o, 0) >= LV_OPA_50 && !lv_color_eq(lv_obj_get_style_bg_color(o, 0), TC(CANVAS))) {
        /* a filled action (any colour) becomes ink with backlight text: one LCD, two tones */
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_bg_color(o, TC(TEXT_PRIMARY), 0);
        for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
            lv_obj_t *ch = lv_obj_get_child(o, (int32_t)i);
            if (lv_obj_check_type(ch, &lv_label_class)) lv_obj_set_style_text_color(ch, TC(CANVAS), 0);
        }
        return;
    }
    if (role == KIT_BUTTON && lv_obj_get_width(o) >= 140) {   /* a wide tap target reads as a row: invert, no frame */
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        lv_obj_set_style_radius(o, 4, 0);
        invert_on_press(o);
        return;
    }
    if (role == KIT_BUTTON) {
        lv_obj_set_style_border_width(o, 2, 0);
        lv_obj_set_style_border_color(o, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
        if (lv_obj_get_style_radius(o, 0) > 8 && lv_obj_get_height(o) < 60) lv_obj_set_style_radius(o, 6, 0);
        invert_on_press(o);
    }
}

/* ---- Home: the main menu ---- */
typedef struct {
    const char *label;
    const char *action;
    void (*open)(void);
    int arrow;
} citem_t;
static void go_np(void) {
    screen_show(SCR_NOWPLAYING);
}
static void go_music(void) {
    screen_show(SCR_LIBRARY);
}
static void go_shuffle(void) {
    disco_nav_action_run(DISCO_NAV_SHUFFLE);
}
static void go_search(void) {
    screen_show(SCR_SEARCH);
}
static void go_queue(void) {
    queue_open();
}
static void go_eq(void) {
    screen_show(SCR_EQ);
}
static void go_modes(void) {
    modes_open();
}
static void go_bt(void) {
    bt_open();
}
static void go_wifi(void) {
    wifi_open();
}
static void go_apps(void) {
    apps_reload();
    screen_show(SCR_APPS);
}
static void go_settings(void) {
    screen_show(SCR_SETTINGS);
}
static void go_ma(void) {
    screen_show(SCR_MA);
}
static void go_weather(void) {
    weather_app_open();
}
/* The main menu's entries, names and order are the same in every theme (docs/SETTINGS_TEMPLATE.md). */
static const citem_t ITEMS[] = {
    { "Now Playing",   "home.graphite.nowplaying", go_np,       1 },
    { "Queue",         "home.graphite.queue",      go_queue,    1 },
    { "Library",       "home.graphite.music",      go_music,    1 },
    { "Search",        "home.graphite.search",     go_search,   1 },
    { "Shuffle Songs", "home.graphite.shuffle",    go_shuffle,  0 },
    { "Equalizer",     "home.graphite.eq",         go_eq,       1 },
    { "Modes",         "home.graphite.modes",      go_modes,    1 },
    { "Sendspin",      "home.graphite.sendspin",   go_ma,       1 },
    { "Bluetooth",     "home.graphite.bt",         go_bt,       1 },
    { "Wi-Fi",         "home.graphite.wifi",       go_wifi,     1 },
    { "Weather",       "home.graphite.weather",    go_weather,  1 },
    { "Shortcuts",     "home.graphite.apps",       go_apps,     1 },
    { "Apps",          "home.graphite.appshelf",   appshelf_open, 1 },
    { "Settings",      "home.graphite.settings",   go_settings, 1 },
};
#define CN ((int)(sizeof ITEMS / sizeof ITEMS[0]))

static void item_cb(lv_event_t *e) {
    if (screen_press_was_long()) return;
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i >= 0 && i < CN) ITEMS[i].open();
}
static lv_obj_t *row(lv_obj_t *list, const char *label, int arrow) {
    lv_obj_t *r = lv_obj_create(list);
    lv_obj_remove_style_all(r);
    kit_keep(r);
    lv_obj_set_size(r, CL_COL_W, CL_ROW_H);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_SCROLL_ON_FOCUS);
    lv_obj_set_style_radius(r, 4, 0);
    invert_on_press(r);
    lv_obj_t *l = lv_label_create(r);
    lv_label_set_text(l, label);
    lv_obj_set_style_text_font(l, TF(UI_20), 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_set_size(l, CL_COL_W - 44, lv_font_get_line_height(TF(UI_20)));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);   /* one line */
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
    if (arrow) {
        lv_obj_t *c = lv_label_create(r);
        lv_label_set_text(c, LV_SYMBOL_RIGHT);
        lv_obj_set_style_text_font(c, TF(UI_14), 0);
        lv_obj_set_style_text_color(c, TC(TEXT_PRIMARY), 0);
        lv_obj_align(c, LV_ALIGN_RIGHT_MID, -10, 0);
    }
    return r;
}
static lv_obj_t *list_new(lv_obj_t *root, int y, int h) {
    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    kit_keep(list);
    lv_obj_set_pos(list, CL_COL_X, y);
    lv_obj_set_size(list, CL_COL_W, h);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_bottom(list, CL_ROW_H, 0);
    return list;
}
static void play_show(lv_obj_t *l) {
    lv_label_set_text(l, state_play()->icon ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
}
static void home_build(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_t *l = lv_label_create(root);
    kit_keep(l);
    lv_obj_set_style_text_font(l, TF(UI_14), 0);
    lv_obj_set_style_text_color(l, TC(TEXT_PRIMARY), 0);
    lv_obj_set_pos(l, 72, CL_TITLE_Y - 8);
    state_watch_play(l, play_show);
    ot_watch_time(title_label(root, "Graphite"));            /* Home's title: the time */
    battery(root, 258, CL_TITLE_Y - 7);
    rule(root, CL_RULE_Y);
    lv_obj_t *list = list_new(root, CL_LIST_Y, CL_LIST_END - CL_LIST_Y);   /* whole rows only */
    for (int i = 0; i < CN; i++) {
        lv_obj_t *r = row(list, ITEMS[i].label, ITEMS[i].arrow);
        ui_on(r, item_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i, ITEMS[i].action, UI_CORE);
    }
}


/* ---- Now Playing chrome: title bar, "n of N", lyrics, decorative bars ---- */
#define CL_BARS 16
#define CL_FMT_W 260           /* the format line in place of the bars */
static lv_obj_t *g_np_state, *g_np_num, *g_np_fmt, *g_bar[CL_BARS];
static int bars_on(void) {
    return cfg_get_int("classic_bars", 1) != 0;
}
static lv_timer_t *g_bars_t;
static uint32_t g_seed = 0x2545F491u;
static int g_level[CL_BARS];
static uint32_t rnd(void) {
    g_seed ^= g_seed << 13;
    g_seed ^= g_seed >> 17;
    g_seed ^= g_seed << 5;
    return g_seed;
}
static void bars_step(void) {
    for (int i = 0; i < CL_BARS; i++) {
        int peak = 38 - i * 26 / CL_BARS;                    /* low bands run taller, as on a real analyser */
        int target = 4 + (int)(rnd() % (unsigned)peak);
        g_level[i] = (g_level[i] * 2 + target) / 3;
        lv_obj_set_height(g_bar[i], g_level[i]);
        lv_obj_set_y(g_bar[i], 222 - g_level[i]);
    }
}
/* ~8 fps while Now Playing is in front and playing; frozen otherwise (decoration: the player's audio is not tapped) */
static void bars_tick(lv_timer_t *t) {
    (void)t;
    if (screen_current() != SCR_NOWPLAYING) return;
    int playing = ui_is_playing();
    if (g_np_state) lv_label_set_text(g_np_state, playing ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    if (!playing || !bars_on()) return;
    bars_step();
}
static void lyrics_cb(lv_event_t *e) {
    (void)e;
    lyrics_open();
}
static void np_chrome(lv_obj_t *scr) {
    if (g_np_num) return;
    g_np_state = lv_label_create(scr);
    kit_keep(g_np_state);
    lv_obj_set_style_text_font(g_np_state, TF(UI_14), 0);
    lv_obj_set_style_text_color(g_np_state, TC(TEXT_PRIMARY), 0);
    lv_obj_set_pos(g_np_state, 72, CL_TITLE_Y - 8);
    lv_label_set_text(g_np_state, ui_is_playing() ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE);
    title_label(scr, "Now Playing");
    battery(scr, 258, CL_TITLE_Y - 7);
    rule(scr, CL_RULE_Y);
    g_np_num = lv_label_create(scr);
    kit_keep(g_np_num);
    lv_label_set_text(g_np_num, "");
    lv_obj_set_style_text_font(g_np_num, TF(UI_14), 0);
    lv_obj_set_style_text_color(g_np_num, TC(TEXT_PRIMARY), 0);
    lv_obj_set_pos(g_np_num, 62, 80);
    lv_obj_t *ly = lv_button_create(scr);
    lv_obj_remove_style_all(ly);
    kit_keep(ly);
    lv_obj_set_pos(ly, 230, 74);
    lv_obj_set_size(ly, 74, 26);
    lv_obj_set_ext_click_area(ly, 8);
    lv_obj_set_style_radius(ly, 13, 0);
    lv_obj_set_style_bg_color(ly, TC(TEXT_PRIMARY), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(ly, LV_OPA_COVER, LV_STATE_PRESSED);
    ui_on(ly, lyrics_cb, LV_EVENT_CLICKED, NULL, "np.graphite.lyrics", UI_REACHABLE);
    lv_obj_t *lt = lv_label_create(ly);
    lv_label_set_text(lt, "Lyrics");
    lv_obj_set_style_text_font(lt, TF(UI_16), 0);
    lv_obj_set_style_text_color(lt, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_text_color(lt, TC(CANVAS), LV_STATE_PRESSED);
    lv_obj_add_flag(lt, LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_obj_center(lt);
    int x0 = 66, w = (294 - x0) / CL_BARS;
    for (int i = 0; i < CL_BARS; i++) {
        g_bar[i] = plain(scr);
        g_level[i] = 6 + (CL_BARS - i) * 2;
        lv_obj_set_pos(g_bar[i], x0 + i * w + 1, 222 - g_level[i]);
        lv_obj_set_size(g_bar[i], w - 3, g_level[i]);
        lv_obj_set_style_bg_opa(g_bar[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(g_bar[i], TC(TEXT_PRIMARY), 0);
    }
    g_np_fmt = lv_label_create(scr);
    kit_keep(g_np_fmt);
    lv_label_set_text(g_np_fmt, "");
    lv_obj_set_style_text_font(g_np_fmt, TF(UI_16), 0);
    lv_obj_set_style_text_color(g_np_fmt, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_text_align(g_np_fmt, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(g_np_fmt, CL_FMT_W);
    lv_label_set_long_mode(g_np_fmt, LV_LABEL_LONG_CLIP);
    lv_obj_set_pos(g_np_fmt, 180 - CL_FMT_W / 2, 194);
    graphite_bars_changed(0);
    for (int i = 0; i < 12; i++) bars_step();               /* a song that is paused from the start shows bars too, not a ramp */
    if (!g_bars_t) g_bars_t = lv_timer_create(bars_tick, 120, NULL);
}
/* Spectrum bars toggle: the bars, or the track's format in their place */
void graphite_bars_changed(int v) {
    (void)v;
    if (!g_np_fmt) return;
    int on = bars_on();
    for (int i = 0; i < CL_BARS; i++) if (g_bar[i]) {
        if (on) lv_obj_remove_flag(g_bar[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(g_bar[i], LV_OBJ_FLAG_HIDDEN);
    }
    if (on) lv_obj_add_flag(g_np_fmt, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_remove_flag(g_np_fmt, LV_OBJ_FLAG_HIDDEN);
}
static int fmt_width(const char *t, const lv_font_t *f) {
    lv_point_t sz;
    lv_text_get_size(&sz, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return sz.x;
}
static void drop_space_before(char *b, const char *word) {   /* " kbps" -> "kbps" */
    char *q = strstr(b, word);
    if (q && q > b && q[-1] == ' ') memmove(q - 1, q, strlen(q) + 1);
}
/* the whole line, never scrolling: compact ("FLAC/1411kbps/44.1kHz") and then a size smaller until it fits */
static void np_format(const char *fmt) {
    if (!g_np_fmt || !fmt) return;
    char b[96];
    snprintf(b, sizeof b, "%s", fmt);
    const lv_font_t *f = TF(UI_16);
    if (fmt_width(b, f) > CL_FMT_W) {
        drop_space_before(b, "kbps");
        drop_space_before(b, "kHz");
        char *q;
        while ((q = strstr(b, " / "))) {
            q[0] = '/';
            memmove(q + 1, q + 3, strlen(q + 3) + 1);
        }
    }
    if (fmt_width(b, f) > CL_FMT_W) f = TF(UI_14);
    if (fmt_width(b, f) > CL_FMT_W) f = TF(UI_12);
    if (lv_obj_get_style_text_font(g_np_fmt, 0) != f) lv_obj_set_style_text_font(g_np_fmt, f, 0);
    if (strcmp(lv_label_get_text(g_np_fmt), b)) lv_label_set_text(g_np_fmt, b);
}
/* "3/19" from the player -> "3 of 19" */
static void np_num(const char *num) {
    if (!g_np_num) return;
    char b[40] = "";
    const char *sl = num ? strchr(num, '/') : NULL;
    if (sl && sl[1]) snprintf(b, sizeof b, "%.*s of %s", (int)(sl - num), num, sl + 1);
    else if (num) snprintf(b, sizeof b, "%s", num);
    if (strcmp(lv_label_get_text(g_np_num), b)) lv_label_set_text(g_np_num, b);
}

/* ---- Music: a title bar, "n of N", three centred lines, decorative bars, a pill seek bar, times, prev / play / next */
lv_obj_t *graphite_np_layout(const np_parts_t *p) {
    static lv_obj_t *seek;
    ot_show(p->dots[0], 0);
    ot_show(p->dots[1], 0);
    ot_show(p->cover, 0);
    ot_show(p->ring, 0);
    ot_show(p->sep, 0);
    ot_show(p->album, 1);
    ot_show(p->fav, 0);
    ot_show(p->queue, 0);
    ot_show(p->mode, 0);
    ot_show(p->sleep, 0);   /* in the actions menu: tap the title */
    lv_obj_t *lines[3] = { p->title, p->artist, p->album };
    const lv_font_t *fonts[3] = { TF(MUSIC_TITLE), TF(MUSIC_ARTIST), TF(MUSIC_ALBUM) };
    const int ys[3] = { 106, 136, 162 };
    for (int i = 0; i < 3; i++) if (lines[i]) {
        lv_obj_set_style_text_font(lines[i], fonts[i], 0);
        lv_obj_set_style_text_color(lines[i], i == 2 ? TC(TEXT_MUTED) : TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_text_align(lines[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_size(lines[i], 260, lv_font_get_line_height(fonts[i]));
        lv_label_set_long_mode(lines[i], LV_LABEL_LONG_DOT);
        lv_obj_align(lines[i], LV_ALIGN_TOP_MID, 0, ys[i]);
    }
    ot_show(p->middle, 1);
    if (p->middle) {
        lv_obj_set_size(p->middle, 260, 80);
        lv_obj_align(p->middle, LV_ALIGN_TOP_MID, 0, 104);
    }
    if (!seek) {
        seek = lv_slider_create(p->root);
        lv_obj_remove_style_all(seek);
        kit_keep(seek);
        lv_obj_set_size(seek, 240, 14);
        lv_obj_set_pos(seek, 60, 230);
        lv_obj_set_style_border_width(seek, 2, LV_PART_MAIN);
        lv_obj_set_style_border_color(seek, TC(TEXT_PRIMARY), LV_PART_MAIN);
        lv_obj_set_style_radius(seek, 7, LV_PART_MAIN);
        lv_obj_set_style_pad_all(seek, 3, LV_PART_MAIN);
        lv_obj_set_style_bg_opa(seek, LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_bg_color(seek, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
        lv_obj_set_style_radius(seek, 4, LV_PART_INDICATOR);
        lv_obj_set_style_bg_opa(seek, LV_OPA_TRANSP, LV_PART_KNOB);
        lv_obj_set_ext_click_area(seek, 18);
        lv_obj_remove_flag(seek, LV_OBJ_FLAG_CLICKABLE);   /* the shared recognizer seeks; the bar only shows */
    }
    lv_obj_t *tm[2] = { p->elapsed, p->remain };
    for (int i = 0; i < 2; i++) if (tm[i]) {
        lv_obj_set_style_text_font(tm[i], TF(UI_18), 0);
        lv_obj_set_style_text_color(tm[i], TC(TEXT_PRIMARY), 0);
        lv_obj_set_width(tm[i], LV_SIZE_CONTENT);
    }
    if (p->elapsed) lv_obj_align(p->elapsed, LV_ALIGN_TOP_LEFT, 62, 252);
    if (p->remain) lv_obj_align(p->remain, LV_ALIGN_TOP_RIGHT, -62, 252);
    lv_obj_t *side[2] = { p->prev, p->next };
    for (int i = 0; i < 2; i++) if (side[i]) {
        lv_obj_set_style_bg_opa(side[i], LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(side[i], 0, 0);
        lv_obj_set_style_shadow_width(side[i], 0, 0);
        lv_obj_set_style_text_font(side[i], TF(UI_20), 0);
        lv_obj_set_style_text_color(side[i], TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_bg_color(side[i], TC(TEXT_PRIMARY), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(side[i], LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_text_color(side[i], TC(CANVAS), LV_STATE_PRESSED);
        lv_obj_set_style_radius(side[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_size(side[i], 48, 48);
        lv_obj_set_style_pad_all(side[i], 0, 0);
        lv_obj_set_style_text_align(side[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(side[i], (48 - lv_font_get_line_height(TF(UI_20))) / 2, 0);
        lv_obj_align(side[i], LV_ALIGN_CENTER, i ? 76 : -76, 300 - 180);
    }
    if (p->pp) {
        lv_obj_set_style_text_font(p->pp, TF(UI_20), 0);
        lv_obj_set_style_text_color(p->pp, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(p->pp, LV_OPA_TRANSP, 0);
        lv_obj_set_style_shadow_width(p->pp, 0, 0);
        lv_obj_set_style_border_color(p->pp, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_border_width(p->pp, 2, 0);
        lv_obj_set_style_border_opa(p->pp, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(p->pp, TC(TEXT_PRIMARY), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(p->pp, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_text_color(p->pp, TC(CANVAS), LV_STATE_PRESSED);
        lv_obj_set_style_radius(p->pp, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_all(p->pp, 0, 0);
        lv_obj_set_size(p->pp, 50, 50);
        lv_obj_set_style_text_align(p->pp, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_pad_top(p->pp, (50 - lv_font_get_line_height(TF(UI_20))) / 2 - 1, 0);
        lv_obj_set_style_pad_left(p->pp, 2, 0);
        lv_obj_align(p->pp, LV_ALIGN_CENTER, 0, 300 - 180);
    }
    np_chrome(p->root);
    return seek;
}
void graphite_np_track(const track_state_t *st, const char *format) {
    np_num(st->playing_num);
    np_format(format);
}

/* ---- volume: a framed box - "Volume", a small and a loud speaker, the theme's pill bar ---- */
lv_obj_t *graphite_volume_bar(lv_obj_t *panel) {
    lv_obj_set_style_bg_color(panel, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(panel, 140, 0);
    lv_obj_t *box = lv_obj_create(panel);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, 280, 68);
    lv_obj_align(box, LV_ALIGN_CENTER, 0, 20);
    lv_obj_set_style_bg_color(box, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(box, 2, 0);
    lv_obj_set_style_border_color(box, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_radius(box, 6, 0);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *cap = lv_label_create(box);
    lv_label_set_text(cap, "Volume");
    lv_obj_set_style_text_font(cap, TF(UI_14), 0);
    lv_obj_set_style_text_color(cap, TC(TEXT_PRIMARY), 0);
    lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 6);
    lv_obj_t *lo = lv_label_create(box);
    lv_label_set_text(lo, LV_SYMBOL_VOLUME_MID);
    lv_obj_set_style_text_font(lo, TF(UI_14), 0);
    lv_obj_set_style_text_color(lo, TC(TEXT_PRIMARY), 0);
    lv_obj_align(lo, LV_ALIGN_BOTTOM_LEFT, 10, -10);
    lv_obj_t *hi = lv_label_create(box);
    lv_label_set_text(hi, LV_SYMBOL_VOLUME_MAX);
    lv_obj_set_style_text_font(hi, TF(UI_20), 0);
    lv_obj_set_style_text_color(hi, TC(TEXT_PRIMARY), 0);
    lv_obj_align(hi, LV_ALIGN_BOTTOM_RIGHT, -8, -8);
    lv_obj_t *bar = lv_slider_create(box);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, 192, 14);
    lv_obj_align(bar, LV_ALIGN_BOTTOM_MID, -2, -12);
    lv_obj_set_style_border_width(bar, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(bar, TC(TEXT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(bar, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_TRANSP, LV_PART_KNOB);
    lv_obj_set_ext_click_area(bar, 16);
    kit_keep(box);
    kit_keep(bar);
    return bar;
}

/* ---- lock screen: battery, big clock, date, a rule, the track and its progress, "tap to wake" ---- */
static lv_obj_t *g_sv_title, *g_sv_artist, *g_sv_state, *g_sv_bar;
static lv_obj_t *sv_label(lv_obj_t *root, const lv_font_t *f, lv_color_t c, int y, int w) {
    lv_obj_t *l = lv_label_create(root);
    kit_keep(l);
    lv_label_set_text(l, "");
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
static void sv_deleted(lv_event_t *e) {
    (void)e;
    g_sv_title = g_sv_artist = g_sv_state = g_sv_bar = NULL;
}
void graphite_saver_create(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(root, sv_deleted, LV_EVENT_DELETE, NULL);
    battery(root, 165, 44);
    ot_watch_time(sv_label(root, TF(SAVER_CLOCK), TC(TEXT_PRIMARY), 98, 300));
    ot_watch_date(sv_label(root, TF(DATE), TC(TEXT_MUTED), 178, 260));
    lv_obj_t *r = plain(root);
    lv_obj_set_pos(r, 70, 204);
    lv_obj_set_size(r, 220, 1);
    lv_obj_set_style_bg_opa(r, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(r, TC(TEXT_MUTED), 0);
    g_sv_title = sv_label(root, TF(UI_16), TC(TEXT_PRIMARY), 216, 200);
    lv_label_set_long_mode(g_sv_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    g_sv_state = lv_label_create(root);
    kit_keep(g_sv_state);
    lv_label_set_text(g_sv_state, "");
    lv_obj_set_style_text_font(g_sv_state, TF(UI_12), 0);
    lv_obj_set_style_text_color(g_sv_state, TC(TEXT_PRIMARY), 0);
    lv_obj_set_pos(g_sv_state, 66, 219);
    g_sv_artist = sv_label(root, TF(UI_14), TC(TEXT_MUTED), 240, 220);
    lv_label_set_long_mode(g_sv_artist, LV_LABEL_LONG_SCROLL_CIRCULAR);
    g_sv_bar = lv_bar_create(root);
    lv_obj_remove_style_all(g_sv_bar);
    kit_keep(g_sv_bar);
    lv_obj_set_pos(g_sv_bar, 96, 266);
    lv_obj_set_size(g_sv_bar, 168, 12);
    lv_bar_set_range(g_sv_bar, 0, 1000);
    lv_obj_set_style_border_width(g_sv_bar, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(g_sv_bar, TC(TEXT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_radius(g_sv_bar, 6, LV_PART_MAIN);
    lv_obj_set_style_pad_all(g_sv_bar, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_sv_bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_sv_bar, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_sv_bar, 3, LV_PART_INDICATOR);
    sv_label(root, TF(UI_14), TC(TEXT_MUTED), 300, 200);
    lv_label_set_text(lv_obj_get_child(root, -1), "tap to wake");
    graphite_saver_track(NULL, NULL);
}
static void sv_progress(void) {
    if (!g_sv_bar) return;
    long pos, dur;
    int playing, on = saver_song(&pos, &dur, &playing);   /* the song's progress */
    int v = on && dur > 0 ? (int)(pos * 1000 / dur) : 0;
    lv_bar_set_value(g_sv_bar, v < 0 ? 0 : v > 1000 ? 1000 : v, LV_ANIM_OFF);
    if (on) lv_obj_remove_flag(g_sv_bar, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(g_sv_bar, LV_OBJ_FLAG_HIDDEN);
    if (g_sv_state) lv_label_set_text(g_sv_state, on ? (playing ? LV_SYMBOL_PLAY : LV_SYMBOL_PAUSE) : "");
}
void graphite_saver_tick(void) {
    sv_progress();
}
void graphite_saver_track(const char *title, const char *artist) {
    if (!g_sv_title) return;
    int have = title != NULL;
    lv_label_set_text(g_sv_title, have ? (title[0] ? title : "Untitled") : "");
    lv_label_set_text(g_sv_artist, have && artist ? artist : "");
    sv_progress();
}

/* ---- the start: a seal - its ring drawing itself round the screen edge, the GR mark and the wordmark coming up,
 * a pill bar between two dots filling; then Home ---- */
LV_IMAGE_DECLARE(img_graphite_mark);
LV_IMAGE_DECLARE(img_graphite_word);
static lv_obj_t *g_cring, *g_cmark, *g_cword, *g_cbar, *g_cdot[2];
static lv_obj_t *seal_image(lv_obj_t *root, const lv_image_dsc_t *src, int y) {
    lv_obj_t *o = lv_image_create(root);
    kit_keep(o);
    lv_image_set_src(o, src);                                      /* A8 coverage: drawn in the recolour (ink) */
    lv_obj_set_style_image_recolor(o, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_image_recolor_opa(o, LV_OPA_COVER, 0);
    lv_obj_align(o, LV_ALIGN_TOP_MID, 0, y);
    return o;
}
void graphite_splash_build(lv_obj_t *root) {
    g_cring = lv_arc_create(root);
    kit_keep(g_cring);
    lv_obj_remove_style(g_cring, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(g_cring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_cring, 336, 336);
    lv_obj_center(g_cring);
    lv_arc_set_rotation(g_cring, 270);
    lv_arc_set_bg_angles(g_cring, 0, 360);
    lv_arc_set_angles(g_cring, 0, 0);
    lv_obj_set_style_arc_opa(g_cring, LV_OPA_TRANSP, LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_cring, 7, LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g_cring, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_cring, false, LV_PART_INDICATOR);
    g_cmark = seal_image(root, &img_graphite_mark, 74);
    g_cword = seal_image(root, &img_graphite_word, 208);
    g_cbar = lv_bar_create(root);
    lv_obj_remove_style_all(g_cbar);
    kit_keep(g_cbar);
    lv_obj_set_size(g_cbar, 110, 14);
    lv_obj_align(g_cbar, LV_ALIGN_TOP_MID, 0, 270);
    lv_bar_set_range(g_cbar, 0, 1000);
    lv_obj_set_style_border_width(g_cbar, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(g_cbar, TC(TEXT_PRIMARY), LV_PART_MAIN);
    lv_obj_set_style_radius(g_cbar, 7, LV_PART_MAIN);
    lv_obj_set_style_pad_all(g_cbar, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(g_cbar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_cbar, TC(TEXT_PRIMARY), LV_PART_INDICATOR);
    lv_obj_set_style_radius(g_cbar, 4, LV_PART_INDICATOR);
    for (int i = 0; i < 2; i++) {                                    /* the dots either side of the bar */
        g_cdot[i] = plain(root);
        kit_keep(g_cdot[i]);
        lv_obj_set_size(g_cdot[i], 8, 8);
        lv_obj_set_style_radius(g_cdot[i], LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(g_cdot[i], TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(g_cdot[i], LV_OPA_COVER, 0);
        lv_obj_align(g_cdot[i], LV_ALIGN_TOP_MID, i ? 71 : -71, 273);
    }
}
void graphite_splash_frame(float t) {
    lv_arc_set_angles(g_cring, 0, (int)(360 * splash_ease(splash_seg(t, 0, 0.36f))));   /* the ring draws itself clockwise */
    lv_obj_set_style_image_opa(g_cmark, (lv_opa_t)(255 * splash_smooth(splash_seg(t, 0.15f, 0.42f))), 0);
    lv_obj_set_style_image_opa(g_cword, (lv_opa_t)(255 * splash_smooth(splash_seg(t, 0.3f, 0.5f))), 0);
    lv_opa_t b = (lv_opa_t)(255 * splash_smooth(splash_seg(t, 0.28f, 0.38f)));
    lv_obj_set_style_opa(g_cbar, b, 0);
    lv_obj_set_style_bg_opa(g_cdot[0], b, 0);
    lv_obj_set_style_bg_opa(g_cdot[1], b, 0);
    lv_bar_set_value(g_cbar, (int32_t)(1000 * splash_ease(splash_seg(t, 0.3f, 0.88f))), LV_ANIM_OFF);
}

/* ---- what the rest of Disco gets ---- */
const theme_kit_t graphite_kit = { .id = "graphite", .header = header, .style = style, .home_build = home_build };
const theme_column_t graphite_column = { .y = CL_LIST_Y, .end = CL_LIST_END, .w = CL_COL_W, .row_h = CL_ROW_H, .list = list_new, .row = row, .row_style = row_style };
