/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef UI_H
#define UI_H
#include "lvgl/lvgl.h"
#include "ipc.h"
void ui_create(lv_obj_t *root);
void ui_update(const track_state_t *st);
const char *ui_current_cover_src(void);
void ui_set_np_style(int vinyl);
void ui_vinyl_spin(int want);

/* Now Playing seek recognizer - fed raw touch from main.c (ring is display-only).
 * press/move arm/own the gesture; release returns 1 if it committed a seek
 * (so the caller skips its own nav-swipe handling). */
int  ui_np_seek_press(int x, int y);
int  ui_np_seek_move(int x, int y);
int  ui_np_seek_release(int x, int y);
/* Modal volume sheet visibility, including theme-specific sheets. */
int ui_volume_overlay_visible(void);
int ui_art_foreground_busy(void);
void ui_zune_art_sync(void);
unsigned ui_art_revision(void);
void ui_shufhist_tick(const track_state_t *);
int ui_np_gz_owns(int x, int y);   /* Braun 2.0's gesture zone: its swipes skip tracks */
void ui_braun2_np_apply(void);
void ui_imm_style_apply(void);
void kit_fork_np_braun(void);
void kit_fork_np_zune(void);
void ui_np_status_changed(void);   /* Now Playing repeats this status line */

#endif
