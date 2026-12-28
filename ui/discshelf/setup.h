/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "connection.h"
typedef struct {
    int source, ready;            /* ready: everything a connection needs is filled in */
    char server[64], share[64];
} ds_about_t;
void ds_setup_open(void(*saved)(void));
int ds_setup_close(void);
void ds_setup_preview_source(int source);
void ds_setup_about(ds_about_t *about);                       /* the saved source, for the start page */
int ds_setup_switch(int source, char *msg, size_t cap);       /* save the other source as the one to use, set up or not */
