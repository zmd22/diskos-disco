/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DISKOS_NULL_THEME_H
#define DISKOS_NULL_THEME_H
#include "lvgl/lvgl.h"
#include "theme_kit.h"
void null_init(lv_obj_t *parent);
void null_home_create(lv_obj_t *root);
void null_saver_create(lv_obj_t *root);
void null_saver_track(const char *title, const char *artist);
void null_art_changed(void);
void null_options_changed(void);
lv_obj_t *null_header(lv_obj_t *root, const char *title, lv_event_cb_t back);
void null_style(lv_obj_t *o, kit_role_t role);
void null_clockinfo_apply(void);            /* Clock and info changed */
void null_menu_refresh(void);
void null_nav_set_open(int open);
void null_nav_refresh(void);              /* Search went to or left its keyboard, where the handle would cover a key */
void null_screen_entered(int which);
void null_screen_leaving(void);
int null_owns_point(int x, int y);
int null_volume_visible(void);
void null_volume_show(int value);
void null_qs_create(lv_obj_t *root);
void null_qs_build(void);
void null_qs_refresh(void);
void null_qs_slide(int open);
lv_obj_t *null_volume_root(void);
lv_obj_t *null_test_qs_field(int);

#endif
