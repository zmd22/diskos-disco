/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* main.c: functions used by other modules. */
#ifndef MAIN_H
#define MAIN_H

int ui_codec_switch_gate(const char *mac);   /* 1 = switch now (nothing playing, or held), 0 = wait */
void ui_route_hold_cancel(void);
void ui_resume_guard_arm(int reason, const char *mac);
void ui_route_forget(const char *why);
int  ui_set_folder_jump(int on);   /* 0687; 0 = sent */
void ui_sd_quiesce_begin(void);
int ui_sd_quiesce_drained(void);
void ui_sd_quiesce_end(void);
uint32_t ui_position_still_ms(void);   /* how long the song position has not moved */
void crash_crumb(int screen);
int  ui_set_artist_class(int album_artist);   /* 0648; 0 sent, -1 not (main.c) */
void ui_set_track_display(int on);   /* 064d where the player has it (main.c) */
void ui_resume_guard_cancel(void);
void ui_route_hold_follow(void);
int ui_play_defer_transport(int is_toggle);

#endif
