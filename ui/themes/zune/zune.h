/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What Zune's files share. First its dial list (parts.c): items in a column that bends with the round glass, the one on the
 * focus line large and white, neighbours smaller and fainter. Used by the Now Playing actions and play-mode menus.
 * One dial at a time: building a new one replaces the previous. */
#ifndef ZUNE_H
#define ZUNE_H
#include "lvgl/lvgl.h"
#include "screens.h"
#include "theme.h"
#include "theme_module.h"
#define ZDIAL_ROWS (PIVOT_DIAL_MAX * 3)
/* labels: n items (lower case); focus: the item on the focus line at start; pick(i): a tap on item i.
 * top: rows above this screen y are hidden (room for a header); action: ui_on name prefix, e.g. "npmenu.zune" */
void zdial_build(lv_obj_t *parent, const char *const *labels, int n, int focus, void (*pick)(int), int top, const char *action);
/* Cached original circle geometry: distance from centre, nearest vs inward integer rounding. */
int zune_curve_inset(int distance, int nearest);
void zdial_wrap_next(void);   /* the next zdial_build loops: past the last item comes the first again */
void zdial_set_color(int i, lv_color_t c);   /* e.g. the accent for the current choice */
void zdial_set_text(int i, const char *t);
void zdial_set_sub(int i, const char *t);   /* a small grey line under item i, shown while it is on the focus line */
const lv_font_t *zune_step_font(int s);     /* a dial row's face at step 0 (in focus) to 3 (far away) */
int  zune_step(int d, int pitch);
void zdial_set_bottom(int y);   /* rows whose centre is below y are hidden (room for a footer) */
void zdial_set_icon(int i, const char *glyph, const char *badge);   /* an icon-font glyph before item i (badge: e.g. "1") */

/* ---- its pieces (parts.c) ---- */
#define zune_font ui_font_intl            /* a cut with the international fonts behind it (user text: lyrics, titles) */
/* the hairline progress ring on the rim (Figma: 352 px, track white 18%, magenta fill from 12 o'clock, 12 px knob).
 * It follows the playing track by itself while screen `scr` is showing. */
lv_obj_t *zune_rim(lv_obj_t *parent, int scr, int knob);
/* pivot header: the title in Light 50, lower case, left at x 75, y 40, running off the right edge; a 36 px round
 * back button left of it, centred on the x-height. back_cb NULL = screen_back(). Returns the title label. */
lv_obj_t *zune_pivot(lv_obj_t *root, const char *title, lv_event_cb_t back_cb);
/* time + battery, centred at the top (as on Home), kept current while screen `scr` is showing */
lv_obj_t *zune_status(lv_obj_t *root, int scr);
void zune_status_refresh(void);
void zune_status_entering(int scr);   /* before a screen is shown: its clock and battery */
/* a yes / no question on the whole glass (Figma 07): cancel | <yes>, the yes half in the accent; on_yes runs after it closes */
void zune_confirm(const char *title, const char *body, const char *no, const char *yes, void (*on_yes)(void));
int  zune_confirm_open(void);
void zune_retype(lv_obj_t *root);   /* move a stock screen's labels onto the Zune Open Sans cuts */
void zune_scan_show(void);   /* Figma 34: the full-glass scan progress and summary */
void zune_empty(lv_obj_t *parent, const char *msg, const char *help);   /* Figma 35: an empty state in the list's place */
int zune_overlay_back(void);
void zune_overlays_close(void);

/* Standby metadata scrolls only while its screen is visible. */
void zsaver_set_visible(int on);
void zune_ui_tick(void);

/* ---- its screens ---- */
void zhome_create(lv_obj_t *root);                                           /* home.c */
void zhome_focus_now_playing(void);
void zmain_create(lv_obj_t *root);                                           /* main_icon.c: the four squares at Home's edge */
void zmain_refresh(void);
void zsaver_create(lv_obj_t *root);                                          /* saver.c */
void zsaver_tick(void);              /* the time, and the lock screen's own settings if they changed */
void zsaver_set_track(const char *title, const char *artist);
void zsaver_progress_tick(void);
void zqs_create(lv_obj_t *root);                                             /* quick.c */
void zqs_build(void);
void zqs_paint(void);
void zqs_shown(int on);
lv_obj_t *zqs_button(int slot);
void zvol_dress(lv_obj_t *panel, lv_obj_t *arc, lv_obj_t *number);           /* volume.c */
void zvol_level(int v, int max);
lv_obj_t *zune_toast(const char *icon, const char *msg);                     /* toast.c */
void zsplash_build(lv_obj_t *root);                                          /* splash.c */
void zsplash_frame(float t);
void zcp_create(lv_obj_t *root);                                             /* accent.c */
void zcp_open(void);
int  zcp_from_cover(void);                                                   /* Music takes its accent from the cover */

/* What the icon at Home's edge can do. Saved numbers: append only. */
enum { ZMAIN_UPNEXT, ZMAIN_QUEUE, ZMAIN_MUSIC, ZMAIN_LIBRARY, ZMAIN_SEARCH,
    ZMAIN_SHORTCUTS, ZMAIN_QUICK, ZMAIN_WEATHER, ZMAIN_EQ, ZMAIN_FOLDERS,
    ZMAIN_IMMERSIVE, ZMAIN_LYRICS, ZMAIN_INFO, ZMAIN_BOOKS, ZMAIN_BATTERY,
    ZMAIN_LASTFM, ZMAIN_APPS, ZMAIN_SETTINGS, ZMAIN_MODES, ZMAIN_VOLUME,
    ZMAIN_SCREENOFF, ZMAIN_PLAYPAUSE, ZMAIN_NEXT, ZMAIN_SHUFFLE, ZMAIN_NONE,
    ZMAIN_WIFI, ZMAIN_BT, ZMAIN_COUNT };
extern const char *const zmain_names[ZMAIN_COUNT];
#endif
