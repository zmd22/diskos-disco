/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Dunkel: near-black, white type and one accent from the album art. Its screens are shared code (dunkel_theme.c, dunkel_sheets.c, disco_home.c):
 * other themes are built on them. So here is what makes it Dunkel, not how it is drawn. */
#include "theme_kit.h"
#include "theme_module.h"
extern const theme_kit_t theme_kit_dunkel;
LV_FONT_DECLARE(font_dunkel_bold_24) LV_FONT_DECLARE(font_dunkel_bold_28) LV_FONT_DECLARE(font_dunkel_bold_32)
LV_FONT_DECLARE(font_dunkel_icons_26) LV_FONT_DECLARE(font_dunkel_icons_40) LV_FONT_DECLARE(font_dunkel_semibold_18)
LV_FONT_DECLARE(font_dunkel_semibold_22) LV_FONT_DECLARE(font_dunkel_text_12) LV_FONT_DECLARE(font_dunkel_text_14)
LV_FONT_DECLARE(font_dunkel_text_16) LV_FONT_DECLARE(font_dunkel_text_18) LV_FONT_DECLARE(font_dunkel_text_20)
LV_FONT_DECLARE(font_inter_bold_16) LV_FONT_DECLARE(font_inter_bold_22) LV_FONT_DECLARE(font_simple_icons_80)
LV_FONT_DECLARE(font_squash_inter_36)

static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {                    /* dark only: light is the same */
    for (int v = 0; v < 2; v++) theme_black_palette(g_pal[v], 0x35C979);
}
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_dunkel = {
    .id = 16, .place = 10, .first = 1, .base = THEME_BASE_DUNKEL, .cfg = "dunkel_", .cfg_app = "dk_app",
    .def = { .name = "Dunkel", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel, .font = {
        F(UI_10) = &font_dunkel_text_12, F(UI_12) = &font_dunkel_text_12, F(UI_14) = &font_dunkel_text_14, F(UI_16) = &font_dunkel_text_16,
        F(UI_18) = &font_dunkel_text_18, F(UI_20) = &font_dunkel_text_20, F(UI_22) = &font_inter_bold_22, F(UI_24) = &font_dunkel_bold_24,
        F(UI_26) = &font_dunkel_bold_24, F(UI_28) = &font_dunkel_bold_28, F(UI_30) = &font_dunkel_bold_28, F(UI_32) = &font_dunkel_bold_32,
        F(UI_36) = &font_squash_inter_36, F(USER_14) = &font_dunkel_text_14, F(USER_16) = &font_dunkel_text_16, F(USER_18) = &font_dunkel_text_18,
        F(USER_20) = &font_dunkel_semibold_22, F(HEADER) = &font_dunkel_bold_24, F(HEADER_SM) = &font_inter_bold_22, F(MUSIC_TITLE) = &font_dunkel_bold_28,
        F(MUSIC_ARTIST) = &font_dunkel_text_20, F(MUSIC_ALBUM) = &font_dunkel_text_16, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40,
        F(LAUNCHER_ICON_80) = &font_simple_icons_80, F(QS_BOLD_16) = &font_inter_bold_16, F(QS_BOLD_18) = &font_dunkel_semibold_18, F(QS_BOLD_22) = &font_inter_bold_22 } },
    .pal = g_pal, .palettes = palettes,
    .no_light = "Dunkel is always dark",
    .no_light_long = "Dunkel always uses its own dark colours.\nLight/Dark is unavailable in this theme.",
    .howto_menu = "Swipe up on Music for the menu; tap a row to open it. Swipe in from the right edge for Next up.",
};
