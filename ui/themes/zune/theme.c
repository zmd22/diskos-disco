/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Zune, after Microsoft's player: words instead of boxes, pure black, one hot accent. Its screens are the shared ones laid out by its
 * pivot (theme_module.h), and Home, lock screen, Quick Settings, volume, messages, start and the accent page of its own. */
#include "themes/zune/zune.h"
#include "config.h"
#include "saver_style.h"
#include "screens.h"
#include "theme_kit.h"
#include "theme_module.h"
#include "ui.h"
#include <string.h>
extern const lv_font_t font_zune_light_18, font_zune_light_21, font_zune_light_24, font_zune_light_28, font_zune_light_32, font_zune_light_40,
    font_zune_light_46, font_zune_light_50, font_zune_light_72, font_zune_light_88, font_zune_light_96, font_zune_regular_12,
    font_zune_regular_13, font_zune_regular_14, font_zune_regular_15, font_zune_regular_16, font_zune_regular_17, font_zune_regular_19,
    font_zune_semibold_11, font_zune_semibold_22, font_zune_semibold_24;

/* ---- colours ------------------------------------------------------------------------------------------------------ */
/* Pure black, white type, one hot accent (magenta by default; cfg zune_accent overrides). Hierarchy comes from
 * size and opacity, so surfaces stay near-black and the accent marks only what is live or selected. */
static uint32_t g_pal[2][THEME_CLR_COUNT];
static void palettes(void) {
    uint32_t acc = (uint32_t)cfg_get_int("zune_accent", 0xEC008C);
    for (int v = 0; v < 2; v++) {
        uint32_t *p = g_pal[v];
        memcpy(p, theme_ring_palette(v), sizeof g_pal[v]);
        if (!v) {
            p[THEME_CLR_CANVAS] = 0x000000;
            p[THEME_CLR_SURFACE] = 0x1C1C1F;
            p[THEME_CLR_SURFACE_RAISED] = 0x2A2A2E;
            p[THEME_CLR_CONTROL_TRACK] = 0x2E2E2E;
            p[THEME_CLR_TEXT_PRIMARY] = 0xFFFFFF;
            p[THEME_CLR_TEXT_SECONDARY] = 0xADADAD;
            p[THEME_CLR_TEXT_MUTED] = 0xADADAD;
            p[THEME_CLR_TEXT_LYRICS] = 0xFFFFFF;
            p[THEME_CLR_TEXT_DISABLED] = 0x4A4A4A;
            p[THEME_CLR_ON_ACCENT] = 0xFFFFFF;
        } else {
            p[THEME_CLR_CANVAS] = 0xFFFFFF;
            p[THEME_CLR_SURFACE] = 0xF0F0F0;
            p[THEME_CLR_SURFACE_RAISED] = 0xE4E4E4;
            p[THEME_CLR_CONTROL_TRACK] = 0xD6D6D6;
            p[THEME_CLR_TEXT_PRIMARY] = 0x000000;
            p[THEME_CLR_TEXT_SECONDARY] = 0x595959;
            p[THEME_CLR_TEXT_MUTED] = 0x595959;
            p[THEME_CLR_TEXT_LYRICS] = 0x000000;
            p[THEME_CLR_TEXT_DISABLED] = 0xB4B4B4;
            p[THEME_CLR_ON_ACCENT] = 0xFFFFFF;
        }
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = acc;
        p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_WIDGET_PRIMARY] = p[THEME_CLR_PAGE_DOT_ACTIVE] = acc;
    }
}

/* ---- settings ----------------------------------------------------------------------------------------------------- */
static void icon_changed(int v) {
    (void)v;
    zmain_refresh();
}
static const char *const LOCK[] = { "Album Art", "Clock Only" };                 /* Figma 78 */
static const char *const LOCK_D[] = { "The cover, time and song while music plays.", "Always the big clock." };
static const char *const TINT[] = { "White", "All Accent", "Minutes", "Colon", "Hours" };
static const setting_t ROWS[] = {
    { "Main icon", ST_CHOICE, "zune_main", 0, 0, 0, zmain_names, ZMAIN_COUNT, NULL, icon_changed, ZMAIN_UPNEXT, "Tap the edge icon on the main menu.", NULL },
    { "Main icon double-tap", ST_CHOICE, "zune_double", 0, 0, 0, zmain_names, ZMAIN_COUNT, NULL, NULL, ZMAIN_SEARCH, "Double-tap the main icon for this shortcut.", NULL },
    { "Main icon hold", ST_CHOICE, "zune_hold", 0, 0, 0, zmain_names, ZMAIN_COUNT, NULL, NULL, ZMAIN_MUSIC, "Hold the main icon for this shortcut.", NULL },
    { "Menu hold", ST_CYCLER, "zune_nav_hold", 0, 0, 0, OPT_NAV_ACTION, DISCO_NAV_COUNT, NULL, NULL, DISCO_NAV_MUSIC, "Hold a row on the Zune main menu. Shuffle! starts the whole library.", NULL },
    { "Lock Screen", ST_CYCLER, "zlock_src", 0, 0, 0, LOCK, 2, NULL, NULL, 0, "What the lock screen shows while music plays.", LOCK_D },
    { "Clock Accent", ST_CYCLER, "zlock_tint", 0, 0, 0, TINT, 5, NULL, NULL, 4, "Which part of the lock-screen clock takes the accent colour.", NULL },
};
static const char *const BESIDE[] = { "disco_nav_hold", "disco_nav_hold", "disco_nav_hold", "disco_nav_hold", SAVER_STYLE_KEY, SAVER_STYLE_KEY };
static const char *const HIDES[] = { "np_style", "disco_qs_style", NULL };

/* ---- the theme ---------------------------------------------------------------------------------------------------- */
/* No button rings at all - its type and the accent carry everything. Ring's pass used to put a 2 px accent ring
 * on any 28-120 px tap target it met (stock pages, links, hit areas), the stray "outline" on some taps. */
static void style(lv_obj_t *o, kit_role_t role) {
    if (role == KIT_TITLE) {
        lv_obj_set_style_border_width(o, 0, 0);
        lv_obj_set_style_outline_width(o, 0, 0);
    }
    if (!lv_obj_has_flag(o, LV_OBJ_FLAG_CLICKABLE)) return;
    lv_obj_set_style_shadow_width(o, 0, 0);
    lv_obj_set_style_outline_width(o, 0, LV_STATE_ANY);
}
static const theme_kit_t kit = { .id = "zune", .header = zune_pivot, .style = style, .home_build = zhome_create };
#define P(face) [PIVOT_##face]
static const lv_font_t *const FACES[PIVOT_FACES] = {
    P(SEMIBOLD_11) = &font_zune_semibold_11, P(SEMIBOLD_22) = &font_zune_semibold_22, P(REGULAR_12) = &font_zune_regular_12,
    P(REGULAR_13) = &font_zune_regular_13, P(REGULAR_14) = &font_zune_regular_14, P(REGULAR_15) = &font_zune_regular_15,
    P(REGULAR_16) = &font_zune_regular_16, P(REGULAR_17) = &font_zune_regular_17, P(REGULAR_19) = &font_zune_regular_19,
    P(LIGHT_18) = &font_zune_light_18, P(LIGHT_21) = &font_zune_light_21, P(LIGHT_24) = &font_zune_light_24,
    P(LIGHT_28) = &font_zune_light_28, P(LIGHT_32) = &font_zune_light_32, P(LIGHT_40) = &font_zune_light_40,
    P(LIGHT_50) = &font_zune_light_50, P(LIGHT_72) = &font_zune_light_72, P(LIGHT_96) = &font_zune_light_96,
};
static const theme_pivot_t words = {
    .face = FACES, .title = zune_pivot, .status = zune_status, .status_now = zune_status_refresh, .status_entering = zune_status_entering, .rim = zune_rim,
    .empty = zune_empty, .confirm = zune_confirm, .confirm_open = zune_confirm_open, .scan = zune_scan_show, .back = zune_overlay_back,
    .close = zune_overlays_close, .retype = zune_retype, .toast = zune_toast, .inset = zune_curve_inset,
    .dial = { .build = zdial_build, .wraps = zdial_wrap_next, .colour = zdial_set_color, .text = zdial_set_text, .sub = zdial_set_sub,
              .icon = zdial_set_icon, .bottom = zdial_set_bottom },
    .tick = zune_ui_tick, .home_start = zhome_focus_now_playing, .lock_shown = zsaver_set_visible, .from_cover = zcp_from_cover,
    .sleep_key = "zune_sleep_min",
};
#define F(role) [THEME_FONT_##role]
const theme_module_t theme_zune = {
    .id = 13, .place = 90, .cfg = "zune",                   /* and zlock_, its lock screen's */
    .def = { .name = "Zune", .texture = THEME_TEX_NONE, .title_case = THEME_CASE_LOWER, .kit = &kit, .font = {
        F(UI_10) = &font_zune_regular_14, F(UI_12) = &font_zune_regular_16, F(UI_14) = &font_zune_regular_16,
        F(UI_16) = &font_zune_regular_17, F(UI_18) = &font_zune_light_18, F(UI_20) = &font_zune_regular_19,
        F(UI_22) = &font_zune_light_21, F(UI_24) = &font_zune_light_24, F(UI_28) = &font_zune_light_32,
        F(UI_32) = &font_zune_light_32, F(UI_46) = &font_zune_light_46, F(USER_14) = &font_zune_regular_16,
        F(USER_16) = &font_zune_regular_17, F(USER_18) = &font_zune_light_18, F(USER_20) = &font_zune_light_21,
        F(HEADER) = &font_zune_light_32, F(HEADER_SM) = &font_zune_light_24, F(CLOCK) = &font_zune_light_88,
        F(SAVER_CLOCK) = &font_zune_light_88, F(DATE) = &font_zune_regular_16, F(MUSIC_TITLE) = &font_zune_semibold_24,
        F(MUSIC_ARTIST) = &font_zune_regular_19, F(MUSIC_ALBUM) = &font_zune_regular_14 } },
    .pal = g_pal, .palettes = palettes, .pivot = &words, .bare_type = 1, .ringlike = 1,
    .qs = { .create = zqs_create, .build = zqs_build, .paint = zqs_paint, .shown = zqs_shown, .button = zqs_button }, .qs_cfg = "zune_qs_items",
    .accent = { .create = zcp_create, .open = zcp_open },
    .volume_dress = zvol_dress, .volume_level = zvol_level,
    .saver = { .create = zsaver_create, .tick = zsaver_tick, .track = zsaver_set_track },
    .splash = { .build = zsplash_build, .frame = zsplash_frame, .dark_cover = 1 },
    .settings = ROWS, .nsettings = sizeof ROWS / sizeof *ROWS, .rows_beside = BESIDE, .hides = HIDES,
    .howto_menu = "Main menu: drag the list and tap an item. Tap, double-tap or hold the edge icon for your shortcuts. Set them in Display > Menus & gestures > Gestures.",
};
