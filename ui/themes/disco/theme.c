/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Disco: every screen on the song's cover, glass keys, and a round menu key at the rim. Its screens are shared: Squash, Dunkel and the themes
 * built on them stand on the same ones (disco.c, disco_home.c, disco_saver.c), so only what makes them Disco is here. */
#include "screens.h"
#include "theme_kit.h"
#include "theme_module.h"
#include "ui.h"
#include <string.h>
LV_FONT_DECLARE(font_disco_13) LV_FONT_DECLARE(font_disco_15) LV_FONT_DECLARE(font_disco_17) LV_FONT_DECLARE(font_disco_19)
LV_FONT_DECLARE(font_disco_21) LV_FONT_DECLARE(font_disco_23) LV_FONT_DECLARE(font_disco_25) LV_FONT_DECLARE(font_disco_30)
LV_FONT_DECLARE(font_disco_35) LV_FONT_DECLARE(font_disco_40) LV_FONT_DECLARE(font_disco_52)
LV_FONT_DECLARE(font_disco_76)

/* ---- colours and type --------------------------------------------------------------------------------------------- */
static uint32_t g_pal[2][THEME_CLR_COUNT];
/* The Ring palette re-tuned for text over the album cover (dark: white on a darkened cover; light: dark grey
 * on a lightened one). Surfaces are drawn translucent over the cover by disco.c; the accent defaults to cyan. */
static void palettes(void) {
    for (int v = 0; v < 2; v++) {
        memcpy(g_pal[v], theme_ring_palette(v), sizeof g_pal[v]);
        uint32_t *p = g_pal[v];
        if (!v) {
            p[THEME_CLR_CANVAS] = 0x05070A;
            p[THEME_CLR_SURFACE] = 0x10151B;
            p[THEME_CLR_SURFACE_RAISED] = 0x1E252E;
            p[THEME_CLR_CONTROL_TRACK] = 0x3A424C;
            p[THEME_CLR_TEXT_PRIMARY] = 0xFFFFFF;
            p[THEME_CLR_TEXT_SECONDARY] = 0xB8C2CC;
            p[THEME_CLR_TEXT_MUTED] = 0x9AA3AD;
            p[THEME_CLR_TEXT_LYRICS] = 0xC8D0D8;
            p[THEME_CLR_TEXT_DISABLED] = 0x6B737D;
            p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = 0x22D3EE;
            p[THEME_CLR_ON_ACCENT] = 0x05070A;
        } else {
            p[THEME_CLR_CANVAS] = 0xF4F2EE;
            p[THEME_CLR_SURFACE] = 0xFFFFFF;
            p[THEME_CLR_SURFACE_RAISED] = 0xE6E8EB;
            p[THEME_CLR_CONTROL_TRACK] = 0xC9CDD2;
            p[THEME_CLR_TEXT_PRIMARY] = 0x1E2228;
            p[THEME_CLR_TEXT_SECONDARY] = 0x4A515A;
            p[THEME_CLR_TEXT_MUTED] = 0x5A616B;
            p[THEME_CLR_TEXT_LYRICS] = 0x3A4048;
            p[THEME_CLR_TEXT_DISABLED] = 0x9AA0A8;
            p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = 0xDDE1E6;
            p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = 0x0B8FAA;   /* cyan, darkened to read on light */
            p[THEME_CLR_ON_ACCENT] = 0xFFFFFF;
        }
    }
}
/* Its type: Outfit, round like the record, a pixel or two larger than the Montserrat size it stands for
 * (its letters are smaller) and SemiBold from 24 px up. The line keeps Montserrat's height wherever the letters fit, so
 * every layout stays as it was; `symbols` (Montserrat of that size and the other alphabets) comes behind it. */
static void type(lv_font_t *out, int px, const lv_font_t *symbols) {
    static const struct {
        int px, size;
        const lv_font_t *face;
    } F[] = { { 12, 13, &font_disco_13 }, { 14, 15, &font_disco_15 }, { 16, 17, &font_disco_17 }, { 18, 19, &font_disco_19 },
              { 20, 21, &font_disco_21 }, { 22, 23, &font_disco_23 }, { 26, 25, &font_disco_25 }, { 30, 30, &font_disco_30 },
              { 34, 35, &font_disco_35 }, { 40, 40, &font_disco_40 }, { 1000, 52, &font_disco_52 } };
    int i = 0;
    while (px > F[i].px) i++;
    int below = symbols->base_line, above = symbols->line_height - below;
    int need_below = (F[i].size * 21 + 50) / 100, need_above = (F[i].size * 95 + 99) / 100;   /* g, and an accent on a capital */
    *out = *F[i].face;
    out->base_line = need_below > below ? need_below : below;
    out->line_height = out->base_line + (need_above > above ? need_above : above);
    out->fallback = symbols;
}

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
static void style(lv_obj_t *o, kit_role_t role) {
    if (role == KIT_TITLE) {
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_outline_width(o, 0, 0);
    }
    if (!lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return;
    int w = lv_obj_get_width(o), h = lv_obj_get_height(o), floating = 0;
    for (lv_obj_t *p = o; p; p = lv_obj_get_parent(p)) if (lv_obj_has_flag(p, LV_OBJ_FLAG_USER_2)) floating = 1;
    lv_obj_set_style_shadow_width(o, 0, 0);
    if (!floating && (role == KIT_BUTTON || role == KIT_ICON_BUTTON) && w >= 28 && h >= 28 && w <= 120 && h <= 80) {
        if (lv_obj_get_style_radius(o, 0) < w/4) lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        ring_button_style(o);
    }
}
static const theme_kit_t kit = { .id = "ring", .style = style };
const theme_module_t theme_disco = {
    .id = 10, .place = 60, .stands_in = 1, .cfg = "disco_", .cfg_app = "dm_app",
    .def = { .name = "Disco", .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &kit },
    .pal = g_pal, .palettes = palettes, .type = type, .saver_clock = &font_disco_76,
    .on_cover = 1, .ringlike = 1, .qs_places = 7,
};
