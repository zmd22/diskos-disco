/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* theme_kits.c - each unique theme's component kit (theme_kit.h): its styler and the builders it replaces. */
#include "theme.h"
#include "theme_kit.h"
#include "screens.h"
#include <string.h>
#include "theme_fonts.h"
#include "ui.h"



/* A's builders participate in upstream's registry while retaining their original geometry. */
/* Ring buttons (fork): every "real" button - a small tappable button or glyph button that isn't floating over a
 * list - wears a 2 px ring in the interface accent (red in Ring, lime in Ring Light) and shows its glyph / text in
 * the album colour. Re-run on every album change (kit_accent_changed). */
static void ring_btn_ink(lv_obj_t *o, lv_color_t c) {
    for (uint32_t k = 0; k < lv_obj_get_child_count(o); k++) {
        lv_obj_t *ch = lv_obj_get_child(o, (int32_t)k);
        if (lv_obj_check_type(ch, &lv_label_class)) lv_obj_set_style_text_color(ch, c, 0);
    }
    if (lv_obj_check_type(o, &lv_label_class)) lv_obj_set_style_text_color(o, c, 0);
}
/* the ring's colour: the theme's own (red / lime), or the Accent colour you picked in Settings > Display */
lv_color_t ring_border_color(void) {
    return ui_accent_is_static() ? ui_current_accent() : TC(ACCENT_PRIMARY);
}
void ring_button_style(lv_obj_t *b) {            /* one Ring button - accent ring, glyph in the album colour */
    if (!b || !th_ringlike()) return;
    if (th_disco_family()) {                                 /* Disco: glass buttons - a fine light ring, glyphs in the text colour */
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_opa(b, 60, 0);
        lv_obj_set_style_border_color(b, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_FULL, 0);
        return;
    }
    lv_obj_set_style_border_width(b, 2, 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(b, ring_border_color(), 0);
    lv_obj_set_style_border_side(b, LV_BORDER_SIDE_FULL, 0);
    /* a button already filled with an accent (Date & Time's Set, the Equalizer's On) keeps text readable on that fill:
     * the album colour on an accent fill vanished */
    lv_color_t bg = lv_obj_get_style_bg_color(b, 0);
    if (lv_obj_get_style_bg_opa(b, 0) >= LV_OPA_50 && (lv_color_eq(bg, ui_current_accent()) || lv_color_eq(bg, TC(ACCENT_PRIMARY)) || lv_color_eq(bg, ui_media_accent())))
        ring_btn_ink(b, theme_on_color(bg));
    else ring_btn_ink(b, ui_media_accent());
}
