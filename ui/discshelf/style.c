/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app_theme.h"
#include "theme_module.h"
/* The app's buttons: filled, the main one (primary) in the accent, as on its one-disc page */
void app_theme_button(lv_obj_t *b, int primary) {
    lv_obj_set_style_bg_color(b, primary ? TC(ACCENT_PRIMARY) : TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_width(b, !primary && blocks() ? 1 : 0, 0);
    lv_obj_set_style_border_color(b, TC(ACCENT_PRIMARY), 0);
    lv_obj_set_style_radius(b, blocks() ? 0 : LV_RADIUS_CIRCLE, 0);
    kit_keep(b);
    lv_obj_t *l = lv_obj_get_child(b, 0);
    if (l) {
        lv_obj_set_style_text_font(l, TF(UI_20), 0);
        lv_obj_set_style_text_color(l, primary ? theme_on_color(TC(ACCENT_PRIMARY)) : TC(TEXT_PRIMARY), 0);
        kit_keep(l);
    }
}
