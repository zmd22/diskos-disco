/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Braun's building blocks: its type, panels, keys, scales and dials, the header and the styler (theme.c lists them). */
#include "themes/braun/braun.h"
#include <time.h>
#include "theme.h"
#include "config.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "screens.h"
#include "theme_kit.h"
#include "curvelist.h"
#include "fork_theme.h"

/* ---- Inter (converted from the open-source Inter typeface): Medium 12/14/16, Bold 16/18/22, Bold 44 digits;
 * anything outside Latin-1 falls back to the international fonts (ui_font_cjk) ---- */
extern const lv_font_t font_inter_medium_12, font_inter_medium_14, font_inter_medium_16, font_inter_medium_20,
                       font_inter_bold_16, font_inter_bold_18, font_inter_bold_22, font_inter_bold_44,
                       font_inter_bold_44_colon;
extern const lv_font_t diskos_braun_ui_24; /* bundled Inter SemiBold, reused for Braun's larger track title */
const lv_font_t *br_font(int size, int bold) {
    static lv_font_t f[7];
    static int init;
    if (size <= 22) {   /* body text follows Font Size (titles, clocks and figures stay fixed) */
        int sz = theme_font_size();
        if (sz == 0) size -= 2;
        else if (sz == 2) size += 2;
        if (!bold && size >= 22) {
            extern const lv_font_t font_np_inter_22;
            static lv_font_t m22;
            static int i22;
            if (!i22) {
                m22 = font_np_inter_22;
                m22.fallback = ui_font_cjk(20);
                i22 = 1;
            }
            return &m22;
        }
    }
    if (!init) {
        const lv_font_t *src[7] = { &font_inter_medium_12, &font_inter_medium_14, &font_inter_medium_16,
                                    &font_inter_bold_16, &font_inter_bold_18, &font_inter_bold_22, &font_inter_bold_44 };
        const int fb[7] = { 14, 14, 16, 16, 18, 20, 20 };
        for (int i = 0; i < 7; i++) {
            f[i] = *src[i];
            f[i].fallback = ui_font_cjk(fb[i]);
        }
        static lv_font_t colon;
        colon = font_inter_bold_44_colon;
        colon.fallback = f[6].fallback;   /* 44 px: digits, then ':' */
        f[6].fallback = &colon;
        init = 1;
    }
    if (size >= 40) return &f[6];
    if (size == 24 && bold) {
        static lv_font_t title24;
        static int ready;
        if (!ready) {
            title24 = diskos_braun_ui_24;
            title24.fallback = ui_font_cjk(24);
            ready = 1;
        }
        return &title24;
    }
    if (bold) {
        if (size >= 22) return &f[5];
        if (size >= 18) return &f[4];
        return &f[3];
    }
    if (size >= 20) {
        static lv_font_t m20;
        static int i20;
        if (!i20) {
            m20 = font_inter_medium_20;
            m20.fallback = ui_font_cjk(20);
            i20 = 1;
        }
        return &m20;
    }
    if (size >= 16) return &f[2];
    if (size >= 14) return &f[1];
    return &f[0];
}

int br_dark(void) {
    return !theme_variant();
}

/* ---- the grille: one 360x360 image, drawn once into RAM and shared by the screens that show it. Punched holes: a dark
 * dot with a light lower lip. It stands behind objects (the clock, the cover), never behind text. ---- */
static lv_image_dsc_t g_grille;
static uint8_t *g_grille_px;
static uint32_t mix(uint32_t a, uint32_t b, float t) {
    uint32_t o = 0;
    for (int sh = 0; sh <= 16; sh += 8) {
        int x = (int)((a >> sh) & 255), y = (int)((b >> sh) & 255);
        o |= (uint32_t)(x + (int)((y - x) * t)) << sh;
    }
    return o;
}
static const lv_image_dsc_t *grille(void) {
    if (g_grille_px) return &g_grille;
    enum { W = 360, PITCH = 9, CELL = 9 };
    const int stride = W * 4;
    g_grille_px = malloc((size_t)stride * W);
    if (!g_grille_px) return NULL;
    uint32_t bg = BR_BG, dot = BR_DOT, lip = mix(bg, 0xFFFFFF, br_dark() ? 0.07f : 0.7f), cell[CELL][CELL];
    for (int y = 0; y < CELL; y++) for (int x = 0; x < CELL; x++) {
        float dx = x - 4.0f, dy = y - 4.0f, r = sqrtf(dx * dx + dy * dy), rl = sqrtf(dx * dx + (dy - 1.0f) * (dy - 1.0f));
        float in = 2.1f - r + 0.5f, li = 2.1f - rl + 0.5f;            /* coverage of the hole, and of the lip 1 px below it */
        in = in < 0 ? 0 : in > 1 ? 1 : in;
        li = li < 0 ? 0 : li > 1 ? 1 : li;
        cell[y][x] = mix(mix(bg, lip, li), dot, in);
    }
    uint32_t *px = (uint32_t *)g_grille_px;
    for (int y = 0; y < W; y++) for (int x = 0; x < W; x++) px[y * W + x] = 0xFF000000u | cell[y % PITCH][x % PITCH];
    memset(&g_grille, 0, sizeof g_grille);
    g_grille.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_grille.header.cf = LV_COLOR_FORMAT_XRGB8888;
    g_grille.header.w = W;
    g_grille.header.h = W;
    g_grille.header.stride = stride;
    g_grille.data = g_grille_px;
    g_grille.data_size = (uint32_t)stride * W;
    return &g_grille;
}
void br_face(lv_obj_t *root) {
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
}
void br_grille(lv_obj_t *root) {   /* as the root's own background: it survives lv_obj_clean() when a screen rebuilds */
    br_face(root);
    const lv_image_dsc_t *g = grille();
    if (g) lv_obj_set_style_bg_image_src(root, g, 0);
}
lv_obj_t *br_segment(lv_obj_t *root, int y) {
    lv_obj_t *s = lv_obj_create(root);
    lv_obj_remove_style_all(s);
    lv_obj_set_pos(s, 0, y);
    lv_obj_set_size(s, 360, 360 - y);    /* the round screen draws its lower edge */
    lv_obj_set_style_bg_color(s, TC(SURFACE_STRONG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_border_side(s, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(s, 1, 0);
    lv_obj_set_style_border_color(s, TC(BORDER), 0);
    lv_obj_clear_flag(s, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return s;
}
lv_obj_t *br_disc(lv_obj_t *parent, int cx, int cy, int r, uint32_t col) {
    lv_obj_t *d = lv_obj_create(parent);
    lv_obj_remove_style_all(d);
    lv_obj_set_size(d, 2 * r, 2 * r);
    lv_obj_set_pos(d, cx - r, cy - r);
    lv_obj_set_style_radius(d, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(d, theme_color_from_rgb(col), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_clear_flag(d, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    return d;
}
lv_obj_t *br_label(lv_obj_t *parent, const char *txt, const lv_font_t *font, uint32_t col) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, txt);
    if (font) lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, theme_color_from_rgb(col), 0);
    return l;
}
/* ---- keys: a matte convex cap with a hairline edge. A key that is on turns to the opposite colour and lights its lamp,
 * so the state never hangs on colour alone. ---- */
void br_key(lv_obj_t *b) {
    lv_obj_set_style_bg_color(b, TC(CONTROL_KNOB), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    br_depth(b);
}
lv_obj_t *br_lamp(lv_obj_t *key, int y) {
    int w = lv_obj_get_style_width(key, 0);
    lv_obj_t *d = br_disc(key, w / 2, y, 3, BR_ACC);
    lv_obj_add_flag(d, LV_OBJ_FLAG_HIDDEN);
    return d;
}
void br_key_on(lv_obj_t *b, lv_obj_t *icon, lv_obj_t *lamp, int on) {
    lv_color_t c = on ? TC(CONTROL_FILL) : TC(CONTROL_KNOB);
    lv_obj_set_style_bg_color(b, c, 0);
    br_depth(b);
    if (icon) lv_obj_set_style_text_color(icon, on ? TC(CANVAS) : TC(ON_CONTROL), 0);
    if (lamp) {
        if (on) lv_obj_remove_flag(lamp, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(lamp, LV_OBJ_FLAG_HIDDEN);
    }
}
lv_obj_t *br_button(lv_obj_t *parent, int cx, int cy, int r, const char *icon, const lv_font_t *font, int primary) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 2 * r, 2 * r);
    lv_obj_set_pos(b, cx - r, cy - r);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, primary ? TC(ACCENT_PRIMARY) : TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, primary ? TC(PRIMARY_PRESSED) : TC(SURFACE_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, icon ? icon : "");
    if (font) lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, primary ? TC(ON_ACCENT) : TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
    return b;
}
/* a slide switch: moving the cap uncovers the orange under it */
void br_style_switch(lv_obj_t *sw) {
    const lv_style_selector_t on = (lv_style_selector_t)LV_PART_INDICATOR | LV_STATE_CHECKED;
    lv_obj_set_size(sw, 46, 26);
    lv_obj_set_style_radius(sw, 8, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sw, TC(CONTROL_TRACK), LV_PART_MAIN);
    lv_obj_set_style_border_width(sw, 0, LV_PART_MAIN);
    lv_obj_set_style_radius(sw, 8, LV_PART_INDICATOR);
    lv_obj_set_style_radius(sw, 8, on);
    lv_obj_set_style_bg_color(sw, TC(ACCENT_PRIMARY), on);
    lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, on);
    lv_obj_set_style_bg_color(sw, br_dark() ? TC(TEXT_PRIMARY) : TC(SURFACE_STRONG), LV_PART_KNOB);
    lv_obj_set_style_radius(sw, 6, LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -3, LV_PART_KNOB);
    lv_obj_set_style_shadow_width(sw, 0, LV_PART_KNOB);
}

/* ---- the scale: printed ticks and an orange needle, drawn by one object. Straight (the tuning scale) or along the rim.
 * value 0..1000; ticks up to it are dark, the rest pale. br_scale_set() redraws only when the picture changes. ---- */
typedef struct {
    int x0, x1, y;                      /* straight: from, to, centre line */
    float a0, a1;                       /* rim: degrees from, to */
    int r;                              /* rim: outer radius around 180,180; 0 = straight */
    int n, major, value, needle, alert, shown;
} br_scale_t;
static void scale_line(lv_layer_t *L, lv_obj_t *o, const br_scale_t *s, float t, float in, float out, int w, lv_color_t c, int round) {
    lv_area_t a;
    lv_obj_get_coords(o, &a);
    float ox = a.x1 - lv_obj_get_style_x(o, 0), oy = a.y1 - lv_obj_get_style_y(o, 0);
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.color = c;
    d.width = w;
    d.round_start = d.round_end = round;
    if (s->r) {
        float an = (s->a0 + (s->a1 - s->a0) * t) * 0.0174533f;
        d.p1.x = ox + 180 + in * cosf(an);
        d.p1.y = oy + 180 + in * sinf(an);
        d.p2.x = ox + 180 + out * cosf(an);
        d.p2.y = oy + 180 + out * sinf(an);
    } else {
        d.p1.x = d.p2.x = ox + s->x0 + (s->x1 - s->x0) * t;
        d.p1.y = oy + s->y + in;
        d.p2.y = oy + s->y + out;
    }
    lv_draw_line(L, &d);
}
static void scale_draw(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *L = lv_event_get_layer(e);
    const br_scale_t *s = lv_obj_get_user_data(o);
    int lit = s->value < 0 ? -1 : s->value * (s->n - 1) / 1000;
    for (int i = 0; i < s->n; i++) {
        int major = i % s->major == 0, on = i <= lit;
        lv_color_t c = on ? (s->alert ? TC(ACCENT_PRIMARY) : TC(TEXT_PRIMARY)) : TC(TEXT_DISABLED);
        float t = i / (float)(s->n - 1);
        if (s->r) scale_line(L, o, s, t, s->r - (major ? 11 : 7), s->r, major ? 3 : 2, c, 0);
        else scale_line(L, o, s, t, major ? -9 : -5, major ? 9 : 5, major ? 3 : 2, c, 0);
    }
    if (s->needle && s->value >= 0) {
        if (s->r) scale_line(L, o, s, s->value / 1000.0f, s->r - 19, s->r + 1, 5, TC(ACCENT_PRIMARY), 1);
        else scale_line(L, o, s, s->value / 1000.0f, -14, 14, 4, TC(ACCENT_PRIMARY), 1);
    }
}
static void scale_free(lv_event_t *e) {
    free(lv_event_get_user_data(e));
}
static lv_obj_t *scale_make(lv_obj_t *parent, br_scale_t v, int x, int y, int w, int h) {
    br_scale_t *s = malloc(sizeof *s);
    if (!s) return NULL;
    *s = v;
    s->value = s->shown = -1;
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_user_data(o, s);
    lv_obj_add_event_cb(o, scale_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, scale_free, LV_EVENT_DELETE, s);
    kit_keep(o);
    return o;
}
lv_obj_t *br_scale_line(lv_obj_t *parent, int x0, int x1, int y, int n, int major) {
    return scale_make(parent, (br_scale_t){ .x0 = x0, .x1 = x1, .y = y, .n = n, .major = major, .needle = 1 }, x0 - 4, y - 17, x1 - x0 + 9, 35);
}
/* a0..a1 in degrees (clockwise from 3 o'clock), within the top or the bottom third of the rim */
lv_obj_t *br_scale_rim(lv_obj_t *parent, float a0, float a1, int n, int major, int needle) {
    enum { R = 172 };
    int half = (int)(R * fabsf(cosf(a0 * 0.0174533f))) + 6, in = (int)((R - 20) * fabsf(sinf(a0 * 0.0174533f))) - 4;
    int top = sinf((a0 + a1) / 2 * 0.0174533f) < 0;
    return scale_make(parent, (br_scale_t){ .a0 = a0, .a1 = a1, .r = R, .n = n, .major = major, .needle = needle },
                      180 - half, top ? 0 : 180 + in, 2 * half, 180 - in);
}
void br_scale_set(lv_obj_t *o, int value, int alert) {
    br_scale_t *s = o ? lv_obj_get_user_data(o) : NULL;
    if (!s) return;
    if (value > 1000) value = 1000;
    float span = s->r ? s->r * fabsf(s->a1 - s->a0) * 0.0174533f : (float)(s->x1 - s->x0);
    int px = value < 0 ? -1 : s->needle ? (int)(value * span / 1000) : value * (s->n - 1) / 1000;   /* the needle's pixel, or the last lit tick */
    int shown = px * 2 + (alert != 0);
    s->value = value;
    s->alert = alert != 0;
    if (shown == s->shown) return;
    s->shown = shown;
    lv_obj_invalidate(o);
}

/* ---- the clock face: drawn once into a canvas (bezel, minute track, numerals; the 3 gives way to the date window).
 * Only the hands move afterwards. ---- */
lv_obj_t *br_clock_face(lv_obj_t *parent, int cx, int cy, int rd, int numerals) {
    const int D = 2 * rd + 12;
    uint8_t *buf = malloc(LV_CANVAS_BUF_SIZE(D, D, 32, LV_DRAW_BUF_STRIDE_ALIGN));
    if (!buf) return NULL;
    lv_obj_t *cv = lv_canvas_create(parent);
    lv_canvas_set_buffer(cv, buf, D, D, LV_COLOR_FORMAT_ARGB8888);
    lv_obj_set_pos(cv, cx - D / 2, cy - D / 2);
    lv_obj_clear_flag(cv, LV_OBJ_FLAG_CLICKABLE);
    lv_canvas_fill_bg(cv, TC(SURFACE_STRONG), LV_OPA_TRANSP);
    lv_layer_t L;
    lv_canvas_init_layer(cv, &L);
    lv_draw_rect_dsc_t rdsc;
    lv_draw_rect_dsc_init(&rdsc);
    rdsc.radius = LV_RADIUS_CIRCLE;
    rdsc.bg_opa = LV_OPA_COVER;
    rdsc.bg_color = TC(BORDER);                              /* the bezel: a hairline, a step, the dial */
    lv_area_t a = { 0, 0, D - 1, D - 1 };
    lv_draw_rect(&L, &rdsc, &a);
    rdsc.bg_color = TC(SURFACE);
    lv_area_t b = { 1, 1, D - 2, D - 2 };
    lv_draw_rect(&L, &rdsc, &b);
    rdsc.bg_color = TC(SURFACE_STRONG);
    lv_area_t f = { 6, 6, D - 7, D - 7 };
    lv_draw_rect(&L, &rdsc, &f);
    float c = (D - 1) / 2.0f;
    for (int k = 0; k < 60; k++) {
        float an = (-90 + k * 6) * 0.0174533f;
        int major = k % 5 == 0;
        float r1 = rd - (major ? (numerals ? 15 : 24) : 10), r2 = rd - 5;
        lv_draw_line_dsc_t ld;
        lv_draw_line_dsc_init(&ld);
        ld.color = major ? TC(TEXT_PRIMARY) : TC(TEXT_MUTED);
        ld.width = major ? (numerals ? 3 : 4) : 1;
        ld.p1.x = c + r1 * cosf(an);
        ld.p1.y = c + r1 * sinf(an);
        ld.p2.x = c + r2 * cosf(an);
        ld.p2.y = c + r2 * sinf(an);
        lv_draw_line(&L, &ld);
    }
    extern const lv_font_t font_inter_medium_16;
    if (numerals) for (int n = 1; n <= 12; n++) {
        if (n == 3) continue;
        static const char *const NUM[13] = { "", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12" };   /* drawn later: must outlive the loop */
        float an = (-90 + n * 30) * 0.0174533f;
        lv_draw_label_dsc_t td;
        lv_draw_label_dsc_init(&td);
        td.color = TC(TEXT_PRIMARY);
        td.font = &font_inter_medium_16;
        td.text = NUM[n];
        td.align = LV_TEXT_ALIGN_CENTER;
        int h = lv_font_get_line_height(td.font);
        int x = (int)lroundf(c + (rd - 28) * cosf(an)), y = (int)lroundf(c + (rd - 28) * sinf(an));
        lv_area_t ta = { x - 14, y - h / 2, x + 14, y - h / 2 + h };
        lv_draw_label(&L, &td, &ta);
    }
    lv_canvas_finish_layer(cv, &L);
    return cv;
}
/* the date window: a small recess with its text */
lv_obj_t *br_window(lv_obj_t *parent, int cx, int cy, int w, int h) {
    lv_obj_t *l = br_label(parent, "", br_font(14, 1), BR_TXT);
    int fh = lv_font_get_line_height(br_font(14, 1));
    lv_obj_set_size(l, w, h);
    lv_obj_set_pos(l, cx - w / 2, cy - h / 2);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_pad_top(l, (h - fh) / 2, 0);
    lv_obj_set_style_radius(l, 3, 0);
    lv_obj_set_style_bg_color(l, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(l, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(l, TC(BORDER), 0);
    lv_obj_set_style_border_width(l, 1, 0);
    return l;
}
/* "<icon>  14°C  Sunny" -> "<icon> 14°" */
void br_weather_text(lv_obj_t *label, const char *s) {
    if (!label) return;
    const char *p = s;
    while (p && *p && !(*p >= '0' && *p <= '9') && *p != '-') p++;
    char out[32] = "";
    int n = 0;
    if (p && *p) {
        for (const char *c = s; c < p && n < 12; c++) if (*c != ' ') out[n++] = *c;
        if (n) out[n++] = ' ';
        for (; *p && *p != ' ' && *p != 'C' && *p != 'F' && n < 30; p++) out[n++] = *p;
        out[n] = 0;
    }
    if (strcmp(lv_label_get_text(label), out)) lv_label_set_text(label, out);
}
/* Inter with the weather glyphs behind it */
const lv_font_t *br_weather_font(void) {
    extern const lv_font_t font_weather16;
    static lv_font_t f;
    f = *br_font(14, 0);
    f.fallback = &font_weather16;
    return &f;
}

/* Braun: straight rows, no pill, a thin rule; dark / grey text; the playing or focused row (shown in the
 * accent colour, or highlighted, by the list itself) becomes the single orange dot + dark type. Rows of long
 * lists are reused as they scroll, so this runs on every scroll step - only for the visible rows. */
static int saturated(lv_color_t c) {
    int mx = c.red, mn = c.red;
    if (c.green > mx) mx = c.green;
    if (c.blue > mx) mx = c.blue;
    if (c.green < mn) mn = c.green;
    if (c.blue < mn) mn = c.blue;
    return mx - mn > 48;
}
void br_row(lv_obj_t *r) {
    /* Dashboard sections use the shared scroller but are not list pills. */
    if ((lv_obj_get_height(r) > 100 || lv_obj_has_flag(r, CURVELIST_BARE))) return;   /* key rows (Play / Shuffle) stay bare */
    int focus = 0, fresh = 0;          /* fresh: the list (re)coloured this row since our last pass */
    lv_color_t bg = lv_obj_get_style_bg_color(r, 0);
    uint32_t bgv = lv_color_to_u32(bg) & 0xFFFFFF;
    if (lv_obj_get_style_bg_opa(r, 0) > LV_OPA_50 && (bgv == TH_SURF2 || saturated(bg))) focus = 1;   /* lifted (the list's own "current") */
    if (lv_obj_get_style_bg_opa(r, 0) != LV_OPA_TRANSP || lv_obj_get_style_border_width(r, 0) != 1) {   /* first time for this row */
        lv_obj_set_style_bg_opa(r, LV_OPA_TRANSP, 0);
        lv_obj_set_style_bg_color(r, TC(SURFACE), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_radius(r, 0, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, TC(BORDER), 0);
    }
    lv_obj_t *dot = NULL;
    lv_obj_t *labels[16];
    int nl = 0;                               /* the row's labels, one container deep */
    for (uint32_t k = 0; k < lv_obj_get_child_count(r) && nl < 16; k++) {
        lv_obj_t *ch = lv_obj_get_child(r, k);
        if (lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_3)) {
            dot = ch;
            continue;
        }
        if (lv_obj_check_type(ch, &lv_label_class)) {
            labels[nl++] = ch;
            continue;
        }
        if (lv_obj_has_flag(ch, LV_OBJ_FLAG_USER_4)) continue;       /* a key styled by its list (e.g. Play All): leave it */
        for (uint32_t j = 0; j < lv_obj_get_child_count(ch) && nl < 16; j++) {
            lv_obj_t *g = lv_obj_get_child(ch, j);
            if (lv_obj_check_type(g, &lv_label_class)) labels[nl++] = g;
        }
    }
    int seen_title = 0;
    for (int k = 0; k < nl; k++) {
        lv_obj_t *ch = labels[k];
        const char *t = lv_label_get_text(ch);
        int icon = theme_text_icon(t);                 /* a symbol glyph (folder, chevron...) */
        lv_color_t col = lv_obj_get_style_text_color(ch, 0);
        uint32_t cv = lv_color_to_u32(col) & 0xFFFFFF;
        if (!icon && cv != BR_TXT && cv != BR_TXT2 && !(saturated(col) && seen_title)) fresh = 1;   /* the list recoloured this row's text (icons and status colours don't count) */
        if (!icon && saturated(col) && !seen_title) {
            focus = 1;         /* only the title's colour marks the current row: */
            lv_obj_set_style_text_color(ch, TC(TEXT_PRIMARY), 0);
        } /* the dot says it; the title goes dark */
        if (!icon) seen_title = 1;
        int white = (col.red + col.green + col.blue) / 3 > 235;       /* primary text -> black; light greys -> Braun grey */
        uint32_t want = icon ? BR_TXT2 : (white || saturated(col)) ? BR_TXT : BR_TXT2;
        if (cv != BR_TXT && cv != BR_TXT2 && !saturated(col)) lv_obj_set_style_text_color(ch, theme_color_from_rgb(want), 0);   /* leftover greys only: coloured status text keeps its meaning */
    }
    if (!dot) {
        dot = lv_obj_create(r);
        lv_obj_remove_style_all(dot);
        lv_obj_set_size(dot, 8, 8);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, TC(ACCENT_PRIMARY), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_add_flag(dot, LV_OBJ_FLAG_USER_3 | LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(dot, LV_OBJ_FLAG_CLICKABLE);   /* hidden until a row is current */
        lv_obj_align(dot, LV_ALIGN_LEFT_MID, 0, 0);
    }
    if ((int32_t)lv_obj_get_index(dot) != (int32_t)lv_obj_get_child_count(r) - 1) lv_obj_move_to_index(dot, -1);   /* the dot stays last: the row's own children keep their order */
    if (!fresh && !focus && lv_obj_get_style_bg_opa(r, 0) == LV_OPA_TRANSP) return;   /* already ours, unchanged: keep the dot as it was */
    if (focus != !lv_obj_has_flag(dot, LV_OBJ_FLAG_HIDDEN)) {
        if (focus) lv_obj_remove_flag(dot, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
    }
}
#define WATCH_MAX 24
static lv_obj_t *g_watch[WATCH_MAX];
static int g_nwatch;
static lv_timer_t *g_watch_tmr;
static void watch_pass(lv_obj_t *list) {
    uint32_t n = lv_obj_get_child_count(list);
    for (uint32_t i = 0; i < n; i++) {
        lv_obj_t *r = lv_obj_get_child(list, i);
        if (lv_obj_check_type(r, &lv_label_class) || lv_obj_has_flag(r, LV_OBJ_FLAG_IGNORE_LAYOUT) || lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN)) continue;
        lv_area_t a;
        lv_obj_get_coords(r, &a);
        if (a.y2 < -40 || a.y1 > 400) continue;
        br_row(r);
    }
}
static void watch_cb(lv_timer_t *t) {
    (void)t;
    for (int i = 0; i < g_nwatch; i++) if (g_watch[i] && lv_obj_is_visible(g_watch[i])) watch_pass(g_watch[i]);
}
static void watch_del_cb(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    for (int i = 0; i < g_nwatch; i++) if (g_watch[i] == o) g_watch[i] = NULL;
}
/* Braun: keep this list's visible rows styled, whenever and however the list fills them */
void br_watch(lv_obj_t *list, int on) {
    if (!list) return;
    for (int i = 0; i < g_nwatch; i++) if (g_watch[i] == list) {
        if (!on) g_watch[i] = NULL;
        return;
    }
    if (!on) return;
    int slot = -1;
    for (int i = 0; i < g_nwatch; i++) if (!g_watch[i]) {
        slot = i;
        break;
    }
    if (slot < 0) {
        if (g_nwatch >= WATCH_MAX) return;
        slot = g_nwatch++;
    }
    g_watch[slot] = list;
    lv_obj_add_event_cb(list, watch_del_cb, LV_EVENT_DELETE, NULL);
    if (!g_watch_tmr) g_watch_tmr = lv_timer_create(watch_cb, 250, NULL);
}

/* ---- the kit: header, component styles, depth ---- */
void br_keep_tree(lv_obj_t *o) {
    kit_keep(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) br_keep_tree(lv_obj_get_child(o, i));
}
static void back(lv_event_t *e) {
    (void)e;
    screen_back();
}
/* A cap's relief, from its own colour: lighter above, a little darker below, a hairline edge and a short shadow. Pressed,
 * it goes flat. Call after the colour is set. */
void br_depth(lv_obj_t *o) {
    lv_color_t c = lv_obj_get_style_bg_color(o, 0);
    int d = br_dark();
    int pale = c.red + c.green + c.blue > 600;                      /* a dark or an orange cap takes far less light than a white one */
    lv_obj_set_style_bg_color(o, theme_color_mix(TC(FIXED_MEDIA_WHITE), c, pale ? 70 : d ? 10 : 24), 0);
    lv_obj_set_style_bg_grad_color(o, theme_color_mix(TC(FIXED_MEDIA_BLACK), c, d ? 18 : 10), 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_NONE, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(o, TC(SURFACE_PRESSED), LV_STATE_PRESSED);
    br_emboss(o, 1);
}
/* raised: a hairline all round and a short shadow; else only the seam along the top */
void br_emboss(lv_obj_t *o, int raised) {
    lv_obj_set_style_border_side(o, raised ? LV_BORDER_SIDE_FULL : LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, TC(BORDER), 0);
    lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    if (raised) {
        lv_obj_set_style_shadow_color(o, TC(ACTION_SHADOW), 0);
        lv_obj_set_style_shadow_width(o, 6, 0);
        lv_obj_set_style_shadow_offset_y(o, 2, 0);
        lv_obj_set_style_shadow_opa(o, 90, 0);
        lv_obj_set_style_shadow_opa(o, 0, LV_STATE_PRESSED);
    }
}
/* The header title steps down 22 -> 18 -> 16 px to fit beside the back knob, then clips; it refits
 * whenever a screen changes the text (album and folder names). */
#define BR_HDR_Y 46      /* the back key's and the title's shared centre line, inside the circle */
#define BR_HDR_X 111
#define BR_HDR_W 146     /* inside the circle at that height */
static void br_header_fit(lv_obj_t *l) {
    const lv_font_t *steps[3] = {br_font(22, 1), br_font(18, 1), br_font(16, 1)}, *f = steps[2];
    const char *t = lv_label_get_text(l);
    for (int k = 0; k < 3; k++) {
        lv_point_t sz;
        lv_text_get_size(&sz, t, steps[k], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (sz.x <= BR_HDR_W) {
            f = steps[k];
            break;
        }
    }
    if (lv_obj_get_style_text_font(l, 0) != f) lv_obj_set_style_text_font(l, f, 0);
    int h = lv_font_get_line_height(f);
    lv_obj_set_height(l, h);
    lv_obj_set_y(l, BR_HDR_Y-h/2);
}
static void br_header_refit(void *l) {
    if (lv_obj_is_valid(l)) br_header_fit(l);
}
static void br_header_text_cb(lv_event_t *e) {   /* a screen set new text: refit after this frame */
    lv_obj_t *l = lv_event_get_target(e);
    uint32_t h = 0;
    for (const char *c = lv_label_get_text(l); *c; c++) h = h*31+(uint8_t)*c;
    if ((uint32_t)(uintptr_t)lv_obj_get_user_data(l) != h) {
        lv_obj_set_user_data(l, (void *)(uintptr_t)h);
        lv_async_call(br_header_refit, l);
    }
}
lv_obj_t *br_header(lv_obj_t *root, const char *text, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 40, 40);
    lv_obj_set_pos(b, 70, BR_HDR_Y - 20);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_PRESSED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_t *ic = lv_label_create(b);
    lv_label_set_text(ic, LV_SYMBOL_LEFT);
    lv_obj_set_style_text_font(ic, TF(UI_20), 0);
    lv_obj_set_style_text_color(ic, TC(TEXT_PRIMARY), 0);
    lv_obj_center(ic);
    ui_on(b, cb ? cb : back, LV_EVENT_CLICKED, NULL, "nav.back", UI_CORE);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_t *l = br_label(root, text, br_font(22, 1), BR_TXT);
    lv_obj_set_width(l, BR_HDR_W);
    lv_obj_set_x(l, BR_HDR_X);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);   /* not DOT: it rewrites the text the refit measures */
    br_header_fit(l);
    lv_obj_add_event_cb(l, br_header_text_cb, LV_EVENT_DRAW_MAIN_BEGIN, NULL);
    br_keep_tree(b);
    kit_keep(l);
    return l;
}
void br_style(lv_obj_t *o, kit_role_t role) {
    switch (role) {
        case KIT_SCREEN:
            br_face(o);
            break;
        case KIT_TITLE:
            lv_obj_set_style_text_font(o, br_font(22, 1), 0);
            lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), 0);
            break;
        case KIT_CARD:
            if (lv_obj_get_width(o) >= 300) {                 /* a full-width container: the face shows through */
                lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
                lv_obj_set_style_border_width(o, 0, 0);
            }
            else if (lv_obj_get_style_radius(o, 0) != LV_RADIUS_CIRCLE) {
                lv_obj_set_style_radius(o, 14, 0);
                lv_obj_set_style_bg_color(o, TC(SURFACE_STRONG), 0);
            }   /* circles (artwork, discs) stay round */
            break;
        case KIT_ROW:
            br_row(o);
            break;
        case KIT_ROW_TEXT:
            lv_obj_set_style_text_font(o, br_font(20, 0), 0);
            lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), 0);
            break;
        case KIT_ROW_SUB:
            lv_obj_set_style_text_font(o, br_font(14, 0), 0);
            lv_obj_set_style_text_color(o, TC(TEXT_SECONDARY), 0);
            break;
        case KIT_TOGGLE:
            br_style_switch(o);
            break;
        case KIT_SLIDER:
        case KIT_BAR:
            lv_obj_set_style_bg_color(o, TC(CONTROL_TRACK), LV_PART_MAIN);
            lv_obj_set_style_radius(o, 4, LV_PART_MAIN);
            lv_obj_set_style_bg_color(o, TC(ACCENT_PRIMARY), LV_PART_INDICATOR);
            lv_obj_set_style_radius(o, 4, LV_PART_INDICATOR);
            if (role == KIT_SLIDER) {
                lv_obj_set_style_bg_color(o, br_dark() ? TC(TEXT_PRIMARY) : TC(SURFACE_STRONG), LV_PART_KNOB);
                lv_obj_set_style_border_color(o, TC(BORDER), LV_PART_KNOB);
                lv_obj_set_style_border_width(o, 1, LV_PART_KNOB);
            }
            break;
        case KIT_ROLLER:
            lv_obj_set_style_bg_color(o, TC(SURFACE_STRONG), LV_PART_SELECTED);
            lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), LV_PART_SELECTED);
            lv_obj_set_style_text_color(o, TC(TEXT_SECONDARY), LV_PART_MAIN);
            break;
        case KIT_KEYBOARD:
            lv_obj_set_style_bg_color(o, TC(CANVAS), LV_PART_MAIN);
            lv_obj_set_style_bg_color(o, TC(SURFACE_STRONG), LV_PART_ITEMS);
            lv_obj_set_style_bg_color(o, TC(ACCENT_PRIMARY), LV_PART_ITEMS|LV_STATE_PRESSED);
            lv_obj_set_style_text_color(o, TC(ON_ACCENT), LV_PART_ITEMS|LV_STATE_PRESSED);
            lv_obj_set_style_radius(o, 12, LV_PART_ITEMS);
            break;
        case KIT_BUTTON:
        case KIT_ICON_BUTTON:
            if (lv_obj_has_flag(o, LV_OBJ_FLAG_USER_2)) break;   /* an accent-filled primary (e.g. Queue's Play) stays orange */
            if (lv_obj_get_width(o) >= 240 && lv_obj_get_height(o) >= 120) {   /* a clickable page (the letter grid), no key */
                if (lv_obj_get_style_bg_opa(o, 0) > LV_OPA_50) br_face(o);
                break;
            }
            lv_obj_set_style_radius(o, role == KIT_ICON_BUTTON ? LV_RADIUS_CIRCLE : 14, 0);
            br_key(o);
            for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
                lv_obj_t *c = lv_obj_get_child(o, i);
                if (lv_obj_check_type(c, &lv_label_class)) lv_obj_set_style_text_color(c, TC(ON_CONTROL), 0);
            }
            break;
        case KIT_POPUP:
            lv_obj_set_style_bg_color(o, TC(SURFACE_STRONG), 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(o, 22, 0);
            lv_obj_set_style_border_color(o, TC(BORDER), 0);
            break;
        case KIT_TEXTAREA:
            lv_obj_set_style_bg_color(o, TC(SURFACE_STRONG), 0);
            lv_obj_set_style_radius(o, 14, 0);
            lv_obj_set_style_text_color(o, TC(TEXT_PRIMARY), 0);
            break;
        default:
            break;
    }
}
