/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Faster loops for LVGL's software renderer on our 32-bit screen buffers (LV_DRAW_SW_ASM_CUSTOM_INCLUDE in lv_conf.h).
 * LVGL's own loops mix one colour channel at a time through byte loads and stores; these mix red and blue together in
 * one 32-bit word. The results are the same to the bit (tests/blend_xrgb_test.c): LVGL's rounded /255, with an
 * opacity of LV_OPA_MAX and up copying the colour. Anything else (24-bit buffers, other blend modes) returns
 * LV_RESULT_INVALID and LVGL's own loop runs. Little-endian only, like the Disc. */
#ifndef BLEND_XRGB_H
#define BLEND_XRGB_H
#ifndef __ASSEMBLY__

#include <stdint.h>
#include <string.h>
#include "lvgl/src/draw/sw/blend/lv_draw_sw_blend_private.h"
#include "lvgl/src/misc/lv_color.h"

#define BX_RB 0x00FF00FFu
/* dst with src over it at mix (1..252); dst's unused top byte stays */
static inline uint32_t bx_mix(uint32_t s, uint32_t d, uint32_t mix) {
    uint32_t inv = 255 - mix;
    uint32_t rb = (s & BX_RB) * mix + (d & BX_RB) * inv + 0x00800080u;
    uint32_t g = ((s >> 8) & 0xFF) * mix + ((d >> 8) & 0xFF) * inv + 0x80u;
    rb = ((rb + ((rb >> 8) & BX_RB)) >> 8) & BX_RB;
    g = (g + (g >> 8)) & 0xFF00u;
    return (d & 0xFF000000u) | rb | g;
}
static inline void bx_px(uint32_t *d, uint32_t s, uint32_t mix) {
    if (mix >= LV_OPA_MAX) *d = (*d & 0xFF000000u) | (s & 0xFFFFFFu);
    else if (mix) *d = bx_mix(s, *d, mix);
}
#define BX_NEXT(p, stride) ((void *)((uintptr_t)(p) + (uintptr_t)(intptr_t)(stride)))

/* one colour: at an opacity, through a mask, or both */
static inline lv_result_t bx_fill(const lv_draw_sw_blend_fill_dsc_t *b, uint32_t px) {
    if (px != 4) return LV_RESULT_INVALID;
    const uint32_t c = lv_color_to_u32(b->color) & 0xFFFFFFu, opa = b->opa;
    uint32_t *d = b->dest_buf;
    const uint8_t *m = b->mask_buf;
    int w = b->dest_w;
    if (!m) {
        if (!opa) return LV_RESULT_OK;
        const uint32_t inv = 255 - opa, crb = (c & BX_RB) * opa + 0x00800080u, cg = ((c >> 8) & 0xFF) * opa + 0x80u;
        for (int y = b->dest_h; y > 0; y--, d = BX_NEXT(d, b->dest_stride)) {
            uint32_t last = ~*d, res = 0;                      /* flat backgrounds: the same pixel again and again */
            for (int x = 0; x < w; x++) {
                uint32_t p = d[x];
                if (p != last) {
                    uint32_t rb = (p & BX_RB) * inv + crb, g = ((p >> 8) & 0xFF) * inv + cg;
                    last = p;
                    res = (p & 0xFF000000u) | (((rb + ((rb >> 8) & BX_RB)) >> 8) & BX_RB) | ((g + (g >> 8)) & 0xFF00u);
                }
                d[x] = res;
            }
        }
        return LV_RESULT_OK;
    }
    for (int y = b->dest_h; y > 0; y--, d = BX_NEXT(d, b->dest_stride), m += b->mask_stride) {
        for (int x = 0; x < w; x++) {
            uint32_t k = m[x];
            if (!k) {                                          /* most of an arc's or a corner's mask is empty */
                for (uint32_t four; x + 5 <= w; x += 4) {
                    memcpy(&four, m + x + 1, 4);
                    if (four) break;
                }
                continue;
            }
            bx_px(&d[x], c, opa >= LV_OPA_MAX ? k : (uint32_t)LV_OPA_MIX2(opa, k));
        }
    }
    return LV_RESULT_OK;
}

/* a 32-bit picture. alpha: it has its own transparency (ARGB); otherwise the top byte means nothing (XRGB) */
static inline lv_result_t bx_image(const lv_draw_sw_blend_image_dsc_t *b, uint32_t px, uint32_t src_px, int alpha) {
    if (px != 4 || src_px != 4) return LV_RESULT_INVALID;
    const uint32_t opa = b->opa;
    uint32_t *d = b->dest_buf;
    const uint32_t *s = b->src_buf;
    const uint8_t *m = b->mask_buf;
    int w = b->dest_w;
    for (int y = b->dest_h; y > 0; y--, d = BX_NEXT(d, b->dest_stride), s = BX_NEXT(s, b->src_stride)) {
        if (!m && opa >= LV_OPA_MAX) {
            if (!alpha) memcpy(d, s, (size_t)w * 4);
            else for (int x = 0; x < w; x++) bx_px(&d[x], s[x], s[x] >> 24);
        } else if (!m) {
            if (!alpha) for (int x = 0; x < w; x++) bx_px(&d[x], s[x], opa);
            else for (int x = 0; x < w; x++) bx_px(&d[x], s[x], LV_OPA_MIX2(s[x] >> 24, opa));
        } else {
            if (!alpha && opa >= LV_OPA_MAX) for (int x = 0; x < w; x++) bx_px(&d[x], s[x], m[x]);
            else if (!alpha) for (int x = 0; x < w; x++) bx_px(&d[x], s[x], LV_OPA_MIX2(opa, m[x]));
            else if (opa >= LV_OPA_MAX) for (int x = 0; x < w; x++) bx_px(&d[x], s[x], LV_OPA_MIX2(s[x] >> 24, m[x]));
            else for (int x = 0; x < w; x++) bx_px(&d[x], s[x], LV_OPA_MIX3(s[x] >> 24, m[x], opa));
            m += b->mask_stride;
        }
    }
    return LV_RESULT_OK;
}

#define LV_DRAW_SW_COLOR_BLEND_TO_RGB888_WITH_OPA(b, px)                 bx_fill(b, px)
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB888_WITH_MASK(b, px)                bx_fill(b, px)
#define LV_DRAW_SW_COLOR_BLEND_TO_RGB888_MIX_MASK_OPA(b, px)             bx_fill(b, px)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB888(b, px, spx)             bx_image(b, px, spx, 0)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB888_WITH_OPA(b, px, spx)    bx_image(b, px, spx, 0)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB888_WITH_MASK(b, px, spx)   bx_image(b, px, spx, 0)
#define LV_DRAW_SW_RGB888_BLEND_NORMAL_TO_RGB888_MIX_MASK_OPA(b, px, spx) bx_image(b, px, spx, 0)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB888(b, px)                bx_image(b, px, 4, 1)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB888_WITH_OPA(b, px)       bx_image(b, px, 4, 1)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB888_WITH_MASK(b, px)      bx_image(b, px, 4, 1)
#define LV_DRAW_SW_ARGB8888_BLEND_NORMAL_TO_RGB888_MIX_MASK_OPA(b, px)   bx_image(b, px, 4, 1)

#endif
#endif
