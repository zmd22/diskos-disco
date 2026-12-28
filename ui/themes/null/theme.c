/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Null: a computer's text screen. Two bright colours on black, pixel type, square corners, and a menu drawer at the right edge of every
 * screen. Music, Quick Settings, volume and screensaver are its own (null.c); the shared screens lay themselves out for its blocks (theme_module.h). */
#include "themes/null/null.h"
#include "config.h"
#include "saver_style.h"
#include "screens.h"
#include "settings.h"
#include "theme_kit.h"
#include "theme_module.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
extern const lv_font_t null_dot_31, null_dot_36, null_fine_12, null_fine_16, null_fine_18, null_fine_20, null_fine_24,
    null_pixel_14, null_pixel_21, null_pixel_28, null_pixel_56, null_pixel_70, null_vt323_18, null_vt323_24,
    null_vt323_27, null_vt323_30, null_vt323_33;

/* ---- colours and type --------------------------------------------------------------------------------------------- */
static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {
    int scheme = cfg_get_int("null_palette", 0);
    int matrix = scheme == 2;
    uint32_t off = matrix ? 0x39FF14 : scheme == 1 ? 0xFF3045 : 0x009FFF;
    uint32_t on = matrix ? 0xFFFFFF : scheme == 1 ? 0xC5F56A : 0xFFE34D;
    for (int v = 0; v < 2; v++) {
        uint32_t *p = g_pal[v];
        memcpy(p, theme_default_dark(), sizeof g_pal[v]);
        for (int r = THEME_CLR_CANVAS; r <= THEME_CLR_RAISED_PRESSED; r++) p[r] = 0;
        p[THEME_CLR_BORDER] = p[THEME_CLR_BORDER_STRONG] = 0x18232B;
        p[THEME_CLR_OUTLINE_BRIGHT] = on;
        p[THEME_CLR_TEXT_PRIMARY] = on;
        p[THEME_CLR_TEXT_SECONDARY] = off;
        p[THEME_CLR_TEXT_MUTED] = off;
        p[THEME_CLR_TEXT_DISABLED] = 0x666B70;
        p[THEME_CLR_TEXT_FOOTNOTE] = p[THEME_CLR_TEXT_HINT] = 0xC7BD76;
        p[THEME_CLR_TEXT_LYRICS] = on;
        p[THEME_CLR_TEXT_SEPARATOR] = off;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = off;
        p[THEME_CLR_CONTROL_TRACK] = p[THEME_CLR_CONTROL_TRACK_STRONG] = off;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = on;
        p[THEME_CLR_CONTROL_FILL_MUTED] = off;
        p[THEME_CLR_ON_CONTROL] = on;
        p[THEME_CLR_CONTROL_OFF] = 0;
        p[THEME_CLR_GRABBER] = off;
        p[THEME_CLR_PAGE_DOT_ACTIVE] = on;
        p[THEME_CLR_PAGE_DOT_INACTIVE] = off;
        p[THEME_CLR_KEY_SURFACE] = 0;
        p[THEME_CLR_KEY_SELECTED] = p[THEME_CLR_KEY_PRESSED] = 0x15212B;
        p[THEME_CLR_KEY_TEXT] = off;
        p[THEME_CLR_SWITCH_OFF] = off;
        p[THEME_CLR_SWITCH_ON] = on;
        p[THEME_CLR_SWITCH_KNOB] = 0;
        p[THEME_CLR_INPUT_CURSOR] = on;
        p[THEME_CLR_INPUT_PLACEHOLDER] = off;
        p[THEME_CLR_ACTION_SURFACE] = 0;
        p[THEME_CLR_ON_ACTION] = off;
        p[THEME_CLR_ACTION_SHADOW] = 0;
        p[THEME_CLR_WIDGET_PRIMARY] = on;
        p[THEME_CLR_WIDGET_TRACK] = off;
        p[THEME_CLR_ON_ACCENT] = 0;
        p[THEME_CLR_SIGNAL_ACTIVE] = on;
        p[THEME_CLR_STATUS_SUCCESS] = theme_default_dark()[THEME_CLR_STATUS_SUCCESS];
        p[THEME_CLR_STATUS_INFO] = off;
        p[THEME_CLR_FOLDER_ICON] = off;
        if (matrix) {
            p[THEME_CLR_BORDER] = p[THEME_CLR_BORDER_STRONG] = 0x12330D;
            p[THEME_CLR_TEXT_FOOTNOTE] = p[THEME_CLR_TEXT_HINT] = off;
            p[THEME_CLR_KEY_SELECTED] = p[THEME_CLR_KEY_PRESSED] = 0x10280B;
            p[THEME_CLR_STATUS_SUCCESS] = off;
        }
    }
}
/* Fonts > Matrix also changes the menus' type */
static const lv_font_t *face(int role, int px) {
    if (cfg_get_int("null_music_fonts", 0) != 3) return NULL;
    if (role == THEME_FONT_HEADER || role == THEME_FONT_CLOCK) return &null_dot_31;
    if (role == THEME_FONT_HEADER_SM) return &null_dot_31;
    if (px >= 28) return &null_dot_36;
    if (px >= 22) return &null_dot_31;
    if (px >= 20) return &null_vt323_33;
    if (px >= 18) return &null_vt323_30;
    if (px >= 16) return &null_vt323_27;
    if (px >= 14) return &null_vt323_24;
    return &null_vt323_18;
}

/* ---- settings ----------------------------------------------------------------------------------------------------- */
/* Its choices and what it has already explained are saved apart from Disco's: the same settings mean something else here. */
static const char *key(const char *shared) {
    static const char *const OWN[][2] = {
        { "disco_menu", "null_menu" }, { "disco_mnu", "null_mnu" }, { "dm_app", "nm_app" }, { "disco_scroll", "null_scroll" }, { "disco_trackno", "null_trackno" },
        { "disco_title_hold", "null_title_hold" }, { "disco_controls", "null_controls" }, { "disco_nav_double", "null_nav_double" },
        { "disco_nav_hold", "null_nav_hold" }, { "disco_hints", "null_hints" }, { "disco_nav_hint", "null_nav_hint" } };
    for (size_t i = 0; i < sizeof OWN / sizeof *OWN; i++) if (!strcmp(shared, OWN[i][0])) return OWN[i][1];
    if (strncmp(shared, "hint_", 5)) return shared;
    static char own[4][40];                                 /* one line may need two of them */
    static int at;
    at = (at + 1) % 4;
    snprintf(own[at], sizeof own[at], "null_%s", shared);
    return own[at];
}
static void reload(int v) {
    (void)v;
    theme_reload_or_revert("null_palette");
}
static void qs_layout(int v) {
    (void)v;
    null_qs_build();
}
static void live(int v) {
    (void)v;
    null_options_changed();
}
static const char *const FONTS[] = { "Original", "Jersey", "Handjet", "Matrix" };
static const char *const QS[] = { "Text", "Icons" };
static const char *const PALETTE[] = { "Cyan / Yellow", "Red / Lime", "Matrix" };
static const char *const ALIGN[] = { "Center", "Left" };
static const char *const GROUND[] = { "Black", "Dark cover", "Pixel cover" };
static const char *const TIMEOUT[] = { "Off", "5 seconds", "10 seconds", "30 seconds" };
/* Each stands where the shared one it replaces would */
#define ROWS(X) \
    X("disco_sheen", "Colour scheme", ST_CYCLER, "null_palette", 0, 0, 2, PALETTE, 3, NULL, reload, 0, "Cyan/yellow, red/lime or Matrix white/green on black") \
    X("disco_sheen", "Menu colours", ST_TOGGLE, "null_drawer_state_colours", 0, 1, 1, NULL, 0, NULL, live, 1, "Closed blue/red; open yellow/lime") \
    X("simple_background", "Background", ST_CYCLER, "null_music_background", 0, 0, 2, GROUND, 3, NULL, live, 0, "Black, dark cover or cached20x20 pixel cover") \
    X("disco_title_hold", "Title hold", ST_CYCLER, "null_title_hold", 0, 0, 0, OPT_DHOLD, 3, NULL, NULL, 0, "Immersive, favourite/unfavourite, or no action when holding track text.") \
    X("disco_controls", "Controls", ST_CYCLER, "null_controls", 0, 0, 2, OPT_DCTRL, 3, NULL, live, 0, "Buttons, autofade or gestures") \
    X("disco_qs_style", "Quick Settings layout", ST_CYCLER, "null_qs_layout", 0, 0, 1, QS, 2, NULL, qs_layout, 0, "Text labels or a grid of icons. Tap, hold and active colours stay the same.") \
    X("np_font", "Track font", ST_CYCLER, "null_music_fonts", 0, 0, 3, FONTS, 4, NULL, reload, 0, "Original, Jersey, Handjet or Matrix. Matrix pairs dot titles with terminal text.") \
    X("disco_title_al", "Text alignment", ST_CYCLER, "null_text_align", 0, 0, 1, ALIGN, 2, NULL, live, 0, "Align only Music title, artist, album and time") \
    X("disco_clock", "Clock", ST_TOGGLE, "null_clock", 0, 1, 1, NULL, 0, NULL, live, 1, "Clock and Wi-Fi, Bluetooth and battery icons. Hold the top strip to show or hide them.") \
    X("disco_trackno", "Track number", ST_TOGGLE, "null_trackno", 0, 1, 1, NULL, 0, NULL, NULL, 0, "Prefix the Music title with its tag track number.") \
    X("disco_trackno", "Album", ST_TOGGLE, "null_music_album", 0, 1, 1, NULL, 0, NULL, live, 1, "Show album on Music") \
    X("disco_side_pick", "Menu timeout", ST_CYCLER, "null_autohide", 0, 0, 3, TIMEOUT, 4, NULL, live, 2, "Navigation drawer timeout") \
    X("disco_scroll", "List motion", ST_CYCLER, "null_scroll", 0, 0, 0, OPT_DSCROLL, 4, NULL, NULL, 0, "Classic curves; Straight stays flat; Disco swings rows. Saved separately for Null.") \
    X("disco_nav_double", "Menu double tap", ST_CYCLER, "null_nav_double", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_SEARCH, "Double-tap the centre of the open menu handle. Dragging still scrolls.") \
    X("disco_nav_hold", "Menu hold", ST_CYCLER, "null_nav_hold", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_MUSIC, "Hold the centre of the open menu handle. Its ends retain continuous scroll.")
#define ROW(beside, ...) { __VA_ARGS__, NULL },
#define BESIDE(beside, ...) beside,
static const setting_t rows[] = { ROWS(ROW) };
static const char *const beside[] = { ROWS(BESIDE) };
static const char *const HIDES[] = { "simple_background", "disco_controls", "np_font", "disco_title_al", "disco_clock", "disco_trackno", "disco_qs_style",
    "disco_side_pick", "disco_title_hold", "disco_nav_double", "disco_nav_hold", "disco_scroll", NULL };

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
static const theme_kit_t kit = { .id = "null", .header = null_header, .style = null_style };
static const theme_blocks_t drawer = {
    .init = null_init, .home = null_home_create, .entered = null_screen_entered, .leaving = null_screen_leaving, .owns = null_owns_point,
    .drawer = null_nav_set_open, .drawer_items = null_menu_refresh, .drawer_sync = null_nav_refresh, .qs_slide = null_qs_slide,
    .volume = null_volume_show, .volume_visible = null_volume_visible, .volume_root = null_volume_root, .clock_info = null_clockinfo_apply,
};
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_null = {
    .id = 11, .place = 70, .cfg = "null_", .cfg_app = "nm_app",
    .def = { .name = "Null", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .title_case = THEME_CASE_UPPER, .texture = THEME_TEX_NONE, .kit = &kit, .font = {
        F(UI_10) = &null_fine_12, F(UI_12) = &null_fine_12, F(UI_14) = &null_fine_16, F(UI_16) = &null_fine_18,
        F(UI_18) = &null_fine_20, F(UI_20) = &null_fine_24, F(UI_22) = &null_pixel_21, F(UI_24) = &null_pixel_21,
        F(UI_28) = &null_pixel_28, F(UI_32) = &null_pixel_28, F(UI_36) = &null_pixel_28, F(UI_40) = &null_pixel_28,
        F(USER_14) = &null_fine_16, F(USER_16) = &null_fine_18, F(USER_18) = &null_fine_20, F(USER_20) = &null_fine_24,
        F(HEADER) = &null_pixel_21, F(HEADER_SM) = &null_pixel_14, F(CLOCK) = &null_pixel_28, F(SAVER_CLOCK) = &null_pixel_56,
        F(DATE) = &null_pixel_14 } },
    .pal = g_pal, .palettes = palettes, .blocks = &drawer, .face = face,
    .qs = { .create = null_qs_create, .build = null_qs_build, .paint = null_qs_refresh, .button = null_test_qs_field }, .qs_cfg = "null_qs_items",
    .saver = { .create = null_saver_create, .track = null_saver_track }, .saver_clock = &null_pixel_70,
    .settings = rows, .nsettings = sizeof rows / sizeof *rows, .rows_beside = beside, .hides = HIDES, .key = key,
    .no_accent = "Null uses fixed colour schemes. Choose a colour scheme in Colours instead of a custom accent.",
    .no_light = "Null uses a fixed dark appearance. Choose a colour scheme instead.",
    .no_light_long = "Null uses a fixed dark appearance.\nLight/Dark is unavailable in this theme.",
};
