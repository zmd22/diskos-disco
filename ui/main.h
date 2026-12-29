/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* main.c: functions used by other modules. */
#ifndef MAIN_H
#define MAIN_H

void ui_route_forget(const char *why);
void ui_sd_quiesce_begin(void);
int ui_sd_quiesce_drained(void);
void ui_sd_quiesce_end(void);
uint32_t ui_position_still_ms(void);   /* how long the song position has not moved */
void crash_crumb(int screen);
int  ui_set_artist_class(int album_artist);   /* 0 = done, -1 = not stored (main.c) */

#endif
