/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* settings.c: a settings row, and functions used by other modules. */
#ifndef SETTINGS_H
#define SETTINGS_H

typedef enum { ST_TOGGLE, ST_SLIDER, ST_CYCLER, ST_READONLY, ST_ACTION, ST_CHOICE } st_type_t;   /* CHOICE: pick from a list */
typedef struct setting_s {            /* which page a row is on, and where: LAYOUT in settings_display.h */
    const char *label;
    st_type_t   type;
    const char *cfg_key;
    int         min, max, step;            /* slider */
    const char *const *opts;
    int nopts;    /* cycler */
    const char *ro_val;                    /* readonly */
    void (*apply)(int v);                  /* optional apply hook / decode seam */
    int  def;
    const char *desc;                      /* detail-page description */
    const char *const *opt_descs;          /* per-option descriptions (cyclers) */
} setting_t;

void settings_diskos_id(char *buf, int n);
void settings_restart_prompt(const char *note);
void theme_reload_or_revert(const char *key);     /* from a row's apply: restart the screen with the new value; if that fails, the old one comes back */

extern const char *OPT_DSCROLL[4], *OPT_DHOLD[3], *OPT_DCTRL[3];     /* List motion, Title hold, Controls: a theme with keys of its own offers the same */
#endif
