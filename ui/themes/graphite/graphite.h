/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What graphite.c gives to theme.c, which fills in the table the rest of Disco asks (theme_module.h) */
#ifndef GRAPHITE_H
#define GRAPHITE_H
#include "theme_module.h"
extern const theme_kit_t graphite_kit;
extern const theme_column_t graphite_column;
lv_obj_t *graphite_np_layout(const np_parts_t *p);
void graphite_np_track(const track_state_t *st, const char *format);
lv_obj_t *graphite_volume_bar(lv_obj_t *panel);
void graphite_saver_create(lv_obj_t *root);
void graphite_saver_tick(void);
void graphite_saver_track(const char *title, const char *artist);
void graphite_splash_build(lv_obj_t *root);
void graphite_splash_frame(float t);
void graphite_bars_changed(int v);              /* Spectrum bars switched on or off */
#endif
