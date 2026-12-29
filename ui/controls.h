/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Screen rotation and volume-key actions. The values are FiiO's, kept in SYSCONFIG, so existing choices still count:
 *   SCREEN_ROT 0,1,2,3 = the frame turned 180, 270, 0, 90 degrees clockwise (the panel is mounted upside down).
 *   KEY_SINGLE_CLICK_SLE, KEY_DOUBLE_CLICK_SLE, KEY_LONG_PRESS_SLE: 1 = volume, anything else = switch track. */
#ifndef DISKOS_CONTROLS_H
#define DISKOS_CONTROLS_H
#include <stddef.h>
#include <stdint.h>

#define CTL_ROT_N 4                    /* stock values 0..3 */
enum { CTL_KEY_SINGLE, CTL_KEY_DOUBLE, CTL_KEY_LONG, CTL_KEY_N };
enum { CTL_ACT_TRACK = 0, CTL_ACT_VOLUME = 1 };

/* ---- rotation (pure) ---- */
int  ctl_rot_deg(int v);                /* stock value -> clockwise degrees applied to the frame (180,270,0,90); bad -> 180 */
/* Raw touch -> logical, as lv_evdev_set_swap_axes / lv_evdev_set_calibration arguments (size = panel edge in px). */
void ctl_rot_touch_cal(int v, int size, int *swap, int *min_x, int *min_y, int *max_x, int *max_y);
/* Copy the logical area [x1..x2] x [y1..y2] (row-major XRGB8888 in src, stride = area width) into the raw frame. */
void ctl_blit(uint8_t *base, uint32_t line_bytes, int w, int h, int v, const uint32_t *src, int x1, int y1, int x2, int y2);
/* The default rotation's flush (value 0 = the panel's 180): the ORIGINAL fb_pan flush loop, unchanged, kept inline so the
 * hot path costs exactly what it always did. fb_pan.c uses it for value 0 and ctl_blit for the other rotations. */
static inline void ctl_flush_default(uint8_t *base, uint32_t line, int W, int H, const uint32_t *src, int x1, int y1, int x2, int y2) {
    int aw = x2 - x1 + 1;
    for (int sy = y1; sy <= y2; sy++) {
        const uint32_t *srcrow = src + (size_t)(sy - y1) * aw;
        uint32_t *dstrow = (uint32_t *)(base + (size_t)(H - 1 - sy) * line); /* 180deg row flip */
        for (int sx = x1; sx <= x2; sx++)
            dstrow[W - 1 - sx] = srcrow[sx - x1];                          /* + column flip */
    }
}
int  ctl_rot_get(void);                 /* the rotation the display is using */
void ctl_rot_set(int v);                /* out-of-range values are ignored */

/* Rotation rollback: a new orientation is kept only if confirmed within CTL_ROLLBACK_MS (pure state machine). */
#define CTL_ROLLBACK_MS 10000
typedef struct {
    int pending, prev, cur;
    uint32_t start;
} ctl_rb_t;
void ctl_rb_begin(ctl_rb_t *r, int prev, int cur, uint32_t now_ms);   /* a second begin keeps the first prev */
int  ctl_rb_left_ms(const ctl_rb_t *r, uint32_t now_ms);              /* 0 when not pending or due */
int  ctl_rb_expired(ctl_rb_t *r, uint32_t now_ms, int *revert_to);    /* 1 once, on timeout: revert_to = old value */
int  ctl_rb_keep(ctl_rb_t *r, int *value);                            /* 1 if pending: value = the new rotation */
int  ctl_rb_revert(ctl_rb_t *r, int *value);                          /* 1 if pending: value = the old rotation */
#define CTL_CFG_ROT "screen_rot"

#ifndef CTL_CORE_ONLY
void controls_boot_rotation(void);      /* fbpan_create: use the stored rotation from the first frame */
void controls_startup_mirror(void);     /* read SYSCONFIG into cfg (settings_apply_startup) */
int  ui_set_screen_rot(int v);          /* turn the display now and ask "Keep this orientation?"; 0 ok, -1 not. Stored on Keep. */
void controls_tick(void);               /* rollback timeout (also driven by the prompt's own timer) */
int  ctl_rotation_pending(void);
void ctl_prompt_keep(void);
void ctl_prompt_revert(void);
int  ui_set_volume_key(int key, int act);
#endif
#endif
