/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The landing screen every app opens with: its icon in a tile, name, tagline, one or two lines about it, one button.
 * Nothing runs until the button is pressed. Texts come from applist.c (built-in apps) or app.conf (installed ones).
 * Colours and fonts are theme roles; the tile and the button take the theme's own shape from its kit. */
#include "screenmgr.h"
#include "screens.h"
#include "applist.h"
#include "discshelf/stage.h"
#include "disco.h"
#include "theme.h"
#include "theme_kit.h"
#include "theme_module.h"
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#define TILE 128
#define ICON 72
#define BUTTON_W 174
typedef struct {
    lv_obj_t *tile, *title, *tag, *about, *button, *button_l;
    shelf_art_t shelf;                 /* Disc Shelf shows its own picture instead of the tile */
    char exec[256];
} landing_t;
static landing_t g_app, g_roulette;   /* SCR_APPLAND, and Album Roulette's own (SCR_ROULETTE, a menu section) */

static void null_landing_button(lv_obj_t *button, lv_obj_t *label) {
    if (!th_null()) return;
    lv_obj_set_size(button, 190, 48);
    lv_obj_align(button, LV_ALIGN_TOP_MID, 0, 284);
    lv_obj_set_style_radius(button, 0, 0);
    lv_obj_set_style_bg_opa(button, 0, 0);
    lv_obj_set_style_bg_color(button, TC(TEXT_SECONDARY), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, 70, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 1, 0);
    lv_obj_set_style_border_color(button, TC(TEXT_SECONDARY), 0);
    lv_obj_set_style_text_color(label, TC(TEXT_PRIMARY), 0);
    lv_obj_set_style_text_font(label, TF(HEADER_SM), 0);
    kit_keep(button);
    kit_keep(label);
}
static void button_cb(lv_event_t *e) {
    const char *exec = ((landing_t *)lv_event_get_user_data(e))->exec;
    const app_def_t *a = app_builtin_find(exec);
    if (a && a->open) {
        a->open();
        return;
    }
    if (!a && access(exec, X_OK)) {
        ui_toast("That app is not installed");
        return;
    }
    app_launch_direct(exec);
}
/* a line's text in the largest of the theme's faces that fits `w`; longer still: `mode` */
static void fit(lv_obj_t *l, const char *s, const lv_font_t *f, int w, int lines, lv_label_long_mode_t mode) {
    lv_label_set_text(l, s);
    for (int k = 0;; k++) {
        lv_point_t sz;
        lv_obj_set_style_text_font(l, f, 0);
        if (pivot()) pivot()->retype(l);                            /* Zune swaps in its own face on entry: measure that one */
        const lv_font_t *own = lv_obj_get_style_text_font(l, 0), *next = theme_font_smaller(f);
        int h = lines * lv_font_get_line_height(own);
        lv_text_get_size(&sz, s, own, 0, 0, lines > 1 ? w : LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_set_size(l, w, h);
        if ((sz.x <= w && sz.y <= h) || !next || next == f || k == 3) break;
        f = next;
    }
    lv_label_set_long_mode(l, mode);
}
static lv_obj_t *line(lv_obj_t *root, int y, lv_color_t color) {
    lv_obj_t *l = lv_label_create(root);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(l, 0, 0);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    kit_keep(l);                                                  /* the fitted face stays */
    return l;
}
static void build(lv_obj_t *root, landing_t *p) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    p->tile = lv_obj_create(root);
    lv_obj_remove_style_all(p->tile);
    lv_obj_set_size(p->tile, TILE, TILE);
    lv_obj_align(p->tile, LV_ALIGN_TOP_MID, 0, 38);
    lv_obj_set_style_radius(p->tile, th_null() ? 0 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(p->tile, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(p->tile, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(p->tile, 2, 0);
    lv_obj_set_style_border_color(p->tile, TC(TEXT_SECONDARY), 0);
    lv_obj_remove_flag(p->tile, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    p->title = line(root, 178, TC(TEXT_PRIMARY));
    p->tag = line(root, 213, TC(ACCENT_PRIMARY));
    p->about = line(root, 241, TC(TEXT_SECONDARY));
    p->button = lv_button_create(root);
    lv_obj_remove_style_all(p->button);
    lv_obj_set_size(p->button, BUTTON_W, 42);
    lv_obj_align(p->button, LV_ALIGN_TOP_MID, 0, 296);
    lv_obj_set_style_radius(p->button, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(p->button, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_bg_opa(p->button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(p->button, TC(PRIMARY_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_event_cb(p->button, button_cb, LV_EVENT_CLICKED, p);
    p->button_l = lv_label_create(p->button);
    lv_obj_set_style_text_color(p->button_l, TC(ON_ACCENT), 0);
    lv_obj_set_style_text_align(p->button_l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(p->button_l);
    null_landing_button(p->button, p->button_l);
}
static void fill(landing_t *p, const char *name, const char *tagline, const char *about, const char *button, const char *exec, const char *icon) {
    snprintf(p->exec, sizeof p->exec, "%s", exec ? exec : "");
    lv_obj_clean(p->tile);
    int shelf = !strcmp(p->exec, APP_BUILTIN_SHELF);
    if (shelf && !p->shelf.group) {
        shelf_art_create(&p->shelf, lv_obj_get_parent(p->tile), 180, 166);
        lv_obj_move_to_index(p->shelf.group, 0);
        kit_bare(p->shelf.group);
    }
    if (p->shelf.group) (shelf ? lv_obj_remove_flag : lv_obj_add_flag)(p->shelf.group, LV_OBJ_FLAG_HIDDEN);
    (shelf ? lv_obj_add_flag : lv_obj_remove_flag)(p->tile, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *l = lv_label_create(p->tile);
    lv_obj_set_style_text_color(l, TC(ACCENT_PRIMARY), 0);
    disco_vec_icon(l, icon && icon[0] ? icon : "@letter:?", ICON);
    lv_obj_center(l);
    char title[96];
    if (th_null()) name = theme_upper(title, sizeof title, name);
    fit(p->title, name, th_null() ? TF(HEADER) : TF(UI_22), 272, 1, LV_LABEL_LONG_SCROLL_CIRCULAR);
    fit(p->tag, tagline && tagline[0] ? tagline : "Installed app", TF(UI_16), 290, 1, LV_LABEL_LONG_DOT);
    fit(p->about, about && about[0] ? about : "Opens full screen.\nYour music keeps playing.", TF(UI_16), 280, 2, LV_LABEL_LONG_DOT);
    fit(p->button_l, button && button[0] ? button : "Open", th_null() ? TF(HEADER_SM) : TF(UI_18), lv_obj_get_style_width(p->button, 0) - 20, 1, LV_LABEL_LONG_DOT);
    lv_obj_set_height(p->button_l, LV_SIZE_CONTENT);   /* the theme may give buttons a face of its own */
}
void roulette_create(lv_obj_t *root) {
    const app_def_t *a = app_builtin_find(APP_BUILTIN_ROULETTE);
    build(root, &g_roulette);
    fill(&g_roulette, a->name, a->tagline, a->about, a->button, a->exec, a->icon);
}
void applanding_create(lv_obj_t *root) {
    build(root, &g_app);
}
void applanding_show(const char *name, const char *tagline, const char *about, const char *button, const char *exec, const char *icon) {
    screen_need(SCR_APPLAND);
    if (!g_app.tile) return;
    fill(&g_app, name && name[0] ? name : "App", tagline, about, button, exec, icon);
    screen_show(SCR_APPLAND);
}
