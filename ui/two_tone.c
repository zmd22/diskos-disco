/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The pairs of colours, and a palette made of one (two_tone.h). */
#include "two_tone.h"
#include "config.h"
#include "simple_theme.h"
#include <stdlib.h>
#include <string.h>

/* The cover's hue picks the pair from this list; every pair reads at 4.5:1 or better both ways round. */
static const struct {
    int hue;                                        /* the cover hue it stands for, degrees; -1 = a cover without colour */
    uint32_t air, water;
} PAIRS[TWO_TONE_PAIRS + TWO_TONE_MIXES] = {
    { 225, TWO_TONE_IDLE, 0x0B3F9E },                    /* first: also what shows with no song */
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
    TWO_TONE_LIST(MIX)                                 /* chosen in settings (the cfg key), whatever the cover is */
    #undef MIX
};
static uint32_t mix_rgb(uint32_t a, uint32_t b, int t) {   /* t/256 of a over b */
    uint32_t o = 0;
    for (int s = 0; s <= 16; s += 8) {
        int x = (int)(a >> s & 255), y = (int)(b >> s & 255);
        o |= (uint32_t)((y * 256 + (x - y) * t + 128) >> 8) << s;
    }
    return o;
}
void two_tone_pair(const two_tone_t *t, int i, uint32_t *air, uint32_t *water) {
    if (i < 0 || i >= TWO_TONE_PAIRS + TWO_TONE_MIXES) i = 0;
    *air = PAIRS[i].air;
    *water = PAIRS[i].water;
    if (t->darker && i < TWO_TONE_PAIRS) *water = mix_rgb(0, *water, 128);
}
static int pair_for(uint32_t rgb) {
    int h = theme_rgb_hue(rgb), best = 0, dist = 999;
    if (h < 0) return TWO_TONE_PAIRS - 1;
    for (int i = 0; i < TWO_TONE_PAIRS; i++) {
        if (PAIRS[i].hue < 0) continue;
        int k = abs(h - PAIRS[i].hue);
        if (k > 180) k = 360 - k;
        if (k < dist) {
            dist = k;
            best = i;
        }
    }
    return best;
}
static int pair_wanted(const two_tone_t *t) {       /* 0 = the cover's, else a mix */
    int m = cfg_get_int(t->cfg, 0);
    return m > 0 && m <= TWO_TONE_MIXES ? TWO_TONE_PAIRS + m - 1 : t->cover;
}
static int brightest(uint32_t c) {
    int r = (int)(c >> 16 & 255), g = (int)(c >> 8 & 255), b = (int)(c & 255), m = r > g ? r : g;
    return m > b ? m : b;
}
void two_tone_palettes(two_tone_t *t) {
    uint32_t air, water;
    t->pair = pair_wanted(t);
    two_tone_pair(t, t->pair, &air, &water);
    memcpy(t->old, t->pal[0], sizeof t->old);
    for (int v = 0; v < 2; v++) {
        uint32_t *p = t->pal[v];
        uint32_t deep = mix_rgb(0, water, 77), low = mix_rgb(0, water, 40);   /* an empty bubble; a press */
        if (t->darker || brightest(water) < 0x24) deep = mix_rgb(air, water, 38), low = mix_rgb(air, water, 60);   /* black gets no darker */
        if (brightest(air) < 0x24) deep = mix_rgb(0, water, 40), low = mix_rgb(0, water, 66);           /* white greys soon enough */
        memcpy(p, theme_default_dark(), sizeof t->pal[v]);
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
int two_tone_cover(two_tone_t *t, uint32_t rgb) {
    if (rgb != t->pal[0][THEME_CLR_ACCENT_PRIMARY]) {
        t->cover = pair_for(rgb);
        for (int i = 0; i < TWO_TONE_PAIRS; i++) if (rgb == PAIRS[i].air) t->cover = 0;   /* no song: the first pair */
    }
    if (pair_wanted(t) == t->pair) return 0;
    two_tone_pair(t, t->pair, &t->old_air, &t->old_water);
    two_tone_palettes(t);
    return 1;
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
uint32_t two_tone_map(const two_tone_t *t, uint32_t c) {
    c &= 0xFFFFFFu;
    for (int r = 0; r < THEME_CLR_COUNT; r++) if (t->old[r] == c) return t->pal[0][r];
    if (c == 0 || c == 0xFFFFFF) return c;
    uint32_t air, water;
    two_tone_pair(t, t->pair, &air, &water);
    int at = on_line(c, t->old_water, t->old_air);
    if (at >= 0) return mix_rgb(air, water, at * 4);
    at = on_line(c, t->old_water, 0);
    return at >= 0 ? mix_rgb(0, water, at * 4) : c;
}
#define NAME(name, air, water) , name
const char *two_tone_names[1 + TWO_TONE_MIXES] = { "From the cover" TWO_TONE_LIST(NAME) };
void two_tone_setting(int v) {
    (void)v;
    if (theme_two_tone_changed()) simple_accent_changed(0, 0);
}
