/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* dunkel_sheets.c and Dunkel's Music screen (disco_home.c) */
#ifndef DUNKEL_H
#define DUNKEL_H
#include "lvgl/lvgl.h"

void dunkel_track_menu(void);       /* the playing song's menu, from the bottom */
void dunkel_nav_sheet(void);        /* the Disco menu's sections (swipe up on Music) */
void dunkel_browse_sheet(void);     /* where to browse from (Up Next) */
#define UN_BAR_Y 270                /* Up Next: the list ends and the bar begins */
void dunkel_next_up_bar(lv_obj_t *root);   /* Up Next's foot: Shuffle, Browse, Repeat */
void dunkel_next_up_bar_paint(void);       /* the play mode as it is now */
void upnext_mode_changed(void);     /* upnext.c: read the list again soon */
void dunkel_next_up_open(void);     /* Next up (right edge of Music) */
int  dunkel_sheet_active(void);     /* a sheet is open: it takes the swipes */
int  dunkel_sheet_top_y(void);     /* the top sheet's upper edge (px) */
void dunkel_sheet_pop(void);        /* close the top sheet */
void dunkel_sheet_close_all(void);
/* a library item's actions as a sheet: n names + glyphs (accent[i]: drawn in the accent), cb(index) after it closes */
void dunkel_action_sheet(const char *title, const char *sub, const void *cover, const char *const *names,
                         const char *const *glyphs, const int *accent, int n, void (*cb)(int));
void dhome_mode_changed(void);
void dunkel_scroll_thumb(lv_obj_t **parts, int count, int position, int total);   /* lists: a fading pill on the right rim */
void dunkel_test_menu_scroll(int px);   /* host renders: scroll the list menu */
void dunkel_test_addpl(void);      /* host renders: open Add to playlist on the track menu */      /* disco_home.c: the play mode changed elsewhere */

#endif
