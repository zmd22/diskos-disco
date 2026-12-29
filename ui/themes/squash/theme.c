/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Squash: large round type, one warm colour, and a wheel of icons behind the D! key. Its screens are shared code (simple_theme.c, disco_home.c):
 * Dunkel and the themes built on it stand on them. So here is what makes it Squash, not how it is drawn. */
#include "config.h"
#include "theme_fonts.h"
#include "theme_kit.h"
#include "theme_module.h"
#include <string.h>
extern const theme_kit_t theme_kit_simple;
LV_FONT_DECLARE(font_inter_medium_20) LV_FONT_DECLARE(font_np_nunito_22) LV_FONT_DECLARE(font_np_nunito_30)
LV_FONT_DECLARE(font_simple_icons_36) LV_FONT_DECLARE(font_simple_icons_80) LV_FONT_DECLARE(font_simple_nunito_26)
LV_FONT_DECLARE(font_simple_nunito_28) LV_FONT_DECLARE(font_simple_nunito_32) LV_FONT_DECLARE(font_simple_nunito_36)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = g_pal[v];
        memcpy(p, v ? theme_default_light() : theme_default_dark(), sizeof g_pal[v]);
        p[THEME_CLR_CANVAS] = v ? 0xF3F0E8 : 0x202124;
        p[THEME_CLR_SURFACE] = v ? 0xE8E4DC : 0x2A2B2E;
        p[THEME_CLR_SURFACE_RAISED] = v ? 0xDEDAD2 : 0x343538;
        p[THEME_CLR_TEXT_PRIMARY] = v ? 0x17181A : 0xFAFAF7;
        p[THEME_CLR_TEXT_SECONDARY] = v ? 0x51504B : 0xC9C7C1;
        p[THEME_CLR_TEXT_MUTED] = v ? 0x62605A : 0xA8A7A0;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = cfg_get_int("simple_accent_color", v ? 0xB84C0C : 0xF28A32);
        p[THEME_CLR_BORDER] = p[THEME_CLR_BORDER_STRONG] = v ? 0xC75B17 : 0xF28A32;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = p[THEME_CLR_ACCENT_PRIMARY];
        p[THEME_CLR_CONTROL_TRACK] = v ? 0xC9C5BD : 0x505154;
        p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = v ? 0xF0D8C3 : 0x493628;
        p[THEME_CLR_ON_ACCENT] = v ? 0xFFFFFF : 0x17181A;
    }
}

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_squash = {
    .id = 12, .place = 80, .base = THEME_BASE_SQUASH, .cfg = "simple_", .cfg_app = "sm_app",
    .def = { .name = "Squash", .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_simple, .font = {
        F(MUSIC_TITLE) = &font_simple_nunito_36, F(MUSIC_ARTIST) = &font_simple_nunito_32, F(MUSIC_ALBUM) = &font_simple_nunito_28, F(QS_ICON_36) = &font_simple_icons_36,
        F(LAUNCHER_ICON_80) = &font_simple_icons_80, F(UI_26) = &font_simple_nunito_26, F(UI_36) = &font_simple_nunito_36, F(UI_22) = &font_np_nunito_22,
        F(UI_24) = &font_np_nunito_22, F(UI_28) = &font_np_nunito_30, F(UI_30) = &font_np_nunito_30, F(UI_32) = &font_np_nunito_30,
        F(HEADER) = &font_np_nunito_30, F(HEADER_SM) = &font_np_nunito_22, F(UI_20) = &font_inter_medium_20 } },
    .pal = g_pal, .palettes = palettes, .saver_clock = &diskos_stone_clk_64, .eq = THEME_EQ_BOLD, .inter_small = 1,
};
