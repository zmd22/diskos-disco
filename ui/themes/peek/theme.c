/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Peek, all of it but its screens (peek.c): what the rest of Disco asks a theme for (theme_module.h). */
#include "themes/peek/peek.h"
#include "config.h"
#include "onboarding.h"
#include "theme_kit.h"
#include "theme_module.h"
#include "two_tone.h"

extern const theme_kit_t theme_kit_dunkel;
LV_FONT_DECLARE(font_peek_14) LV_FONT_DECLARE(font_peek_16) LV_FONT_DECLARE(font_peek_18) LV_FONT_DECLARE(font_peek_20)
LV_FONT_DECLARE(font_peek_22) LV_FONT_DECLARE(font_peek_25) LV_FONT_DECLARE(font_peek_29) LV_FONT_DECLARE(font_peek_38)
LV_FONT_DECLARE(font_peek_96) LV_FONT_DECLARE(font_dunkel_icons_26) LV_FONT_DECLARE(font_dunkel_icons_40)
LV_FONT_DECLARE(font_simple_icons_80)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
/* Two colours: from the cover, on a darker ground for the cover to stand out, or from a fixed mix. */
static two_tone_t g_two = { .cfg = "peek_colours", .darker = 1 };
static void palettes(void) {
    two_tone_palettes(&g_two);
}

/* ---- settings and words ------------------------------------------------------------------------------------------- */
static const char *CONTROLS[] = { "Buttons", "Gestures" };
static const char *SCREENS[] = { "Middle", "Spotlight", "Curtain" };
static const setting_t ROWS[] = {
    TWO_TONE_SETTING("peek_colours", "Text and background: from the cover of each song, or one mix that stays."),
    { "Main screen", ST_CHOICE, "peek_screen", 0, 0, 0, SCREENS, 3, NULL, own_theme_changed, 0,
      "Middle: the strips open from the centre. Spotlight: the music lights up the cover from below. Curtain: the strips hang from the edge.", NULL },
    { "Controls", ST_CYCLER, "peek_controls", 0, 0, 0, CONTROLS, 2, NULL, own_theme_changed, 0,
      "Buttons, or Gestures on title and artist: swipe right for next, left for previous, double-tap for play/pause.", NULL },
    { "Moving strips", ST_TOGGLE, "peek_moves", 0, 1, 1, NULL, 0, NULL, own_theme_changed, 1,
      "The strips move to the music. Off: they stay open and use a little less battery.", NULL },
};
static const char *hint(int id) {
    if (id == HINT_VOLUME) return "Drag up or down for volume. Tap to close.";
    if (id == HINT_BRIGHTNESS) return "Drag the middle strip up or down for brightness.";
    if (id == HINT_SEEK) return "Drag the line to move in the song.";
    if (id == HINT_CLOCK) return "Tap the clock for the weather.";
    if (id == HINT_MUSIC_GESTURES && cfg_get_int("peek_controls", 0) == 1) return "Swipe the title right for next, left for previous. Double-tap it to play or pause.";
    return NULL;
}

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
static const lv_font_t *const NAMES[7] = { &font_peek_25, &font_peek_25, &font_peek_22, &font_peek_20, &font_peek_18, &font_peek_16, &font_peek_14 };
static const uint8_t NAMES_ROOM[7] = { 1, 0, 0, 0, 1, 0, 2 };
const theme_module_t theme_peek = {
    .id = 19, .place = 40, .base = THEME_PRESET_DUNKEL, .cfg = "peek_", .cfg_app = "pk_app",
    .def = { .name = "Peek", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel, .font = {
        F(UI_10) = &font_peek_14, F(UI_12) = &font_peek_14, F(UI_14) = &font_peek_16, F(UI_16) = &font_peek_18, F(UI_18) = &font_peek_18,
        F(UI_20) = &font_peek_22, F(UI_22) = &font_peek_22, F(UI_24) = &font_peek_25, F(UI_26) = &font_peek_25, F(UI_28) = &font_peek_29,
        F(UI_30) = &font_peek_29, F(UI_32) = &font_peek_29, F(UI_34) = &font_peek_38, F(UI_36) = &font_peek_38, F(UI_40) = &font_peek_38,
        F(UI_48) = &font_peek_38, F(USER_14) = &font_peek_16, F(USER_16) = &font_peek_18, F(USER_18) = &font_peek_20,
        F(USER_20) = &font_peek_22, F(HEADER) = &font_peek_25, F(HEADER_SM) = &font_peek_22, F(MUSIC_TITLE) = &font_peek_29,
        F(MUSIC_ARTIST) = &font_peek_20, F(MUSIC_ALBUM) = &font_peek_18, F(QS_BOLD_16) = &font_peek_18, F(QS_BOLD_18) = &font_peek_18,
        F(QS_BOLD_22) = &font_peek_22, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40,
        F(LAUNCHER_ICON_80) = &font_simple_icons_80 } },
    .pal = g_two.pal, .palettes = palettes, .two_tone = &g_two,
    .own = &peek_own, .menu = { .beside = peek_menu_strip }, .plain_sheets = 1,
    .qs_cfg = "peek_qs_items", .qs_places = 4, .qs_one_free = 1, .title_low = 84,
    .saver_clock = &font_peek_96, .names = NAMES, .names_room = NAMES_ROOM,
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .hint = hint,
    .no_light = "Peek has its own two colours",
    .no_light_long = "Peek has its own two colours: Peek settings > Colours.\nLight/Dark is unavailable in this theme.",
    .howto_menu = "Swipe up on Music for the menu; tap a row to open it. Swipe the cover to skip, double-tap it to play or pause.",
};
