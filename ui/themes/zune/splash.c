/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The start in Zune (Figma 01): "disc" with an accent dot, "snowsky" small and spaced under it, a hairline ring on the rim with an
 * accent loader sweeping round it; in, a turn or two, out to Home. */
#include "themes/zune/zune.h"
#include "screens.h"
#include "textutil.h"
#include "theme_kit.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern const lv_font_t font_zune_light_64, font_zune_regular_12, font_zune_semibold_11;

static lv_obj_t *g_zword, *g_zdot, *g_zsub, *g_zload;
void zsplash_build(lv_obj_t *root) {
    lv_obj_t *tr = splash_arc(root, 176, 2, TC(CONTROL_TRACK), LV_OPA_COVER);
    lv_arc_set_bg_angles(tr, 0, 360);
    g_zload = splash_arc(root, 176, 3, ui_current_accent(), LV_OPA_COVER);
    lv_obj_set_style_arc_rounded(g_zload, true, LV_PART_MAIN);
    lv_arc_set_bg_angles(g_zload, 270, 330);
    g_zword = lv_label_create(root);
    kit_keep(g_zword);
    lv_label_set_text(g_zword, "disc");
    lv_obj_set_style_text_font(g_zword, &font_zune_light_64, 0);
    lv_obj_set_style_text_color(g_zword, TC(TEXT_PRIMARY), 0);
    lv_obj_update_layout(g_zword);
    int w = lv_obj_get_width(g_zword), h = lv_obj_get_height(g_zword);
    lv_obj_set_pos(g_zword, 180 - (w + 14) / 2, 174 - h / 2 - 8);
    g_zdot = splash_plain(root);
    lv_obj_set_size(g_zdot, 10, 10);
    lv_obj_set_style_radius(g_zdot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(g_zdot, ui_current_accent(), 0);
    lv_obj_set_style_bg_opa(g_zdot, LV_OPA_COVER, 0);
    lv_obj_set_pos(g_zdot, 180 - (w + 14) / 2 + w + 4, 174 - h / 2 - 8 + h - 18);
    g_zsub = lv_label_create(root);
    kit_keep(g_zsub);
    lv_label_set_text(g_zsub, "snowsky");
    lv_obj_set_style_text_font(g_zsub, &font_zune_semibold_11, 0);
    lv_obj_set_style_text_letter_space(g_zsub, 3, 0);
    lv_obj_set_style_text_color(g_zsub, TC(TEXT_MUTED), 0);
    lv_obj_align(g_zsub, LV_ALIGN_TOP_MID, 0, 222);
    /* which build booted: VERSION from the launcher's run record ("2.6.1-zune27" -> "zune27"), so an update can be confirmed */
    char ver[48] = "";
    const char *ev = getenv("ZSPLASH_VER");
    if (ev) snprintf(ver, sizeof ver, "%s", ev);
    else {
        FILE *f = fopen("/tmp/.diskos_run", "r");
        char ln[160];
        if (f) {
            while (fgets(ln, sizeof ln, f)) if (!strncmp(ln, "VERSION=", 8)) {
                ln[strcspn(ln, "\r\n")] = 0;
                text_copy(ver, sizeof ver, ln + 8);
                break;
            }
            fclose(f);
        }
    }
    if (ver[0] && strcmp(ver, "flashed")) {
        const char *v = strchr(ver, '-');
        v = v ? v + 1 : ver;
        lv_obj_t *vl = lv_label_create(root);
        kit_keep(vl);
        lv_label_set_text(vl, v);
        lv_obj_set_style_text_font(vl, zune_font(&font_zune_regular_12), 0);
        lv_obj_set_style_text_color(vl, TC(TEXT_MUTED), 0);
        lv_obj_align(vl, LV_ALIGN_TOP_MID, 0, 290);
    }
}
void zsplash_frame(float t) {
    float in = splash_smooth(splash_seg(t, 0, 0.18f));
    lv_obj_set_style_opa(g_zword, (lv_opa_t)(255 * in), 0);
    lv_obj_set_style_opa(g_zsub, (lv_opa_t)(255 * splash_smooth(splash_seg(t, 0.1f, 0.3f))), 0);
    lv_obj_set_style_opa(g_zdot, (lv_opa_t)(255 * splash_smooth(splash_seg(t, 0.22f, 0.32f))), 0);
    int a = 270 + (int)(720 * splash_ease(t));                                   /* two turns, easing out */
    int len = 40 + (int)(80 * splash_smooth(splash_seg(t, 0, 0.5f)));
    lv_arc_set_bg_angles(g_zload, a % 360, (a + len) % 360);
}
