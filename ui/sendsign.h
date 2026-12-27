/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The small sign in front of the song's title while the Disc's sound goes to Music Assistant (sendsign.c), and the same
 * drawing as an icon. */
#ifndef SENDSIGN_H
#define SENDSIGN_H
#include "lvgl/lvgl.h"
/* this label is a Music screen's title: it carries the sign. refit: called when the sign comes or goes, for a title whose
 * lines are fitted by hand to a width less send_sign_room() (NULL = none) */
void send_sign_title(lv_obj_t *label, void (*refit)(void));
int  send_sign_room(void);           /* what the sign takes from a title's width now: 0 while it isn't shown */
void send_sign_sync(void);           /* ma.c, twice a second: shows or hides it */
void send_sign_test(int on);         /* host renders */
/* the drawing, `size` high, centred on cx, cy */
void send_sign_draw(lv_layer_t *layer, int cx, int cy, int size, lv_color_t c, lv_opa_t opa);
#endif
