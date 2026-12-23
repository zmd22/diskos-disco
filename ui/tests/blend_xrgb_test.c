/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* blend_xrgb.h must give the same pixels as LVGL's own loops (lv_draw_sw_blend_to_rgb888.c).
 * cd ui && gcc -O2 -Wall -DLV_CONF_INCLUDE_SIMPLE -I. -o /tmp/blend_xrgb_test tests/blend_xrgb_test.c && /tmp/blend_xrgb_test */
#include "lvgl/lvgl.h"
#include "blend_xrgb.h"
#include <stdio.h>
#include <stdlib.h>

uint32_t lv_color_to_u32(lv_color_t c) {
    return 0xFF000000u | ((uint32_t)c.red << 16) | ((uint32_t)c.green << 8) | c.blue;
}
/* LVGL's lv_color_24_24_mix as this repo carries it */
static void ref_mix(const uint8_t *s, uint8_t *d, uint8_t mix) {
    if (mix == 0) return;
    for (int i = 0; i < 3; i++)
        d[i] = mix >= LV_OPA_MAX ? s[i] : (uint8_t)((((uint32_t)s[i] * mix + d[i] * (255u - mix) + 128) * 257) >> 16);
}
enum { W = 67, H = 3, DS = 71, SS = 69, MS = 73 };
static uint32_t d0[DS * H], d1[DS * H], d2[DS * H], s[SS * H];
static uint8_t m[MS * H];
static uint32_t rnd(void) {
    return ((uint32_t)rand() << 17) ^ ((uint32_t)rand() << 5) ^ (uint32_t)rand();
}
static uint8_t edge(void) {                         /* the ends of the range matter most */
    static const uint8_t e[] = { 0, 1, 2, 127, 128, 251, 252, 253, 254, 255 };
    return rand() & 1 ? e[rand() % 10] : (uint8_t)rand();
}
int main(void) {
    int bad = 0;
    for (int a = 0; a < 256 && !bad; a++)            /* every opacity and channel pair */
        for (int c = 0; c < 65536; c++) {
            uint32_t sv = (uint32_t)(c >> 8) * 0x010101u, dv = 0x5A000000u | (uint32_t)(c & 255) * 0x010101u, r = dv, t = dv;
            ref_mix((uint8_t *)&sv, (uint8_t *)&r, (uint8_t)a);
            bx_px(&t, sv, (uint32_t)a);
            if (r != t) { printf("mix %d: src %02x dst %02x\n", a, c >> 8, c & 255); bad = 1; break; }
        }
    for (int it = 0; it < 60000 && !bad; it++) {
        int kind = it % 3, masked = rand() & 1, w = 1 + rand() % W, opa = rand() % 3 ? edge() : 255, flat = rand() & 1;
        for (int i = 0; i < DS * H; i++) d0[i] = flat && i ? d0[i - 1] ^ (rand() % 16 ? 0 : rnd()) : rnd();
        for (int i = 0; i < SS * H; i++) s[i] = (rnd() & 0xFFFFFF) | (uint32_t)edge() << 24;
        for (int i = 0; i < MS * H; i++) m[i] = i && rand() % 8 ? m[i - 1] : edge();
        memcpy(d1, d0, sizeof d0);
        memcpy(d2, d0, sizeof d0);
        uint32_t c = rnd();
        if (!kind) {
            if (!masked && opa >= LV_OPA_MAX) continue;                  /* a plain fill stays LVGL's */
            lv_draw_sw_blend_fill_dsc_t b = { 0 };
            b.dest_buf = d2; b.dest_w = w; b.dest_h = H; b.dest_stride = DS * 4;
            b.mask_buf = masked ? m : NULL; b.mask_stride = MS; b.opa = (lv_opa_t)opa;
            b.color.red = (c >> 16) & 255; b.color.green = (c >> 8) & 255; b.color.blue = c & 255;
            if (bx_fill(&b, 4) != LV_RESULT_OK || bx_fill(&b, 3) != LV_RESULT_INVALID) bad = 1;
        } else {
            lv_draw_sw_blend_image_dsc_t b = { 0 };
            b.dest_buf = d2; b.dest_w = w; b.dest_h = H; b.dest_stride = DS * 4;
            b.src_buf = s; b.src_stride = SS * 4;
            b.mask_buf = masked ? m : NULL; b.mask_stride = MS; b.opa = (lv_opa_t)opa;
            if (bx_image(&b, 4, 4, kind == 2) != LV_RESULT_OK || bx_image(&b, 4, 3, 0) != LV_RESULT_INVALID) bad = 1;
        }
        for (int y = 0; y < H; y++)
            for (int x = 0; x < w; x++) {
                int a = kind == 2 ? (int)(s[y * SS + x] >> 24) : 255, k = m[y * MS + x], mix;
                if (kind == 2) mix = !masked ? (opa >= LV_OPA_MAX ? a : LV_OPA_MIX2(a, opa)) : opa >= LV_OPA_MAX ? LV_OPA_MIX2(a, k) : LV_OPA_MIX3(a, k, opa);
                else mix = !masked ? opa : opa >= LV_OPA_MAX ? k : LV_OPA_MIX2(opa, k);
                if (kind == 1 && !masked && opa >= LV_OPA_MAX) d1[y * DS + x] = s[y * SS + x];
                else ref_mix(kind ? (uint8_t *)&s[y * SS + x] : (uint8_t *)&c, (uint8_t *)&d1[y * DS + x], (uint8_t)mix);
            }
        if (memcmp(d1, d2, sizeof d1)) { printf("run %d: kind %d mask %d opa %d w %d differs\n", it, kind, masked, opa, w); bad = 1; }
    }
    puts(bad ? "blend_xrgb: FAIL" : "blend_xrgb: OK");
    return bad;
}
