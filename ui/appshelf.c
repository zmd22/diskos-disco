/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "screenmgr.h"
#include "simple_theme.h"
/* Apps (a Disco menu section): up to five apps you pick, each with its icon, opening its landing page.
 *
 * The list: the built-in apps (applist.c) and every installed app in /usr/data/apps (menu_apps.c), with their icons
 * (appicon.c). The five choices are kept by the app's id (its folder), as apps_p1..apps_p5; until you choose,
 * the first five apps are shown. "Choose apps" (the pill under the list) opens the picker: tap to add or remove,
 * the number says the order. */
#include "theme_module.h"
#include "screens.h"
#include "applist.h"
#include "own_theme.h"
#include "theme.h"
#include "theme_kit.h"
#include "config.h"
#include "curvelist.h"
#include "menu_apps.h"
#include "md5.h"
#include "disco.h"
#include "classic.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define NPIN 5
#define MAXA 48
#define ROW_W 304
#define ROW_H 64
#define TILE 46
typedef struct {
    char id[33], name[64], tagline[64], exec[256], icon[264];
} shelf_app_t;
static shelf_app_t g_all[MAXA];
static int g_nall, g_pin[NPIN], g_npin;
static lv_obj_t *g_shelf_root, *g_shelf_list, *g_pick_root, *g_pick_list, *g_pick_sub;
static curvelist_t g_scl, g_pcl;

/* ---- the apps ---- */
static void add_app(const char *id, const char *name, const char *tagline, const char *exec, const char *icon) {
    if (g_nall >= MAXA) return;
    shelf_app_t *a = &g_all[g_nall++];
    snprintf(a->id, sizeof a->id, "%s", id);
    snprintf(a->name, sizeof a->name, "%s", name);
    snprintf(a->tagline, sizeof a->tagline, "%s", tagline);
    snprintf(a->exec, sizeof a->exec, "%s", exec);
    snprintf(a->icon, sizeof a->icon, "%s", icon);
}
static void add_builtin(const char *exec) {
    const app_def_t *b = app_builtin_find(exec);
    char id[33];
    if (!b || (b->enabled && !b->enabled())) return;
    md5_hex(b->key, strlen(b->key), id);
    add_app(id, b->name, b->tagline, b->exec, b->icon);
}
static void scan(void) {   /* this order decides the first five, shown until you choose: keep it */
    g_nall = 0;
    add_builtin(APP_BUILTIN_BOOMSHINE);
    add_builtin(APP_BUILTIN_STATS);
    add_builtin(APP_BUILTIN_ROULETTE);
    add_builtin(APP_BUILTIN_SPHERE);
    menu_apps_scan();
    for (int i = 0; i < menu_apps_count(); i++) {
        const menu_app_t *m = menu_apps_get(i);
        if (!strcmp(m->exec, APP_BUILTIN_SHELF)) add_builtin(m->exec);
        else add_app(m->id, m->name, m->tagline, m->exec, m->glyph);
    }
    add_builtin(APP_BUILTIN_RUNNER);
}
static int find_id(const char *id) {
    for (int i = 0; i < g_nall; i++) if (id[0] && !strcmp(g_all[i].id, id)) return i;
    return -1;
}
static void pins_load(void) {
    g_npin = 0;
    if (!simple_cfg_get_str("apps_p1", NULL)) {                                            /* never chosen: the first five */
        for (int i = 0; i < g_nall && g_npin < NPIN; i++) g_pin[g_npin++] = i;
        return;
    }
    for (int s = 0; s < NPIN; s++) {
        char k[12];
        snprintf(k, sizeof k, "apps_p%d", s + 1);
        int i = find_id(simple_cfg_get_str(k, ""));                                      /* an app since removed: skipped */
        if (i >= 0) g_pin[g_npin++] = i;
    }
}
static int pins_save(void) {
    cfg_begin();
    for (int s = 0; s < NPIN; s++) {
        char k[12];
        snprintf(k, sizeof k, "apps_p%d", s + 1);
        simple_cfg_set_str_deferred(k, s < g_npin ? g_all[g_pin[s]].id : "");
    }
    return cfg_commit();
}

/* ---- the pieces ---- */
static lv_obj_t *label(lv_obj_t *p, const char *s, int x, int y, int w, const lv_font_t *f, lv_color_t c, lv_text_align_t al) {
    lv_obj_t *l = lv_label_create(p);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, al, 0);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_height(l, lv_font_get_line_height(f));
    lv_obj_set_pos(l, x, y);
    lv_obj_remove_flag(l, LV_OBJ_FLAG_CLICKABLE);
    return l;
}
/* the app's icon in a rounded tile; its own picture fills it */
static lv_obj_t *tile(lv_obj_t *p, int x, int y, int size, const shelf_app_t *a) {
    lv_obj_t *t = lv_obj_create(p);
    int pic = !strncmp(a->icon, "@file:", 6);
    lv_obj_remove_style_all(t);
    lv_obj_set_pos(t, x, y);
    lv_obj_set_size(t, size, size);
    lv_obj_set_style_radius(t, size * 3 / 10, 0);
    lv_obj_set_style_bg_color(t, TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(t, pic ? 0 : 1, 0);
    lv_obj_set_style_border_color(t, TC(BORDER), 0);
    lv_obj_remove_flag(t, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *l = lv_label_create(t);
    lv_obj_set_style_text_color(l, ui_current_accent(), 0);
    disco_vec_icon(l, a->icon, pic ? size : size * 56 / 100);
    lv_obj_center(l);
    return t;
}
static lv_obj_t *row(lv_obj_t *list, const shelf_app_t *a, lv_event_cb_t cb, intptr_t ud) {
    lv_obj_t *r = lv_obj_create(list);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, ROW_W, ROW_H);
    lv_obj_add_flag(r, LV_OBJ_FLAG_USER_1);                                       /* curves like a Library row */
    lv_obj_set_style_radius(r, 16, 0);
    lv_obj_set_style_bg_color(r, TC(SURFACE), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(r, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_remove_flag(r, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(r, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r, cb, LV_EVENT_CLICKED, (void *)ud);
    tile(r, 10, (ROW_H - TILE) / 2, TILE, a);
    const lv_font_t *ft = ui_font_cjk(th_simple() ? 22 : 20), *fs = ui_font_cjk(14);
    int h1 = lv_font_get_line_height(ft), h2 = lv_font_get_line_height(fs), y = (ROW_H - h1 - h2) / 2;
    label(r, a->name, 68, y, 180, ft, TC(TEXT_PRIMARY), LV_TEXT_ALIGN_LEFT);
    label(r, a->tagline[0] ? a->tagline : "Installed app", 68, y + h1, 180, fs, TC(TEXT_SECONDARY), LV_TEXT_ALIGN_LEFT);
    return r;
}
static lv_obj_t *block(lv_obj_t *list, int h) {
    lv_obj_t *b = lv_obj_create(list);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 360, h);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return b;
}
static lv_obj_t *list_make(lv_obj_t *root, curvelist_t *cl, int top) {
    lv_obj_t *l = lv_obj_create(root);
    lv_obj_remove_style_all(l);
    lv_obj_set_size(l, 360, 360);
    lv_obj_set_flex_flow(l, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_top(l, top, 0);
    lv_obj_set_style_pad_bottom(l, 70, 0);
    lv_obj_set_style_pad_row(l, 4, 0);
    lv_obj_set_scroll_dir(l, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(l, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(l, LV_OBJ_FLAG_SCROLL_MOMENTUM);
    curvelist_attach(cl, l, root, ROW_W);
    return l;
}
/* a centred pill button (the Stats headings' look) */
static lv_obj_t *pill(lv_obj_t *p, int y, const char *s, const char *glyph, lv_event_cb_t cb) {
    const lv_font_t *f = TF(UI_18);
    lv_point_t sz;
    lv_text_get_size(&sz, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    int gw = glyph ? 26 : 0, w = sz.x + gw + 40;
    lv_obj_t *b = lv_obj_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, 180 - w / 2, y);
    lv_obj_set_size(b, w, 42);
    lv_obj_set_style_radius(b, 21, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_border_opa(b, LV_OPA_40, 0);
    lv_obj_remove_flag(b, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    if (glyph) label(b, glyph, 18, (42 - lv_font_get_line_height(TF(UI_16))) / 2, 22, TF(UI_16), TC(ACCENT_PRIMARY), LV_TEXT_ALIGN_LEFT);
    label(b, s, 20 + gw, (42 - lv_font_get_line_height(f)) / 2, sz.x + 2, f, TC(ACCENT_PRIMARY), LV_TEXT_ALIGN_LEFT);
    return b;
}

/* ---- the Apps screen ---- */
static void open_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= g_nall) return;
    app_launch(g_all[i].exec);   /* its landing screen */
}
static void choose_cb(lv_event_t *e) {
    (void)e;
    appshelf_pick_open();
}
static void shelf_build(void) {
    if (!g_shelf_list) return;
    lv_obj_clean(g_shelf_list);
    lv_obj_t *h = block(g_shelf_list, 56);
    label(h, "Apps", 80, th_simple() ? 12 : 18, 200, th_simple() ? TF(HEADER) : TF(UI_22), th_simple() ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY), LV_TEXT_ALIGN_CENTER);
    if (!g_npin) {
        lv_obj_t *b = block(g_shelf_list, 120);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, g_nall ? "No apps chosen yet.\nPick up to five to keep here." : "No apps installed.");
        lv_obj_set_style_text_font(l, TF(UI_16), 0);
        lv_obj_set_style_text_color(l, TC(TEXT_SECONDARY), 0);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(l, LV_ALIGN_CENTER, 0, 10);
    }
    for (int s = 0; s < g_npin; s++) row(g_shelf_list, &g_all[g_pin[s]], open_cb, g_pin[s]);
    if (g_nall) {
        lv_obj_t *b = block(g_shelf_list, 62);
        pill(b, 12, "Choose apps", LV_SYMBOL_EDIT, choose_cb);
    }
    lv_obj_update_layout(g_shelf_list);
    lv_obj_scroll_to_y(g_shelf_list, 0, LV_ANIM_OFF);
    curvelist_update(&g_scl);
}
void appshelf_reload(void) {
    screen_need(SCR_APPSHELF);
    scan();
    pins_load();
    shelf_build();
}
void appshelf_open(void) {
    screen_need(SCR_APPSHELF);
    appshelf_reload();
    screen_section(SCR_APPSHELF, +1);
}
void appshelf_create(lv_obj_t *root) {
    g_shelf_root = root;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    g_shelf_list = list_make(root, &g_scl, 6);
}
lv_obj_t *appshelf_scroller(void) {
    return screen_current() == SCR_APPPICK ? g_pick_list : g_shelf_list;
}

/* ---- Choose apps: every app; a tap adds it at the end or takes it out ---- */
static void pick_build(void);
static void pick_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e), at = -1;
    for (int s = 0; s < g_npin; s++) if (g_pin[s] == i) at = s;
    if (at >= 0) {
        memmove(g_pin + at, g_pin + at + 1, sizeof(int) * (size_t)(g_npin - at - 1));
        g_npin--;
    }
    else if (g_npin >= NPIN) {
        ui_toast("Up to five apps: take one out first");
        return;
    }
    else g_pin[g_npin++] = i;
    if (pins_save() != 0) {
        ui_toast("Couldn't save your apps");
        pins_load();
    }
    int y = (int)lv_obj_get_scroll_y(g_pick_list);
    pick_build();
    shelf_build();
    lv_obj_scroll_to_y(g_pick_list, y, LV_ANIM_OFF);
    curvelist_update(&g_pcl);
}
static void pick_back_cb(lv_event_t *e) {
    (void)e;
    screen_back();
}
static void pick_build(void) {
    if (!g_pick_list) return;
    lv_obj_clean(g_pick_list);
    char sub[48];
    snprintf(sub, sizeof sub, "%d of 5 chosen", g_npin);
    lv_label_set_text(g_pick_sub, sub);
    for (int i = 0; i < g_nall; i++) {
        lv_obj_t *r = row(g_pick_list, &g_all[i], pick_cb, i);
        int at = -1;
        for (int s = 0; s < g_npin; s++) if (g_pin[s] == i) at = s;
        lv_obj_t *m = lv_obj_create(r);
        lv_obj_remove_style_all(m);                /* the mark on the tile's corner: its place, or empty */
        lv_obj_set_size(m, 24, 24);
        lv_obj_set_pos(m, 10 + TILE - 16, (ROW_H - TILE) / 2 - 6);
        lv_obj_set_style_radius(m, LV_RADIUS_CIRCLE, 0);
        lv_obj_remove_flag(m, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        if (own_theme()) kit_bare(m);                /* a mark, not a card: it keeps its fill */
        if (at >= 0) {
            lv_obj_set_style_bg_color(m, TC(ACCENT_PRIMARY), 0);
            lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
            char n[12];
            snprintf(n, sizeof n, "%d", at + 1);
            lv_obj_set_style_border_width(m, 2, 0);
            lv_obj_set_style_border_color(m, TC(CANVAS), 0);
            label(m, n, 0, (24 - lv_font_get_line_height(TF(UI_14))) / 2, 24, TF(UI_14), TC(ON_ACCENT), LV_TEXT_ALIGN_CENTER);
        } else {
            lv_obj_set_style_bg_color(m, TC(CANVAS), 0);
            lv_obj_set_style_bg_opa(m, LV_OPA_COVER, 0);
            lv_obj_set_style_border_width(m, 2, 0);
            lv_obj_set_style_border_color(m, TC(TEXT_MUTED), 0);
            label(m, "+", 0, (24 - lv_font_get_line_height(TF(UI_14))) / 2 - 1, 24, TF(UI_14), TC(TEXT_SECONDARY), LV_TEXT_ALIGN_CENTER);
            lv_obj_set_style_opa(lv_obj_get_child(r, 0), LV_OPA_60, 0);           /* not chosen: the tile a little quieter */
        }
    }
    lv_obj_update_layout(g_pick_list);
    curvelist_update(&g_pcl);
}
void appshelf_pick_open(void) {
    screen_need(SCR_APPPICK);
    scan();
    pins_load();
    pick_build();
    shelf_build();   /* the same scan for both: Apps' indices stay right */
    lv_obj_scroll_to_y(g_pick_list, 0, LV_ANIM_OFF);
    curvelist_update(&g_pcl);
    screen_show(SCR_APPPICK);
}
void appshelf_pick_create(lv_obj_t *root) {
    g_pick_root = root;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    g_pick_list = list_make(root, &g_pcl, 84);
    lv_obj_t *hd = themed()->veil ? themed()->veil(root, 0, 84, 1) : lv_obj_create(root);
    if (!themed()->veil) {
        lv_obj_remove_style_all(hd);              /* the header sits over the list */
        lv_obj_set_size(hd, 360, 84);
        lv_obj_set_style_bg_color(hd, TC(CANVAS), 0);
        lv_obj_set_style_bg_opa(hd, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_color(hd, TC(CANVAS), 0);
        lv_obj_set_style_bg_main_opa(hd, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_grad_opa(hd, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_main_stop(hd, 170, 0);
        lv_obj_set_style_bg_grad_stop(hd, 255, 0);
        lv_obj_set_style_bg_grad_dir(hd, LV_GRAD_DIR_VER, 0);   /* fades into the list */
        lv_obj_remove_flag(hd, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_t *title = ui_header_cb(root, "Choose apps", pick_back_cb);
    lv_obj_update_layout(root);
    int y = lv_obj_get_y(title) + lv_obj_get_height(title) + 2;   /* under the title, wherever this theme's header puts it */
    if (th_classic()) y = CLASSIC_LIST_Y;                           /* ... and under Graphite's rule */
    if (y < 52) y = 52;
    g_pick_sub = label(root, "", 80, y, 200, TF(UI_14), TC(ACCENT_PRIMARY), LV_TEXT_ALIGN_CENTER);
    int top = y + lv_font_get_line_height(TF(UI_14)) + 8;
    if (top > 84) {
        lv_obj_set_height(hd, top);
        lv_obj_set_style_pad_top(g_pick_list, top, 0);
    }
}
