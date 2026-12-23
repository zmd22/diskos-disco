/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DISCO_APPLIST_H
#define DISCO_APPLIST_H
/* The built-in apps: one entry each, used by the launcher, the Apps screen, the menus and the landing screen.
 * How to add an app: docs/APPS.md. */
typedef struct {
    const char *key;       /* its id everywhere (md5 of this in the settings): never change it */
    const char *name, *tagline, *about, *button;
    const char *exec;      /* APP_BUILTIN_... (screens.h) */
    const char *icon;      /* appicon.c */
    void (*open)(void);    /* the landing screen's button; NULL = a program of its own (mq_ui --boomshine) */
    int (*enabled)(void);  /* NULL = always listed */
} app_def_t;
int app_builtin_count(void);
const app_def_t *app_builtin_get(int i);
const app_def_t *app_builtin_find(const char *exec_or_key);
int app_builtin_land(const char *exec);   /* show its landing screen; 0 = not a built-in app */
#endif
