/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Tide, all of it but its screens (tide.c): what the rest of Disco asks a theme for (theme_module.h). */
#include "themes/tide/tide.h"
#include "config.h"
#include "onboarding.h"
#include "theme_kit.h"
#include "theme_module.h"
#include "two_tone.h"

extern const theme_kit_t theme_kit_dunkel;
LV_FONT_DECLARE(font_tide_14) LV_FONT_DECLARE(font_tide_16) LV_FONT_DECLARE(font_tide_18) LV_FONT_DECLARE(font_tide_20)
LV_FONT_DECLARE(font_tide_22) LV_FONT_DECLARE(font_tide_27) LV_FONT_DECLARE(font_tide_30) LV_FONT_DECLARE(font_tide_40)
LV_FONT_DECLARE(font_tide_52) LV_FONT_DECLARE(font_tide_112) LV_FONT_DECLARE(font_dunkel_icons_26)
LV_FONT_DECLARE(font_dunkel_icons_40) LV_FONT_DECLARE(font_simple_icons_80)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
/* Two colours at a time: water is the canvas, air the ink, and both swap at the waterline (tide.c). */
static two_tone_t g_two = { .cfg = "tide_colours" };
static void palettes(void) {
    two_tone_palettes(&g_two);
}

/* ---- settings and words ------------------------------------------------------------------------------------------- */
static const char *CONTROLS[] = { "Buttons", "Gestures" };
static const setting_t ROWS[] = {
    TWO_TONE_SETTING("tide_colours", "The two colours of Tide: from the cover of each song, or one mix that stays."),
    { "Controls", ST_CYCLER, "tide_controls", 0, 0, 0, CONTROLS, 2, NULL, own_theme_changed, 0,
      "Buttons, or Gestures on title and artist: swipe right for next, left for previous, double-tap for play/pause.", NULL },
    { "Waves", ST_TOGGLE, "tide_waves", 0, 1, 1, NULL, 0, NULL, own_theme_changed, 1,
      "The water moves while music plays. Off: it stays flat and uses a little less battery.", NULL },
};
static const char *hint(int id) {
    if (id == HINT_VOLUME) return "Drag up or down for volume. Tap to close.";
    if (id == HINT_BRIGHTNESS) return "Drag the middle bubble up or down for brightness.";
    if (id == HINT_MUSIC_GESTURES && cfg_get_int("tide_controls", 0) == 1) return "Swipe the title right for next, left for previous. Double-tap it to play or pause.";
    if (id == HINT_MUSIC_GESTURES || id == HINT_SEEK) return "Drag the cover up or down to move in the song. Swipe it to skip.";
    if (id == HINT_CLOCK) return "Tap the clock for the weather.";
    return NULL;
}

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
static const lv_font_t *const NAMES[7] = { &font_tide_27, &font_tide_22, &font_tide_22, &font_tide_20, &font_tide_18, &font_tide_16, &font_tide_14 };
const theme_module_t theme_tide = {
    .id = 17, .place = 20, .base = THEME_PRESET_DUNKEL, .cfg = "tide_", .cfg_app = "td_app",
    .def = { .name = "Tide", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel, .font = {
        F(UI_10) = &font_tide_14, F(UI_12) = &font_tide_14, F(UI_14) = &font_tide_16, F(UI_16) = &font_tide_18, F(UI_18) = &font_tide_18,
        F(UI_20) = &font_tide_22, F(UI_22) = &font_tide_22, F(UI_24) = &font_tide_27, F(UI_26) = &font_tide_27, F(UI_28) = &font_tide_30,
        F(UI_30) = &font_tide_30, F(UI_32) = &font_tide_30, F(UI_34) = &font_tide_40, F(UI_36) = &font_tide_40, F(UI_40) = &font_tide_40,
        F(UI_48) = &font_tide_52, F(USER_14) = &font_tide_16, F(USER_16) = &font_tide_18, F(USER_18) = &font_tide_20,
        F(USER_20) = &font_tide_22, F(HEADER) = &font_tide_27, F(HEADER_SM) = &font_tide_22, F(MUSIC_TITLE) = &font_tide_52,
        F(MUSIC_ARTIST) = &font_tide_22, F(MUSIC_ALBUM) = &font_tide_18, F(QS_BOLD_16) = &font_tide_18, F(QS_BOLD_18) = &font_tide_18,
        F(QS_BOLD_22) = &font_tide_22, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40,
        F(LAUNCHER_ICON_80) = &font_simple_icons_80 } },
    .pal = g_two.pal, .palettes = palettes, .two_tone = &g_two,
    .own = &tide_own, .overlay_last = 1, .outlined_switch = 1, .qs_places = 6, .title_low = 88, .eq = THEME_EQ_WATER,
    .saver_clock = &font_tide_112, .names = NAMES,
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .hint = hint,
    .no_light = "Tide has its own two colours",
    .no_light_long = "Tide has its own two colours: Tide settings > Colours.\nLight/Dark is unavailable in this theme.",
    .howto_menu = "Swipe up on Music for the menu; tap a row to open it. Drag the cover up or down to move in the song.",
};
