/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Screensavers for every theme: Cover, Analog, Minimal, Digital, Vinyl and Ring. Each lies over the theme's own
 * screensaver like the GIF does and exists only while it is open. The layout is the same everywhere; the type is the
 * theme's, and so is the accent (the cover's colour, where the theme follows it). The ground is always black.
 *
 * They need no decoder of their own: the covers are the pictures Now Playing already holds. Nothing scrolls, so between
 * two ticks nothing is drawn. Per tick: Analog redraws the second hand's boxes, Ring the few pixels its cover moved,
 * Vinyl turns the label only (a fifth of the screen), 15 times a second. */
#include "theme_module.h"
#include "saver_style.h"
#include "config.h"
#include "ipc.h"
#include "own_theme.h"
#include "screens.h"
#include "state.h"
#include "theme.h"
#include "theme_kit.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

LV_FONT_DECLARE(font_saver_100)
LV_FONT_DECLARE(font_tide_112)
LV_FONT_DECLARE(font_peek_96)

LV_FONT_DECLARE(font_ring_104)
LV_FONT_DECLARE(font_disco_76)
LV_FONT_DECLARE(font_zune_light_96)
LV_FONT_DECLARE(font_classic_64)
LV_FONT_DECLARE(diskos_stone_clk_64)
LV_FONT_DECLARE(null_pixel_70)
LV_FONT_DECLARE(font_weather20)

#define W 360
#define MID 180
#define WHITE 0xF2F2F4
#define GREY  0xA8A8AE
#define FAINT 0x2A2A2E

const char *const saver_style_names[SAVER_STYLES] = { "Theme", "Cover", "Analog", "Minimal", "Digital", "Vinyl", "Ring" };

/* what the screensaver was told last */
static char g_title[256], g_artist[256];
static int g_have;                                   /* a song (or a mode's lines) */

static lv_obj_t *g_box, *g_clock, *g_mer, *g_datel, *g_wxl, *g_battl, *g_titlel, *g_artistl, *g_draw, *g_pic;
static lv_timer_t *g_tick;
static int g_style;                                  /* the one showing */
static int g_clock_y, g_clock_w;                     /* the digits' middle, and the room across */
static lv_font_t g_wxfont, g_wxicons;

/* ---- choosing ----------------------------------------------------------------------------------------------------- */
int saver_style_get(void) {
    int v = cfg_get_int(SAVER_STYLE_KEY, SAVER_THEME);
    if (v <= SAVER_THEME || v >= SAVER_STYLES) v = SAVER_THEME;
    /* Stone, a custom theme and Ring until it has its own: Ring is their screensaver */
    if (v == SAVER_THEME && !own_theme() && !th_disco_family() && !th_null() && !th_braun() && !th_zune() && !th_classic()) return SAVER_RING;
    return v;
}
void saver_style_migrate(void) {
    if (cfg_get_int(SAVER_STYLE_KEY, -1) >= 0) return;
    int old = cfg_get_int("saver_style", 5), used = theme_preset() == THEME_PRESET_RING || theme_preset() == THEME_PRESET_STONE || theme_custom_active();
    /* everyone has the old key at 5 (Ring), but only these themes ever showed it: elsewhere the theme's own stays */
    cfg_set_int(SAVER_STYLE_KEY, used && old >= 0 && old < 5 ? old + 1 : SAVER_THEME);
}

/* ---- small parts -------------------------------------------------------------------------------------------------- */
static lv_color_t rgb(uint32_t c) {
    return theme_color_from_rgb(c);
}
/* the accent, never too dark to be seen on black at the screensaver's brightness */
static lv_color_t accent(void) {
    if (th_classic()) return rgb(WHITE);
    lv_color_t c = ui_media_accent();
    for (int k = 0; k < 12 && ((c.red * 77 + c.green * 150 + c.blue * 29) >> 8) < 110; k++)
        c = theme_color_mix(TC(FIXED_MEDIA_WHITE), c, 32);
    return c;
}
/* the theme's largest numerals */
static const lv_font_t *clock_face(void) {
    if (theme_module() && theme_module()->saver_clock) return theme_module()->saver_clock;
    return th_tide() ? &font_tide_112 : th_peek() ? &font_peek_96 : th_ring() ? &font_ring_104 : th_disco() ? &font_disco_76 :
           th_zune() ? &font_zune_light_96 : th_classic() ? &font_classic_64 : th_null() ? &null_pixel_70 :
           th_squash() || theme_preset() == THEME_PRESET_STONE ? &diskos_stone_clk_64 : &font_saver_100;
}
/* for names and translated words: a theme without type of its own has no accents and no Japanese behind TF() */
static const lv_font_t *names(const lv_font_t *f, int px) {
    return f->fallback ? f : ui_font_cjk(px);
}
static lv_obj_t *text(const char *s, const lv_font_t *f, uint32_t colour, int width, int y) {
    lv_obj_t *l = ot_text(g_box, s, f);
    lv_obj_set_style_text_color(l, rgb(colour), 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, width, lv_font_get_line_height(f));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
static int width(const char *t, const lv_font_t *f) {
    lv_point_t p;
    lv_text_get_size(&p, t, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}
/* digits centred on g_clock_y by their ink, AM/PM small on their foot, the pair centred across. A face too wide for the
 * room is drawn smaller, by the widest time there is, so that the size stays the same all day. */
static void clock_put(void) {
    if (!g_clock) return;
    char hm[16];
    snprintf(hm, sizeof hm, "%s", state_clock()->time);
    char *mer = strchr(hm, ' ');
    if (mer) *mer++ = 0;
    const lv_font_t *f = lv_obj_get_style_text_font(g_clock, 0), *mf = lv_obj_get_style_text_font(g_mer, 0);
    lv_font_glyph_dsc_t g;
    int ink = f->line_height, low = 0, mw = mer ? width("PM", mf) + 6 : 0;
    if (lv_font_get_glyph_dsc(f, &g, '0', 0)) {
        ink = g.box_h;
        low = g.ofs_y;
    }
    int widest = width(mer ? "10:00" : "00:00", f), scale = LV_MIN(256, (g_clock_w - mw) * 256 / LV_MAX(widest, 1));
    int top = f->line_height - f->base_line - low - ink, foot = g_clock_y + (ink / 2 + low) * scale / 256;   /* the baseline */
    ot_put(g_clock, hm);
    ot_put(g_mer, mer ? mer : "");
    int w = width(hm, f) * scale / 256, x = MID - (w + (mer ? mw : 0)) / 2;
    lv_obj_set_style_transform_scale(g_clock, scale, 0);                        /* about its top left corner */
    lv_obj_set_pos(g_clock, x, g_clock_y - (top + ink / 2) * scale / 256);
    lv_obj_set_pos(g_mer, x + w + 6, foot - (mf->line_height - mf->base_line));
}
static void clock_new(int y, int room) {
    g_clock_y = y;
    g_clock_w = room;
    g_clock = ot_text(g_box, "", clock_face());
    g_mer = ot_text(g_box, "", TF(UI_16));
    lv_obj_set_style_text_color(g_clock, rgb(WHITE), 0);
    lv_obj_set_style_text_color(g_mer, rgb(GREY), 0);
    clock_put();
}
/* "<icon>  14°C  Partly cloudy": the whole reading, or without the words */
static void weather_put(void) {
    if (!g_wxl) return;
    char s[sizeof state_weather()->line];
    snprintf(s, sizeof s, "%s", state_weather()->line);
    char *a = strstr(s, "  "), *b = a ? strstr(a + 2, "  ") : NULL;
    if (b && (g_style != SAVER_DIGITAL || width(s, &g_wxfont) > lv_obj_get_style_width(g_wxl, 0))) *b = 0;
    ot_put(g_wxl, s);
}
static void weather_new(int width, int y) {
    const lv_font_t *f = names(TF(UI_18), 18);
    g_wxicons = font_weather20;
    g_wxicons.fallback = f->fallback;
    g_wxfont = *f;
    g_wxfont.fallback = &g_wxicons;
    g_wxl = text("", &g_wxfont, GREY, width, y);
    weather_put();
}
static void song_put(void) {
    if (g_titlel) lv_label_set_text(g_titlel, g_title);
    if (g_artistl) lv_label_set_text(g_artistl, g_artist);
}
static lv_obj_t *canvas(lv_event_cb_t draw) {
    lv_obj_t *o = ot_plain(g_box, 0, 0, W, W);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, NULL);
    return o;
}
static void redraw(int x1, int y1, int x2, int y2) {
    lv_area_t a = { x1, y1, x2, y2 };
    if (g_draw) lv_obj_invalidate_area(g_draw, &a);
}
static int touches(const lv_layer_t *l, int x1, int y1, int x2, int y2) {
    const lv_area_t *c = &l->_clip_area;
    return x2 >= c->x1 && x1 <= c->x2 && y2 >= c->y1 && y1 <= c->y2;
}

/* ---- Cover: the sharp cover, falling into black where the text stands --------------------------------------------- */
static void shade(int y, int h, int from, int to) {
    lv_obj_t *o = ot_plain(g_box, 0, y, W, h);
    lv_obj_set_style_bg_color(o, TC(FIXED_MEDIA_BLACK), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    if (from == to) {
        lv_obj_set_style_bg_opa(o, (lv_opa_t)to, 0);
        return;
    }
    lv_obj_set_style_bg_grad_color(o, TC(FIXED_MEDIA_BLACK), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_main_opa(o, (lv_opa_t)from, 0);
    lv_obj_set_style_bg_grad_opa(o, (lv_opa_t)to, 0);
}
static void cover_put(void) {
    if (!g_pic) return;
    const void *src = saver_mode_active() || !g_have ? NULL : ui_current_sharp_img();
    int blurred = 0;
    if (!src && g_have && !saver_mode_active() && (src = ui_current_backdrop_img())) blurred = 1;
    lv_image_set_src(g_pic, NULL);
    ot_show(g_pic, src != NULL);
    if (!src) return;
    lv_image_set_src(g_pic, src);
    lv_obj_set_pos(g_pic, blurred ? 0 : -2, blurred ? 0 : -2);
    lv_obj_invalidate(g_pic);
}
static void cover_new(void) {
    g_pic = lv_image_create(g_box);
    kit_keep(g_pic);
    shade(0, 90, 40, 40);
    shade(90, 140, 40, 226);
    shade(230, 130, 226, 226);
    g_datel = text(state_clock()->date, TF(UI_18), 0xD6D6DA, 260, 133);
    clock_new(208, 280);
    g_titlel = text("", names(TF(UI_20), 20), WHITE, 256, 262);
    g_artistl = text("", names(TF(UI_16), 16), GREY, 214, 290);
    cover_put();
}

/* ---- Analog ------------------------------------------------------------------------------------------------------- */
static int g_s = -1, g_m, g_h;                       /* what the hands show: seconds, minutes, minutes of the 12 hours */
static void line(lv_layer_t *l, int deg10, int r1, int r2, int width, lv_color_t c, int round) {
    float s = sinf((float)deg10 * 0.00174533f), k = cosf((float)deg10 * 0.00174533f);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = width;
    d.round_start = d.round_end = round;
    d.p1.x = MID + (int)lroundf(s * (float)r1);
    d.p1.y = MID - (int)lroundf(k * (float)r1);
    d.p2.x = MID + (int)lroundf(s * (float)r2);
    d.p2.y = MID - (int)lroundf(k * (float)r2);
    int x1 = LV_MIN(d.p1.x, d.p2.x) - width, x2 = LV_MAX(d.p1.x, d.p2.x) + width, y1 = LV_MIN(d.p1.y, d.p2.y) - width, y2 = LV_MAX(d.p1.y, d.p2.y) + width;
    if (touches(l, x1, y1, x2, y2)) lv_draw_line(l, &d);
}
static void dot(lv_layer_t *l, int x, int y, int r, lv_color_t c) {
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    d.radius = LV_RADIUS_CIRCLE;
    lv_area_t a = { x - r, y - r, x + r - 1, y + r - 1 };
    lv_draw_rect(l, &d, &a);
}
static void marks_draw(lv_event_t *e) {
    lv_layer_t *l = lv_event_get_layer(e);
    for (int i = 0; i < 60; i++) {
        if (i % 5) line(l, i * 60, 170, 174, 2, rgb(0x55555B), 0);
        else line(l, i * 60, i % 15 ? 160 : 154, 174, i % 15 ? 3 : 5, rgb(i % 15 ? GREY : WHITE), 0);
    }
}
static void hands_draw(lv_event_t *e) {
    lv_layer_t *l = lv_event_get_layer(e);
    if (g_s < 0) return;
    lv_color_t black = TC(FIXED_MEDIA_BLACK), white = rgb(WHITE), a = accent();
    line(l, g_h * 5, 0, 90, 8, white, 1);
    line(l, g_m * 60, 0, 144, 9, black, 1);          /* a black edge keeps the hands apart where they cross */
    line(l, g_m * 60, 0, 144, 5, white, 1);
    line(l, g_s * 60, -28, 156, 2, a, 0);
    dot(l, MID, MID, 7, a);
    dot(l, MID, MID, 2, black);
}
static void hand_box(int deg10, int r, int width) {
    int x = MID + (int)lroundf(sinf((float)deg10 * 0.00174533f) * (float)r), y = MID - (int)lroundf(cosf((float)deg10 * 0.00174533f) * (float)r);
    int tx = MID - (x - MID) / 5, ty = MID - (y - MID) / 5;                 /* the second hand's tail */
    redraw(LV_MIN(x, tx) - width, LV_MIN(y, ty) - width, LV_MAX(x, tx) + width, LV_MAX(y, ty) + width);
}
/* the date stands where neither hand lies: under the middle, else above, right or left of it */
static void date_put(void) {
    static const struct { int deg, x, y; } SPOT[4] = { { 180, 0, 62 }, { 0, 0, -62 }, { 90, 68, 0 }, { 270, -68, 0 } };
    int i, hand[2] = { g_h / 2, g_m * 6 };
    for (i = 0; i < 3; i++) {
        int room = i < 2 ? 42 : 18, hit = 0;                                     /* a line of text is wide: more room above and below */
        for (int k = 0; k < 2; k++) {
            int d = abs(hand[k] - SPOT[i].deg);
            hit |= LV_MIN(d, 360 - d) < room;
        }
        if (!hit) break;
    }
    lv_obj_align(g_datel, LV_ALIGN_CENTER, SPOT[i].x, SPOT[i].y);
    char s[sizeof state_clock()->date];
    snprintf(s, sizeof s, "%s", state_clock()->date);
    char *month = strrchr(s, ' ');
    if (month && i >= 2) *month = 0;                                             /* "Sun 27": the numeral stands close by */
    ot_put(g_datel, s);
}
static void hands_tick(void) {
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    if (t.tm_sec == g_s) return;
    int h = t.tm_hour % 12 * 60 + t.tm_min;
    int minute = g_s < 0 || h != g_h;
    if (minute) redraw(0, 0, W - 1, W - 1);
    else hand_box(g_s * 60, 156, 4);
    g_s = t.tm_sec;
    g_m = t.tm_min;
    g_h = h;
    if (minute) date_put();
    hand_box(g_s * 60, 156, 4);
}
static void analog_new(void) {
    static const struct { const char *s; int x, y; } N[4] = { { "12", 0, -132 }, { "3", 134, 0 }, { "6", 0, 132 }, { "9", -134, 0 } };
    canvas(marks_draw);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *n = ot_text(g_box, N[i].s, TF(UI_28));
        lv_obj_set_style_text_color(n, rgb(WHITE), 0);
        lv_obj_align(n, LV_ALIGN_CENTER, N[i].x, N[i].y);
    }
    g_datel = text(state_clock()->date, TF(UI_16), GREY, 112, 234);
    g_draw = canvas(hands_draw);
    g_s = -1;
    hands_tick();
}

/* ---- Ring: the song runs round the clock, its cover rides at the head --------------------------------------------- */
#define RING_R 153
#define RIDER 44
static int g_deg = -1, g_rx, g_ry;                   /* the head: whole degrees, and the rider's middle */
static int ring_on(void) {
    return g_deg >= 0;
}
static void arc(lv_layer_t *l, int a1, int a2, int width, lv_color_t c) {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.center.x = d.center.y = MID;
    d.radius = RING_R + width / 2;
    d.width = width;
    d.color = c;
    d.start_angle = a1 - 90;
    d.end_angle = a2 - 90;
    if (d.start_angle < 0) {
        d.start_angle += 360;
        d.end_angle += 360;
    }
    lv_draw_arc(l, &d);
}
static void ring_draw(lv_event_t *e) {
    lv_layer_t *l = lv_event_get_layer(e);
    if (!ring_on()) return;
    lv_color_t a = accent();
    arc(l, 0, 360, 2, rgb(FAINT));
    for (int from = 0; from < g_deg; from += 15) {   /* brighter towards the head */
        int to = LV_MIN(from + 15, g_deg);
        arc(l, from, to, 4, theme_color_mix(a, TC(FIXED_MEDIA_BLACK), (uint8_t)(70 + 185 * to / LV_MAX(g_deg, 90))));
    }
    dot(l, g_rx, g_ry, RIDER / 2 + 4, TC(FIXED_MEDIA_BLACK));
    dot(l, g_rx, g_ry, RIDER / 2, th_classic() ? rgb(GREY) : theme_color_mix(a, TC(FIXED_MEDIA_BLACK), 150));   /* no cover: a plain disc */
}
static void ring_put(void) {
    long pos = 0, dur = 0;
    int playing, on = saver_song(&pos, &dur, &playing) && dur > 0;
    if (!g_draw) return;
    if (!on) {
        if (ring_on()) redraw(0, 0, W - 1, W - 1);
        g_deg = -1;
        ot_show(g_pic, 0);
        return;
    }
    float turn = (float)LV_CLAMP(0, pos, dur) / (float)dur;
    int x = MID + (int)lroundf(sinf(turn * 6.2831853f) * RING_R), y = MID - (int)lroundf(cosf(turn * 6.2831853f) * RING_R);
    int deg = (int)(turn * 360.0f), first = !ring_on();
    if (!first && x == g_rx && y == g_ry) return;
    int far = first || deg < g_deg || deg > g_deg + 3;
    int r = RIDER / 2 + 5, ox = g_rx, oy = g_ry;
    g_deg = deg;
    g_rx = x;
    g_ry = y;
    if (far) redraw(0, 0, W - 1, W - 1);
    else redraw(LV_MIN(x, ox) - r, LV_MIN(y, oy) - r, LV_MAX(x, ox) + r, LV_MAX(y, oy) + r);
    lv_obj_set_pos(g_pic, x - RIDER / 2, y - RIDER / 2);
    ot_show(g_pic, lv_obj_get_child_count(g_pic) && lv_image_get_src(lv_obj_get_child(g_pic, 0)) != NULL);
}
static void rider_put(void) {
    if (!g_pic) return;
    const lv_image_dsc_t *d = saver_mode_active() || !g_have ? NULL : ui_current_cover_dsc();
    lv_obj_t *img = lv_obj_get_child(g_pic, 0);
    lv_image_set_src(img, d);
    if (d && d->header.w > 0) {
        lv_image_set_scale(img, (uint32_t)(RIDER * 256 / d->header.w) + 2);
        lv_obj_center(img);
    }
    ot_show(g_pic, d && ring_on());
}
static void ring_new(void) {
    g_draw = canvas(ring_draw);
    g_deg = -1;
    weather_new(150, 76);
    clock_new(152, 214);
    g_titlel = text("", names(TF(UI_24), 24), WHITE, 236, 212);
    lv_obj_set_style_text_color(g_titlel, accent(), 0);
    g_artistl = text("", names(TF(UI_18), 18), GREY, 210, 246);
    g_pic = ot_plain(g_box, 0, 0, RIDER, RIDER);
    lv_obj_set_style_radius(g_pic, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(g_pic, true, 0);
    kit_keep(lv_image_create(g_pic));
    lv_obj_add_flag(g_pic, LV_OBJ_FLAG_HIDDEN);
    rider_put();
    ring_put();
}

/* ---- Vinyl: a black record under a still light; only its label, the cover, turns ----------------------------------- */
#define LABEL 172                                    /* across */
static uint32_t *g_disc;                             /* W x W, XRGB: the record */
static uint32_t *g_label;                            /* LABEL x LABEL, XRGB: the cover, upright */
static lv_image_dsc_t g_discd;
static int g_angle, g_spinning;                      /* 0.1 degree */
static uint32_t g_t0;
static int g_a0;
#define TURN_MS 27000

static void record_bake(void) {
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) {
        int dx = 2 * x + 1 - W, dy = 2 * y + 1 - W, r2 = dx * dx + dy * dy;     /* half pixels */
        uint32_t *p = &g_disc[y * W + x];
        *p = 0xFF000000;
        if (r2 > 358 * 358) continue;
        float r = sqrtf((float)r2) / 2;
        int ri = (int)(r * 2), v = 15 + (ri * 37 % 7) - (ri * 53 % 5);           /* the grooves: uneven from one to the next */
        if (r > 175) v = 30;                                                     /* the rim */
        else if (r < 94) v = 13;                                                 /* the run-out */
        else if (fabsf(r - 118) < 1 || fabsf(r - 141) < 1 || fabsf(r - 160) < 1) v = 6;   /* between the songs */
        float c = (0.5f * (float)(dx * dx - dy * dy) + 0.866f * 2 * (float)dx * (float)dy) / (float)r2;      /* cos 2(a - 30 degrees) */
        if (c > 0) {
            float s = c * c;
            s *= s;
            s *= s * s;                                                          /* narrow */
            v += (int)(s * (float)(r < 94 ? 34 : 58 + (ri * 37 % 7) * 3));
        }
        if (r > 178) v = v * 2 / 3;
        if (r < 7) v = 0;                                                        /* the hole */
        *p = 0xFF000000u | (uint32_t)v << 16 | (uint32_t)v << 8 | (uint32_t)(v + v / 12);
    }
}
/* the label from the sharp cover (three bytes a pixel) or Now Playing's smaller one (four), averaged down */
static int label_make(void) {
    const lv_image_dsc_t *d = ui_current_sharp_img();
    if (!d) d = ui_current_cover_dsc();
    int bpp = !d ? 0 : d->header.cf == LV_COLOR_FORMAT_RGB888 ? 3 : 4, w = d ? d->header.w : 0, h = d ? d->header.h : 0;
    uint32_t plain = lv_color_to_u32(theme_color_mix(accent(), TC(FIXED_MEDIA_BLACK), 170));
    for (int y = 0; y < LABEL; y++) for (int x = 0; x < LABEL; x++) {
        if (!w || !h) {
            g_label[y * LABEL + x] = plain;
            continue;
        }
        int x1 = x * w / LABEL, x2 = LV_MAX((x + 1) * w / LABEL, x1 + 1), y1 = y * h / LABEL, y2 = LV_MAX((y + 1) * h / LABEL, y1 + 1);
        unsigned b = 0, g = 0, r = 0, n = 0;
        for (int v = y1; v < y2; v++) for (int u = x1; u < x2; u++, n++) {
            const uint8_t *q = d->data + v * d->header.stride + u * bpp;
            b += q[0];
            g += q[1];
            r += q[2];
        }
        g_label[y * LABEL + x] = 0xFF000000u | r / n << 16 | g / n << 8 | b / n;
    }
    return w > 0;
}
static inline uint32_t blend(uint32_t a, uint32_t b, uint32_t w) {              /* a..b, w in 0..256 */
    uint32_t rb = (((a & 0xFF00FFu) * (256 - w) + (b & 0xFF00FFu) * w) >> 8) & 0xFF00FFu;
    uint32_t g = (((a & 0xFF00u) * (256 - w) + (b & 0xFF00u) * w) >> 8) & 0xFF00u;
    return rb | g;
}
/* the label, turned, into the record. Fixed point, bilinear; its edge blends into the run-out */
__attribute__((optimize("O2"))) static void label_turn(void) {
    if (!g_disc || !g_label) return;
    float a = (float)g_angle * 0.00174533f;
    int32_t c = (int32_t)lroundf(cosf(a) * 65536.0f), s = (int32_t)lroundf(sinf(a) * 65536.0f);
    const int half = LABEL / 2, rim = half - 2;
    for (int y = -rim; y < rim; y++) {
        int span = ot_isqrt(rim * rim - y * y);
        uint32_t *o = g_disc + (MID + y) * W + MID;
        int32_t u = -span * c + y * s + (half << 16), v = span * s + y * c + (half << 16);
        for (int x = -span; x < span; x++, u += c, v -= s) {
            int r2 = x * x + y * y;
            if (r2 < 42) continue;                                               /* the hole */
            const uint32_t *q = g_label + (v >> 16) * LABEL + (u >> 16);
            uint32_t fx = (u >> 8) & 0xFF, fy = (v >> 8) & 0xFF;
            uint32_t px = blend(blend(q[0], q[1], fx), blend(q[LABEL], q[LABEL + 1], fx), fy);
            if (r2 > (rim - 1) * (rim - 1)) px = blend(px, 0x0D0D0E, 128);
            o[x] = 0xFF000000u | px;
        }
    }
    lv_image_cache_drop(&g_discd);
    redraw(MID - half, MID - half, MID + half, MID + half);
}
static void spin_tick(void) {
    if (!g_spinning) return;
    g_angle = (g_a0 + (int)((uint64_t)lv_tick_elaps(g_t0) * 3600 / TURN_MS)) % 3600;
    label_turn();
}
static int vinyl_new(void) {
    g_disc = malloc((size_t)W * W * 4);
    g_label = malloc((size_t)LABEL * LABEL * 4);
    if (!g_disc || !g_label) return 0;
    record_bake();
    label_make();
    memset(&g_discd, 0, sizeof g_discd);
    g_discd.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_discd.header.cf = LV_COLOR_FORMAT_XRGB8888;
    g_discd.header.w = g_discd.header.h = W;
    g_discd.header.stride = W * 4;
    g_discd.data = (const uint8_t *)g_disc;
    g_discd.data_size = (uint32_t)W * W * 4;
    g_draw = lv_image_create(g_box);
    kit_keep(g_draw);
    lv_image_set_src(g_draw, &g_discd);
    label_turn();
    return 1;
}

/* ---- the two without a picture ------------------------------------------------------------------------------------ */
static void minimal_new(void) {
    clock_new(MID, 300);
}
static void battery_put(void) {                      /* under the weather, or in its place */
    if (!g_battl) return;
    char b[32] = "";
    int charging = state_status()->charging, pct = state_status()->batt;
    if (pct >= 0) snprintf(b, sizeof b, "%s  %d%%", ot_batt_glyph(pct, charging), pct);
    ot_put(g_battl, b);
    lv_obj_set_y(g_battl, state_weather()->line[0] ? 276 : 246);
}
static void digital_new(void) {
    g_datel = text(state_clock()->date, TF(UI_22), WHITE, 250, 92);
    clock_new(MID, 300);
    weather_new(290, 244);
    g_battl = text("", TF(UI_16), 0x7E7E84, 200, 276);
    battery_put();
}

/* ---- showing ------------------------------------------------------------------------------------------------------ */
static void tick(lv_timer_t *t) {
    (void)t;
    if (g_style == SAVER_ANALOG) hands_tick();
    else if (g_style == SAVER_RING) ring_put();
    else if (g_style == SAVER_VINYL) spin_tick();
}
int saver_style_on(void) {
    return g_box != NULL;
}
int saver_style_bright(void) {                       /* the record is there to be looked at; the clocks are dimmed */
    return g_box && g_style == SAVER_VINYL;
}
void saver_style_hide(void) {
    if (g_tick) lv_timer_delete(g_tick);
    g_tick = NULL;
    if (g_box) lv_obj_delete(g_box);
    g_box = g_clock = g_mer = g_datel = g_wxl = g_battl = g_titlel = g_artistl = g_draw = g_pic = NULL;
    if (g_disc) lv_image_cache_drop(&g_discd);
    free(g_disc);
    free(g_label);
    g_disc = g_label = NULL;
    g_spinning = 0;
}
static void clock_show(lv_obj_t *box) {
    (void)box;
    clock_put();
    if (g_style == SAVER_ANALOG) date_put();
    else if (g_datel) ot_put(g_datel, state_clock()->date);
}
static void weather_show(lv_obj_t *box) {
    (void)box;
    weather_put();
    battery_put();                                   /* it moves up into an empty weather line */
}
static void battery_show(lv_obj_t *box) {
    (void)box;
    battery_put();
}
void saver_style_show(lv_obj_t *root) {
    saver_style_hide();
    int s = saver_style_get();
    if (!root || s == SAVER_THEME) return;
    /* Cover and Vinyl show a song that plays. Without one: the time. Another mode's lines stand on Cover, without a picture */
    if (s == SAVER_VINYL && saver_mode_active()) s = SAVER_COVER;
    if ((s == SAVER_COVER || s == SAVER_VINYL) && !saver_mode_active() && !(g_have && ui_is_playing())) s = SAVER_MINIMAL;
    g_box = ot_plain(root, 0, 0, W, W);
    kit_bare(g_box);
    lv_obj_set_style_bg_color(g_box, TC(FIXED_MEDIA_BLACK), 0);
    lv_obj_set_style_bg_opa(g_box, LV_OPA_COVER, 0);                             /* nothing below is drawn */
    if (s == SAVER_VINYL && !vinyl_new()) {
        free(g_disc);
        free(g_label);
        g_disc = g_label = NULL;
        s = SAVER_COVER;
    }
    g_style = s;
    if (s == SAVER_COVER) cover_new();
    else if (s == SAVER_ANALOG) analog_new();
    else if (s == SAVER_MINIMAL) minimal_new();
    else if (s == SAVER_DIGITAL) digital_new();
    else if (s == SAVER_RING) ring_new();
    song_put();
    state_watch_clock(g_box, clock_show);
    state_watch_weather(g_box, weather_show);
    state_watch_status(g_box, battery_show);
    if (s == SAVER_ANALOG || s == SAVER_RING) g_tick = lv_timer_create(tick, 1000, NULL);
}
void saver_style_track(const char *title, const char *artist) {
    g_have = title != NULL;
    snprintf(g_title, sizeof g_title, "%s", title ? title : "");
    snprintf(g_artist, sizeof g_artist, "%s", artist ? artist : "");
    if (!g_box) return;
    song_put();
    if (g_style == SAVER_COVER) cover_put();
    else if (g_style == SAVER_VINYL) {
        label_make();
        label_turn();
    } else if (g_style == SAVER_RING) {
        rider_put();
        ring_put();
    }
}
void saver_style_accent(void) {
    if (!g_box || (g_style != SAVER_RING && g_style != SAVER_ANALOG)) return;
    if (g_style == SAVER_RING) lv_obj_set_style_text_color(g_titlel, accent(), 0);
    redraw(0, 0, W - 1, W - 1);
}
void saver_style_spin(int playing) {
    int on = playing && g_box && g_style == SAVER_VINYL;
    if (on == g_spinning) return;
    g_spinning = on;
    if (on) {
        g_a0 = g_angle;
        g_t0 = lv_tick_get();
        if (!g_tick) g_tick = lv_timer_create(tick, 66, NULL);
    } else if (g_tick && g_style == SAVER_VINYL) {
        lv_timer_delete(g_tick);
        g_tick = NULL;
    }
}
