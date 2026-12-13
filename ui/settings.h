/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* settings.c: functions used by other modules. */
#ifndef SETTINGS_H
#define SETTINGS_H

void settings_diskos_id(char *buf, int n);
void settings_restart_prompt(const char *note);

#endif
