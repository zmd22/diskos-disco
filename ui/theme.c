/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* theme.c - the theme presets and the active theme: palettes, colour and font roles, and the custom theme file. */
#include "theme.h"
#include "own_theme.h"
#include "theme_kit.h"
#include "screens.h"   /* ui_font_cjk: the CJK-capable user-text chains (built in ui.c) */
#include "config.h"
#include "i18n.h"
#include "theme_model.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <stdlib.h>
#include "lvgl/src/themes/lv_theme_private.h"   /* lv_theme_t layout: our overlay copies the base theme */

LV_FONT_DECLARE(font_inter_bold_16)
LV_FONT_DECLARE(font_inter_bold_18)
LV_FONT_DECLARE(font_inter_bold_22)
LV_FONT_DECLARE(font_icons_20)
LV_FONT_DECLARE(font_icons_28)
/* "something" faces (SIL OFL 1.1, texts in licenses/): IBM Plex Mono SemiBold/Bold converted as "diskos_mono"
 * (the licence reserves the name "Plex"), and Doto (weight 700, square dots) as "diskos_dot" */
LV_FONT_DECLARE(diskos_mono_14)
LV_FONT_DECLARE(diskos_mono_16)
LV_FONT_DECLARE(diskos_mono_18)
LV_FONT_DECLARE(diskos_mono_20)
LV_FONT_DECLARE(diskos_mono_24)
LV_FONT_DECLARE(diskos_mono_bold_12)
LV_FONT_DECLARE(diskos_dot_18)
LV_FONT_DECLARE(diskos_dot_28)

static const uint32_t DEFAULT_DARK[THEME_CLR_COUNT] = {
    [THEME_CLR_CANVAS]                 = 0x000000,
    [THEME_CLR_SCRIM]                  = 0x000000,
    [THEME_CLR_IMAGE_TINT]             = 0x000000,
    [THEME_CLR_SURFACE]                = 0x1C1C1E,
    [THEME_CLR_SURFACE_RAISED]         = 0x2C2C2E,
    [THEME_CLR_SURFACE_STRONG]         = 0x3A3A3C,
    [THEME_CLR_SURFACE_SELECTED]       = 0x242426,
    [THEME_CLR_ART_PLACEHOLDER]        = 0x1C1C1E,
    [THEME_CLR_LIST_PRESSED]           = 0x1C1C1E,
    [THEME_CLR_SURFACE_PRESSED]        = 0x2C2C2E,
    [THEME_CLR_RAISED_PRESSED]         = 0x3A3A3C,
    [THEME_CLR_BORDER]                 = 0x2C2C2E,
    [THEME_CLR_BORDER_STRONG]          = 0x3A3A3C,
    [THEME_CLR_OUTLINE_BRIGHT]         = 0xFFFFFF,
    [THEME_CLR_CONNECTED_SURFACE]      = 0x0A2A4A,
    [THEME_CLR_CONTROL_TRACK]          = 0x2C2C2E,
    [THEME_CLR_CONTROL_TRACK_STRONG]   = 0x3A3A3C,
    [THEME_CLR_CONTROL_FILL]           = 0xFFFFFF,
    [THEME_CLR_CONTROL_KNOB]           = 0xFFFFFF,
    [THEME_CLR_CONTROL_FILL_MUTED]     = 0x8E8E93,
    [THEME_CLR_ON_CONTROL]             = 0x3A3A3C,
    [THEME_CLR_CONTROL_OFF]            = 0x3A3A3C,
    [THEME_CLR_GRABBER]                = 0x5A5A5E,
    [THEME_CLR_PAGE_DOT_ACTIVE]        = 0xFFFFFF,
    [THEME_CLR_PAGE_DOT_INACTIVE]      = 0x48484A,
    [THEME_CLR_PAGE_DOT_DIM]           = 0x2C2C2E,
    [THEME_CLR_KEY_SURFACE]            = 0x202022,
    [THEME_CLR_KEY_SELECTED]           = 0x425A78,
    [THEME_CLR_KEY_TEXT]               = 0xF0F0F0,
    [THEME_CLR_KEY_PRESSED]            = 0x3A3A3C,
    [THEME_CLR_SWITCH_OFF]             = 0xE0E0E0,
    [THEME_CLR_SWITCH_ON]              = 0x2196F3,
    [THEME_CLR_SWITCH_KNOB]            = 0xFFFFFF,
    [THEME_CLR_INPUT_CURSOR]           = 0x212121,
    [THEME_CLR_INPUT_PLACEHOLDER]      = 0xBDBDBD,
    [THEME_CLR_ACTION_SURFACE]         = 0x2196F3,
    [THEME_CLR_ON_ACTION]              = 0xFFFFFF,
    [THEME_CLR_ACTION_SHADOW]          = 0x9E9E9E,
    [THEME_CLR_WIDGET_PRIMARY]         = 0x2196F3,
    [THEME_CLR_WIDGET_TRACK]           = 0xE0E0E0,
    [THEME_CLR_SIGNAL_ACTIVE]          = 0xFFFFFF,
    [THEME_CLR_SIGNAL_INACTIVE]        = 0x3A3A3C,
    [THEME_CLR_ART_WALL_FRONT]         = 0x2C2C2E,
    [THEME_CLR_ART_WALL_SIDE]          = 0x1E1E20,
    [THEME_CLR_DOT_GRID]               = 0x000000,
    [THEME_CLR_DECOR_1]               = 0x000000,
    [THEME_CLR_DECOR_2]               = 0x000000,
    [THEME_CLR_TEXT_PRIMARY]           = 0xFFFFFF,
    [THEME_CLR_TEXT_SECONDARY]         = 0xC7C7CC,
    [THEME_CLR_TEXT_MUTED]             = 0x8E8E93,
    [THEME_CLR_TEXT_DISABLED]          = 0x636366,
    [THEME_CLR_TEXT_FOOTNOTE]          = 0x6E6E73,
    [THEME_CLR_TEXT_LYRICS]            = 0xE5E5EA,
    [THEME_CLR_TEXT_SEPARATOR]         = 0x2C2C2E,
    [THEME_CLR_TEXT_HINT]              = 0x48484A,
    [THEME_CLR_ON_ACCENT]              = 0xFFFFFF,
    [THEME_CLR_ACCENT_PRIMARY]         = 0xFF375F,
    [THEME_CLR_ACCENT_EMPHASIS]        = 0xF23260,
    [THEME_CLR_ACCENT_IDLE]            = 0xC4C6CB,
    [THEME_CLR_STATUS_INFO]            = 0x0A84FF,
    [THEME_CLR_STATUS_SUCCESS]         = 0x34C759,
    [THEME_CLR_STATUS_DANGER]          = 0xFF453A,
    [THEME_CLR_STATUS_DANGER_STRONG]   = 0xFF6961,
    [THEME_CLR_STATUS_WARNING]         = 0xFF5E5B,
    [THEME_CLR_FOLDER_ICON]            = 0xE5C158,
    [THEME_CLR_DANGER_SURFACE]         = 0x2A1416,
    [THEME_CLR_DANGER_SURFACE_PRESSED] = 0x3A1C1E,
    [THEME_CLR_DANGER_BUTTON_SURFACE]  = 0x3A1416,
    [THEME_CLR_DANGER_PANEL_SURFACE]   = 0x3A1417,
    [THEME_CLR_FIXED_LASTFM]           = 0xD51007,
    [THEME_CLR_FIXED_ON_LASTFM]        = 0xFFFFFF,
    [THEME_CLR_FIXED_QR_DARK]          = 0x000000,
    [THEME_CLR_FIXED_QR_LIGHT]         = 0xFFFFFF,
    [THEME_CLR_FIXED_DEBUG_TOUCH]      = 0x00FF66,
    [THEME_CLR_FIXED_SPLASH_BG]        = 0x07080A,
    [THEME_CLR_FIXED_SPLASH_RING]      = 0x0B0C0F,
    [THEME_CLR_FIXED_SPLASH_1]         = 0xD9DCE2,
    [THEME_CLR_FIXED_SPLASH_2]         = 0x9EA3AD,
    [THEME_CLR_FIXED_SPLASH_WELL]      = 0x0C0D10,
    [THEME_CLR_FIXED_SPLASH_SPINDLE]   = 0x1D1F24,
    [THEME_CLR_FIXED_SPLASH_HUB_LINE]  = 0x787D87,
    [THEME_CLR_FIXED_SPLASH_HOLE]      = 0x050506,
    [THEME_CLR_FIXED_SPLASH_MARK]      = 0x2C3038,
    [THEME_CLR_FIXED_SPLASH_BAND_1]    = 0xFF5D7E,
    [THEME_CLR_FIXED_SPLASH_BAND_2]    = 0xFFC15D,
    [THEME_CLR_FIXED_SPLASH_BAND_3]    = 0x9CF07A,
    [THEME_CLR_FIXED_SPLASH_BAND_4]    = 0x5DC8FF,
    [THEME_CLR_FIXED_SPLASH_BAND_5]    = 0x9A73FF,
    [THEME_CLR_FIXED_SPLASH_BLACK_HI]  = 0x4A4C51,
    [THEME_CLR_FIXED_SPLASH_BLACK_LO]  = 0x232428,
    [THEME_CLR_FIXED_SPLASH_TURQ_HI]   = 0x9FE0E8,
    [THEME_CLR_FIXED_SPLASH_TURQ_LO]   = 0x5AB3BF,
    [THEME_CLR_FIXED_SPLASH_PINK_HI]   = 0xF4C8C8,
    [THEME_CLR_FIXED_SPLASH_PINK_LO]   = 0xDA9CA2,
    [THEME_CLR_FIXED_SPLASH_3]         = 0xF6F2F8,
    [THEME_CLR_FIXED_MEDIA_BLACK] = 0x000000,
    [THEME_CLR_FIXED_MEDIA_WHITE] = 0xFFFFFF,
    [THEME_CLR_FIXED_MEDIA_TRACK] = 0x2C2C2E,
    [THEME_CLR_FIXED_MEDIA_LABEL] = 0x0C0C0E,
    [THEME_CLR_FIXED_MEDIA_HUB] = 0x2A2A2E,
    [THEME_CLR_FIXED_MEDIA_SPINDLE] = 0x2E2A2A,
    [THEME_CLR_FIXED_MEDIA_LYRIC_CURRENT] = 0xF6F6F8,
    [THEME_CLR_FIXED_MEDIA_LYRIC_ADJACENT] = 0xC4C4CA,
    [THEME_CLR_FIXED_MEDIA_HINT] = 0x8E8E93,
    [THEME_CLR_FIXED_MEDIA_TITLE] = 0xE6E6EA,
    [THEME_CLR_FIXED_MEDIA_ARTIST] = 0xC7C7CC,
    [THEME_CLR_VOLUME_TRACK] = 0x46464A,
    [THEME_CLR_VOLUME_BADGE] = 0x141416,
    [THEME_CLR_VOLUME_TICK_MAJOR] = 0xECE8E0,
    [THEME_CLR_VOLUME_TICK_MINOR] = 0x96928B,
    [THEME_CLR_VOLUME_DIGITS] = 0xF8F5EE,
    [THEME_CLR_VOLUME_CAPTION] = 0xB0ACA4,
    [THEME_CLR_PAGE_DOT_QUIET] = 0x5A5A60,
    [THEME_CLR_SAVER_TITLE] = 0xC8C8CD,
    [THEME_CLR_SAVER_SUBTITLE] = 0x78787E,
    [THEME_CLR_SAVER_ARTIST] = 0x68686E,
    [THEME_CLR_SAVER_RING] = 0x222224,
    [THEME_CLR_SAVER_DISC] = 0x28282C,
    [THEME_CLR_EQ_ZERO] = 0xBAB4AA,
    [THEME_CLR_EQ_SLOT] = 0x282624,
    [THEME_CLR_EQ_CAP_DISABLED] = 0x96928B,
    [THEME_CLR_EQ_FADER] = 0xC8C4BC,
    [THEME_CLR_EQ_FADER_DISABLED] = 0xDCD8D0,
    [THEME_CLR_EQ_READONLY] = 0x808084,
    [THEME_CLR_EQ_CHIP] = 0x28282C,
    [THEME_CLR_BOOK_HEARD] = 0x6E6E74,
    [THEME_CLR_WEATHER_SUN] = 0xFFD60A,
    [THEME_CLR_WEATHER_MOON] = 0xA8B4E0,
    [THEME_CLR_WEATHER_RAIN] = 0x64B5F6,
    [THEME_CLR_WEATHER_BORDER] = 0x1E1E20,
    [THEME_CLR_TOAST_SURFACE] = 0x18181A,
    [THEME_CLR_TOAST_BORDER] = 0x38383C,
    [THEME_CLR_TOAST_ORB] = 0x8E897F,
    [THEME_CLR_ORBIT_PRESSED] = 0x2A2927,
    [THEME_CLR_ORBIT_SHADOW] = 0xA8A296,
    [THEME_CLR_ORBIT_POINTER] = 0xC8C4BC,
    [THEME_CLR_ORBIT_HUB] = 0x121214,
    [THEME_CLR_USAGE_GRID] = 0x28282A,
    [THEME_CLR_USAGE_TEXT] = 0xF0F0F5,
    [THEME_CLR_USAGE_AMBER] = 0xFFD60A,
    [THEME_CLR_USAGE_FAINT] = 0x1E1E20,
    [THEME_CLR_QUEUE_DRAG] = 0x3A3A3E,
    [THEME_CLR_QUEUE_HANDLE] = 0x78787E,
    [THEME_CLR_PRIMARY_PRESSED] = 0xC84C12,
    [THEME_CLR_SWITCH_SELECTED] = 0xF3C7AE,
    [THEME_CLR_DANGER_DIALOG] = 0x3A1416,
    [THEME_CLR_POSTER_SUBTITLE] = 0xE6E6EA,
    [THEME_CLR_POSTER_SIDE] = 0xF6F6F8,
    [THEME_CLR_USAGE_CHARGE_BAND] = 0x0F3A1B,
    [THEME_CLR_USAGE_BAND] = 0x2E2E32,
};

/* The default theme's LIGHT variant (Outdoor mode forces it). Every text/control pair passes the contrast rules in
 * tests/release (text >= 4.5:1 on the surfaces it sits on, quiet text/controls >= 3:1). */
static const uint32_t DEFAULT_LIGHT[THEME_CLR_COUNT] = {
    [THEME_CLR_CANVAS]                 = 0xFFFFFF,
    [THEME_CLR_SCRIM]                  = 0x000000,
    [THEME_CLR_IMAGE_TINT]             = 0xFFFFFF,   /* lightens a background image so dark text stays readable */
    [THEME_CLR_SURFACE]                = 0xF2F2F7,
    [THEME_CLR_SURFACE_RAISED]         = 0xE5E5EA,
    [THEME_CLR_SURFACE_STRONG]         = 0xD1D1D6,
    [THEME_CLR_SURFACE_SELECTED]       = 0xE3E9F4,
    [THEME_CLR_ART_PLACEHOLDER]        = 0xE5E5EA,
    [THEME_CLR_LIST_PRESSED]           = 0xE5E5EA,
    [THEME_CLR_SURFACE_PRESSED]        = 0xD1D1D6,
    [THEME_CLR_RAISED_PRESSED]         = 0xC7C7CC,
    [THEME_CLR_BORDER]                 = 0xC7C7CC,
    [THEME_CLR_BORDER_STRONG]          = 0xAEAEB2,
    [THEME_CLR_OUTLINE_BRIGHT]         = 0x000000,
    [THEME_CLR_CONNECTED_SURFACE]      = 0xDCEBFF,
    [THEME_CLR_CONTROL_TRACK]          = 0xD1D1D6,
    [THEME_CLR_CONTROL_TRACK_STRONG]   = 0xC7C7CC,
    [THEME_CLR_CONTROL_FILL]           = 0x3A3A3C,
    [THEME_CLR_CONTROL_KNOB]           = 0x1C1C1E,
    [THEME_CLR_CONTROL_FILL_MUTED]     = 0x6C6C70,
    [THEME_CLR_ON_CONTROL]             = 0xF2F2F7,
    [THEME_CLR_CONTROL_OFF]            = 0xD1D1D6,
    [THEME_CLR_GRABBER]                = 0x7A7A7F,
    [THEME_CLR_PAGE_DOT_ACTIVE]        = 0x1C1C1E,
    [THEME_CLR_PAGE_DOT_INACTIVE]      = 0xAEAEB2,
    [THEME_CLR_PAGE_DOT_DIM]           = 0xC7C7CC,
    [THEME_CLR_KEY_SURFACE]            = 0xF2F2F7,
    [THEME_CLR_KEY_SELECTED]           = 0xB9D2F0,
    [THEME_CLR_KEY_TEXT]               = 0x1C1C1E,
    [THEME_CLR_KEY_PRESSED]            = 0xC7C7CC,
    [THEME_CLR_SWITCH_OFF]             = 0x87878C,
    [THEME_CLR_SWITCH_ON]              = 0xC8184A,
    [THEME_CLR_SWITCH_KNOB]            = 0xFFFFFF,
    [THEME_CLR_INPUT_CURSOR]           = 0x000000,
    [THEME_CLR_INPUT_PLACEHOLDER]      = 0x6C6C70,
    [THEME_CLR_ACTION_SURFACE]         = 0xC8184A,
    [THEME_CLR_ON_ACTION]              = 0xFFFFFF,
    [THEME_CLR_ACTION_SHADOW]          = 0xAEAEB2,
    [THEME_CLR_WIDGET_PRIMARY]         = 0xC8184A,
    [THEME_CLR_WIDGET_TRACK]           = 0xD1D1D6,
    [THEME_CLR_SIGNAL_ACTIVE]          = 0x1C1C1E,
    [THEME_CLR_SIGNAL_INACTIVE]        = 0x7C7C80,
    [THEME_CLR_ART_WALL_FRONT]         = 0xE5E5EA,
    [THEME_CLR_ART_WALL_SIDE]          = 0xD1D1D6,
    [THEME_CLR_DOT_GRID]               = 0xFFFFFF,
    [THEME_CLR_DECOR_1]               = 0xFFFFFF,
    [THEME_CLR_DECOR_2]               = 0xFFFFFF,
    [THEME_CLR_TEXT_PRIMARY]           = 0x000000,
    [THEME_CLR_TEXT_SECONDARY]         = 0x3A3A3C,
    [THEME_CLR_TEXT_MUTED]             = 0x5E5E63,
    [THEME_CLR_TEXT_DISABLED]          = 0x8A8A8F,
    [THEME_CLR_TEXT_FOOTNOTE]          = 0x6C6C70,
    [THEME_CLR_TEXT_LYRICS]            = 0x1C1C1E,
    [THEME_CLR_TEXT_SEPARATOR]         = 0x8A8A8F,
    [THEME_CLR_TEXT_HINT]              = 0x8A8A8F,
    [THEME_CLR_ON_ACCENT]              = 0xFFFFFF,
    [THEME_CLR_ACCENT_PRIMARY]         = 0xC8184A,
    [THEME_CLR_ACCENT_EMPHASIS]        = 0xC0144A,
    [THEME_CLR_ACCENT_IDLE]            = 0x6C6C70,
    [THEME_CLR_STATUS_INFO]            = 0x0059B8,
    [THEME_CLR_STATUS_SUCCESS]         = 0x1B7A34,
    [THEME_CLR_STATUS_DANGER]          = 0xC4121E,
    [THEME_CLR_STATUS_DANGER_STRONG]   = 0xA50E18,
    [THEME_CLR_STATUS_WARNING]         = 0xA93C00,
    [THEME_CLR_FOLDER_ICON]            = 0x8A6400,
    [THEME_CLR_DANGER_SURFACE]         = 0xFDE8EA,
    [THEME_CLR_DANGER_SURFACE_PRESSED] = 0xFADCDF,
    [THEME_CLR_DANGER_BUTTON_SURFACE]  = 0xFAD9DC,
    [THEME_CLR_DANGER_PANEL_SURFACE]   = 0xFDE8EA,
    [THEME_CLR_FIXED_LASTFM]           = 0xD51007,
    [THEME_CLR_FIXED_ON_LASTFM]        = 0xFFFFFF,
    [THEME_CLR_FIXED_QR_DARK]          = 0x000000,
    [THEME_CLR_FIXED_QR_LIGHT]         = 0xFFFFFF,
    [THEME_CLR_FIXED_DEBUG_TOUCH]      = 0x00FF66,
    [THEME_CLR_FIXED_SPLASH_BG]        = 0x07080A,
    [THEME_CLR_FIXED_SPLASH_RING]      = 0x0B0C0F,
    [THEME_CLR_FIXED_SPLASH_1]         = 0xD9DCE2,
    [THEME_CLR_FIXED_SPLASH_2]         = 0x9EA3AD,
    [THEME_CLR_FIXED_SPLASH_WELL]      = 0x0C0D10,
    [THEME_CLR_FIXED_SPLASH_SPINDLE]   = 0x1D1F24,
    [THEME_CLR_FIXED_SPLASH_HUB_LINE]  = 0x787D87,
    [THEME_CLR_FIXED_SPLASH_HOLE]      = 0x050506,
    [THEME_CLR_FIXED_SPLASH_MARK]      = 0x2C3038,
    [THEME_CLR_FIXED_SPLASH_BAND_1]    = 0xFF5D7E,
    [THEME_CLR_FIXED_SPLASH_BAND_2]    = 0xFFC15D,
    [THEME_CLR_FIXED_SPLASH_BAND_3]    = 0x9CF07A,
    [THEME_CLR_FIXED_SPLASH_BAND_4]    = 0x5DC8FF,
    [THEME_CLR_FIXED_SPLASH_BAND_5]    = 0x9A73FF,
    [THEME_CLR_FIXED_SPLASH_BLACK_HI]  = 0x4A4C51,
    [THEME_CLR_FIXED_SPLASH_BLACK_LO]  = 0x232428,
    [THEME_CLR_FIXED_SPLASH_TURQ_HI]   = 0x9FE0E8,
    [THEME_CLR_FIXED_SPLASH_TURQ_LO]   = 0x5AB3BF,
    [THEME_CLR_FIXED_SPLASH_PINK_HI]   = 0xF4C8C8,
    [THEME_CLR_FIXED_SPLASH_PINK_LO]   = 0xDA9CA2,
    [THEME_CLR_FIXED_SPLASH_3]         = 0xF6F2F8,
    [THEME_CLR_FIXED_MEDIA_BLACK] = 0x000000,
    [THEME_CLR_FIXED_MEDIA_WHITE] = 0xFFFFFF,
    [THEME_CLR_FIXED_MEDIA_TRACK] = 0x2C2C2E,
    [THEME_CLR_FIXED_MEDIA_LABEL] = 0x0C0C0E,
    [THEME_CLR_FIXED_MEDIA_HUB] = 0x2A2A2E,
    [THEME_CLR_FIXED_MEDIA_SPINDLE] = 0x2E2A2A,
    [THEME_CLR_FIXED_MEDIA_LYRIC_CURRENT] = 0xF6F6F8,
    [THEME_CLR_FIXED_MEDIA_LYRIC_ADJACENT] = 0xC4C4CA,
    [THEME_CLR_FIXED_MEDIA_HINT] = 0x8E8E93,
    [THEME_CLR_FIXED_MEDIA_TITLE] = 0xE6E6EA,
    [THEME_CLR_FIXED_MEDIA_ARTIST] = 0xC7C7CC,
    [THEME_CLR_VOLUME_TRACK] = 0xC7C7CC,
    [THEME_CLR_VOLUME_BADGE] = 0xF2F2F7,
    [THEME_CLR_VOLUME_TICK_MAJOR] = 0x000000,
    [THEME_CLR_VOLUME_TICK_MINOR] = 0x8A8A8F,
    [THEME_CLR_VOLUME_DIGITS] = 0x000000,
    [THEME_CLR_VOLUME_CAPTION] = 0x3A3A3C,
    [THEME_CLR_PAGE_DOT_QUIET] = 0xAEAEB2,
    [THEME_CLR_SAVER_TITLE] = 0x000000,
    [THEME_CLR_SAVER_SUBTITLE] = 0x3A3A3C,
    [THEME_CLR_SAVER_ARTIST] = 0x5E5E63,
    [THEME_CLR_SAVER_RING] = 0xD1D1D6,
    [THEME_CLR_SAVER_DISC] = 0xE5E5EA,
    [THEME_CLR_EQ_ZERO] = 0xC7C7CC,
    [THEME_CLR_EQ_SLOT] = 0xD1D1D6,
    [THEME_CLR_EQ_CAP_DISABLED] = 0x8A8A8F,
    [THEME_CLR_EQ_FADER] = 0x3A3A3C,
    [THEME_CLR_EQ_FADER_DISABLED] = 0x6C6C70,
    [THEME_CLR_EQ_READONLY] = 0x8A8A8F,
    [THEME_CLR_EQ_CHIP] = 0xE5E5EA,
    [THEME_CLR_BOOK_HEARD] = 0x6C6C70,
    [THEME_CLR_WEATHER_SUN] = 0xA93C00,
    [THEME_CLR_WEATHER_MOON] = 0x3A3A3C,
    [THEME_CLR_WEATHER_RAIN] = 0x0059B8,
    [THEME_CLR_WEATHER_BORDER] = 0xC7C7CC,
    [THEME_CLR_TOAST_SURFACE] = 0xE5E5EA,
    [THEME_CLR_TOAST_BORDER] = 0xC7C7CC,
    [THEME_CLR_TOAST_ORB] = 0x8A8A8F,
    [THEME_CLR_ORBIT_PRESSED] = 0xD1D1D6,
    [THEME_CLR_ORBIT_SHADOW] = 0xAEAEB2,
    [THEME_CLR_ORBIT_POINTER] = 0x7A7A7F,
    [THEME_CLR_ORBIT_HUB] = 0xD1D1D6,
    [THEME_CLR_USAGE_GRID] = 0xC7C7CC,
    [THEME_CLR_USAGE_TEXT] = 0x000000,
    [THEME_CLR_USAGE_AMBER] = 0xA93C00,
    [THEME_CLR_USAGE_FAINT] = 0xC7C7CC,
    [THEME_CLR_QUEUE_DRAG] = 0xE3E9F4,
    [THEME_CLR_QUEUE_HANDLE] = 0x8A8A8F,
    [THEME_CLR_PRIMARY_PRESSED] = 0xC0144A,
    [THEME_CLR_SWITCH_SELECTED] = 0xC8184A,
    [THEME_CLR_DANGER_DIALOG] = 0xFAD9DC,
    [THEME_CLR_POSTER_SUBTITLE] = 0x3A3A3C,
    [THEME_CLR_POSTER_SIDE] = 0x000000,
    [THEME_CLR_USAGE_CHARGE_BAND] = 0x1B7A34,
    [THEME_CLR_USAGE_BAND] = 0xD1D1D6,
};

#include "theme_presets.inc"   /* generated: tools/gen_theme_presets.py */

typedef struct {
    const char *name;
    const uint32_t *dark, *light;
} theme_preset_t;
static uint32_t FORK_RING[2][THEME_CLR_COUNT], FORK_BRAUN[2][THEME_CLR_COUNT], FORK_DISCO[2][THEME_CLR_COUNT], FORK_NULL[2][THEME_CLR_COUNT], FORK_SIMPLE[2][THEME_CLR_COUNT], FORK_DUNKEL[2][THEME_CLR_COUNT], FORK_ZUNE[2][THEME_CLR_COUNT], FORK_TIDE[2][THEME_CLR_COUNT], FORK_BLINK[2][THEME_CLR_COUNT], FORK_PEEK[2][THEME_CLR_COUNT], FORK_ORBIT[2][THEME_CLR_COUNT], FORK_CLASSIC[2][THEME_CLR_COUNT];
/* Sparse slots preserve every shipped theme ID; retired IDs are unavailable. */
static const theme_preset_t PRESETS[THEME_PRESET_COUNT] = {
    THEME_PRESETS_GENERATED
    [THEME_PRESET_RING] = { "Ring", FORK_ORBIT[0], FORK_ORBIT[1] },
    [THEME_PRESET_BRAUN] = { "Braun", FORK_BRAUN[0], FORK_BRAUN[1] },
    [THEME_PRESET_DISCO] = { "Disco", FORK_DISCO[0], FORK_DISCO[1] },
    [THEME_PRESET_NULL] = { "Null", FORK_NULL[0], FORK_NULL[1] },
    [THEME_PRESET_SIMPLE] = { "Squash", FORK_SIMPLE[0], FORK_SIMPLE[1] },
    [THEME_PRESET_DUNKEL] = { "Dunkel", FORK_DUNKEL[0], FORK_DUNKEL[1] },
    [THEME_PRESET_TIDE] = { "Tide", FORK_TIDE[0], FORK_TIDE[1] },
    [THEME_PRESET_BLINK] = { "Blink", FORK_BLINK[0], FORK_BLINK[1] },
    [THEME_PRESET_PEEK] = { "Peek", FORK_PEEK[0], FORK_PEEK[1] },
    [THEME_PRESET_ZUNE] = { "Zune", FORK_ZUNE[0], FORK_ZUNE[1] },
    [THEME_PRESET_CLASSIC] = { "Graphite", FORK_CLASSIC[0], FORK_CLASSIC[1] },
};
_Static_assert(sizeof PRESETS / sizeof PRESETS[0] == THEME_PRESET_COUNT, "THEME_PRESET_COUNT (theme.h) is stale");
const char *const theme_preset_names[THEME_PRESET_COUNT] = { THEME_PRESET_NAMES_GENERATED,
 [THEME_PRESET_RING] = "Ring", [THEME_PRESET_BRAUN] = "Braun", [THEME_PRESET_DISCO] = "Disco", [THEME_PRESET_NULL] = "Null", [THEME_PRESET_SIMPLE] = "Squash", [THEME_PRESET_DUNKEL] = "Dunkel", [THEME_PRESET_TIDE] = "Tide", [THEME_PRESET_BLINK] = "Blink", [THEME_PRESET_PEEK] = "Peek", [THEME_PRESET_ZUNE] = "Zune", [THEME_PRESET_CLASSIC] = "Graphite" };
int theme_preset_available(int preset) {
    return preset >= 0 && preset < THEME_PRESET_COUNT && PRESETS[preset].name != NULL;
}
static int g_preset;
static uint32_t g_custom[2][THEME_CLR_COUNT];      /* the saved custom theme, fixed roles filled from Default */
static int g_custom_on, g_custom_fixed_accent;
static const theme_def_t *g_def;                     /* the active unique theme, NULL = Default / custom */
static unsigned g_traits;
/* the active theme's fonts, as copies whose fallback is the matching international/CJK chain (symbols, accents, CJK):
 * text a face lacks renders in the chain instead of disappearing */
static lv_font_t g_tf[THEME_FONT_COUNT];
static const lv_font_t *g_tfp[THEME_FONT_COUNT];
static int role_px(int role) {
    static const unsigned char PX[THEME_FONT_COUNT] = {
        [THEME_FONT_UI_10] = 10, [THEME_FONT_UI_12] = 12, [THEME_FONT_UI_14] = 14, [THEME_FONT_UI_16] = 16,
        [THEME_FONT_UI_18] = 18, [THEME_FONT_UI_20] = 20, [THEME_FONT_UI_22] = 22, [THEME_FONT_UI_24] = 24,
        [THEME_FONT_UI_28] = 28, [THEME_FONT_UI_32] = 32, [THEME_FONT_UI_36] = 36, [THEME_FONT_UI_40] = 40,
        [THEME_FONT_USER_14] = 14, [THEME_FONT_USER_16] = 16, [THEME_FONT_USER_18] = 18, [THEME_FONT_USER_20] = 20,
        [THEME_FONT_HEADER] = 28, [THEME_FONT_CLOCK] = 28, [THEME_FONT_SAVER_CLOCK] = 40, [THEME_FONT_DATE] = 18,
        [THEME_FONT_MUSIC_TITLE] = 38, [THEME_FONT_MUSIC_ARTIST] = 32, [THEME_FONT_MUSIC_ALBUM] = 28, [THEME_FONT_QS_ICON_36] = 36, [THEME_FONT_LAUNCHER_ICON_80] = 80, [THEME_FONT_ICON_20] = 20, [THEME_FONT_ICON_28] = 28, [THEME_FONT_HEADER_SM] = 22,
        [THEME_FONT_UI_8] = 8, [THEME_FONT_UI_26] = 26, [THEME_FONT_UI_30] = 30, [THEME_FONT_UI_34] = 34, [THEME_FONT_UI_38] = 38, [THEME_FONT_UI_42] = 42, [THEME_FONT_UI_44] = 44, [THEME_FONT_UI_46] = 46, [THEME_FONT_UI_48] = 48,
        [THEME_FONT_QS_BOLD_16] = 16, [THEME_FONT_QS_BOLD_18] = 18, [THEME_FONT_QS_BOLD_22] = 22 };
    return PX[role];
}
/* Disco: every text role in its own face at the size it had in Montserrat, which stays behind it for the symbols */
static void disco_fonts_install(void) {
    static const unsigned char PX[THEME_FONT_COUNT] = {
        [THEME_FONT_UI_8] = 8, [THEME_FONT_UI_10] = 10, [THEME_FONT_UI_12] = 12, [THEME_FONT_UI_14] = 14, [THEME_FONT_UI_16] = 16,
        [THEME_FONT_UI_18] = 18, [THEME_FONT_UI_20] = 20, [THEME_FONT_UI_22] = 22, [THEME_FONT_UI_24] = 24, [THEME_FONT_UI_26] = 26,
        [THEME_FONT_UI_28] = 28, [THEME_FONT_UI_30] = 30, [THEME_FONT_UI_32] = 32, [THEME_FONT_UI_34] = 34, [THEME_FONT_UI_36] = 36,
        [THEME_FONT_UI_38] = 38, [THEME_FONT_UI_40] = 40, [THEME_FONT_UI_42] = 42, [THEME_FONT_UI_44] = 44, [THEME_FONT_UI_46] = 46,
        [THEME_FONT_UI_48] = 48, [THEME_FONT_USER_14] = 14, [THEME_FONT_USER_16] = 16, [THEME_FONT_USER_18] = 18, [THEME_FONT_USER_20] = 20,
        [THEME_FONT_HEADER] = 18, [THEME_FONT_HEADER_SM] = 16, [THEME_FONT_CLOCK] = 28, [THEME_FONT_SAVER_CLOCK] = 40, [THEME_FONT_DATE] = 14,
        [THEME_FONT_MUSIC_TITLE] = 28, [THEME_FONT_MUSIC_ARTIST] = 20, [THEME_FONT_MUSIC_ALBUM] = 16,
        [THEME_FONT_QS_BOLD_16] = 16, [THEME_FONT_QS_BOLD_18] = 18, [THEME_FONT_QS_BOLD_22] = 22 };
    static lv_font_t symbols[THEME_FONT_COUNT];
    for (int r = 0; r < THEME_FONT_COUNT; r++) {
        g_tfp[r] = NULL;
        if (!PX[r]) continue;                                              /* icon faces */
        symbols[r] = *theme_font_original(PX[r]);
        symbols[r].fallback = ui_font_cjk(PX[r] > 20 ? 20 : PX[r]);
        disco_font(&g_tf[r], PX[r], &symbols[r]);
        g_tfp[r] = &g_tf[r];
    }
}
static void theme_fonts_install(void) {
    if (th_disco()) {
        disco_fonts_install();
        return;
    }
    for (int r = 0; r < THEME_FONT_COUNT; r++) {
        g_tfp[r] = NULL;
        if (!g_def || !g_def->font[r]) continue;
        int px = role_px(r);
        const lv_font_t *face = g_def->font[r];
        if (th_simple() && !own_theme() && r >= THEME_FONT_MUSIC_TITLE && r <= THEME_FONT_MUSIC_ALBUM) {
            extern const lv_font_t font_squash_inter_36, font_squash_inter_32, font_squash_inter_28;
            const lv_font_t *original[] = {&lv_font_montserrat_36, &lv_font_montserrat_32, &lv_font_montserrat_28};
            const lv_font_t *inter[] = {&font_squash_inter_36, &font_squash_inter_32, &font_squash_inter_28};
            int choice = cfg_get_int("simple_track_font", 2), i = r-THEME_FONT_MUSIC_TITLE;
            if (choice == 0) face = original[i];
            else if (choice == 1) face = inter[i];
        }
        if (th_null() && cfg_get_int("null_music_fonts", 0) == 3) {
            extern const lv_font_t null_dot_31, null_dot_36, null_vt323_18, null_vt323_24, null_vt323_27, null_vt323_30, null_vt323_33;
            if (r == THEME_FONT_HEADER || r == THEME_FONT_CLOCK) face = &null_dot_31;
            else if (r == THEME_FONT_HEADER_SM) face = &null_dot_31;
            else if (px >= 28) face = &null_dot_36;
            else if (px >= 22) face = &null_dot_31;
            else if (px >= 20) face = &null_vt323_33;
            else if (px >= 18) face = &null_vt323_30;
            else if (px >= 16) face = &null_vt323_27;
            else if (px >= 14) face = &null_vt323_24;
            else face = &null_vt323_18;
        }
        g_tf[r] = *face;
        /* the chain of the role's size; 12 px and under: Montserrat 12 (symbols) before it */
        static lv_font_t small;
        if (!small.dsc) {
            small = lv_font_montserrat_12;
            small.fallback = ui_font_cjk(14);
        }
        g_tf[r].fallback = px <= 12 ? &small : ui_font_cjk_behind(face, px);
        if (th_zune() || th_braun()) {
            /* Open Sans (Zune) and Inter (Braun) lack the shared magnifier and several app symbols.
             * Reuse Squash's icon faces before the existing language fallback. */
            static lv_font_t symbols[THEME_FONT_COUNT];
            extern const lv_font_t font_theme_20, font_theme_24;
            symbols[r] = px >= 24 ? font_theme_24 : font_theme_20;
            symbols[r].fallback = g_tf[r].fallback;
            g_tf[r].fallback = &symbols[r];
        }
        g_tfp[r] = &g_tf[r];
    }
    /* a text size the theme's set lacks takes the theme's nearest own face: otherwise Default's face shows through
     * (the weather's "Fetching..." in Montserrat on a monospace theme) */
    static const theme_font_role_t GAP[][3] = { { THEME_FONT_UI_22, THEME_FONT_UI_24, THEME_FONT_UI_20 },
                                                { THEME_FONT_UI_10, THEME_FONT_UI_12, THEME_FONT_UI_14 } };
    if (g_def) for (unsigned i = 0; i < sizeof GAP / sizeof GAP[0]; i++)
        if (!g_tfp[GAP[i][0]]) g_tfp[GAP[i][0]] = g_tfp[GAP[i][1]] ? g_tfp[GAP[i][1]] : g_tfp[GAP[i][2]];
}
const theme_def_t *theme_def(void) {
    return g_def;
}
int theme_screen_plain(unsigned which) {
    return g_def && (g_def->plain & which) != 0;
}
const lv_font_t *theme_font_smaller(const lv_font_t *f) {   /* the theme's next smaller text face (NULL = none) */
    static const theme_font_role_t R[] = { THEME_FONT_UI_24, THEME_FONT_UI_20, THEME_FONT_UI_18, THEME_FONT_UI_16,
                                           THEME_FONT_UI_14, THEME_FONT_UI_12 };
    if (!g_def || !f) return NULL;
    if (th_null()) {
        const int px[] = {14, 16, 18, 20};
        for (int k = 0; k < 4; k++) if (f == ui_font_cjk(px[k])) return theme_font((theme_font_role_t)(THEME_FONT_USER_14+k));
    }
    int h = lv_font_get_line_height(f);
    for (unsigned i = 0; i < sizeof R / sizeof R[0]; i++)
        if (g_tfp[R[i]] && lv_font_get_line_height(g_tfp[R[i]]) < h) return g_tfp[R[i]];
    return NULL;
}
/* A label still in one of Default's Montserrat text sizes, under a theme with its own faces: the theme's face at the
 * nearest role size (NULL = keep). Glyph-only labels are the caller's to skip (the icons live in Montserrat). */
const lv_font_t *theme_font_substitute(const lv_font_t *f) {
    static const struct {
        const lv_font_t *m;
        theme_font_role_t r;
    } T[] = {
        { &lv_font_montserrat_12, THEME_FONT_UI_12 }, { &lv_font_montserrat_14, THEME_FONT_UI_14 },
        { &lv_font_montserrat_16, THEME_FONT_UI_16 }, { &lv_font_montserrat_18, THEME_FONT_UI_18 },
        { &lv_font_montserrat_20, THEME_FONT_UI_20 }, { &lv_font_montserrat_22, THEME_FONT_UI_24 },
        { &lv_font_montserrat_24, THEME_FONT_UI_24 }, { &lv_font_montserrat_28, THEME_FONT_UI_24 },
        { &lv_font_montserrat_32, THEME_FONT_UI_24 }, { &lv_font_montserrat_36, THEME_FONT_UI_24 },
        { &lv_font_montserrat_40, THEME_FONT_UI_24 } };
    if (!g_def || !f) return NULL;
    if (th_null() || th_classic()) {
        const int px[] = {14, 16, 18, 20};
        for (int k = 0; k < 4; k++) if (f == ui_font_cjk(px[k])) return theme_font((theme_font_role_t)(THEME_FONT_USER_14+k));
    }
    if (th_classic()) {
        if (f == ui_font_cjk(22)) return theme_font(THEME_FONT_UI_22);
        if (f == ui_font_cjk(24)) return theme_font(THEME_FONT_UI_24);
        if (f == ui_font_cjk(28)) return theme_font(THEME_FONT_UI_28);
    }
    if (th_disco()) {                                                      /* each size has its own face: nothing shrinks */
        static const struct {
            const lv_font_t *m;
            theme_font_role_t r;
        } D[] = { { &lv_font_montserrat_10, THEME_FONT_UI_10 }, { &lv_font_montserrat_22, THEME_FONT_UI_22 }, { &lv_font_montserrat_28, THEME_FONT_UI_28 },
                  { &lv_font_montserrat_32, THEME_FONT_UI_32 }, { &lv_font_montserrat_36, THEME_FONT_UI_36 }, { &lv_font_montserrat_40, THEME_FONT_UI_40 } };
        for (unsigned i = 0; i < sizeof D / sizeof D[0]; i++) if (D[i].m == f) return g_tfp[D[i].r];
    }
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++)
        if (T[i].m == f && g_tfp[T[i].r]) return g_tfp[T[i].r];
    return NULL;
}
/* Load the saved custom theme into g_custom. Any problem (none saved, unreadable, invalid, future schema) -> 0 and
 * the caller uses Default; the file itself is never changed here. */
static int load_custom(void) {
    static theme_model_t m;
    char err[128];
    if (theme_model_load(THEME_CUSTOM_PATH, &m, err, sizeof err) != THEME_OK) {
        fprintf(stderr, "theme: custom theme not used: %s\n", err);
        return 0;
    }
    for (int v = 0; v < 2; v++)
        for (int r = 0; r < THEME_CLR_COUNT; r++)
            g_custom[v][r] = theme_role_key(r) ? m.pal[v][r] : DEFAULT_DARK[r];   /* keyless = fixed identity */
    g_custom_fixed_accent = m.accent_fixed;
    return 1;
}

static const uint32_t *g_pal = DEFAULT_DARK;

static int g_variant;   /* 0 dark, 1 light */
static int g_outdoor;   /* Outdoor mode was on at startup */

/* Called once at startup, after the config is loaded and before any screen is built (a theme change re-launches
 * the UI, so the palette never changes under live objects). Outdoor mode forces the light variant. */
static void theme_install_lvgl(void);
/* Preserve upstream numeric IDs; fork presets are appended. */
static void fork_palettes_init(void) {
    static const uint32_t base[3][9] = {
        {0x000000, 0x1C1C1E, 0x2C2C2E, 0x3A3A3C, 0xFFFFFF, 0xAEAEB2, 0x636366, 0xE4122C, 0x8E8E93},
        {0xECE8E0, 0xDED8CD, 0xCFC8BC, 0xDED8CD, 0x1C1B19, 0x68645E, 0x96928B, 0xE85A16, 0x7A766F},
        {0x1F1E1C, 0x34332F, 0x3E3D39, 0x34332F, 0xECE8E0, 0xA8A39A, 0x77736C, 0xE85A16, 0x8A867E}
    };
    for (int v = 0; v < 2; v++) {
        memcpy(FORK_RING[v], v ? DEFAULT_LIGHT : DEFAULT_DARK, sizeof DEFAULT_DARK);
        memcpy(FORK_BRAUN[v], v ? DEFAULT_LIGHT : DEFAULT_DARK, sizeof DEFAULT_DARK);
        for (int family = 0; family < 2; family++) {
            uint32_t *pal = family ? FORK_BRAUN[v] : FORK_RING[v];
            const uint32_t *b = base[family ? (v ? 1 : 2) : 0];
            pal[THEME_CLR_CANVAS] = b[0];
            pal[THEME_CLR_SURFACE] = b[1];
            pal[THEME_CLR_SURFACE_RAISED] = b[2];
            pal[THEME_CLR_CONTROL_TRACK] = b[3];
            pal[THEME_CLR_TEXT_PRIMARY] = b[4];
            pal[THEME_CLR_TEXT_SECONDARY] = b[5];
            pal[THEME_CLR_TEXT_DISABLED] = b[6];
            pal[THEME_CLR_TEXT_MUTED] = b[8];
            pal[THEME_CLR_ACCENT_PRIMARY] = pal[THEME_CLR_ACCENT_EMPHASIS] = pal[THEME_CLR_ACCENT_IDLE] = b[7];
            pal[THEME_CLR_ON_ACCENT] = 0xFFFFFF;
            pal[THEME_CLR_TEXT_LYRICS] = family ? (v ? 0x55524C : 0xC8C4BB) : 0xC7C7CC;
        }
        if (v) {
            uint32_t *p = FORK_RING[v];
            p[THEME_CLR_CANVAS] = 0xF5F4EE;
            p[THEME_CLR_SURFACE] = 0xE8E8E0;
            p[THEME_CLR_SURFACE_RAISED] = 0xDDDED5;
            p[THEME_CLR_TEXT_PRIMARY] = 0x242622;
            p[THEME_CLR_TEXT_SECONDARY] = 0x393D35;
            p[THEME_CLR_TEXT_MUTED] = 0x53584E;
            p[THEME_CLR_TEXT_LYRICS] = 0x393D35;
            p[THEME_CLR_TEXT_DISABLED] = 0x999E93;
            p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = 0xDADDD1;
            p[THEME_CLR_CONTROL_TRACK] = 0xDDDED5;
            p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = 0xA6CF22;
            p[THEME_CLR_ON_ACCENT] = 0x242622;
        }
        FORK_BRAUN[v][THEME_CLR_VOLUME_TICK_MAJOR] = v ? 0xECE8E0 : 0x2A2926;
        FORK_BRAUN[v][THEME_CLR_VOLUME_TICK_MINOR] = v ? 0x96928B : 0x6A6862;
        FORK_BRAUN[v][THEME_CLR_VOLUME_DIGITS] = v ? 0xF8F5EE : 0x1C1B19;
        FORK_BRAUN[v][THEME_CLR_VOLUME_CAPTION] = v ? 0xB0ACA4 : 0x55534E;
        FORK_BRAUN[v][THEME_CLR_EQ_ZERO] = v ? 0xBAB4AA : 0x55534E;
        FORK_BRAUN[v][THEME_CLR_EQ_SLOT] = v ? 0x282624 : 0x0E0E0D;
        FORK_BRAUN[v][THEME_CLR_EQ_CAP_DISABLED] = v ? 0x96928B : 0x6A6862;
        FORK_BRAUN[v][THEME_CLR_EQ_FADER] = v ? 0xC8C4BC : 0x4A4945;
        FORK_BRAUN[v][THEME_CLR_EQ_FADER_DISABLED] = v ? 0xDCD8D0 : 0x8A867E;
        FORK_BRAUN[v][THEME_CLR_TOAST_SURFACE] = v ? 0xF5F2EC : 0x2A2926;
        FORK_BRAUN[v][THEME_CLR_TOAST_BORDER] = v ? 0xC4BEB4 : 0x3A3935;
        FORK_BRAUN[v][THEME_CLR_TOAST_ORB] = v ? 0x8E897F : 0x77736C;
        FORK_BRAUN[v][THEME_CLR_ORBIT_PRESSED] = v ? 0x2A2927 : 0x2A2927;
        FORK_BRAUN[v][THEME_CLR_ORBIT_SHADOW] = v ? 0xA8A296 : 0xA8A296;
        FORK_BRAUN[v][THEME_CLR_ORBIT_POINTER] = v ? 0xC8C4BC : 0xC8C4BC;
        FORK_BRAUN[v][THEME_CLR_ORBIT_HUB] = v ? 0xF5F2EC : 0x2A2926;
        FORK_BRAUN[v][THEME_CLR_USAGE_GRID] = v ? 0xD6D0C6 : 0x3A3935;
        FORK_BRAUN[v][THEME_CLR_USAGE_TEXT] = v ? 0x1C1B19 : 0xECE8E0;
        FORK_BRAUN[v][THEME_CLR_USAGE_AMBER] = v ? 0x68645E : 0xA8A39A;
        FORK_BRAUN[v][THEME_CLR_USAGE_FAINT] = v ? 0xE4DED4 : 0x2A2926;
        FORK_BRAUN[v][THEME_CLR_PRIMARY_PRESSED] = v ? 0xC84C12 : 0xC84C12;
        FORK_BRAUN[v][THEME_CLR_SWITCH_SELECTED] = v ? 0xF3C7AE : 0x6A3518;
        FORK_BRAUN[v][THEME_CLR_ART_PLACEHOLDER] = v ? 0xDCD6CB : 0x33322E;
        FORK_BRAUN[v][THEME_CLR_USAGE_CHARGE_BAND] = v ? 0xC6DEC9 : 0x22352A;
        FORK_BRAUN[v][THEME_CLR_USAGE_BAND] = v ? 0xD2CCC2 : 0x3E3D39;
        /* Braun component colours are palette roles too: the renderer never owns a second palette. */
        static const struct {
            theme_color_role_t role;
            uint32_t light, dark;
        } parts[] = {
            {THEME_CLR_CANVAS, 0xE9E5DB, 0x1B1A18},                  /* the matte body */
            {THEME_CLR_SURFACE_STRONG, 0xF9F6EF, 0x272623},          /* the panel, dials, cards */
            {THEME_CLR_SURFACE, 0xDFD9CD, 0x3A3833},                 /* flat keys on the panel, wells */
            {THEME_CLR_SURFACE_RAISED, 0xD3CCBF, 0x45433D},
            {THEME_CLR_SURFACE_PRESSED, 0xD3CCBF, 0x4A4842},
            {THEME_CLR_SURFACE_SELECTED, 0xDFD9CD, 0x3A3833},
            {THEME_CLR_LIST_PRESSED, 0xDFD9CD, 0x3A3833},
            {THEME_CLR_CONTROL_TRACK, 0xCFC8BA, 0x4A4842},
            {THEME_CLR_BORDER, 0xCDC6B8, 0x3F3D38},
            {THEME_CLR_DOT_GRID, 0xBDB6A8, 0x0D0C0B},                /* the grille's holes */
            {THEME_CLR_TEXT_PRIMARY, 0x1C1B19, 0xEDE9E0},
            {THEME_CLR_TEXT_SECONDARY, 0x5F5B54, 0xACA79D},
            {THEME_CLR_TEXT_MUTED, 0x6B675F, 0x9A958B},
            {THEME_CLR_TEXT_DISABLED, 0xA8A296, 0x67635C},           /* unlit ticks, off */
            {THEME_CLR_CONTROL_KNOB, 0xF6F2E9, 0x35332F},            /* a key's cap, and its glyph */
            {THEME_CLR_ON_CONTROL, 0x1C1B19, 0xEDE9E0},
            {THEME_CLR_CONTROL_FILL, 0x2E2D2A, 0xE4DFD5},            /* the cap of a key that is on */
            {THEME_CLR_GRABBER, 0xC8C4BC, 0x5E5C57},
            {THEME_CLR_ACTION_SHADOW, 0x8F897C, 0x000000},
            {THEME_CLR_ACCENT_PRIMARY, 0xE85A16, 0xEF6A24},
            {THEME_CLR_ACCENT_EMPHASIS, 0xE85A16, 0xEF6A24},
            {THEME_CLR_ACCENT_IDLE, 0xE85A16, 0xEF6A24},
            {THEME_CLR_SWITCH_ON, 0xE85A16, 0xEF6A24},
            {THEME_CLR_STATUS_SUCCESS, 0xE85A16, 0xEF6A24},
            {THEME_CLR_STATUS_DANGER, 0xE85A16, 0xEF6A24},
            {THEME_CLR_PRIMARY_PRESSED, 0xC84C12, 0xD85A18},
            {THEME_CLR_ORBIT_HUB, 0xF9F6EF, 0x272623}
        };
        for (unsigned i = 0; i < sizeof parts/sizeof *parts; i++)
            FORK_BRAUN[v][parts[i].role] = v ? parts[i].light : parts[i].dark;
    }
}
/* Disco: the Ring palette re-tuned for text over the album cover (dark: white on a darkened cover; light: dark grey
 * on a lightened one). Surfaces are drawn translucent over the cover by disco.c; the accent defaults to cyan. */
static void disco_palettes_init(void) {
    for (int v = 0; v < 2; v++) {
        memcpy(FORK_DISCO[v], FORK_RING[v], sizeof FORK_DISCO[v]);
        uint32_t *p = FORK_DISCO[v];
        if (!v) {
            p[THEME_CLR_CANVAS] = 0x05070A;
            p[THEME_CLR_SURFACE] = 0x10151B;
            p[THEME_CLR_SURFACE_RAISED] = 0x1E252E;
            p[THEME_CLR_CONTROL_TRACK] = 0x3A424C;
            p[THEME_CLR_TEXT_PRIMARY] = 0xFFFFFF;
            p[THEME_CLR_TEXT_SECONDARY] = 0xB8C2CC;
            p[THEME_CLR_TEXT_MUTED] = 0x9AA3AD;
            p[THEME_CLR_TEXT_LYRICS] = 0xC8D0D8;
            p[THEME_CLR_TEXT_DISABLED] = 0x6B737D;
            p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = 0x22D3EE;
            p[THEME_CLR_ON_ACCENT] = 0x05070A;
        } else {
            p[THEME_CLR_CANVAS] = 0xF4F2EE;
            p[THEME_CLR_SURFACE] = 0xFFFFFF;
            p[THEME_CLR_SURFACE_RAISED] = 0xE6E8EB;
            p[THEME_CLR_CONTROL_TRACK] = 0xC9CDD2;
            p[THEME_CLR_TEXT_PRIMARY] = 0x1E2228;
            p[THEME_CLR_TEXT_SECONDARY] = 0x4A515A;
            p[THEME_CLR_TEXT_MUTED] = 0x5A616B;
            p[THEME_CLR_TEXT_LYRICS] = 0x3A4048;
            p[THEME_CLR_TEXT_DISABLED] = 0x9AA0A8;
            p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = 0xDDE1E6;
            p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = 0x0B8FAA;   /* cyan, darkened to read on light */
            p[THEME_CLR_ON_ACCENT] = 0xFFFFFF;
        }
    }
}
static void null_palettes_init(void) {
    int scheme = cfg_get_int("null_palette", 0);
    int matrix = scheme == 2;
    uint32_t off = matrix ? 0x39FF14 : scheme == 1 ? 0xFF3045 : 0x009FFF;
    uint32_t on = matrix ? 0xFFFFFF : scheme == 1 ? 0xC5F56A : 0xFFE34D;
    for (int v = 0; v < 2; v++) {
        uint32_t *p = FORK_NULL[v];
        memcpy(p, DEFAULT_DARK, sizeof FORK_NULL[v]);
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
        p[THEME_CLR_STATUS_SUCCESS] = DEFAULT_DARK[THEME_CLR_STATUS_SUCCESS];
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


/* Zune: pure black, white type, one hot accent (magenta by default; cfg zune_accent overrides). Hierarchy comes from
 * size and opacity, so surfaces stay near-black and the accent marks only what is live or selected. */
static void zune_palettes_init(void) {
    uint32_t acc = (uint32_t)cfg_get_int("zune_accent", 0xEC008C);
    for (int v = 0; v < 2; v++) {
        uint32_t *p = FORK_ZUNE[v];
        memcpy(p, FORK_RING[v], sizeof FORK_ZUNE[v]);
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
int th_zune(void) {
    return g_preset == THEME_PRESET_ZUNE;
}

/* Classic: a monochrome LCD - one backlight colour, one ink, one mid tone; selection is ink with backlight text. */
int theme_classic_backlight(void) {
    int b = cfg_get_int("classic_backlight", 0);
    return b >= 0 && b <= 2 ? b : 0;
}
static uint32_t classic_mix(uint32_t a, uint32_t b, int pct) {   /* pct% of a over b, per channel */
    uint32_t o = 0;
    for (int sh = 0; sh < 24; sh += 8) {
        uint32_t x = a>>sh&255, y = b>>sh&255;
        o |= ((x*pct+y*(100-pct))/100)<<sh;
    }
    return o;
}
static void classic_palettes_init(void) {
    static const uint32_t LIGHT[3][3] = {{0xE2E5E6, 0x141416, 0x5E6064}, {0xB8BFAE, 0x1E211C, 0x4E5448}, {0xF6B25C, 0x241608, 0x6A4216}};
    const uint32_t *l = LIGHT[theme_classic_backlight()];
    const uint32_t DARK[3] = {0x121412, 0xD6DCCE, 0x9AA092};
    for (int v = 0; v < 2; v++) {
        const uint32_t *c = v ? l : DARK;
        uint32_t bg = c[0], ink = c[1], mid = c[2];
        uint32_t *p = FORK_CLASSIC[v];
        memcpy(p, v ? DEFAULT_LIGHT : DEFAULT_DARK, sizeof FORK_CLASSIC[v]);
        uint32_t t12 = classic_mix(ink, bg, 12), t25 = classic_mix(ink, bg, 25), t35 = classic_mix(ink, bg, 35);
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
int th_classic(void) {
    return g_preset == THEME_PRESET_CLASSIC;
}

/* Squash following the Accent Colour: the live accent - fitted to read on Squash's surfaces - takes every orange role.
 * The orange stays as ACCENT_IDLE, what shows with no song in album mode. */
int theme_squash_follows_accent(void) {
    return th_dunkel() || cfg_get_int("squash_accent", 0) == 1;
}
static void lvgl_colours(void);
#define ORBIT_IDLE 0xFFC98A                         /* Ring with no song ... */
#define ORBIT_GREY 0xEFD3B2                         /* ... and with a cover that has no colour: moonlight */
static int tide_live_accent(uint32_t rgb);
static int blink_live_accent(uint32_t rgb);
int theme_squash_live_accent(lv_color_t c, uint32_t *old_acc, uint32_t *old_sel) {
    if (!th_simple() || !theme_squash_follows_accent()) return 0;
    if (th_pairs()) return tide_live_accent(lv_color_to_u32(c)&0xFFFFFFu);
    if (th_blink()) return blink_live_accent(lv_color_to_u32(c)&0xFFFFFFu);
    uint32_t *p = th_ring() ? FORK_ORBIT[0] : th_dunkel() ? FORK_DUNKEL[0] : FORK_SIMPLE[g_variant ? 1 : 0];
    if (g_pal != p) return 0;
    if (th_ring() && !ui_accent_is_static() && LV_MAX3(c.red, c.green, c.blue) - LV_MIN3(c.red, c.green, c.blue) < 28) c = lv_color_hex(ORBIT_GREY);
    uint32_t rgb = lv_color_to_u32(theme_accent_from_rgb(lv_color_to_u32(c)&0xFFFFFFu))&0xFFFFFFu;
    if (p[THEME_CLR_ACCENT_PRIMARY] == rgb) return 0;
    if (old_acc) *old_acc = p[THEME_CLR_ACCENT_PRIMARY];
    if (old_sel) *old_sel = p[THEME_CLR_SURFACE_SELECTED];
    p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = rgb;
    if (!th_dunkel()) p[THEME_CLR_BORDER] = p[THEME_CLR_BORDER_STRONG] = rgb;
    p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_SIGNAL_ACTIVE] = p[THEME_CLR_WIDGET_PRIMARY] = th_dunkel() ? rgb : p[THEME_CLR_SWITCH_ON];
    uint32_t sel = lv_color_to_u32(lv_color_mix(lv_color_hex(rgb), lv_color_hex(p[THEME_CLR_CANVAS]), g_variant ? 40 : 51))&0xFFFFFFu;
    p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = sel;
    return 1;
}

static void simple_palettes_init(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = FORK_SIMPLE[v];
        memcpy(p, v ? DEFAULT_LIGHT : DEFAULT_DARK, sizeof FORK_SIMPLE[v]);
        p[THEME_CLR_CANVAS] = v ? 0xF3F0E8 : 0x202124;
        p[THEME_CLR_SURFACE] = v ? 0xE8E4DC : 0x2A2B2E;
        p[THEME_CLR_SURFACE_RAISED] = v ? 0xDEDAD2 : 0x343538;
        p[THEME_CLR_TEXT_PRIMARY] = v ? 0x17181A : 0xFAFAF7;
        p[THEME_CLR_TEXT_SECONDARY] = v ? 0x51504B : 0xC9C7C1;
        p[THEME_CLR_TEXT_MUTED] = v ? 0x62605A : 0xA8A7A0;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = cfg_get_int("simple_accent_color", v ? 0xB84C0C : 0xF28A32);
        p[THEME_CLR_BORDER] = p[THEME_CLR_BORDER_STRONG] = v ? 0xC75B17 : 0xF28A32;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = p[THEME_CLR_ACCENT_PRIMARY];
        p[THEME_CLR_CONTROL_TRACK] = v ? 0xC9C5BD : 0x505154;
        p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = v ? 0xF0D8C3 : 0x493628;
        p[THEME_CLR_ON_ACCENT] = v ? 0xFFFFFF : 0x17181A;
    }
}
/* Dunkel: near-black (#0D0D0D), white type, grey secondary text, hairline separators. The accent is the album art's
 * (theme_squash_live_accent); DUNKEL_IDLE is what shows with no song. Dark only: light shares the dark palette. */
#define DUNKEL_IDLE 0x35C979
static void dunkel_palettes_init(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = FORK_DUNKEL[v];
        memcpy(p, DEFAULT_DARK, sizeof FORK_DUNKEL[v]);
        p[THEME_CLR_SCRIM] = p[THEME_CLR_IMAGE_TINT] = 0x000000;
        p[THEME_CLR_CANVAS] = p[THEME_CLR_SURFACE] = 0x0D0D0D;   /* every background, sheets too; the scrim stays black */
        p[THEME_CLR_SURFACE_RAISED] = 0x1A1A1A;
        p[THEME_CLR_SURFACE_STRONG] = 0x2A2A2A;
        p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = 0x1A1A1A;
        p[THEME_CLR_SURFACE_PRESSED] = 0x242424;
        p[THEME_CLR_RAISED_PRESSED] = 0x2A2A2A;
        p[THEME_CLR_ART_PLACEHOLDER] = 0x1A1A1A;
        p[THEME_CLR_BORDER] = 0x242424;
        p[THEME_CLR_BORDER_STRONG] = 0x3A3A3A;
        p[THEME_CLR_TEXT_PRIMARY] = 0xFFFFFF;
        p[THEME_CLR_TEXT_SECONDARY] = p[THEME_CLR_TEXT_MUTED] = p[THEME_CLR_TEXT_LYRICS] = 0xD0D0D0;
        p[THEME_CLR_TEXT_DISABLED] = 0x5E5E5E;
        p[THEME_CLR_TEXT_FOOTNOTE] = 0x8A8A8A;
        p[THEME_CLR_TEXT_HINT] = 0x6A6A6A;
        p[THEME_CLR_TEXT_SEPARATOR] = 0x242424;
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = DUNKEL_IDLE;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = DUNKEL_IDLE;
        p[THEME_CLR_CONTROL_TRACK] = 0x4D4D4D;
        p[THEME_CLR_CONTROL_TRACK_STRONG] = 0x5E5E5E;
        p[THEME_CLR_CONTROL_FILL_MUTED] = 0x8A8A8A;
        p[THEME_CLR_GRABBER] = 0x5A5A5A;
        p[THEME_CLR_PAGE_DOT_INACTIVE] = 0x4D4D4D;
        p[THEME_CLR_SWITCH_OFF] = 0x4D4D4D;
        p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_SIGNAL_ACTIVE] = p[THEME_CLR_WIDGET_PRIMARY] = DUNKEL_IDLE;
        p[THEME_CLR_SWITCH_KNOB] = 0xFFFFFF;
        p[THEME_CLR_KEY_SURFACE] = 0x000000;                        /* keys and text fields: black on the #0D0D0D page */
        p[THEME_CLR_KEY_SELECTED] = p[THEME_CLR_KEY_PRESSED] = 0x2A2A2A;
        p[THEME_CLR_ACTION_SURFACE] = 0xFFFFFF;
        p[THEME_CLR_ON_ACTION] = 0x000000;
        p[THEME_CLR_ON_ACCENT] = 0x000000;
        p[THEME_CLR_TOAST_SURFACE] = 0x1A1A1A;
        p[THEME_CLR_TOAST_BORDER] = 0x1A1A1A;
    }
}
/* Ring: Dunkel's roles over the blurred cover (ring.c): near-black space with a little blue in it, moonlight for type and glass for
 * surfaces. The accent is the cover's; with no song it is the sun's. */
static void orbit_palettes_init(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = FORK_ORBIT[v];
        memcpy(p, FORK_DUNKEL[v], sizeof FORK_ORBIT[v]);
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
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = ORBIT_IDLE;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = ORBIT_IDLE;
        p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_SIGNAL_ACTIVE] = p[THEME_CLR_WIDGET_PRIMARY] = ORBIT_IDLE;
    }
}
/* Tide, and Peek with it: two colours at a time. Water is the canvas, air the ink, and both swap at the waterline (tide.c). The cover's
 * hue picks the pair from this list; every pair reads at 4.5:1 or better both ways round. */
static const struct {
    int hue;                                        /* the cover hue it stands for, degrees; -1 = a cover without colour */
    uint32_t air, water;
} TIDE_PAIRS[THEME_TIDE_PAIRS + THEME_TIDE_MIXES] = {
    { 225, 0xFFC2B0, 0x0B3F9E },                    /* first: also what shows with no song */
    { 4,   0xBFE4FF, 0xA3230F },
    { 24,  0xFFE3B3, 0x8A3410 },
    { 44,  0xFFD65C, 0x8E1F45 },
    { 68,  0xE8F08C, 0x35521A },
    { 105, 0xCFEFC0, 0x0F5B45 },
    { 150, 0xFAD7BC, 0x0B5A4C },
    { 182, 0xFFE18F, 0x0A5264 },
    { 205, 0xFFD3C2, 0x0A4C86 },
    { 250, 0xFFD9E8, 0x33309C },
    { 275, 0xE6F3A2, 0x4C2390 },
    { 300, 0xFFD2B8, 0x6C1D78 },
    { 335, 0xC7F2E3, 0x931650 },
    { -1,  0xECE5D6, 0x252A33 },
    #define MIX(name, air, water) { -1, air, water },
    TIDE_MIXES(MIX)                                 /* chosen in settings (tide_colours), whatever the cover is */
    #undef MIX
};
static uint32_t g_tide_old[THEME_CLR_COUNT], g_tide_old_air, g_tide_old_water;
static int g_tide_pair, g_tide_cover;                  /* the one that shows; the one the cover asks for */
static uint32_t mix_rgb(uint32_t a, uint32_t b, int t) {   /* t/256 of a over b */
    uint32_t o = 0;
    for (int s = 0; s <= 16; s += 8) {
        int x = (int)(a >> s & 255), y = (int)(b >> s & 255);
        o |= (uint32_t)((y * 256 + (x - y) * t + 128) >> 8) << s;
    }
    return o;
}
static void pair_get(int peek, int i, uint32_t *air, uint32_t *water) {
    if (i < 0 || i >= THEME_TIDE_PAIRS + THEME_TIDE_MIXES) i = 0;
    *air = TIDE_PAIRS[i].air;
    *water = TIDE_PAIRS[i].water;
    if (peek && i < THEME_TIDE_PAIRS) *water = mix_rgb(0, *water, 128);   /* from the cover: a darker ground, for the cover to stand out */
}
void theme_tide_pair(int i, uint32_t *air, uint32_t *water) {
    pair_get(th_peek(), i, air, water);
}
static int rgb_hue(uint32_t rgb) {                  /* degrees, or -1 for a colour that is nearly grey */
    int r = (int)(rgb >> 16 & 255), g = (int)(rgb >> 8 & 255), b = (int)(rgb & 255);
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b), mn = r < g ? (r < b ? r : b) : (g < b ? g : b), d = mx - mn;
    if (mx == 0 || d * 100 < mx * 14) return -1;
    int h = mx == r ? 60 * (g - b) / d : mx == g ? 120 + 60 * (b - r) / d : 240 + 60 * (r - g) / d;
    return h < 0 ? h + 360 : h;
}
static int tide_pair_for(uint32_t rgb) {
    int h = rgb_hue(rgb), best = 0, dist = 999;
    if (h < 0) return THEME_TIDE_PAIRS - 1;
    for (int i = 0; i < THEME_TIDE_PAIRS; i++) {
        if (TIDE_PAIRS[i].hue < 0) continue;
        int k = abs(h - TIDE_PAIRS[i].hue);
        if (k > 180) k = 360 - k;
        if (k < dist) {
            dist = k;
            best = i;
        }
    }
    return best;
}
static int tide_pair_wanted(int peek) {             /* 0 = the cover's, else a mix */
    int m = cfg_get_int(peek ? "peek_colours" : "tide_colours", 0);
    return m > 0 && m <= THEME_TIDE_MIXES ? THEME_TIDE_PAIRS + m - 1 : g_tide_cover;
}
static int brightest(uint32_t c) {
    int r = (int)(c >> 16 & 255), g = (int)(c >> 8 & 255), b = (int)(c & 255), m = r > g ? r : g;
    return m > b ? m : b;
}
static void tide_palettes_init(int peek) {          /* Tide's palettes, or Peek's */
    uint32_t air, water, (*pal)[THEME_CLR_COUNT] = peek ? FORK_PEEK : FORK_TIDE;
    g_tide_pair = tide_pair_wanted(peek);
    pair_get(peek, g_tide_pair, &air, &water);
    memcpy(g_tide_old, pal[0], sizeof g_tide_old);
    for (int v = 0; v < 2; v++) {
        uint32_t *p = pal[v];
        uint32_t deep = mix_rgb(0, water, 77), low = mix_rgb(0, water, 40);   /* an empty bubble; a press */
        if (peek || brightest(water) < 0x24) deep = mix_rgb(air, water, 38), low = mix_rgb(air, water, 60);   /* black gets no darker */
        if (brightest(air) < 0x24) deep = mix_rgb(0, water, 40), low = mix_rgb(0, water, 66);           /* white greys soon enough */
        memcpy(p, DEFAULT_DARK, sizeof pal[v]);
        p[THEME_CLR_SCRIM] = p[THEME_CLR_IMAGE_TINT] = 0x000000;
        p[THEME_CLR_CANVAS] = p[THEME_CLR_SURFACE] = water;
        p[THEME_CLR_SURFACE_RAISED] = p[THEME_CLR_ART_PLACEHOLDER] = deep;
        p[THEME_CLR_SURFACE_STRONG] = p[THEME_CLR_RAISED_PRESSED] = low;
        p[THEME_CLR_SURFACE_SELECTED] = p[THEME_CLR_LIST_PRESSED] = p[THEME_CLR_SURFACE_PRESSED] = deep;
        p[THEME_CLR_BORDER] = p[THEME_CLR_TEXT_SEPARATOR] = deep;
        p[THEME_CLR_BORDER_STRONG] = mix_rgb(air, water, 90);
        p[THEME_CLR_TEXT_PRIMARY] = air;
        p[THEME_CLR_TEXT_SECONDARY] = p[THEME_CLR_TEXT_MUTED] = mix_rgb(air, water, 236);
        p[THEME_CLR_TEXT_FOOTNOTE] = mix_rgb(air, water, 214);
        p[THEME_CLR_TEXT_HINT] = mix_rgb(air, water, 165);
        p[THEME_CLR_TEXT_DISABLED] = mix_rgb(air, water, 115);
        p[THEME_CLR_ACCENT_PRIMARY] = p[THEME_CLR_ACCENT_EMPHASIS] = p[THEME_CLR_ACCENT_IDLE] = air;
        p[THEME_CLR_CONTROL_FILL] = p[THEME_CLR_CONTROL_KNOB] = air;
        p[THEME_CLR_CONTROL_TRACK] = p[THEME_CLR_SWITCH_OFF] = p[THEME_CLR_WIDGET_TRACK] = deep;
        p[THEME_CLR_CONTROL_TRACK_STRONG] = low;
        p[THEME_CLR_CONTROL_FILL_MUTED] = mix_rgb(air, water, 165);
        p[THEME_CLR_GRABBER] = p[THEME_CLR_PAGE_DOT_INACTIVE] = mix_rgb(air, water, 115);
        p[THEME_CLR_SWITCH_ON] = p[THEME_CLR_SIGNAL_ACTIVE] = p[THEME_CLR_WIDGET_PRIMARY] = air;
        p[THEME_CLR_SWITCH_KNOB] = p[THEME_CLR_CANVAS];        /* on: water on air */
        p[THEME_CLR_KEY_SURFACE] = deep;
        p[THEME_CLR_KEY_SELECTED] = p[THEME_CLR_KEY_PRESSED] = mix_rgb(air, water, 90);
        p[THEME_CLR_INPUT_CURSOR] = air;
        p[THEME_CLR_INPUT_PLACEHOLDER] = mix_rgb(air, water, 165);
        p[THEME_CLR_ACTION_SURFACE] = air;
        p[THEME_CLR_ON_ACTION] = p[THEME_CLR_ON_ACCENT] = water;
        p[THEME_CLR_TOAST_SURFACE] = p[THEME_CLR_TOAST_BORDER] = low;
        /* the greys other themes keep for single screens are shades of the pair here */
        static const uint8_t bright[] = {THEME_CLR_OUTLINE_BRIGHT, THEME_CLR_PAGE_DOT_ACTIVE, THEME_CLR_KEY_TEXT,
            THEME_CLR_VOLUME_TICK_MAJOR, THEME_CLR_VOLUME_DIGITS, THEME_CLR_EQ_FADER, THEME_CLR_EQ_FADER_DISABLED,
            THEME_CLR_USAGE_TEXT, THEME_CLR_POSTER_SUBTITLE, THEME_CLR_POSTER_SIDE, THEME_CLR_SAVER_TITLE, THEME_CLR_FOLDER_ICON};
        static const uint8_t soft[] = {THEME_CLR_VOLUME_TICK_MINOR, THEME_CLR_VOLUME_CAPTION, THEME_CLR_EQ_ZERO,
            THEME_CLR_EQ_CAP_DISABLED, THEME_CLR_EQ_READONLY, THEME_CLR_BOOK_HEARD, THEME_CLR_SAVER_SUBTITLE,
            THEME_CLR_SAVER_ARTIST, THEME_CLR_TOAST_ORB, THEME_CLR_ORBIT_POINTER, THEME_CLR_QUEUE_HANDLE, THEME_CLR_PAGE_DOT_QUIET};
        static const uint8_t dark[] = {THEME_CLR_CONNECTED_SURFACE, THEME_CLR_CONTROL_OFF, THEME_CLR_PAGE_DOT_DIM,
            THEME_CLR_SIGNAL_INACTIVE, THEME_CLR_ART_WALL_FRONT, THEME_CLR_ART_WALL_SIDE, THEME_CLR_VOLUME_TRACK,
            THEME_CLR_VOLUME_BADGE, THEME_CLR_SAVER_RING, THEME_CLR_SAVER_DISC, THEME_CLR_EQ_SLOT, THEME_CLR_EQ_CHIP,
            THEME_CLR_WEATHER_BORDER, THEME_CLR_ORBIT_PRESSED, THEME_CLR_ORBIT_HUB, THEME_CLR_USAGE_GRID, THEME_CLR_USAGE_FAINT,
            THEME_CLR_USAGE_BAND, THEME_CLR_USAGE_CHARGE_BAND, THEME_CLR_QUEUE_DRAG};
        for (size_t i = 0; i < sizeof bright; i++) p[bright[i]] = air;
        for (size_t i = 0; i < sizeof soft; i++) p[soft[i]] = mix_rgb(air, water, 198);
        for (size_t i = 0; i < sizeof dark; i++) p[dark[i]] = deep;
        p[THEME_CLR_WEATHER_SUN] = p[THEME_CLR_WEATHER_MOON] = p[THEME_CLR_WEATHER_RAIN] = air;
        p[THEME_CLR_STATUS_INFO] = p[THEME_CLR_TEXT_LYRICS] = air;       /* the others below: light enough for every water */
        p[THEME_CLR_STATUS_SUCCESS] = 0xA6F0B8;
        p[THEME_CLR_STATUS_DANGER] = p[THEME_CLR_STATUS_DANGER_STRONG] = 0xFFB3A6;
        p[THEME_CLR_STATUS_WARNING] = 0xFFD98A;
        if (brightest(air) < 0x24) {                /* white water: dark enough for it */
            p[THEME_CLR_STATUS_SUCCESS] = 0x14672F;
            p[THEME_CLR_STATUS_DANGER] = p[THEME_CLR_STATUS_DANGER_STRONG] = 0xA3230F;
            p[THEME_CLR_STATUS_WARNING] = 0x7A4B00;
        }
    }
}
static uint32_t (*pair_pal(void))[THEME_CLR_COUNT] {
    return th_peek() ? FORK_PEEK : FORK_TIDE;
}
/* the pair the cover asks for, unless a mix is set; 1 if it is another one than now (theme_tide_map then carries built colours over) */
static int tide_live_accent(uint32_t rgb) {
    if (rgb != pair_pal()[0][THEME_CLR_ACCENT_PRIMARY]) {
        g_tide_cover = tide_pair_for(rgb);
        for (int i = 0; i < THEME_TIDE_PAIRS; i++) if (rgb == TIDE_PAIRS[i].air) g_tide_cover = 0;   /* no song: the first pair */
    }
    int want = tide_pair_wanted(th_peek());
    if (want == g_tide_pair) return 0;
    theme_tide_pair(g_tide_pair, &g_tide_old_air, &g_tide_old_water);
    tide_palettes_init(th_peek());
    lvgl_colours();
    return 1;
}
int theme_tide_mix_changed(void) {
    return th_pairs() && tide_live_accent(pair_pal()[0][THEME_CLR_ACCENT_PRIMARY]);
}
/* Where c sits between two ends, in 1/64: its distance off that line must stay within a few steps of rounding */
static int on_line(uint32_t c, uint32_t from, uint32_t to) {
    int num = 0, den = 0;
    for (int s = 0; s <= 16; s += 8) {
        int d = (int)(to >> s & 255) - (int)(from >> s & 255);
        num += ((int)(c >> s & 255) - (int)(from >> s & 255)) * d;
        den += d * d;
    }
    if (!den) return -1;
    int t = (num * 64 + (num > 0 ? den / 2 : -den / 2)) / den;
    if (t < 0 || t > 64) return -1;
    uint32_t e = mix_rgb(to, from, t * 4);
    for (int s = 0; s <= 16; s += 8) if (abs((int)(e >> s & 255) - (int)(c >> s & 255)) > 6) return -1;
    return t;
}
uint32_t theme_tide_map(uint32_t c) {
    c &= 0xFFFFFFu;
    for (int r = 0; r < THEME_CLR_COUNT; r++) if (g_tide_old[r] == c) return pair_pal()[0][r];
    if (c == 0 || c == 0xFFFFFF) return c;
    uint32_t air, water;
    theme_tide_pair(g_tide_pair, &air, &water);
    int t = on_line(c, g_tide_old_water, g_tide_old_air);
    if (t >= 0) return mix_rgb(air, water, t * 4);
    t = on_line(c, g_tide_old_water, 0);
    return t >= 0 ? mix_rgb(0, water, t * 4) : c;
}
/* Blink: a dark green-black mouth with white type, a coral tongue as the accent, and one skin out of these. The skin is
 * light enough for ink-coloured text (4.5:1 or better) and only appears where blink.c paints it. */
static const struct {
    int hue;                                        /* the cover hue it stands for, degrees; -1 = a cover without colour */
    uint32_t skin, lid;
} BLINK_SKINS[] = {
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
static int g_blink_skin;
void theme_blink_skin(uint32_t *skin, uint32_t *lid) {
    *skin = BLINK_SKINS[g_blink_skin].skin;
    *lid = BLINK_SKINS[g_blink_skin].lid;
}
static void blink_palettes_init(void) {
    for (int v = 0; v < 2; v++) {
        uint32_t *p = FORK_BLINK[v];
        memcpy(p, DEFAULT_DARK, sizeof FORK_BLINK[v]);
        p[THEME_CLR_SCRIM] = p[THEME_CLR_IMAGE_TINT] = 0x000000;
        p[THEME_CLR_CANVAS] = p[THEME_CLR_SURFACE] = 0x12251A;
        p[THEME_CLR_DECOR_1] = BLINK_SKINS[0].skin;             /* Settings > Theme shows it */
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
static int blink_live_accent(uint32_t rgb) {
    int h = rgb == FORK_BLINK[0][THEME_CLR_ACCENT_PRIMARY] ? BLINK_SKINS[0].hue : rgb_hue(rgb), best = 0, dist = 999;
    for (int i = 0; i < (int)(sizeof BLINK_SKINS / sizeof BLINK_SKINS[0]); i++) {
        int k = h < 0 || BLINK_SKINS[i].hue < 0 ? h == BLINK_SKINS[i].hue ? 0 : 999 : abs(h - BLINK_SKINS[i].hue);
        if (k > 180 && k < 360) k = 360 - k;
        if (k < dist) {
            dist = k;
            best = i;
        }
    }
    if (best == g_blink_skin) return 0;
    g_blink_skin = best;
    return 1;
}
uint32_t theme_squash_orange(void) {
    return (uint32_t)cfg_get_int("simple_accent_color", g_variant ? 0xB84C0C : 0xF28A32) & 0xFFFFFFu;
}
int theme_squash_reset_palette(uint32_t *old_acc, uint32_t *old_sel) {
    if (!th_simple()) return 0;
    if (th_pairs()) return tide_live_accent(TIDE_PAIRS[0].air);
    if (th_blink()) return blink_live_accent(FORK_BLINK[0][THEME_CLR_ACCENT_PRIMARY]);
    const uint32_t *p = th_ring() ? FORK_ORBIT[0] : th_dunkel() ? FORK_DUNKEL[0] : FORK_SIMPLE[g_variant ? 1 : 0];
    if (old_acc) *old_acc = p[THEME_CLR_ACCENT_PRIMARY];
    if (old_sel) *old_sel = p[THEME_CLR_SURFACE_SELECTED];
    if (th_ring()) orbit_palettes_init();
    else if (th_dunkel()) dunkel_palettes_init();
    else simple_palettes_init();
    return 1;
}
static void fork_config_migrate(void) {
    if (cfg_get_int("fork_theme_migrated", 0)) return;
    cfg_begin();
    if (cfg_get_int("theme_preset", -1) < 0) {
        int old = cfg_get_int("ui_theme", -1);
        if (old < 0) {
            /* First flash: never replace saved theme or Music preferences. */
            cfg_set_int("theme_preset", THEME_PRESET_DUNKEL);
            if (cfg_get_int("theme_variant", -1) < 0) cfg_set_int("theme_variant", 0);
            if (cfg_get_int("disco_hints", -1) < 0) cfg_set_int("disco_hints", 1);
            if (cfg_get_int("disco_prog_shape", -1) < 0) cfg_set_int("disco_prog_shape", 0);
            if (cfg_get_int("disco_trackno", -1) < 0) cfg_set_int("disco_trackno", 0);
        } else {
            cfg_set_int("theme_preset", old == 0 ? THEME_PRESET_RING : THEME_PRESET_BRAUN);
            cfg_set_int("theme_variant", (old == 0 || old == 2) ? 0 : 1);
        }
    } else if (cfg_get_int("theme_variant", -1) < 0) {
        /* Upstream configurations without this key used the dark variant. */
        cfg_set_int("theme_variant", 0);
    }
    cfg_set_int("fork_theme_migrated", 1);
    if (cfg_commit()) fprintf(stderr, "theme: migration save failed\n");
}

void theme_init(void) {
    fork_palettes_init();
    disco_palettes_init();
    null_palettes_init();
    simple_palettes_init();
    dunkel_palettes_init();
    orbit_palettes_init();
    tide_palettes_init(0);
    blink_palettes_init();
    tide_palettes_init(1);
    zune_palettes_init();
    classic_palettes_init();
    fork_config_migrate();
    if (cfg_get_int("theme_preset", -1) == THEME_PRESET_BRAUN2) cfg_set_int("theme_preset", THEME_PRESET_BRAUN);   /* the two became one */
    /* Import the retired toggle once; the three-way setting owns all new changes. */
    if (cfg_get_int("theme_auto", 0)) {
        if (cfg_set_int("theme_variant", 2) == 0) cfg_set_int("theme_auto", 0);
    }
    g_preset = cfg_get_int("theme_preset", THEME_PRESET_DISCO);
    if (g_preset != THEME_PRESET_CUSTOM && !theme_preset_available(g_preset)) {
        g_preset = THEME_PRESET_DISCO;
        cfg_set_int("theme_preset", g_preset);
    }
    /* Zune hides the Outdoor toggle: a value saved under another theme must not lock it in Light */
    int outdoor = cfg_get_int("outdoor", 0) == 1 && g_preset != THEME_PRESET_ZUNE;
    g_outdoor = outdoor;
    g_variant = (outdoor || cfg_get_int("theme_variant", 0) == 1) ? 1 : 0;
    if (g_preset == THEME_PRESET_NULL || th_dunkel()) g_variant = 0;   /* dark-only themes */
    if (th_tide()) tide_palettes_init(0);               /* its pair is the current one, not Peek's */
    if (theme_auto_supported() && cfg_get_int("theme_variant", 0) == 2 && !outdoor) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        g_variant = !(tm.tm_hour >= 19 || tm.tm_hour < 7);
    }
    g_custom_on = 0;
    g_def = NULL;
    if (g_preset == THEME_PRESET_CUSTOM && load_custom()) {
        g_custom_on = 1;
        g_pal = g_custom[g_variant];
    } else if (g_preset == THEME_PRESET_CUSTOM) {
        g_preset = THEME_PRESET_DISCO;  /* temporary fallback; KEEP the custom choice in configuration */
        g_pal = g_variant ? FORK_DISCO[1] : FORK_DISCO[0];
        g_def = theme_def_find("Disco");
    } else {
        g_pal = g_variant ? PRESETS[g_preset].light : PRESETS[g_preset].dark;
        g_def = theme_def_find(PRESETS[g_preset].name);   /* NULL for Default */
    }
    /* fixed identities (brand, QR, splash, debug) are the same in every palette; a palette that changes one is
     * refused as a whole rather than half-applied */
    for (int r = THEME_CLR_FIXED_LASTFM; r <= THEME_CLR_FIXED_MEDIA_ARTIST; r++)
        if (g_pal[r] != DEFAULT_DARK[r]) {
            fprintf(stderr, "theme: palette changes fixed role %d, using dark\n", r);
            g_pal = FORK_DISCO[0];
            g_variant = 0;
            g_preset = THEME_PRESET_DISCO;
            g_custom_on = 0;
            g_def = theme_def_find("Disco");
            break;
        }
    g_traits = g_def ? g_def->traits : 0;
    if (g_def && g_def->texture != THEME_TEX_NONE) g_traits |= 1u << THEME_TRAIT_DOT_GRID;   /* textured screens */
    theme_fonts_install();
    theme_install_lvgl();
}
int theme_variant(void) {
    return g_variant;
}
int theme_outdoor(void) {
    return g_outdoor;
}
int theme_preset(void) {
    return g_preset;
}
int theme_custom_active(void) {
    return g_custom_on;
}
lv_color_t theme_preset_color(int preset, theme_color_role_t role) {
    if (!theme_preset_available(preset) || (unsigned)role >= THEME_CLR_COUNT) return lv_color_hex(0xFF00FF);
    return lv_color_hex((g_variant ? PRESETS[preset].light : PRESETS[preset].dark)[role]);
}

uint32_t theme_rgb(theme_color_role_t role) {
    return ((unsigned)role < THEME_CLR_COUNT) ? g_pal[role] : 0xFF00FFu;   /* magenta = a bug, never a silent black */
}
lv_color_t theme_color(theme_color_role_t role) {
    return lv_color_hex(theme_rgb(role));
}
lv_color_t theme_color_mix(lv_color_t foreground, lv_color_t background, uint8_t opacity) {
    return lv_color_mix(foreground, background, opacity);
}
lv_color_t theme_color_from_rgb(uint32_t rgb) {
    return lv_color_hex(rgb & 0xFFFFFFu);
}

const lv_font_t *theme_font_original(int px) {
    switch (px) {
        case 8:
            return &lv_font_montserrat_8;
        case 10:
            return &lv_font_montserrat_10;
        case 12:
            return &lv_font_montserrat_12;
        case 14:
            return &lv_font_montserrat_14;
        case 16:
            return &lv_font_montserrat_16;
        case 18:
            return &lv_font_montserrat_18;
        case 20:
            return &lv_font_montserrat_20;
        case 22:
            return &lv_font_montserrat_22;
        case 24:
            return &lv_font_montserrat_24;
        case 26:
            return &lv_font_montserrat_26;
        case 28:
            return &lv_font_montserrat_28;
        case 30:
            return &lv_font_montserrat_30;
        case 32:
            return &lv_font_montserrat_32;
        case 34:
            return &lv_font_montserrat_34;
        case 36:
            return &lv_font_montserrat_36;
        case 38:
            return &lv_font_montserrat_38;
        case 40:
            return &lv_font_montserrat_40;
        case 42:
            return &lv_font_montserrat_42;
        case 44:
            return &lv_font_montserrat_44;
        case 46:
            return &lv_font_montserrat_46;
        case 48:
            return &lv_font_montserrat_48;
        default:
            return &lv_font_montserrat_16;
    }
}

const lv_font_t *theme_font_base(int px) {
    return px >= 20 ? &lv_font_montserrat_20 : px >= 18 ? &lv_font_montserrat_18 : px >= 16 ? &lv_font_montserrat_16
                    : &lv_font_montserrat_14;
}
int theme_trait(theme_trait_t t) {
    return (unsigned)t < THEME_TRAIT_COUNT && (g_traits >> t & 1u);
}

/* flat list rows: no card, a hairline underneath, accent drill-down chevrons, and the pressed row as an accent-outlined
 * pill (assets/reference/something/library_dark.png). Default theme: nothing changes. */
void theme_list_row(lv_obj_t *row) {
    if (!row || !theme_trait(THEME_TRAIT_FLAT_LISTS)) return;
    int h = lv_obj_get_style_height(row, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, LV_STATE_PRESSED);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(row, 1, 0);
    lv_obj_set_style_border_color(row, TC(BORDER), 0);
    lv_obj_set_style_border_side(row, LV_BORDER_SIDE_FULL, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(row, 2, LV_STATE_PRESSED);
    lv_obj_set_style_border_color(row, TC(ACCENT_PRIMARY), LV_STATE_PRESSED);
    lv_obj_set_style_radius(row, h > 0 ? h / 2 : 24, 0);
    uint32_t n = lv_obj_get_child_count(row);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *c = lv_obj_get_child(row, (int32_t)i);
        if (lv_obj_check_type(c, &lv_label_class) && !strcmp(lv_label_get_text(c), LV_SYMBOL_RIGHT))
            lv_obj_set_style_text_color(c, TC(ACCENT_PRIMARY), 0);
    }
}
char *theme_upper(char *dst, int cap, const char *src) {
    if (!dst || cap <= 0) return dst;
    int n = 0;
    if (src) while (src[n]) {
        unsigned char c = (unsigned char)src[n];
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 1;
        for (int k = 1; k < len; k++)                   /* malformed (a missing or wrong continuation byte, or the */
            if (((unsigned char)src[n + k] & 0xC0) != 0x80) {
                len = 1;
                break;
            }   /* string ends early): one byte */
        if (n + len > cap - 1) break;                   /* would not fit whole: stop at the character boundary */
        for (int k = 0; k < len && src[n + k]; k++) dst[n + k] = src[n + k];
        if (len == 1 && c >= 'a' && c <= 'z') dst[n] = (char)(c - 32);
        n += len;
    }
    dst[n] = 0;
    return dst;
}
char *theme_lower(char *dst, int cap, const char *src) {
    theme_upper(dst, cap, src);                       /* same UTF-8-safe copy and truncation */
    for (char *p = dst; p && *p; p++) if (*p >= 'A' && *p <= 'Z' && (unsigned char)*p < 0x80) *p = (char)(*p + 32);
    return dst;
}
void theme_case_text(lv_obj_t *label, const char *text) {   /* the theme's case only (dates, captions) */
    if (!label) return;
    theme_case_t c = g_def ? g_def->title_case : THEME_CASE_KEEP;
    char buf[160];
    if (c == THEME_CASE_UPPER) theme_upper(buf, sizeof buf, text);
    else if (c == THEME_CASE_LOWER) theme_lower(buf, sizeof buf, text);
    else lv_snprintf(buf, sizeof buf, "%s", text ? text : "");
    lv_label_set_text(label, buf);
}
/* A header title set after its header was laid out (a playlist's name) that is too wide for its box steps down the
 * theme's smaller faces rather than ending in "...", its last line staying where it was. Chosen before the text is
 * set: a dotted label edits its own copy. A title form may add a little (the terminal's "~/"): measured with it. */
#define TITLE_STEPPED THEME_TITLE_STEPPED
const char theme_title_tag = 0;
/* a title's next smaller face: a display-face theme steps inside its own face first (HEADER_SM), so titles don't
 * mix two families, then down the theme's text faces */
const lv_font_t *theme_title_smaller(const lv_font_t *f) {
    const lv_font_t *hf = theme_font(THEME_FONT_HEADER), *hsm = g_def ? g_tfp[THEME_FONT_HEADER_SM] : NULL;
    if (f == hf && hsm && lv_font_get_line_height(hsm) < lv_font_get_line_height(hf)) return hsm;
    return theme_font_smaller(f);
}
static void title_face(lv_obj_t *l, const char *text) {
    if (!g_def) return;
    const lv_font_t *hf = theme_font(THEME_FONT_HEADER), *cur = lv_obj_get_style_text_font(l, 0);
    if ((cur != hf && !lv_obj_has_flag(l, TITLE_STEPPED)) || lv_obj_get_style_width(l, 0) == LV_SIZE_CONTENT) return;
    lv_obj_update_layout(l);
    int room = lv_obj_get_content_width(l);
    if (room <= 0) return;
    char m[168];
    lv_snprintf(m, sizeof m, "%s%s", theme_kit()->title ? "~/" : "", text);
    const lv_font_t *f = hf;
    for (int k = 0; k < 4; k++) {
        lv_point_t sz;
        lv_text_get_size(&sz, m, f, lv_obj_get_style_text_letter_space(l, 0), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        const lv_font_t *sm = theme_title_smaller(f);
        if (sz.x <= room || !sm) break;
        f = sm;
    }
    if (f == cur) return;
    lv_obj_set_style_pad_top(l, lv_obj_get_style_pad_top(l, 0) + lv_font_get_line_height(cur) - lv_font_get_line_height(f), 0);
    lv_obj_set_style_text_font(l, f, 0);
    if (f == hf) lv_obj_remove_flag(l, TITLE_STEPPED);
    else lv_obj_add_flag(l, TITLE_STEPPED);
}
void theme_title_text(lv_obj_t *label, const char *text) {
    if (!label) return;
    theme_case_t c = g_def ? g_def->title_case : THEME_CASE_KEEP;
    char buf[160];
    if (c == THEME_CASE_UPPER) theme_upper(buf, sizeof buf, text);
    else if (c == THEME_CASE_LOWER) theme_lower(buf, sizeof buf, text);
    else lv_snprintf(buf, sizeof buf, "%s", text ? text : "");
    title_face(label, buf);
    /* A content-sized dotted title (blueprint) still has the old text's box when the new text is set, and the label
     * picks its dots against that box: a longer title wrapped, became "..." and then shrank to fit the dots. Set the
     * text at the title's widest instead, so it dots only past that, then let it take its content size again. */
    int fit = lv_obj_get_style_width(label, 0) == LV_SIZE_CONTENT && lv_label_get_long_mode(label) == LV_LABEL_LONG_SCROLL_CIRCULAR;
    if (fit && theme_kit()->title_fit) theme_kit()->title_fit(label, buf);   /* the theme sizes it for this text */
    else if (fit) {
        int32_t mw = lv_obj_get_style_max_width(label, 0);
        if (mw <= 0 || mw >= LV_COORD_MAX || LV_COORD_IS_PCT(mw)) mw = lv_obj_get_content_width(lv_obj_get_parent(label));
        lv_obj_set_width(label, mw);
        lv_obj_update_layout(label);
    }
    if (theme_kit()->title) theme_kit()->title(label, buf);   /* the theme's title form (e.g. "~/library") */
    else lv_label_set_text(label, buf);
    if (fit) lv_obj_set_width(label, LV_SIZE_CONTENT);
}

/* dot grid: one 2x2 dot every 12 px, DOT_GRID on CANVAS, pre-rendered once as a full 360x360 image (a single blit
 * per redraw; tiling a small image would cost ~900 blits on this GPU-less CPU). Built on first use, never freed. */
#define GRID_W 360
#define GRID_H 360
static uint8_t *g_grid_px;
static lv_image_dsc_t g_grid_img;
static uint32_t mix(uint32_t a, uint32_t b, int k) {   /* a -> b by k/256 */
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int ca = a >> sh & 255, cb = b >> sh & 255;
        o |= (uint32_t)(ca + (cb - ca) * k / 256) << sh;
    }
    return o;
}
/* one texel of the active theme's background texture (the texture colour is DOT_GRID) */
static uint32_t texel(int x, int y, uint32_t bg, uint32_t tx, uint32_t ink) {
    switch (g_def ? g_def->texture : THEME_TEX_NONE) {
        case THEME_TEX_DOTS:
            return (x % 12 >= 5 && x % 12 < 7 && y % 12 >= 5 && y % 12 < 7) ? tx : bg;
        case THEME_TEX_GRID:      /* drafting paper: a fine line every 12 px, a rule in the drawing ink every 60 */
            if (x % 60 == 0 || y % 60 == 0) return mix(bg, ink, 72);
            return (x % 12 == 0 || y % 12 == 0) ? tx : bg;
        case THEME_TEX_SCANLINES:
            return (y % 3 == 0) ? tx : bg;
        case THEME_TEX_PAPER: {   /* photocopy grain: sparse deterministic speckle */
            uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            h ^= h >> 16;
            return (h & 1023) < 22 ? tx : bg;
        }
        case THEME_TEX_BEZEL: {   /* hi-fi: minute ticks round the whole rim (no gap: a gap read as a flaw), a longer one every 5 */
            int dx = x - 180, dy = y - 180, r2 = dx * dx + dy * dy;
            if (r2 < 166 * 166 || r2 > 176 * 176) return bg;
            double a = __builtin_atan2(dy, dx) * 60.0 / 6.283185307179586;   /* in minute steps */
            double f = a - __builtin_floor(a + 0.5);
            int m = (int)__builtin_floor(a + 0.5);
            int major = (m % 5) == 0;
            if (!major && r2 < 170 * 170) return bg;
            double half = (major ? 0.9 : 0.5) / 2.0 * 60.0 / (6.283185307179586 * 171);   /* ~1.8 / 1 px wide */
            return (f > -half && f < half) ? tx : bg;
        }
        default:
            return bg;
    }
}
void theme_screen_bg(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    if (!theme_trait(THEME_TRAIT_DOT_GRID)) return;
    if (!g_grid_px) {
        g_grid_px = malloc(GRID_W * GRID_H * 4);
        if (!g_grid_px) return;                       /* out of memory: plain canvas */
        uint32_t bg = theme_rgb(THEME_CLR_CANVAS), dot = theme_rgb(THEME_CLR_DOT_GRID), ink = theme_rgb(THEME_CLR_DECOR_2);
        for (int y = 0; y < GRID_H; y++) for (int x = 0; x < GRID_W; x++) {
            uint32_t c = texel(x, y, bg, dot, ink);
            uint8_t *p = g_grid_px + (y * GRID_W + x) * 4;
            p[0] = c & 255;
            p[1] = c >> 8 & 255;
            p[2] = c >> 16 & 255;
            p[3] = 255;   /* BGRA */
        }
        g_grid_img.header.magic = LV_IMAGE_HEADER_MAGIC;
        g_grid_img.header.cf = LV_COLOR_FORMAT_XRGB8888;
        g_grid_img.header.w = GRID_W;
        g_grid_img.header.h = GRID_H;
        g_grid_img.header.stride = GRID_W * 4;
        g_grid_img.data_size = GRID_W * GRID_H * 4;
        g_grid_img.data = g_grid_px;
    }
    lv_obj_set_style_bg_image_src(root, &g_grid_img, 0);
}

void theme_screen_solid(lv_obj_t *root) {
    if (root) lv_obj_set_style_bg_image_src(root, NULL, 0);
}

/* Font size (Settings > Display, stock's Small / Medium / Large): body text roles move one rung where the
 * fixed-height layouts fit. Large keeps UI_12/UI_14 and USER_14/USER_16 at Medium: enlarging those clips Home
 * controls or overlaps Now Playing metadata. Titles, clocks and display sizes stay fixed. Read once at startup. */
int theme_font_size(void) {
    static int v = -1;
    if (v < 0) {
        v = cfg_get_int("font_size", 1);
        if (v < 0 || v > 2) v = 1;
    }
    return v;
}
static theme_font_role_t sized_role(theme_font_role_t r) {
    static const signed char STEP[THEME_FONT_COUNT][2] = {   /* {Small, Large} replacement, 0 = unchanged */
        [THEME_FONT_UI_14] = { THEME_FONT_UI_12, 0 },
        [THEME_FONT_UI_16] = { THEME_FONT_UI_14, THEME_FONT_UI_18 },
        [THEME_FONT_UI_18] = { THEME_FONT_UI_16, THEME_FONT_UI_20 },
        [THEME_FONT_UI_20] = { THEME_FONT_UI_18, 0 },
        [THEME_FONT_USER_16] = { THEME_FONT_USER_14, 0 },
        [THEME_FONT_USER_18] = { THEME_FONT_USER_16, THEME_FONT_USER_20 },
        [THEME_FONT_USER_20] = { THEME_FONT_USER_18, 0 },
        [THEME_FONT_USER_14] = { 0, 0 } };
    int sz = theme_font_size();
    if (sz == 1 || (unsigned)r >= THEME_FONT_COUNT) return r;
    int n = STEP[r][sz == 0 ? 0 : 1];
    return n ? (theme_font_role_t)n : r;
}
/* Default theme, a language that is not English: Montserrat has neither accents nor Cyrillic nor CJK, so its text
 * sizes get the same fallback chain the user-text fonts use (mutable copies; .fallback cannot be set on the const ones) */
static const lv_font_t *lang_font(int px, const lv_font_t *base) {
    static lv_font_t c[8];
    static const lv_font_t *b[8];
    for (int i = 0; i < 8; i++) {
        if (b[i] == base) return &c[i];
        if (!b[i]) {
            b[i] = base;
            c[i] = *base;
            c[i].fallback = ui_font_cjk(px < 14 ? 14 : px > 20 ? 20 : px);
            return &c[i];
        }
    }
    return base;
}
static const lv_font_t *font_for_role(theme_font_role_t role, int themed) {
    role = sized_role(role);
    if (themed && (unsigned)role < THEME_FONT_COUNT && g_tfp[role]) return g_tfp[role];
    if (i18n_needs_fallback_font()) {
        switch (role) {
            case THEME_FONT_UI_12:
                return lang_font(12, &lv_font_montserrat_12);
            case THEME_FONT_UI_14:
                return lang_font(14, &lv_font_montserrat_14);
            case THEME_FONT_UI_16:
                return lang_font(16, &lv_font_montserrat_16);
            case THEME_FONT_UI_18:
                return lang_font(18, &lv_font_montserrat_18);
            case THEME_FONT_UI_20:
                return lang_font(20, &lv_font_montserrat_20);
            case THEME_FONT_UI_24:
                return lang_font(24, &lv_font_montserrat_24);
            default:
                break;
        }
    }
    switch (role) {
        case THEME_FONT_QS_BOLD_16:
            return &font_inter_bold_16;
        case THEME_FONT_QS_BOLD_18:
            return &font_inter_bold_18;
        case THEME_FONT_QS_BOLD_22:
            return &font_inter_bold_22;
        case THEME_FONT_UI_8:
            return theme_font_original(8);
        case THEME_FONT_UI_26:
            return theme_font_original(26);
        case THEME_FONT_UI_30:
            return theme_font_original(30);
        case THEME_FONT_UI_34:
            return theme_font_original(34);
        case THEME_FONT_UI_38:
            return theme_font_original(38);
        case THEME_FONT_UI_42:
            return theme_font_original(42);
        case THEME_FONT_UI_44:
            return theme_font_original(44);
        case THEME_FONT_UI_46:
            return theme_font_original(46);
        case THEME_FONT_UI_48:
            return theme_font_original(48);
        case THEME_FONT_UI_10:
            return &lv_font_montserrat_10;
        case THEME_FONT_UI_12:
            return &lv_font_montserrat_12;
        case THEME_FONT_UI_14:
            return &lv_font_montserrat_14;
        case THEME_FONT_UI_16:
            return &lv_font_montserrat_16;
        case THEME_FONT_UI_18:
            return &lv_font_montserrat_18;
        case THEME_FONT_UI_20:
            return &lv_font_montserrat_20;
        case THEME_FONT_UI_22:
            return &lv_font_montserrat_22;
        case THEME_FONT_UI_24:
            return &lv_font_montserrat_24;
        case THEME_FONT_UI_28:
            return &lv_font_montserrat_28;
        case THEME_FONT_UI_32:
            return &lv_font_montserrat_32;
        case THEME_FONT_UI_36:
            return &lv_font_montserrat_36;
        case THEME_FONT_UI_40:
            return &lv_font_montserrat_40;
        case THEME_FONT_USER_14:
            return ui_font_cjk(14);
        case THEME_FONT_USER_16:
            return ui_font_cjk(16);
        case THEME_FONT_USER_18:
            return ui_font_cjk(18);
        case THEME_FONT_USER_20:
            return ui_font_cjk(20);
        case THEME_FONT_HEADER:
            return ui_font_cjk(18);
        case THEME_FONT_CLOCK:
            return &lv_font_montserrat_28;
        case THEME_FONT_SAVER_CLOCK:
            return &lv_font_montserrat_40;
        case THEME_FONT_DATE:
            return &lv_font_montserrat_14;
        case THEME_FONT_ICON_20:
            return &font_icons_20;
        case THEME_FONT_ICON_28:
            return &font_icons_28;
        case THEME_FONT_QS_ICON_36:
            return &font_icons_28;
        case THEME_FONT_LAUNCHER_ICON_80:
            return &font_icons_28;
        case THEME_FONT_QS_ICON_28: {
            static lv_font_t base, extra, symbols;
            extern const lv_font_t font_theme_24;
            symbols = font_theme_24;
            extra = font_icons_28;
            extra.fallback = &symbols;
            base = lv_font_montserrat_28;
            base.fallback = &extra;
            return &base;
        }
        default:
            return &lv_font_montserrat_16;
    }
}

/* Every themed font gets the AirPlay glyph (U+E800, the matching size) right behind its own face, ahead of the rest of
 * its fallback chain. Stable per-role copies, refreshed when the role's font changes (theme switch). */
const lv_font_t *airplay_glyph_font(int px);
static const lv_font_t *with_airplay(theme_font_role_t role, const lv_font_t *f) {
    static lv_font_t face[THEME_FONT_COUNT], ap[THEME_FONT_COUNT], seen[THEME_FONT_COUNT];
    static const lv_font_t *src[THEME_FONT_COUNT];
    if (!f || role < 0 || role >= THEME_FONT_COUNT) return f;
    if (src[role] != f || memcmp(&seen[role], f, sizeof *f)) {
        src[role] = f;
        seen[role] = *f;
        ap[role] = *airplay_glyph_font(role_px(role) ? role_px(role) : f->line_height);
        ap[role].fallback = f->fallback;
        face[role] = *f;
        face[role].fallback = &ap[role];
    }
    return &face[role];
}
const lv_font_t *theme_font(theme_font_role_t role) {
    return with_airplay(role, font_for_role(role, 1));
}
const lv_font_t *theme_font_default(theme_font_role_t role) {
    return font_for_role(role, 0);
}

/* WCAG 2 relative luminance / contrast */
static float lin(unsigned c) {
    float v = c / 255.0f;
    return v <= 0.03928f ? v / 12.92f : __builtin_powf((v + 0.055f) / 1.055f, 2.4f);
}
static float lum(uint32_t rgb) {
    return 0.2126f * lin(rgb >> 16 & 255) + 0.7152f * lin(rgb >> 8 & 255) + 0.0722f * lin(rgb & 255);
}
static float contrast(uint32_t a, uint32_t b) {
    float x = lum(a), y = lum(b);
    return x > y ? (x + 0.05f) / (y + 0.05f) : (y + 0.05f) / (x + 0.05f);
}

/* text on a fill of `bg`: the palette's ON_ACCENT while it reads at 3:1 (the rule for glyphs on the accent, below), else
 * black or white, whichever reads better
 * (Default dark passes album/user accents through unchecked, and a light one under white text is unreadable) */
lv_color_t theme_on_color(lv_color_t bg) {
    uint32_t b = lv_color_to_u32(bg) & 0xFFFFFFu, on = g_pal[THEME_CLR_ON_ACCENT] & 0xFFFFFFu;
    if (contrast(on, b) >= 3.0f) return lv_color_hex(on);
    return lv_color_hex(contrast(0x000000u, b) >= contrast(0xFFFFFFu, b) ? 0x000000u : 0xFFFFFFu);
}
/* The album-art accent is fitted (and cached per song) for the default DARK surfaces. Default dark returns it
 * unchanged (the shipped look). Every other palette moves it in small steps, keeping its hue - toward white on a dark
 * palette, toward black on a light one - until it reads at 4.5:1 on the canvas and on surfaces AND glyphs drawn on it
 * (ON_ACCENT) read at 3:1. Both ends always pass (white on dark surfaces with black ON_ACCENT, black on light ones
 * with white ON_ACCENT), so the loop ends. */
lv_color_t theme_accent_from_rgb(uint32_t rgb) {
    rgb &= 0xFFFFFFu;
    if ((g_custom_on && g_custom_fixed_accent) || (g_def && g_def->fixed_accent))
        return lv_color_hex(g_pal[THEME_CLR_ACCENT_PRIMARY]);                  /* the theme's one accent */
    if (th_pairs() || th_blink()) return lv_color_hex(g_pal[THEME_CLR_ACCENT_PRIMARY]);   /* the pair's air; the tongue */
    if (!g_variant && g_preset == 0) return lv_color_hex(rgb);
    uint32_t bg1 = g_pal[THEME_CLR_CANVAS], bg2 = g_pal[THEME_CLR_SURFACE], on = g_pal[THEME_CLR_ON_ACCENT];
    int lighten = !g_variant;
    float r = (float)(rgb >> 16 & 255), g = (float)(rgb >> 8 & 255), b = (float)(rgb & 255);
    uint32_t c = rgb;
    for (int i = 0; i < 200; i++) {
        c = ((uint32_t)(r + 0.5f) << 16) | ((uint32_t)(g + 0.5f) << 8) | (uint32_t)(b + 0.5f);
        if (contrast(c, bg1) >= 4.5f && contrast(c, bg2) >= 4.5f && contrast(c, on) >= 3.0f) break;
        if (lighten) {
            r += (255.0f - r) * 0.05f;
            g += (255.0f - g) * 0.05f;
            b += (255.0f - b) * 0.05f;
        }
        else       {
            r *= 0.95f;
            g *= 0.95f;
            b *= 0.95f;
        }
    }
    return lv_color_hex(c);
}

/* a generated accent (the no-art fallback hue), fitted like an album accent */
lv_color_t theme_accent_from_hsv(uint16_t h, uint8_t s, uint8_t v) {
    lv_color_t c = lv_color_hsv_to_rgb(h, s, v);
    return theme_accent_from_rgb(((uint32_t)c.red << 16) | ((uint32_t)c.green << 8) | c.blue);
}

/* ---- LVGL's built-in theme ---------------------------------------------------------------------------------------
 * LVGL styles every widget with its default theme before the app touches it. Screens that do not restyle a widget
 * (switches, the text-entry cursor/placeholder, plain buttons) would keep LVGL's own colours in every palette, so an
 * overlay theme on top of it re-colours exactly those parts from roles. Only colours: sizes, radii, animations stay
 * LVGL's. Screen-local styles still win over these (they are theme styles). */
static lv_theme_t g_lv_overlay;
static int g_lvgl_styles;
static lv_style_t st_sw_main, st_sw_on, st_sw_knob, st_ta_cursor, st_ta_placeholder, st_btn, st_btn_checked,
                  st_primary_bg, st_arc_track, st_arc_indic;
static void overlay_apply(lv_theme_t *th, lv_obj_t *obj) {
    (void)th;
#if LV_USE_SWITCH
    if (lv_obj_check_type(obj, &lv_switch_class)) {
        lv_obj_add_style(obj, &st_sw_main, 0);
        lv_obj_add_style(obj, &st_sw_on, LV_PART_INDICATOR | LV_STATE_CHECKED);
        lv_obj_add_style(obj, &st_sw_knob, LV_PART_KNOB);
        return;
    }
#endif
#if LV_USE_TEXTAREA
    if (lv_obj_check_type(obj, &lv_textarea_class)) {
        lv_obj_add_style(obj, &st_ta_cursor, LV_PART_CURSOR | LV_STATE_FOCUSED);
        lv_obj_add_style(obj, &st_ta_placeholder, LV_PART_TEXTAREA_PLACEHOLDER);
        return;
    }
#endif
    if (lv_obj_check_type(obj, &lv_button_class)) {
        lv_obj_add_style(obj, &st_btn, 0);
        lv_obj_add_style(obj, &st_btn_checked, LV_STATE_CHECKED);
        return;
    }
#if LV_USE_SLIDER
    if (lv_obj_check_type(obj, &lv_slider_class) || lv_obj_check_type(obj, &lv_bar_class)) {
        lv_obj_add_style(obj, &st_primary_bg, 0);                   /* LVGL draws the track at 20% of this */
        lv_obj_add_style(obj, &st_primary_bg, LV_PART_INDICATOR);
        lv_obj_add_style(obj, &st_primary_bg, LV_PART_KNOB);
        return;
    }
#endif
#if LV_USE_ARC
    if (lv_obj_check_type(obj, &lv_arc_class)) {
        lv_obj_add_style(obj, &st_arc_track, 0);
        lv_obj_add_style(obj, &st_arc_indic, LV_PART_INDICATOR);
        lv_obj_add_style(obj, &st_primary_bg, LV_PART_KNOB);
    }
#endif
    /* Not colours, so not roles: LVGL's pressed (darken 35/255) and disabled (50% toward grey) filters shade
     * whatever role colour is underneath, in every palette. Focus-key/edited outlines need a keypad or encoder,
     * which this UI never attaches. */
}
/* the overlay's colours, again when Tide or Peek changes its pair */
static void lvgl_colours(void) {
    if (!g_lvgl_styles) return;
    lv_style_set_bg_color(&st_sw_main, TC(SWITCH_OFF));
    lv_style_set_bg_color(&st_sw_on, TC(SWITCH_ON));
    lv_style_set_bg_color(&st_sw_knob, TC(SWITCH_KNOB));
    lv_style_set_border_color(&st_ta_cursor, TC(INPUT_CURSOR));
    lv_style_set_text_color(&st_ta_placeholder, TC(INPUT_PLACEHOLDER));
    lv_style_set_bg_color(&st_btn, TC(ACTION_SURFACE));
    lv_style_set_text_color(&st_btn, TC(ON_ACTION));
    lv_style_set_shadow_color(&st_btn, TC(ACTION_SHADOW));
    lv_style_set_bg_color(&st_btn_checked, TC(WIDGET_PRIMARY));
    lv_style_set_text_color(&st_btn_checked, TC(WIDGET_PRIMARY));
    lv_style_set_bg_color(&st_primary_bg, TC(WIDGET_PRIMARY));
    lv_style_set_arc_color(&st_arc_track, TC(WIDGET_TRACK));
    lv_style_set_arc_color(&st_arc_indic, TC(WIDGET_PRIMARY));
}
static void theme_install_lvgl(void) {
    lv_display_t *d = lv_display_get_default();
    lv_theme_t *base = d ? lv_display_get_theme(d) : NULL;
    if (!base || g_lvgl_styles) return;     /* one-shot: a theme change re-launches the UI, so styles never go stale */
    lv_style_t *all[] = { &st_sw_main, &st_sw_on, &st_sw_knob, &st_ta_cursor, &st_ta_placeholder, &st_btn, &st_btn_checked, &st_primary_bg, &st_arc_track, &st_arc_indic };
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) lv_style_init(all[i]);
    g_lvgl_styles = 1;
    lvgl_colours();
    g_lv_overlay = *base;                        /* same fonts + primary/secondary as the base */
    lv_theme_set_parent(&g_lv_overlay, base);
    lv_theme_set_apply_cb(&g_lv_overlay, overlay_apply);
    lv_display_set_theme(d, &g_lv_overlay);
}

/* the active preset's component kit (theme_kit.h); presets without their own kit use Default's builders */
const theme_kit_t *theme_kit_for_active(void) {
    return (g_def && g_def->kit) ? g_def->kit : &theme_kit_default;
}

int theme_ring_light(void) {
    return g_preset == THEME_PRESET_DISCO && g_variant == 1;
}
int theme_auto_supported(void) {
    return g_preset != THEME_PRESET_NULL && !th_dunkel();
}
int th_null(void) {
    return g_preset == THEME_PRESET_NULL;
}
int th_disco(void) {
    return g_preset == THEME_PRESET_DISCO;
}
int th_simple(void) {
    return g_preset == THEME_PRESET_SIMPLE || th_dunkel();
}
int th_squash(void) {
    return g_preset == THEME_PRESET_SIMPLE;
}
int th_dunkel(void) {
    return g_preset == THEME_PRESET_DUNKEL || g_preset == THEME_PRESET_TIDE || g_preset == THEME_PRESET_BLINK || g_preset == THEME_PRESET_PEEK || g_preset == THEME_PRESET_RING;
}
int th_tide(void) {
    return g_preset == THEME_PRESET_TIDE;
}
int th_blink(void) {
    return g_preset == THEME_PRESET_BLINK;
}
int th_peek(void) {
    return g_preset == THEME_PRESET_PEEK;
}
int th_ring(void) {
    return g_preset == THEME_PRESET_RING;
}
int th_pairs(void) {
    return th_tide() || th_peek();
}
int th_disco_family(void) {
    return th_disco() || th_simple();
}
int th_ringlike(void) {
    return g_preset == THEME_PRESET_DISCO || g_preset == THEME_PRESET_ZUNE || th_simple();
}
