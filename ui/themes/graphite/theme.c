/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Graphite, all of it but its screens (graphite.c): what the rest of Disco asks a theme for (theme_module.h). By ericklv. */
#include "themes/graphite/graphite.h"
#include "config.h"
#include <string.h>

LV_FONT_DECLARE(font_graphite_12) LV_FONT_DECLARE(font_graphite_14) LV_FONT_DECLARE(font_graphite_16) LV_FONT_DECLARE(font_graphite_18)
LV_FONT_DECLARE(font_graphite_20) LV_FONT_DECLARE(font_graphite_22) LV_FONT_DECLARE(font_graphite_24) LV_FONT_DECLARE(font_graphite_28)
LV_FONT_DECLARE(font_graphite_32) LV_FONT_DECLARE(font_graphite_64)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
static uint32_t g_pal[2][THEME_CLR_COUNT];
/* A monochrome LCD - one backlight colour, one ink, one mid tone; selection is ink with backlight text. */
static int backlight(void) {
    int b = cfg_get_int("classic_backlight", 0);
    return b >= 0 && b <= 2 ? b : 0;
}
static uint32_t mix(uint32_t a, uint32_t b, int pct) {   /* pct% of a over b, per channel */
    uint32_t o = 0;
    for (int sh = 0; sh < 24; sh += 8) {
        uint32_t x = a>>sh&255, y = b>>sh&255;
        o |= ((x*pct+y*(100-pct))/100)<<sh;
    }
    return o;
}
static void palettes(void) {
    static const uint32_t LIGHT[3][3] = {{0xE2E5E6, 0x141416, 0x5E6064}, {0xB8BFAE, 0x1E211C, 0x4E5448}, {0xF6B25C, 0x241608, 0x6A4216}};
    const uint32_t *l = LIGHT[backlight()];
    const uint32_t DARK[3] = {0x121412, 0xD6DCCE, 0x9AA092};
    for (int v = 0; v < 2; v++) {
        const uint32_t *c = v ? l : DARK;
        uint32_t bg = c[0], ink = c[1], mid = c[2];
        uint32_t *p = g_pal[v];
        memcpy(p, v ? theme_default_light() : theme_default_dark(), sizeof g_pal[v]);
        uint32_t t12 = mix(ink, bg, 12), t25 = mix(ink, bg, 25), t35 = mix(ink, bg, 35);
        p[THEME_CLR_CANVAS] = p[THEME_CLR_SURFACE] = p[THEME_CLR_IMAGE_TINT] = p[THEME_CLR_KEY_SURFACE] = bg;
        p[THEME_CLR_SURFACE_RAISED] = p[THEME_CLR_ART_PLACEHOLDER] = p[THEME_CLR_CONNECTED_SURFACE] = p[THEME_CLR_ART_WALL_FRONT] = t12;
        p[THEME_CLR_SURFACE_STRONG] = p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_ART_WALL_SIDE] = t25;
        p[THEME_CLR_LIST_PRESSED] = p[THEME_CLR_SURFACE_PRESSED] = p[THEME_CLR_RAISED_PRESSED] = p[THEME_CLR_KEY_PRESSED] = p[THEME_CLR_KEY_SELECTED] = t35;
        p[THEME_CLR_BORDER] = p[THEME_CLR_TEXT_SEPARATOR] = t35;
        p[THEME_CLR_BORDER_STRONG] = ink;
        p[THEME_CLR_TEXT_PRIMARY] = p[THEME_CLR_TEXT_LYRICS] = p[THEME_CLR_KEY_TEXT] = p[THEME_CLR_INPUT_CURSOR] = ink;
        p[THEME_CLR_TEXT_SECONDARY] = p[THEME_CLR_TEXT_MUTED] = p[THEME_CLR_INPUT_PLACEHOLDER] = p[THEME_CLR_FOLDER_ICON] = mid;
        p[THEME_CLR_TEXT_FOOTNOTE] = p[THEME_CLR_TEXT_HINT] = mid;
        p[THEME_CLR_TEXT_DISABLED] = t35;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = ink;
        p[THEME_CLR_ON_ACCENT] = bg;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = p[THEME_CLR_WIDGET_PRIMARY] = p[THEME_CLR_PAGE_DOT_ACTIVE] = ink;
        p[THEME_CLR_CONTROL_TRACK] = p[THEME_CLR_CONTROL_TRACK_STRONG] = p[THEME_CLR_WIDGET_TRACK] = p[THEME_CLR_PAGE_DOT_INACTIVE] = t25;
        p[THEME_CLR_SWITCH_ON] = ink;
        p[THEME_CLR_SWITCH_OFF] = t35;
        p[THEME_CLR_SWITCH_KNOB] = bg;
        p[THEME_CLR_ACTION_SURFACE] = ink;
        p[THEME_CLR_ON_ACTION] = bg;
        p[THEME_CLR_SIGNAL_ACTIVE] = ink;
        p[THEME_CLR_SIGNAL_INACTIVE] = mid;
        p[THEME_CLR_GRABBER] = mid;
        p[THEME_CLR_DOT_GRID] = t12;
        p[THEME_CLR_STATUS_SUCCESS] = p[THEME_CLR_STATUS_INFO] = ink;
        p[THEME_CLR_STATUS_WARNING] = p[THEME_CLR_STATUS_DANGER] = p[THEME_CLR_STATUS_DANGER_STRONG] = ink;
        p[THEME_CLR_DANGER_SURFACE] = p[THEME_CLR_DANGER_BUTTON_SURFACE] = p[THEME_CLR_DANGER_PANEL_SURFACE] = p[THEME_CLR_DANGER_DIALOG] = t12;
        p[THEME_CLR_DANGER_SURFACE_PRESSED] = t25;
        p[THEME_CLR_EQ_ZERO] = p[THEME_CLR_EQ_READONLY] = mid;
        p[THEME_CLR_EQ_SLOT] = t12;
        p[THEME_CLR_EQ_FADER] = ink;
        p[THEME_CLR_EQ_CHIP] = bg;
        p[THEME_CLR_EQ_FADER_DISABLED] = p[THEME_CLR_EQ_CAP_DISABLED] = t35;
        p[THEME_CLR_WEATHER_SUN] = p[THEME_CLR_WEATHER_MOON] = p[THEME_CLR_WEATHER_RAIN] = ink;
        p[THEME_CLR_WEATHER_BORDER] = t35;
        p[THEME_CLR_TOAST_SURFACE] = bg;
        p[THEME_CLR_TOAST_BORDER] = ink;
        p[THEME_CLR_TOAST_ORB] = mid;
        p[THEME_CLR_VOLUME_TRACK] = t25;
        p[THEME_CLR_VOLUME_BADGE] = bg;
        p[THEME_CLR_VOLUME_TICK_MAJOR] = p[THEME_CLR_VOLUME_DIGITS] = ink;
        p[THEME_CLR_VOLUME_TICK_MINOR] = p[THEME_CLR_VOLUME_CAPTION] = mid;
        p[THEME_CLR_ORBIT_PRESSED] = t35;
        p[THEME_CLR_ORBIT_SHADOW] = t25;
        p[THEME_CLR_ORBIT_POINTER] = ink;
        p[THEME_CLR_ORBIT_HUB] = bg;
    }
}

/* ---- settings ----------------------------------------------------------------------------------------------------- */
static const char *BACKLIGHTS[] = { "White", "Grey", "Amber" };
static void backlight_changed(int v) {
    (void)v;
    theme_reload_or_revert("classic_backlight");
}
static const setting_t ROWS[] = {
    { "Backlight", ST_CYCLER, "classic_backlight", 0, 0, 0, BACKLIGHTS, 3, NULL, backlight_changed, 0,
      "Graphite: the LCD backlight colour in Light. Dark is always ink on black.", NULL },
    { "Spectrum bars", ST_TOGGLE, "classic_bars", 0, 1, 1, NULL, 0, NULL, graphite_bars_changed, 1,
      "Graphite: decorative bars on Now Playing. Off shows the track's format instead.", NULL },
};
static const char *const HIDES[] = { "np_style", "qs_style", "Accent Colour", "Music Screen", NULL };       /* one ink, one Music layout */

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_graphite = {
    .id = 15, .place = 120, .cfg = "classic_",              /* the keys keep the name it had while it was made */
    .def = { .name = "Graphite", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP,
             .fixed_accent = 1, .kit = &graphite_kit, .font = {
        F(UI_10) = &font_graphite_12, F(UI_12) = &font_graphite_12, F(UI_14) = &font_graphite_14, F(UI_16) = &font_graphite_16,
        F(UI_18) = &font_graphite_18, F(UI_20) = &font_graphite_20, F(UI_22) = &font_graphite_22, F(UI_24) = &font_graphite_24,
        F(UI_28) = &font_graphite_28, F(UI_32) = &font_graphite_32, F(USER_14) = &font_graphite_14, F(USER_16) = &font_graphite_16,
        F(USER_18) = &font_graphite_18, F(USER_20) = &font_graphite_20, F(HEADER) = &font_graphite_18, F(HEADER_SM) = &font_graphite_16,
        F(CLOCK) = &font_graphite_64, F(SAVER_CLOCK) = &font_graphite_64, F(DATE) = &font_graphite_16, F(MUSIC_TITLE) = &font_graphite_22,
        F(MUSIC_ARTIST) = &font_graphite_20, F(MUSIC_ALBUM) = &font_graphite_16, F(UI_8) = &font_graphite_12, F(UI_26) = &font_graphite_24,
        F(UI_30) = &font_graphite_28, F(UI_34) = &font_graphite_32, F(UI_36) = &font_graphite_32, F(UI_38) = &font_graphite_32,
        F(UI_40) = &font_graphite_32, F(UI_42) = &font_graphite_32, F(UI_44) = &font_graphite_32, F(UI_46) = &font_graphite_32,
        F(UI_48) = &font_graphite_32 } },
    .pal = g_pal, .palettes = palettes, .one_ink = 1,
    .column = &graphite_column, .volume_bar = graphite_volume_bar,
    .np = { .menu = 1, .up_home = 1, .layout = graphite_np_layout, .track = graphite_np_track },
    .saver = { .create = graphite_saver_create, .tick = graphite_saver_tick, .track = graphite_saver_track },
    .splash = { .build = graphite_splash_build, .frame = graphite_splash_frame },
    .framed = 1, .pixels = 1, .own_names = 1, .space_key = "SPC", .lyrics_font = THEME_FONT_UI_24,
    .saver_clock = &font_graphite_64, .eq = THEME_EQ_DITHER, .qs_cfg = "classic_qs_items",
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .hides = HIDES,
    .howto_menu = "Home is the main menu: scroll the list and tap a row. Shortcuts has your shortcuts and all apps.",
};
