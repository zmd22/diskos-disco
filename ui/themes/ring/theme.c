/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Ring, all of it but its screens (ring.c): what the rest of Disco asks a theme for (theme_module.h). */
#include "themes/ring/ring.h"
#include "config.h"
#include "onboarding.h"
#include "theme_kit.h"
#include "theme_module.h"
#include <string.h>

extern const theme_kit_t theme_kit_dunkel;
LV_FONT_DECLARE(font_ring_15) LV_FONT_DECLARE(font_ring_17) LV_FONT_DECLARE(font_ring_19) LV_FONT_DECLARE(font_ring_21)
LV_FONT_DECLARE(font_ring_23) LV_FONT_DECLARE(font_ring_27) LV_FONT_DECLARE(font_ring_31) LV_FONT_DECLARE(font_ring_36)
LV_FONT_DECLARE(font_ring_104) LV_FONT_DECLARE(font_dunkel_icons_26) LV_FONT_DECLARE(font_dunkel_icons_40) LV_FONT_DECLARE(font_simple_icons_80)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
/* Dunkel's roles over the blurred cover (ring.c): near-black space with a little blue in it, moonlight for type and glass for
 * surfaces. The accent is the cover's; with no song it is the sun's. */
#define IDLE 0xFFC98A
static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = g_pal[v];
        memcpy(p, theme_preset_palette(THEME_PRESET_DUNKEL, v), sizeof g_pal[v]);
        p[THEME_CLR_CANVAS] = p[THEME_CLR_SURFACE] = 0x08090D;
        p[THEME_CLR_SURFACE_RAISED] = p[THEME_CLR_ART_PLACEHOLDER] = p[THEME_CLR_TOAST_SURFACE] = p[THEME_CLR_TOAST_BORDER] = 0x1B1C24;
        p[THEME_CLR_SURFACE_STRONG] = p[THEME_CLR_RAISED_PRESSED] = p[THEME_CLR_KEY_SELECTED] = p[THEME_CLR_KEY_PRESSED] = 0x34353F;
        p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = p[THEME_CLR_SURFACE_PRESSED] = 0x2A2B35;
        p[THEME_CLR_BORDER] = p[THEME_CLR_TEXT_SEPARATOR] = 0x34353F;
        p[THEME_CLR_BORDER_STRONG] = 0x5A5B66;
        p[THEME_CLR_TEXT_SECONDARY] = p[THEME_CLR_TEXT_MUTED] = p[THEME_CLR_TEXT_LYRICS] = 0xD9D7DC;
        p[THEME_CLR_TEXT_DISABLED] = 0x85848C;
        p[THEME_CLR_TEXT_FOOTNOTE] = p[THEME_CLR_TEXT_HINT] = 0xA9A8B0;
        p[THEME_CLR_CONTROL_TRACK] = p[THEME_CLR_SWITCH_OFF] = p[THEME_CLR_PAGE_DOT_INACTIVE] = 0x55565F;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = IDLE;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = IDLE;
        p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_SIGNAL_ACTIVE] = p[THEME_CLR_WIDGET_PRIMARY] = IDLE;
    }
}

/* ---- settings and words ------------------------------------------------------------------------------------------- */
static const char *CONTROLS[] = { "Buttons", "Gestures" };
static const setting_t ROWS[] = {
    { "Controls", ST_CYCLER, "ring_controls", 0, 0, 0, CONTROLS, 2, NULL, own_theme_changed, 0,
      "Buttons, or Gestures on title and artist: swipe right for next, left for previous, double-tap for play/pause.", NULL },
    { "Daylight", ST_TOGGLE, "ring_day", 0, 1, 1, NULL, 0, NULL, own_theme_changed, 1,
      "The light on the cover follows the sun from the start of the song to its end. Off: it is always noon.", NULL },
};
static const char *hint(int id) {
    if (id == HINT_VOLUME) return "Drag up or down for volume. Tap to close.";
    if (id == HINT_BRIGHTNESS) return "Drag the middle moon up or down for brightness.";
    if (id == HINT_SEEK) return "Drag the sun to move in the song.";
    if (id == HINT_CLOCK) return "Tap the clock for the weather.";
    if (id == HINT_MUSIC_GESTURES && cfg_get_int("ring_controls", 0) == 1) return "Swipe the title right for next, left for previous. Double-tap it to play or pause.";
    return NULL;
}

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
static const lv_font_t *const NAMES[7] = { &font_ring_27, &font_ring_27, &font_ring_23, &font_ring_21, &font_ring_19, &font_ring_17, &font_ring_15 };
const theme_module_t theme_ring = {
    .id = 8, .place = 50, .base = THEME_PRESET_DUNKEL, .cfg = "ring_", .cfg_app = "rg_app",
    .def = { .name = "Ring", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel, .font = {
        F(UI_10) = &font_ring_15, F(UI_12) = &font_ring_15, F(UI_14) = &font_ring_17, F(UI_16) = &font_ring_19, F(UI_18) = &font_ring_19,
        F(UI_20) = &font_ring_23, F(UI_22) = &font_ring_23, F(UI_24) = &font_ring_27, F(UI_26) = &font_ring_27, F(UI_28) = &font_ring_31,
        F(UI_30) = &font_ring_31, F(UI_32) = &font_ring_31, F(UI_34) = &font_ring_36, F(UI_36) = &font_ring_36, F(UI_40) = &font_ring_36,
        F(UI_48) = &font_ring_36, F(USER_14) = &font_ring_17, F(USER_16) = &font_ring_19, F(USER_18) = &font_ring_21, F(USER_20) = &font_ring_23,
        F(HEADER) = &font_ring_27, F(HEADER_SM) = &font_ring_23, F(MUSIC_TITLE) = &font_ring_31, F(MUSIC_ARTIST) = &font_ring_21,
        F(MUSIC_ALBUM) = &font_ring_19, F(QS_BOLD_16) = &font_ring_19, F(QS_BOLD_18) = &font_ring_19, F(QS_BOLD_22) = &font_ring_23,
        F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40, F(LAUNCHER_ICON_80) = &font_simple_icons_80 } },
    .pal = g_pal, .palettes = palettes, .grey_accent = 0xEFD3B2,            /* moonlight */
    .own = &ring_own, .ground = ring_ground, .veil = ring_veil, .scrim = 244,
    .menu = { .row = ring_menu_row, .done = ring_menu_done },
    .rows_on_rim = 1, .round_covers = 1, .pill_keys = 1, .song_row_opa = LV_OPA_50,         /* small planets on their way round */
    .qs_places = 6, .search_text_w = 280, .search_glass_y = 212, .title_low = 84,
    .saver_clock = &font_ring_104, .names = NAMES,
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .hint = hint,
    .no_light = "Ring takes its colours from the cover",
    .no_light_long = "Ring takes its colours from the cover.\nLight/Dark is unavailable in this theme.",
    .howto_menu = "Swipe up on Music for the menu; tap a row to open it. Drag the sun to move in the song.",
};
