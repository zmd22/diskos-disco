/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "lvgl/lvgl.h"
/* Disc Shelf's picture and its one-disc page (start, download, result), after the Sendspin screen. */
enum { ART_SPINES = 8 };
typedef struct {
    lv_obj_t *group, *plank, *spine[ART_SPINES], *disc, *groove[3], *hub, *hole, *mid;
} shelf_art_t;
/* A disc on a shelf between records; its bottom edge stands at y = base. */
void shelf_art_create(shelf_art_t *a, lv_obj_t *parent, int cx, int base);
/* lit: the disc is in use. mid: text in the middle of the disc, or NULL for the hub */
void shelf_art_paint(shelf_art_t *a, int lit, const char *mid);

typedef struct {
    const char *top;              /* the small line at the top */
    int sources;                  /* 1 = the Navidrome / SMB switch under it, 0 = the picture moves up a little */
    int side;                     /* the source that shows (DS_NAVIDROME, DS_SMB) */
    const char *line[3];          /* the large line, and two small ones (NULL or "" = none) */
    const char *mid;              /* in the middle of the disc: "42%" or a symbol */
    int lit, moving;              /* the disc in use; the records light up one after the other */
    int done;                     /* the ring round the disc, 0..1000; -1 = none */
    const char *button;           /* NULL = none */
    int quiet;                    /* the button without the accent */
    const char *foot;             /* the small link at the bottom */
} shelf_face_t;
typedef struct {
    void (*button)(void);
    void (*foot)(void);
    void (*source)(int side);
} shelf_stage_cb_t;
lv_obj_t *shelf_stage_create(lv_obj_t *parent, const shelf_stage_cb_t *cb);
void shelf_stage_show(const shelf_face_t *f);
void shelf_stage_visible(int on);
void shelf_stage_closed(void);    /* its objects were deleted with the screen's */
