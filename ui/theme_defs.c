/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* theme_defs.c - the unique themes' definitions: fonts per role, texture, title case, component kit.
 * Colours are in theme_presets.inc (tools/gen_theme_presets.py); fonts in font_<theme>_*.c
 * (tools/gen_theme_fonts.py). Roles a theme leaves NULL keep Default's font (mostly the icon-bearing sizes 22+). */
#include "theme.h"
#include "theme_kit.h"
#include "theme_fonts.h"
#include <string.h>

LV_FONT_DECLARE(diskos_mono_14)
LV_FONT_DECLARE(diskos_mono_16)
LV_FONT_DECLARE(diskos_mono_18)
LV_FONT_DECLARE(diskos_mono_20)
LV_FONT_DECLARE(diskos_mono_24)
LV_FONT_DECLARE(diskos_mono_bold_12)
LV_FONT_DECLARE(diskos_dot_18)
LV_FONT_DECLARE(diskos_dot_28)

#define TRAIT(t) (1u << THEME_TRAIT_##t)
#define F(role) [THEME_FONT_##role]

extern const theme_kit_t theme_kit_ring, theme_kit_braun, theme_kit_zune;
extern const theme_kit_t theme_kit_stone, theme_kit_classic;

extern const theme_kit_t theme_kit_null, theme_kit_simple, theme_kit_dunkel;
LV_FONT_DECLARE(font_tide_14) LV_FONT_DECLARE(font_tide_16) LV_FONT_DECLARE(font_tide_18) LV_FONT_DECLARE(font_tide_20)
LV_FONT_DECLARE(font_peek_14) LV_FONT_DECLARE(font_peek_16) LV_FONT_DECLARE(font_peek_18) LV_FONT_DECLARE(font_peek_20)
LV_FONT_DECLARE(font_peek_22) LV_FONT_DECLARE(font_peek_25) LV_FONT_DECLARE(font_peek_29) LV_FONT_DECLARE(font_peek_38)
LV_FONT_DECLARE(font_ring_15) LV_FONT_DECLARE(font_ring_17) LV_FONT_DECLARE(font_ring_19) LV_FONT_DECLARE(font_ring_21)
LV_FONT_DECLARE(font_ring_23) LV_FONT_DECLARE(font_ring_27) LV_FONT_DECLARE(font_ring_31) LV_FONT_DECLARE(font_ring_36)
LV_FONT_DECLARE(font_blink_16) LV_FONT_DECLARE(font_blink_17) LV_FONT_DECLARE(font_blink_19) LV_FONT_DECLARE(font_blink_21)
LV_FONT_DECLARE(font_blink_23) LV_FONT_DECLARE(font_blink_28) LV_FONT_DECLARE(font_blink_33) LV_FONT_DECLARE(font_blink_40)
LV_FONT_DECLARE(font_tide_22) LV_FONT_DECLARE(font_tide_27) LV_FONT_DECLARE(font_tide_30) LV_FONT_DECLARE(font_tide_40) LV_FONT_DECLARE(font_tide_52)
LV_FONT_DECLARE(font_dunkel_bold_24) LV_FONT_DECLARE(font_dunkel_bold_28) LV_FONT_DECLARE(font_dunkel_bold_32)
LV_FONT_DECLARE(font_dunkel_semibold_18) LV_FONT_DECLARE(font_dunkel_semibold_22)
LV_FONT_DECLARE(font_dunkel_text_12) LV_FONT_DECLARE(font_dunkel_text_14) LV_FONT_DECLARE(font_dunkel_text_16) LV_FONT_DECLARE(font_dunkel_text_18) LV_FONT_DECLARE(font_dunkel_text_20)
LV_FONT_DECLARE(font_dunkel_icons_26)
LV_FONT_DECLARE(font_dunkel_icons_40) LV_FONT_DECLARE(font_inter_medium_12)
LV_FONT_DECLARE(font_simple_icons_36)
LV_FONT_DECLARE(font_simple_icons_80)
LV_FONT_DECLARE(font_simple_nunito_28)
LV_FONT_DECLARE(font_simple_nunito_32)
LV_FONT_DECLARE(font_simple_nunito_38)
LV_FONT_DECLARE(font_simple_nunito_26)
LV_FONT_DECLARE(font_simple_nunito_36)
LV_FONT_DECLARE(font_np_nunito_22)
LV_FONT_DECLARE(font_np_nunito_30)
LV_FONT_DECLARE(font_inter_medium_20)
LV_FONT_DECLARE(null_pixel_14) LV_FONT_DECLARE(null_pixel_21) LV_FONT_DECLARE(null_pixel_28) LV_FONT_DECLARE(null_pixel_56)
LV_FONT_DECLARE(null_fine_12) LV_FONT_DECLARE(null_fine_14) LV_FONT_DECLARE(null_fine_16) LV_FONT_DECLARE(null_fine_18) LV_FONT_DECLARE(null_fine_20) LV_FONT_DECLARE(null_fine_24)
LV_FONT_DECLARE(font_zune_light_18)
LV_FONT_DECLARE(font_zune_light_21)
LV_FONT_DECLARE(font_zune_light_24)
LV_FONT_DECLARE(font_zune_light_32)
LV_FONT_DECLARE(font_zune_light_46)
LV_FONT_DECLARE(font_zune_light_50)
LV_FONT_DECLARE(font_zune_light_88)
LV_FONT_DECLARE(font_zune_regular_12)
LV_FONT_DECLARE(font_zune_regular_13)
LV_FONT_DECLARE(font_zune_regular_14)
LV_FONT_DECLARE(font_zune_regular_15)
LV_FONT_DECLARE(font_zune_regular_19)
LV_FONT_DECLARE(font_zune_semibold_10)
LV_FONT_DECLARE(font_zune_semibold_11)
LV_FONT_DECLARE(font_zune_semibold_22)
LV_FONT_DECLARE(font_zune_semibold_12)
LV_FONT_DECLARE(font_zune_semibold_24)
LV_FONT_DECLARE(font_zune_regular_16)
LV_FONT_DECLARE(font_zune_regular_17)
LV_FONT_DECLARE(font_inter_medium_14)
LV_FONT_DECLARE(font_inter_medium_16)
LV_FONT_DECLARE(font_inter_medium_20)
LV_FONT_DECLARE(font_inter_bold_22)
LV_FONT_DECLARE(font_inter_bold_16)
LV_FONT_DECLARE(font_inter_bold_44)
LV_FONT_DECLARE(font_np_inter_30)
LV_FONT_DECLARE(font_np_inter_22)
LV_FONT_DECLARE(diskos_hifi_ui_24)
LV_FONT_DECLARE(font_squash_inter_28)
LV_FONT_DECLARE(font_squash_inter_36)
LV_FONT_DECLARE(font_classic_12) LV_FONT_DECLARE(font_classic_14) LV_FONT_DECLARE(font_classic_16) LV_FONT_DECLARE(font_classic_18) LV_FONT_DECLARE(font_classic_20) LV_FONT_DECLARE(font_classic_22) LV_FONT_DECLARE(font_classic_24) LV_FONT_DECLARE(font_classic_28) LV_FONT_DECLARE(font_classic_32) LV_FONT_DECLARE(font_classic_64)
static const theme_def_t DEFS[] = {
 { .name = "Graphite", .font = {F(UI_10) = &font_classic_12, F(UI_12) = &font_classic_12, F(UI_14) = &font_classic_14, F(UI_16) = &font_classic_16, F(UI_18) = &font_classic_18, F(UI_20) = &font_classic_20, F(UI_22) = &font_classic_22, F(UI_24) = &font_classic_24, F(UI_28) = &font_classic_28, F(UI_32) = &font_classic_32, F(USER_14) = &font_classic_14, F(USER_16) = &font_classic_16, F(USER_18) = &font_classic_18, F(USER_20) = &font_classic_20, F(HEADER) = &font_classic_18, F(HEADER_SM) = &font_classic_16, F(CLOCK) = &font_classic_64, F(SAVER_CLOCK) = &font_classic_64, F(DATE) = &font_classic_16, F(MUSIC_TITLE) = &font_classic_22, F(MUSIC_ARTIST) = &font_classic_20, F(MUSIC_ALBUM) = &font_classic_16, F(UI_8) = &font_classic_12, F(UI_26) = &font_classic_24, F(UI_30) = &font_classic_28, F(UI_34) = &font_classic_32, F(UI_36) = &font_classic_32, F(UI_38) = &font_classic_32, F(UI_40) = &font_classic_32, F(UI_42) = &font_classic_32, F(UI_44) = &font_classic_32, F(UI_46) = &font_classic_32, F(UI_48) = &font_classic_32}, .traits = TRAIT(FLAT_LISTS), .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .fixed_accent = 1, .kit = &theme_kit_classic },
 { .name = "Braun", .font = {F(UI_12) = &font_inter_medium_14, F(UI_14) = &font_inter_medium_14, F(UI_16) = &font_inter_medium_16, F(UI_18) = &font_inter_medium_20, F(UI_20) = &font_inter_medium_20, F(HEADER) = &font_inter_bold_22, F(HEADER_SM) = &font_inter_bold_22, F(MUSIC_TITLE) = &font_np_inter_30, F(MUSIC_ARTIST) = &font_inter_medium_20, F(UI_32) = &font_np_inter_30, F(UI_46) = &font_inter_bold_44, F(UI_22) = &font_np_inter_22, F(UI_24) = &diskos_hifi_ui_24, F(UI_26) = &font_squash_inter_28, F(UI_28) = &font_squash_inter_28, F(UI_36) = &font_squash_inter_36, F(DATE) = &font_inter_medium_20, F(SAVER_CLOCK) = &font_squash_inter_36}, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .fixed_accent = 1, .kit = &theme_kit_braun },
 { .name = "Zune", .font = {F(UI_10) = &font_zune_regular_14, F(UI_12) = &font_zune_regular_16, F(UI_14) = &font_zune_regular_16, F(UI_16) = &font_zune_regular_17, F(UI_18) = &font_zune_light_18, F(UI_20) = &font_zune_regular_19, F(UI_22) = &font_zune_light_21, F(UI_24) = &font_zune_light_24, F(UI_28) = &font_zune_light_32, F(UI_32) = &font_zune_light_32, F(UI_46) = &font_zune_light_46, F(USER_14) = &font_zune_regular_16, F(USER_16) = &font_zune_regular_17, F(USER_18) = &font_zune_light_18, F(USER_20) = &font_zune_light_21, F(HEADER) = &font_zune_light_32, F(HEADER_SM) = &font_zune_light_24, F(CLOCK) = &font_zune_light_88, F(SAVER_CLOCK) = &font_zune_light_88, F(DATE) = &font_zune_regular_16, F(MUSIC_TITLE) = &font_zune_semibold_24, F(MUSIC_ARTIST) = &font_zune_regular_19, F(MUSIC_ALBUM) = &font_zune_regular_14}, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_LOWER, .kit = &theme_kit_zune },
 { .name = "Squash", .font = {F(MUSIC_TITLE) = &font_simple_nunito_36, F(MUSIC_ARTIST) = &font_simple_nunito_32, F(MUSIC_ALBUM) = &font_simple_nunito_28, F(QS_ICON_36) = &font_simple_icons_36, F(LAUNCHER_ICON_80) = &font_simple_icons_80, F(UI_26) = &font_simple_nunito_26, F(UI_36) = &font_simple_nunito_36, F(UI_22) = &font_np_nunito_22, F(UI_24) = &font_np_nunito_22, F(UI_28) = &font_np_nunito_30, F(UI_30) = &font_np_nunito_30, F(UI_32) = &font_np_nunito_30, F(HEADER) = &font_np_nunito_30, F(HEADER_SM) = &font_np_nunito_22, F(UI_20) = &font_inter_medium_20}, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_simple },
 { .name = "Peek", .font = {F(UI_10) = &font_peek_14, F(UI_12) = &font_peek_14, F(UI_14) = &font_peek_16, F(UI_16) = &font_peek_18, F(UI_18) = &font_peek_18, F(UI_20) = &font_peek_22, F(UI_22) = &font_peek_22, F(UI_24) = &font_peek_25, F(UI_26) = &font_peek_25, F(UI_28) = &font_peek_29, F(UI_30) = &font_peek_29, F(UI_32) = &font_peek_29, F(UI_34) = &font_peek_38, F(UI_36) = &font_peek_38, F(UI_40) = &font_peek_38, F(UI_48) = &font_peek_38, F(USER_14) = &font_peek_16, F(USER_16) = &font_peek_18, F(USER_18) = &font_peek_20, F(USER_20) = &font_peek_22, F(HEADER) = &font_peek_25, F(HEADER_SM) = &font_peek_22, F(MUSIC_TITLE) = &font_peek_29, F(MUSIC_ARTIST) = &font_peek_20, F(MUSIC_ALBUM) = &font_peek_18, F(QS_BOLD_16) = &font_peek_18, F(QS_BOLD_18) = &font_peek_18, F(QS_BOLD_22) = &font_peek_22, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40, F(LAUNCHER_ICON_80) = &font_simple_icons_80}, .traits = TRAIT(FLAT_LISTS), .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel },
 { .name = "Ring", .font = {F(UI_10) = &font_ring_15, F(UI_12) = &font_ring_15, F(UI_14) = &font_ring_17, F(UI_16) = &font_ring_19, F(UI_18) = &font_ring_19, F(UI_20) = &font_ring_23, F(UI_22) = &font_ring_23, F(UI_24) = &font_ring_27, F(UI_26) = &font_ring_27, F(UI_28) = &font_ring_31, F(UI_30) = &font_ring_31, F(UI_32) = &font_ring_31, F(UI_34) = &font_ring_36, F(UI_36) = &font_ring_36, F(UI_40) = &font_ring_36, F(UI_48) = &font_ring_36, F(USER_14) = &font_ring_17, F(USER_16) = &font_ring_19, F(USER_18) = &font_ring_21, F(USER_20) = &font_ring_23, F(HEADER) = &font_ring_27, F(HEADER_SM) = &font_ring_23, F(MUSIC_TITLE) = &font_ring_31, F(MUSIC_ARTIST) = &font_ring_21, F(MUSIC_ALBUM) = &font_ring_19, F(QS_BOLD_16) = &font_ring_19, F(QS_BOLD_18) = &font_ring_19, F(QS_BOLD_22) = &font_ring_23, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40, F(LAUNCHER_ICON_80) = &font_simple_icons_80}, .traits = TRAIT(FLAT_LISTS), .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel },
 { .name = "Blink", .font = {F(UI_10) = &font_blink_16, F(UI_12) = &font_blink_16, F(UI_14) = &font_blink_17, F(UI_16) = &font_blink_19, F(UI_18) = &font_blink_19, F(UI_20) = &font_blink_23, F(UI_22) = &font_blink_23, F(UI_24) = &font_blink_28, F(UI_26) = &font_blink_28, F(UI_28) = &font_blink_33, F(UI_30) = &font_blink_33, F(UI_32) = &font_blink_33, F(UI_34) = &font_blink_40, F(UI_36) = &font_blink_40, F(UI_40) = &font_blink_40, F(UI_48) = &font_blink_40, F(USER_14) = &font_blink_17, F(USER_16) = &font_blink_19, F(USER_18) = &font_blink_21, F(USER_20) = &font_blink_23, F(HEADER) = &font_blink_28, F(HEADER_SM) = &font_blink_23, F(MUSIC_TITLE) = &font_blink_33, F(MUSIC_ARTIST) = &font_blink_21, F(MUSIC_ALBUM) = &font_blink_19, F(QS_BOLD_16) = &font_blink_19, F(QS_BOLD_18) = &font_blink_19, F(QS_BOLD_22) = &font_blink_23, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40, F(LAUNCHER_ICON_80) = &font_simple_icons_80}, .traits = TRAIT(FLAT_LISTS), .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel },
 { .name = "Tide", .font = {F(UI_10) = &font_tide_14, F(UI_12) = &font_tide_14, F(UI_14) = &font_tide_16, F(UI_16) = &font_tide_18, F(UI_18) = &font_tide_18, F(UI_20) = &font_tide_22, F(UI_22) = &font_tide_22, F(UI_24) = &font_tide_27, F(UI_26) = &font_tide_27, F(UI_28) = &font_tide_30, F(UI_30) = &font_tide_30, F(UI_32) = &font_tide_30, F(UI_34) = &font_tide_40, F(UI_36) = &font_tide_40, F(UI_40) = &font_tide_40, F(UI_48) = &font_tide_52, F(USER_14) = &font_tide_16, F(USER_16) = &font_tide_18, F(USER_18) = &font_tide_20, F(USER_20) = &font_tide_22, F(HEADER) = &font_tide_27, F(HEADER_SM) = &font_tide_22, F(MUSIC_TITLE) = &font_tide_52, F(MUSIC_ARTIST) = &font_tide_22, F(MUSIC_ALBUM) = &font_tide_18, F(QS_BOLD_16) = &font_tide_18, F(QS_BOLD_18) = &font_tide_18, F(QS_BOLD_22) = &font_tide_22, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40, F(LAUNCHER_ICON_80) = &font_simple_icons_80}, .traits = TRAIT(FLAT_LISTS), .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel },
 { .name = "Dunkel", .font = {F(UI_10) = &font_dunkel_text_12, F(UI_12) = &font_dunkel_text_12, F(UI_14) = &font_dunkel_text_14, F(UI_16) = &font_dunkel_text_16, F(UI_18) = &font_dunkel_text_18, F(UI_20) = &font_dunkel_text_20, F(UI_22) = &font_inter_bold_22, F(UI_24) = &font_dunkel_bold_24, F(UI_26) = &font_dunkel_bold_24, F(UI_28) = &font_dunkel_bold_28, F(UI_30) = &font_dunkel_bold_28, F(UI_32) = &font_dunkel_bold_32, F(UI_36) = &font_squash_inter_36, F(USER_14) = &font_dunkel_text_14, F(USER_16) = &font_dunkel_text_16, F(USER_18) = &font_dunkel_text_18, F(USER_20) = &font_dunkel_semibold_22, F(HEADER) = &font_dunkel_bold_24, F(HEADER_SM) = &font_inter_bold_22, F(MUSIC_TITLE) = &font_dunkel_bold_28, F(MUSIC_ARTIST) = &font_dunkel_text_20, F(MUSIC_ALBUM) = &font_dunkel_text_16, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40, F(LAUNCHER_ICON_80) = &font_simple_icons_80, F(QS_BOLD_16) = &font_inter_bold_16, F(QS_BOLD_18) = &font_dunkel_semibold_18, F(QS_BOLD_22) = &font_inter_bold_22}, .traits = TRAIT(FLAT_LISTS), .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel },
 { .name = "Null", .font = {F(UI_10) = &null_fine_12, F(UI_12) = &null_fine_12, F(UI_14) = &null_fine_16, F(UI_16) = &null_fine_18, F(UI_18) = &null_fine_20, F(UI_20) = &null_fine_24, F(UI_22) = &null_pixel_21, F(UI_24) = &null_pixel_21, F(UI_28) = &null_pixel_28, F(UI_32) = &null_pixel_28, F(UI_36) = &null_pixel_28, F(UI_40) = &null_pixel_28, F(USER_14) = &null_fine_16, F(USER_16) = &null_fine_18, F(USER_18) = &null_fine_20, F(USER_20) = &null_fine_24, F(HEADER) = &null_pixel_21, F(HEADER_SM) = &null_pixel_14, F(CLOCK) = &null_pixel_28, F(SAVER_CLOCK) = &null_pixel_56, F(DATE) = &null_pixel_14}, .traits = TRAIT(FLAT_LISTS), .title_case = THEME_CASE_UPPER, .texture = THEME_TEX_NONE, .kit = &theme_kit_null },
    { .name = "Disco", .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_ring },
    { .name = "stone",
      .font = { F(UI_12) = &diskos_stone_ui_12, F(UI_14) = &diskos_stone_ui_14, F(USER_14) = &diskos_stone_ui_14,
                F(UI_16) = &diskos_stone_ui_16, F(USER_16) = &diskos_stone_ui_16, F(UI_18) = &diskos_stone_ui_18,
                F(USER_18) = &diskos_stone_ui_18, F(UI_20) = &diskos_stone_ui_20, F(USER_20) = &diskos_stone_ui_20,
                F(UI_24) = &diskos_stone_ui_24, F(HEADER) = &diskos_stone_ui_20, F(CLOCK) = &diskos_stone_clk_64,
                F(SAVER_CLOCK) = &diskos_stone_clk_64, F(DATE) = &diskos_stone_ui_16 },
      .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .fixed_accent = 1, .kit = &theme_kit_stone },

};

const theme_def_t *theme_def_find(const char *name) {
    for (unsigned i = 0; name && i < sizeof DEFS / sizeof DEFS[0]; i++) if (!strcmp(DEFS[i].name, name)) return &DEFS[i];
    return NULL;
}
