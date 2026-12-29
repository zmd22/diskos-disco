/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Braun: what the rest of Disco asks a theme for (theme_module.h). */
#include "themes/braun/braun.h"
#include "screens.h"
#include "theme_module.h"
#include "ui.h"
#include <string.h>

LV_FONT_DECLARE(diskos_braun_ui_24) LV_FONT_DECLARE(font_inter_bold_22) LV_FONT_DECLARE(font_inter_bold_44)
LV_FONT_DECLARE(font_inter_medium_14) LV_FONT_DECLARE(font_inter_medium_16) LV_FONT_DECLARE(font_inter_medium_20)
LV_FONT_DECLARE(font_np_inter_22) LV_FONT_DECLARE(font_np_inter_30) LV_FONT_DECLARE(font_squash_inter_28)
LV_FONT_DECLARE(font_squash_inter_36)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {
    static const struct {
        theme_color_role_t role;
        uint32_t light, dark;
    } COLOURS[] = {
        {THEME_CLR_ON_ACCENT, 0xFFFFFF, 0xFFFFFF},
        {THEME_CLR_TEXT_LYRICS, 0x55524C, 0xC8C4BB},
        {THEME_CLR_VOLUME_TICK_MAJOR, 0xECE8E0, 0x2A2926},
        {THEME_CLR_VOLUME_TICK_MINOR, 0x96928B, 0x6A6862},
        {THEME_CLR_VOLUME_DIGITS, 0xF8F5EE, 0x1C1B19},
        {THEME_CLR_VOLUME_CAPTION, 0xB0ACA4, 0x55534E},
        {THEME_CLR_EQ_ZERO, 0xBAB4AA, 0x55534E},
        {THEME_CLR_EQ_SLOT, 0x282624, 0x0E0E0D},
        {THEME_CLR_EQ_CAP_DISABLED, 0x96928B, 0x6A6862},
        {THEME_CLR_EQ_FADER, 0xC8C4BC, 0x4A4945},
        {THEME_CLR_EQ_FADER_DISABLED, 0xDCD8D0, 0x8A867E},
        {THEME_CLR_TOAST_SURFACE, 0xF5F2EC, 0x2A2926},
        {THEME_CLR_TOAST_BORDER, 0xC4BEB4, 0x3A3935},
        {THEME_CLR_TOAST_ORB, 0x8E897F, 0x77736C},
        {THEME_CLR_ORBIT_PRESSED, 0x2A2927, 0x2A2927},
        {THEME_CLR_ORBIT_SHADOW, 0xA8A296, 0xA8A296},
        {THEME_CLR_ORBIT_POINTER, 0xC8C4BC, 0xC8C4BC},
        {THEME_CLR_USAGE_GRID, 0xD6D0C6, 0x3A3935},
        {THEME_CLR_USAGE_TEXT, 0x1C1B19, 0xECE8E0},
        {THEME_CLR_USAGE_AMBER, 0x68645E, 0xA8A39A},
        {THEME_CLR_USAGE_FAINT, 0xE4DED4, 0x2A2926},
        {THEME_CLR_SWITCH_SELECTED, 0xF3C7AE, 0x6A3518},
        {THEME_CLR_ART_PLACEHOLDER, 0xDCD6CB, 0x33322E},
        {THEME_CLR_USAGE_CHARGE_BAND, 0xC6DEC9, 0x22352A},
        {THEME_CLR_USAGE_BAND, 0xD2CCC2, 0x3E3D39},
        {THEME_CLR_CANVAS, 0xE9E5DB, 0x1B1A18},                   /* the matte body */
        {THEME_CLR_SURFACE_STRONG, 0xF9F6EF, 0x272623},           /* the panel, dials, cards */
        {THEME_CLR_SURFACE, 0xDFD9CD, 0x3A3833},                  /* flat keys on the panel, wells */
        {THEME_CLR_SURFACE_RAISED, 0xD3CCBF, 0x45433D},
        {THEME_CLR_SURFACE_PRESSED, 0xD3CCBF, 0x4A4842},
        {THEME_CLR_SURFACE_SELECTED, 0xDFD9CD, 0x3A3833},
        {THEME_CLR_LIST_PRESSED, 0xDFD9CD, 0x3A3833},
        {THEME_CLR_CONTROL_TRACK, 0xCFC8BA, 0x4A4842},
        {THEME_CLR_BORDER, 0xCDC6B8, 0x3F3D38},
        {THEME_CLR_DOT_GRID, 0xBDB6A8, 0x0D0C0B},                 /* the grille's holes */
        {THEME_CLR_TEXT_PRIMARY, 0x1C1B19, 0xEDE9E0},
        {THEME_CLR_TEXT_SECONDARY, 0x5F5B54, 0xACA79D},
        {THEME_CLR_TEXT_MUTED, 0x6B675F, 0x9A958B},
        {THEME_CLR_TEXT_DISABLED, 0xA8A296, 0x67635C},            /* unlit ticks, off */
        {THEME_CLR_CONTROL_KNOB, 0xF6F2E9, 0x35332F},             /* a key's cap, and its glyph */
        {THEME_CLR_ON_CONTROL, 0x1C1B19, 0xEDE9E0},
        {THEME_CLR_CONTROL_FILL, 0x2E2D2A, 0xE4DFD5},             /* the cap of a key that is on */
        {THEME_CLR_GRABBER, 0xC8C4BC, 0x5E5C57},
        {THEME_CLR_ACTION_SHADOW, 0x8F897C, 0x000000},
        {THEME_CLR_ACCENT_PRIMARY, 0xE85A16, 0xEF6A24},
        {THEME_CLR_ACCENT_EMPHASIS, 0xE85A16, 0xEF6A24},
        {THEME_CLR_ACCENT_IDLE, 0xE85A16, 0xEF6A24},
        {THEME_CLR_SWITCH_ON, 0xE85A16, 0xEF6A24},
        {THEME_CLR_STATUS_SUCCESS, 0xE85A16, 0xEF6A24},
        {THEME_CLR_STATUS_DANGER, 0xE85A16, 0xEF6A24},
        {THEME_CLR_PRIMARY_PRESSED, 0xC84C12, 0xD85A18},
        {THEME_CLR_ORBIT_HUB, 0xF9F6EF, 0x272623},
    };
    for (int v = 0; v < 2; v++) {
        memcpy(g_pal[v], v ? theme_default_light() : theme_default_dark(), sizeof g_pal[v]);
        for (unsigned i = 0; i < sizeof COLOURS / sizeof *COLOURS; i++) g_pal[v][COLOURS[i].role] = v ? COLOURS[i].light : COLOURS[i].dark;
    }
}

/* ---- settings ----------------------------------------------------------------------------------------------------- */
static const char *CONTROLS[] = { "Buttons", "Gestures" };
static const char *LAYOUTS[] = { "Record", "Radio" };
static void np_changed(int v) {
    (void)v;
    ui_np_layout_again();
}
static const setting_t ROWS[] = {
    { "Controls", ST_CYCLER, "braun2_controls", 0, 0, 0, CONTROLS, 2, NULL, np_changed, 0,
      "Buttons, or Gestures at the bottom: double-tap play/pause; swipe right next, left previous.", NULL },
    { "Layout", ST_CYCLER, "braun_layout", 0, 0, 0, LAYOUTS, 2, NULL, np_changed, 0,
      "Record: the cover is round, with the title below. Radio: the whole cover, with title, artist and album beside it. Drag the scale to seek in both.", NULL },
};
static const char *const HIDES[] = { "np_style", "disco_qs_style", "Accent Colour", NULL };

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
static const theme_kit_t kit = { .id = "braun", .header = br_header, .style = br_style, .home_build = braun_home };
static const theme_plate_t parts = {
    .font = br_font, .face = br_face, .segment = br_segment, .disc = br_disc, .label = br_label, .button = br_button, .key = br_key,
    .lamp = br_lamp, .key_on = br_key_on, .depth = br_depth, .emboss = br_emboss, .row = br_row, .watch = br_watch, .keep_tree = br_keep_tree,
};
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_braun = {
    .id = 9, .place = 100, .cfg = "braun",                  /* braun_ and braun2_, from the two themes it took over from */
    .def = { .name = "Braun", .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .fixed_accent = 1, .kit = &kit, .font = {
        F(UI_12) = &font_inter_medium_14, F(UI_14) = &font_inter_medium_14, F(UI_16) = &font_inter_medium_16,
        F(UI_18) = &font_inter_medium_20, F(UI_20) = &font_inter_medium_20, F(HEADER) = &font_inter_bold_22,
        F(HEADER_SM) = &font_inter_bold_22, F(MUSIC_TITLE) = &font_np_inter_30, F(MUSIC_ARTIST) = &font_inter_medium_20,
        F(UI_32) = &font_np_inter_30, F(UI_46) = &font_inter_bold_44, F(UI_22) = &font_np_inter_22, F(UI_24) = &diskos_braun_ui_24,
        F(UI_26) = &font_squash_inter_28, F(UI_28) = &font_squash_inter_28, F(UI_36) = &font_squash_inter_36,
        F(DATE) = &font_inter_medium_20, F(SAVER_CLOCK) = &font_squash_inter_36 } },
    .pal = g_pal, .palettes = palettes, .plate = &parts, .bare_type = 1,
    .np = { .layout = braun_np_layout, .text = braun_np_text, .seek = braun_np_seek, .glyphs = braun_np_glyphs, .owns = braun_np_owns,
            .on_ring = 1, .song_menu = 1, .grab = 20, .wander = 60 },               /* clear of the title below and the cover above */
    .qs = { .create = braun_qs_create, .build = braun_qs_build, .paint = braun_qs_paint, .button = braun_qs_button },
    .qs_cfg = "braun2_qs_items", .qs_places = 8,
    .volume_dress = braun_volume_dress, .volume_level = braun_volume_level,
    .saver = { .create = braun_saver_create, .track = braun_saver_track },
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .hides = HIDES,
    .no_accent = "Braun keeps its orange: it marks what is on.",
};
