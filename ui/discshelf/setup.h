/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
void ds_setup_open(void (*saved)(void));
int ds_setup_close(void);
void ds_setup_preview_source(int);
