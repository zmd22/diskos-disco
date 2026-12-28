/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Blink, all of it but its screens (blink.c): what the rest of Disco asks a theme for (theme_module.h). */
#include "themes/blink/blink.h"
#include "config.h"
#include "onboarding.h"
#include "theme_kit.h"
#include "theme_module.h"
#include <stdlib.h>
#include <string.h>

extern const theme_kit_t theme_kit_dunkel;
LV_FONT_DECLARE(font_blink_16) LV_FONT_DECLARE(font_blink_17) LV_FONT_DECLARE(font_blink_19) LV_FONT_DECLARE(font_blink_21)
LV_FONT_DECLARE(font_blink_23) LV_FONT_DECLARE(font_blink_28) LV_FONT_DECLARE(font_blink_33) LV_FONT_DECLARE(font_blink_40)
LV_FONT_DECLARE(font_blink_84) LV_FONT_DECLARE(font_dunkel_icons_26) LV_FONT_DECLARE(font_dunkel_icons_40) LV_FONT_DECLARE(font_simple_icons_80)

/* ---- colours ------------------------------------------------------------------------------------------------------ */
/* Blink: a dark green-black mouth with white type, a coral tongue as the accent, and one skin out of these. The skin is
 * light enough for ink-coloured text (4.5:1 or better) and only appears where blink.c paints it. */
static const struct {
    int hue;                                        /* the cover hue it stands for, degrees; -1 = a cover without colour */
    uint32_t skin, lid;
} SKINS[] = {
    { 110, 0x6CCB5F, 0x4FAF45 },                    /* first: also what shows with no song */
    { 2,   0xF7857A, 0xD9655B },
    { 28,  0xFF9A3D, 0xE07F22 },
    { 50,  0xFFD43B, 0xE3B41C },
    { 172, 0x4CC9BE, 0x34A99F },
    { 208, 0x74BDF5, 0x529CD8 },
    { 262, 0xB79CF5, 0x977ADB },
    { 325, 0xF58FB0, 0xD96F93 },
    { -1,  0xC5CDC6, 0xA5AFA7 },
};
static int g_skin;
void blink_skin(uint32_t *skin, uint32_t *lid) {
    *skin = SKINS[g_skin].skin;
    *lid = SKINS[g_skin].lid;
}
static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = g_pal[v];
        memcpy(p, theme_default_dark(), sizeof g_pal[v]);
        p[THEME_CLR_SCRIM] = p[THEME_CLR_IMAGE_TINT] = 0x000000;
        p[THEME_CLR_CANVAS] = p[THEME_CLR_SURFACE] = 0x12251A;
        p[THEME_CLR_DECOR_1] = SKINS[0].skin;             /* Settings > Theme shows it */
        p[THEME_CLR_SURFACE_RAISED] = p[THEME_CLR_ART_PLACEHOLDER] = p[THEME_CLR_KEY_SURFACE] = 0x203A2B;
        p[THEME_CLR_SURFACE_STRONG] = p[THEME_CLR_RAISED_PRESSED] = 0x2E4F3C;
        p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = p[THEME_CLR_SURFACE_PRESSED] = 0x2E4F3C;
        p[THEME_CLR_BORDER] = p[THEME_CLR_TEXT_SEPARATOR] = 0x2A4635;
        p[THEME_CLR_BORDER_STRONG] = 0x4C6B58;
        p[THEME_CLR_TEXT_PRIMARY] = 0xFFFFFF;
        p[THEME_CLR_TEXT_SECONDARY] = 0xCDE0D1;
        p[THEME_CLR_TEXT_MUTED] = p[THEME_CLR_TEXT_FOOTNOTE] = 0xB9D0BE;
        p[THEME_CLR_TEXT_HINT] = p[THEME_CLR_INPUT_PLACEHOLDER] = 0x8FAA96;
        p[THEME_CLR_TEXT_DISABLED] = 0x66806D;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = 0xFF6A4D;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_WIDGET_PRIMARY] = p[THEME_CLR_INPUT_CURSOR] = p[THEME_CLR_ACTION_SURFACE] = 0xFF6A4D;
        p[THEME_CLR_CONTROL_KNOB] = p[THEME_CLR_SWITCH_KNOB] = 0xFFFFFF;
        p[THEME_CLR_CONTROL_TRACK] = p[THEME_CLR_SWITCH_OFF] = p[THEME_CLR_WIDGET_TRACK] = 0x3B5443;
        p[THEME_CLR_CONTROL_TRACK_STRONG] = 0x4C6B58;
        p[THEME_CLR_CONTROL_FILL_MUTED] = 0xB4CDB9;
        p[THEME_CLR_GRABBER] = p[THEME_CLR_PAGE_DOT_INACTIVE] = 0x4C6B58;
        p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_SIGNAL_ACTIVE] = 0xFF6A4D;
        p[THEME_CLR_KEY_SELECTED] = p[THEME_CLR_KEY_PRESSED] = 0x4C6B58;
        p[THEME_CLR_ON_ACTION] = p[THEME_CLR_ON_ACCENT] = 0x12251A;
        p[THEME_CLR_TOAST_SURFACE] = p[THEME_CLR_TOAST_BORDER] = 0x2E4F3C;
        p[THEME_CLR_STATUS_INFO] = 0x9FD0FF;
        p[THEME_CLR_STATUS_SUCCESS] = 0x8FE38A;
        p[THEME_CLR_STATUS_DANGER] = p[THEME_CLR_STATUS_DANGER_STRONG] = 0xFFA08C;
        p[THEME_CLR_STATUS_WARNING] = 0xFFD43B;
    }
}
/* the skin the cover asks for; 1 if it is another one than now. The tongue's own colour stands for "no song" */
static int cover_colour(uint32_t rgb) {
    int h = rgb == g_pal[0][THEME_CLR_ACCENT_PRIMARY] ? SKINS[0].hue : theme_rgb_hue(rgb), best = 0, dist = 999;
    for (int i = 0; i < (int)(sizeof SKINS / sizeof SKINS[0]); i++) {
        int k = h < 0 || SKINS[i].hue < 0 ? h == SKINS[i].hue ? 0 : 999 : abs(h - SKINS[i].hue);
        if (k > 180 && k < 360) k = 360 - k;
        if (k < dist) {
            dist = k;
            best = i;
        }
    }
    if (best == g_skin) return 0;
    g_skin = best;
    return 1;
}

/* ---- settings and words ------------------------------------------------------------------------------------------- */
static const setting_t ROWS[] = {
    { "Blinking", ST_TOGGLE, "blink_blinks", 0, 1, 1, NULL, 0, NULL, own_theme_changed, 1,
      "The eyes blink and look around while music plays. Off: they stay still and use a little less battery.", NULL },
    { "Cover in the eyes", ST_TOGGLE, "blink_cover", 0, 1, 1, NULL, 0, NULL, own_theme_changed, 1,
      "Both pupils show the cover. Off: plain dark pupils.", NULL },
};
static const char *const HIDES[] = { "disco_times", "disco_title_hold", NULL };
static const char *hint(int id) {
    if (id == HINT_VOLUME) return "Drag up or down for volume. Tap to close.";
    if (id == HINT_BRIGHTNESS) return "Drag the line under the teeth for brightness.";
    if (id == HINT_MUSIC_GESTURES) return "Tap the mouth to play or pause. Tap the right eye for the next song, the left one for the previous.";
    if (id == HINT_SEEK) return "Drag the tongue to move in the song.";
    if (id == HINT_CLOCK) return "Tap the clock for the weather.";
    if (id == HINT_MUSIC) return "Hold the mouth for track options.";
    return NULL;
}

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
#define F(role) [THEME_FONT_##role]
static const lv_font_t *const NAMES[7] = { &font_blink_28, &font_blink_28, &font_blink_23, &font_blink_21, &font_blink_19, &font_blink_17, &font_blink_16 };
const theme_module_t theme_blink = {
    .id = 18, .place = 30, .base = THEME_PRESET_DUNKEL, .cfg = "blink_", .cfg_app = "bk_app",
    .def = { .name = "Blink", .traits = 1u << THEME_TRAIT_FLAT_LISTS, .texture = THEME_TEX_NONE, .title_case = THEME_CASE_KEEP, .kit = &theme_kit_dunkel, .font = {
        F(UI_10) = &font_blink_16, F(UI_12) = &font_blink_16, F(UI_14) = &font_blink_17, F(UI_16) = &font_blink_19,
        F(UI_18) = &font_blink_19, F(UI_20) = &font_blink_23, F(UI_22) = &font_blink_23, F(UI_24) = &font_blink_28,
        F(UI_26) = &font_blink_28, F(UI_28) = &font_blink_33, F(UI_30) = &font_blink_33, F(UI_32) = &font_blink_33,
        F(UI_34) = &font_blink_40, F(UI_36) = &font_blink_40, F(UI_40) = &font_blink_40, F(UI_48) = &font_blink_40,
        F(USER_14) = &font_blink_17, F(USER_16) = &font_blink_19, F(USER_18) = &font_blink_21, F(USER_20) = &font_blink_23,
        F(HEADER) = &font_blink_28, F(HEADER_SM) = &font_blink_23, F(MUSIC_TITLE) = &font_blink_33, F(MUSIC_ARTIST) = &font_blink_21,
        F(MUSIC_ALBUM) = &font_blink_19, F(QS_BOLD_16) = &font_blink_19, F(QS_BOLD_18) = &font_blink_19,
        F(QS_BOLD_22) = &font_blink_23, F(QS_ICON_28) = &font_dunkel_icons_26, F(QS_ICON_36) = &font_dunkel_icons_40,
        F(LAUNCHER_ICON_80) = &font_simple_icons_80 } },
    .pal = g_pal, .palettes = palettes, .cover_colour = cover_colour, .fixed_accent = 1, .repaints = 1, .dot = THEME_CLR_DECOR_1,
    .own = &blink_own,
    .menu = { .top = 104, .head = 4, .plain = 1, .song_on_accent = 1 },     /* the eyes are above, looking at the rows; the song sits on the tongue */
    .no_grabber = 1,                                                        /* the lip says it can be pulled */
    .thumb_accent = 1, .title_low = 90, .page_top = 92, .eq = THEME_EQ_EYES,
    .saver_clock = &font_blink_84, .names = NAMES,
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .hides = HIDES,
    .hint = hint, .play_hint_first = 1,                                     /* there is no play button */
    .no_light = "Blink takes its skin colour from the cover",
    .no_light_long = "Blink takes its skin colour from the cover.\nLight/Dark is unavailable in this theme.",
    .howto_menu = "Tap the mouth to play or pause, an eye to skip. Swipe up for the menu; tap a row to open it.",
};
