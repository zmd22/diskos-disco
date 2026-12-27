/* SPDX-License-Identifier: GPL-3.0-or-later */
/* App icons: every app has one, drawn in the colour its label already has, so it follows any theme. docs/APPS.md says
 * how to add one. disco_vec_icon(label, icon, size) turns a label into the icon:
 *   "@boom" "@sphere" "@vinyl" "@stats" "@cat" "@shelf"   the built-in apps
 *   "@apps" "@mic" "@mix"                                the Apps section, artists, Mix
 *   "@file:<path>"                                       an installed app's own picture (BMP)
 *   "@letter:M"                                          an installed app without one
 * Any other text is left alone (a font glyph). */
#include "sendsign.h"
#include "disco.h"
#include "screens.h"
#include "theme.h"
#include "theme_kit.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* one line weight for the whole set */
static int stroke(int size) {
    return size >= 56 ? 3 : size >= 24 ? 2 : 1;
}
/* Theme-coloured vector icons (no new font glyph): Album Roulette's vinyl (three rings) and Boomshine's burst (a
 * filled dot inside a ring, with three small dots flying off). */
static void stats_icon(lv_obj_t *label, int size) {                 /* Listening Stats: four rising bars */
    if (lv_obj_get_child_count(label) && (intptr_t)lv_obj_get_user_data(label) == 3) {   /* already drawn: clear the "@..." */
        lv_label_set_text(label, "");
        lv_obj_set_size(label, size, size);
        return;
    }      /* name the caller just set as text */
    lv_obj_clean(label);
    lv_obj_set_user_data(label, (void *)(intptr_t)3);
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    static const signed char H[4] = { 40, 70, 55, 100 };          /* % of size */
    int bw = size / 6 > 2 ? size / 6 : 2, gap = (size - 4 * bw) / 5;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_obj_create(label);
        lv_obj_remove_style_all(b);
        int h = H[i] * size * 85 / 10000;
        if (h < 3) h = 3;
        lv_obj_set_size(b, bw, h);
        lv_obj_set_pos(b, gap + i * (bw + gap), size - size / 10 - h);
        lv_obj_set_style_radius(b, bw / 3, 0);
        lv_obj_set_style_bg_color(b, color, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
}
static void apps_icon(lv_obj_t *label, int size) {                  /* Apps: four rounded tiles */
    if (lv_obj_get_child_count(label) && (intptr_t)lv_obj_get_user_data(label) == 4) {   /* already drawn: clear the "@..." */
        lv_label_set_text(label, "");
        lv_obj_set_size(label, size, size);
        return;
    }      /* name the caller just set as text */
    lv_obj_clean(label);
    lv_obj_set_user_data(label, (void *)(intptr_t)4);
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    int g = size / 7 > 2 ? size / 7 : 2, t = (size - g) / 2;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *b = lv_obj_create(label);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, t, t);
        lv_obj_set_pos(b, (i & 1) * (t + g), (i >> 1) * (t + g));
        lv_obj_set_style_radius(b, t / 3, 0);
        lv_obj_set_style_bg_color(b, color, 0);
        lv_obj_set_style_bg_opa(b, i == 3 ? LV_OPA_50 : LV_OPA_COVER, 0);
        lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    }
}
static void sphere_icon(lv_obj_t *label, int size) {                /* SongSphere: a ball with its marker (a dot in a ring) */
    if (lv_obj_get_child_count(label) && (intptr_t)lv_obj_get_user_data(label) == 5) {   /* already drawn: clear the "@..." */
        lv_label_set_text(label, "");
        lv_obj_set_size(label, size, size);
        return;
    }      /* name the caller just set as text */
    lv_obj_clean(label);
    lv_obj_set_user_data(label, (void *)(intptr_t)5);
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *o = lv_obj_create(label);
        lv_obj_remove_style_all(o);
        lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        if (i == 0) {
            lv_obj_set_size(o, size, size);
            lv_obj_center(o);
            lv_obj_set_style_border_width(o, stroke(size), 0);
            lv_obj_set_style_border_color(o, color, 0);
            lv_obj_set_style_bg_color(o, color, 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_20, 0);
        }
        else {
            int d = i == 1 ? size * 3 / 8 : size / 6;
            if (d < 3) d = 3;
            lv_obj_set_size(o, d, d);
            lv_obj_align(o, LV_ALIGN_CENTER, size / 6, -size / 6);
            if (i == 1) {
                lv_obj_set_style_border_width(o, stroke(size), 0);
                lv_obj_set_style_border_color(o, color, 0);
            }
            else {
                lv_obj_set_style_bg_color(o, color, 0);
                lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            }
        }
    }
}
/* A jewel case with a visible spine and CD: shared by Apps and navigation. */
static void shelf_icon(lv_obj_t *label, int size) {
    if ((intptr_t)lv_obj_get_user_data(label) != 6) {
        lv_obj_clean(label);
        lv_obj_set_user_data(label, (void *)(intptr_t)6);
    }
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *o = lv_obj_get_child(label, i);
        if (!o) {
            o = lv_obj_create(label);
            lv_obj_remove_style_all(o);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE|LV_OBJ_FLAG_SCROLLABLE);
        }
        int border = size < 28 ? 1 : stroke(size);
        lv_obj_set_style_border_color(o, color, 0);
        lv_obj_set_style_border_width(o, border, 0);
        lv_obj_set_style_radius(o, i >= 2 ? LV_RADIUS_CIRCLE : 1, 0);
        if (i == 0) {
            lv_obj_set_size(o, size, size*9/10);
            lv_obj_center(o);
        }
        if (i == 1) {
            lv_obj_set_size(o, size/6, size*9/10);
            lv_obj_align(o, LV_ALIGN_LEFT_MID, 0, 0);
        }
        if (i == 2) {
            lv_obj_set_size(o, size*2/3, size*2/3);
            lv_obj_align(o, LV_ALIGN_CENTER, size/12, 0);
        }
        if (i == 3) {
            int d = size/6;
            if (d < 3) d = 3;
            lv_obj_set_size(o, d, d);
            lv_obj_align(o, LV_ALIGN_CENTER, size/12, 0);
        }
    }
}
/* A microphone: a rounded head, the U of its holder, a short stem and a foot (track menus: artist) */
static void mic_icon(lv_obj_t *label, int size) {
    if ((intptr_t)lv_obj_get_user_data(label) != 7) {
        lv_obj_clean(label);
        lv_obj_set_user_data(label, (void *)(intptr_t)7);
    }
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    int bw = stroke(size);
    for (int i = 0; i < 4; i++) {
        lv_obj_t *o = lv_obj_get_child(label, i);
        if (!o) {
            o = i == 1 ? lv_arc_create(label) : lv_obj_create(label);
            if (i == 1) {
                lv_obj_remove_style(o, NULL, LV_PART_KNOB);
                lv_obj_remove_style(o, NULL, LV_PART_MAIN);
            }
            else lv_obj_remove_style_all(o);
            lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        }
        if (i == 0) {   /* the head: filled capsule */
            lv_obj_set_size(o, size * 2 / 5, size * 3 / 5);
            lv_obj_align(o, LV_ALIGN_TOP_MID, 0, 0);
            lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(o, color, 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        } else if (i == 1) {   /* the U holder: the lower half of a ring */
            lv_obj_set_size(o, size * 2 / 3, size * 2 / 3);
            lv_obj_align(o, LV_ALIGN_TOP_MID, 0, size / 8);
            lv_arc_set_bg_angles(o, 0, 180);
            lv_arc_set_value(o, 0);
            lv_obj_set_style_arc_width(o, bw, LV_PART_MAIN);
            lv_obj_set_style_arc_color(o, color, LV_PART_MAIN);
            lv_obj_set_style_arc_opa(o, LV_OPA_COVER, LV_PART_MAIN);
            lv_obj_set_style_arc_opa(o, LV_OPA_TRANSP, LV_PART_INDICATOR);
        } else if (i == 2) {   /* the stem */
            lv_obj_set_size(o, bw, size / 6);
            lv_obj_align(o, LV_ALIGN_TOP_MID, 0, size * 19 / 24);
            lv_obj_set_style_bg_color(o, color, 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
        } else {             /* the foot */
            lv_obj_set_size(o, size * 2 / 5, bw);
            lv_obj_align(o, LV_ALIGN_TOP_MID, 0, size * 23 / 24 - bw);
            lv_obj_set_style_bg_color(o, color, 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_radius(o, 1, 0);
        }
    }
}
/* a fresh start for the icons below: the label becomes an empty size x size box */
static void icon_box(lv_obj_t *label, int id, int size) {
    lv_obj_clean(label);
    lv_obj_set_user_data(label, (void *)(intptr_t)id);
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
}
/* Cat Dash: the game's own cat (runner.c, cat_build), standing: tail, body, head, two ears, four legs */
static void cat_icon(lv_obj_t *label, int size) {
    static const signed char P[9][5] = {   /* x, y, w, h, radius in 36ths of the icon */
        { 0, 7, 4, 11, 2 }, { 2, 14, 23, 11, 5 }, { 21, 9, 14, 12, 4 }, { 22, 5, 4, 7, 1 }, { 30, 5, 4, 7, 1 },
        { 4, 22, 4, 9, 1 }, { 9, 22, 4, 9, 1 }, { 16, 22, 4, 9, 1 }, { 21, 22, 4, 9, 1 } };
    icon_box(label, 8, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    for (int i = 0; i < 9; i++) {
        int x = P[i][0] * size / 36, y = P[i][1] * size / 36, x2 = (P[i][0] + P[i][2]) * size / 36, y2 = (P[i][1] + P[i][3]) * size / 36;
        lv_obj_t *o = lv_obj_create(label);
        lv_obj_remove_style_all(o);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(o, x, y);
        lv_obj_set_size(o, x2 - x, y2 - y);
        lv_obj_set_style_radius(o, P[i][4] * size / 36, 0);
        lv_obj_set_style_bg_color(o, color, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    }
}
/* Mix: a sound wave, five round-ended bars */
static void mix_icon(lv_obj_t *label, int size) {
    static const unsigned char H[5] = { 10, 22, 30, 16, 8 };    /* heights in 36ths of the icon */
    icon_box(label, 11, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    int w = size >= 24 ? size / 8 : 2, step = (size - w) / 4;
    for (int i = 0; i < 5; i++) {
        lv_obj_t *o = lv_obj_create(label);
        lv_obj_remove_style_all(o);
        lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_size(o, w, H[i] * size / 36);
        lv_obj_align(o, LV_ALIGN_CENTER, (i - 2) * step, 0);
        lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(o, color, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    }
}
/* Sendspin: a small disc sending out waves, the sign that stands before the title while the Disc sends (sendsign.c) */
static void sendspin_draw(lv_event_t *e) {
    lv_obj_t *l = lv_event_get_target(e);
    if ((intptr_t)lv_obj_get_user_data(l) != 12) return;                /* the label shows another icon by now */
    lv_area_t a;
    lv_obj_get_coords(l, &a);
    send_sign_draw(lv_event_get_layer(e), (a.x1 + a.x2 + 1) / 2, (a.y1 + a.y2 + 1) / 2, lv_area_get_width(&a) - 1, lv_obj_get_style_text_color(l, 0), lv_obj_get_style_text_opa(l, 0));
}
static void sendspin_icon(lv_obj_t *label, int size) {
    icon_box(label, 12, size);
    lv_obj_remove_event_cb(label, sendspin_draw);
    lv_obj_add_event_cb(label, sendspin_draw, LV_EVENT_DRAW_MAIN_END, NULL);
}
/* an installed app without a picture: its first letter in a rounded frame */
static void letter_icon(lv_obj_t *label, const char *letter, int size) {
    icon_box(label, 9, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    lv_obj_t *o = lv_obj_create(label);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(o, size, size);
    lv_obj_set_style_radius(o, size / 4, 0);
    lv_obj_set_style_border_width(o, stroke(size), 0);
    lv_obj_set_style_border_color(o, color, 0);
    lv_obj_t *l = lv_label_create(o);
    lv_label_set_text(l, letter);
    lv_obj_set_style_text_font(l, size >= 56 && (unsigned char)letter[0] < 0x80 ? TF(UI_36) : ui_font_cjk(size >= 28 ? 20 : 14), 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_center(l);
    kit_keep(l);
}

/* An app's icon: a 24- or 32-bit BMP (up to 512 px a side) read once into RAM and box-filtered to `size`, so it draws
 * like any cover (LVGL's own BMP decoder streams lines and can't be scaled). NULL: no file, or not such a BMP. */
static lv_image_dsc_t *bmp_load(const char *path, int size) {
    if (!path || !path[0] || size <= 0) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    uint8_t h[54];
    lv_image_dsc_t *d = NULL;
    uint8_t *src = NULL;
    if (fread(h, 1, 54, f) != 54 || h[0] != 'B' || h[1] != 'M') goto out;
    uint32_t off = h[10] | h[11] << 8 | h[12] << 16 | (uint32_t)h[13] << 24;
    int32_t w = (int32_t)(h[18] | h[19] << 8 | h[20] << 16 | (uint32_t)h[21] << 24);
    int32_t ht = (int32_t)(h[22] | h[23] << 8 | h[24] << 16 | (uint32_t)h[25] << 24);
    int bpp = h[28] | h[29] << 8;
    uint32_t comp = h[30] | h[31] << 8 | h[32] << 16 | (uint32_t)h[33] << 24;   /* the whole 32-bit field */
    if (ht < -512 || ht > 512) goto out;                                          /* (also keeps -ht in range) */
    int down = ht > 0;
    if (ht < 0) ht = -ht;
    if ((bpp != 24 && bpp != 32) || comp != 0 /* BI_RGB only: bitfield BMPs need their masks */ || w <= 0 || w > 512 || ht <= 0 || ht > 512) goto out;
    size_t stride = ((size_t)w * (size_t)bpp / 8 + 3) & ~(size_t)3;
    src = malloc(stride * (size_t)ht);
    if (!src || fseek(f, (long)off, SEEK_SET) || fread(src, 1, stride * (size_t)ht, f) != stride * (size_t)ht) goto out;
    d = calloc(1, sizeof *d + (size_t)size * size * 4);
    if (!d) goto out;
    uint8_t *dst = (uint8_t *)(d + 1);
    int bytes = bpp / 8;
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {                 /* average the source pixels under each one */
        int x0 = x * w / size, x1 = (x + 1) * w / size, y0 = y * ht / size, y1 = (y + 1) * ht / size, acc[3] = { 0, 0, 0 }, k = 0;
        if (x1 <= x0) x1 = x0 + 1;
        if (y1 <= y0) y1 = y0 + 1;
        for (int yy = y0; yy < y1; yy++) {
            const uint8_t *row = src + (size_t)(down ? ht - 1 - yy : yy) * stride;
            for (int xx = x0; xx < x1; xx++) {
                const uint8_t *p = row + (size_t)xx * bytes;
                acc[0] += p[0];
                acc[1] += p[1];
                acc[2] += p[2];
                k++;
            }
        }
        uint8_t *o = dst + ((size_t)y * size + x) * 4;
        o[0] = (uint8_t)(acc[0] / k);
        o[1] = (uint8_t)(acc[1] / k);
        o[2] = (uint8_t)(acc[2] / k);
        o[3] = 0xFF;
    }
    d->header.magic = LV_IMAGE_HEADER_MAGIC;
    d->header.cf = LV_COLOR_FORMAT_XRGB8888;
    d->header.w = d->header.h = (uint32_t)size;
    d->header.stride = (uint32_t)size * 4;
    d->data = dst;
    d->data_size = (uint32_t)size * size * 4;
    out:
    free(src);
    fclose(f);
    return d;
}
/* The pictures in use, shared between rows and screens: read from storage once per size. One nobody shows any more is
 * kept until its place is needed; a replaced file (other time or length) is read again. */
#define PICS 24
static struct {
    char path[256];
    int size, refs;
    time_t mtime;
    off_t len;
    lv_image_dsc_t *img;
} g_pic[PICS];
static void pic_gone(lv_event_t *e) {
    g_pic[(intptr_t)lv_event_get_user_data(e)].refs--;
}
static int pic_get(const char *path, int size) {
    struct stat st;
    if (stat(path, &st)) return -1;
    int spare = -1;
    for (int i = 0; i < PICS; i++) {
        if (g_pic[i].img && g_pic[i].size == size && g_pic[i].mtime == st.st_mtime && g_pic[i].len == st.st_size && !strcmp(g_pic[i].path, path)) return i;
        if (!g_pic[i].refs && (spare < 0 || (g_pic[spare].img && !g_pic[i].img))) spare = i;
    }
    if (spare < 0 || strlen(path) >= sizeof g_pic[0].path) return -1;
    lv_image_dsc_t *img = bmp_load(path, size);
    if (!img) return -1;
    if (g_pic[spare].img) {
        lv_image_cache_drop(g_pic[spare].img);
        free(g_pic[spare].img);
    }
    snprintf(g_pic[spare].path, sizeof g_pic[0].path, "%s", path);
    g_pic[spare].size = size;
    g_pic[spare].mtime = st.st_mtime;
    g_pic[spare].len = st.st_size;
    g_pic[spare].img = img;
    return spare;
}
static void file_icon(lv_obj_t *label, const char *path, int size) {
    icon_box(label, 10, size);
    int i = pic_get(path, size);
    if (i < 0) {   /* gone, or not a BMP it can read */
        letter_icon(label, "?", size);
        return;
    }
    lv_obj_t *im = lv_image_create(label);
    lv_image_set_src(im, g_pic[i].img);
    lv_obj_set_style_radius(im, size / 4, 0);
    lv_obj_remove_flag(im, LV_OBJ_FLAG_CLICKABLE);
    kit_keep(im);
    g_pic[i].refs++;
    lv_obj_add_event_cb(im, pic_gone, LV_EVENT_DELETE, (void *)(intptr_t)i);
}
void disco_vec_icon(lv_obj_t *label, const char *icon, int size) {
    if ((intptr_t)lv_obj_get_user_data(label) == 12) lv_obj_set_user_data(label, NULL);   /* drawn, not made of parts: nothing to clean up */
    if (!strcmp(icon, "@cat")) {
        cat_icon(label, size);
        return;
    }
    if (!strncmp(icon, "@letter:", 8)) {
        letter_icon(label, icon + 8, size);
        return;
    }
    if (!strncmp(icon, "@file:", 6)) {
        file_icon(label, icon + 6, size);
        return;
    }
    if (!strcmp(icon, "@shelf")) {
        shelf_icon(label, size);
        return;
    }
    if (!strcmp(icon, "@mix")) {
        mix_icon(label, size);
        return;
    }
    if (!strcmp(icon, "@sendspin")) {
        sendspin_icon(label, size);
        return;
    }
    if (!strcmp(icon, "@mic")) {
        mic_icon(label, size);
        return;
    }
    if (!strcmp(icon, "@stats")) {
        stats_icon(label, size);
        return;
    }
    if (!strcmp(icon, "@sphere")) {
        sphere_icon(label, size);
        return;
    }
    if (!strcmp(icon, "@apps")) {
        apps_icon(label, size);
        return;
    }
    int vinyl = !strcmp(icon, "@vinyl"), boom = !strcmp(icon, "@boom");
    if (lv_obj_get_child_count(label) && (!(vinyl || boom) || (intptr_t)lv_obj_get_user_data(label) != (boom ? 2 : 1))) lv_obj_clean(label);
    if (!vinyl && !boom) {
        lv_obj_set_size(label, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        return;
    }
    lv_obj_set_user_data(label, (void *)(intptr_t)(boom ? 2 : 1));
    lv_label_set_text(label, "");
    lv_obj_set_size(label, size, size);
    lv_color_t color = lv_obj_get_style_text_color(label, 0);
    int n = boom ? 5 : 3;
    for (int i = 0; i < n; i++) {
        lv_obj_t *ring = lv_obj_get_child(label, i);
        if (!ring) {
            ring = lv_obj_create(label);
            lv_obj_remove_style_all(ring);
            lv_obj_clear_flag(ring, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        }
        lv_obj_set_style_radius(ring, LV_RADIUS_CIRCLE, 0);
        if (!boom) {
            int big = size >= 56, d = i == 0 ? size : i == 1 ? size * 3 / 4 : size / 4;
            lv_obj_set_size(ring, d, d);
            lv_obj_center(ring);
            lv_obj_set_style_border_width(ring, i == 0 ? stroke(size) : i == 2 && big ? d * 3 / 8 : big ? 2 : 1, 0);   /* large: a solid hub */
            lv_obj_set_style_border_color(ring, color, 0);
            continue;
        }
        if (i == 0) {                                               /* the burst: a ring */
            int d = size * 3 / 4;
            lv_obj_set_size(ring, d, d);
            lv_obj_align(ring, LV_ALIGN_CENTER, -size / 10, size / 10);
            lv_obj_set_style_border_width(ring, stroke(size), 0);
            lv_obj_set_style_border_color(ring, color, 0);
        } else if (i == 1) {                                        /* its glowing core */
            int d = size * 3 / 8;
            lv_obj_set_size(ring, d, d);
            lv_obj_align(ring, LV_ALIGN_CENTER, -size / 10, size / 10);
            lv_obj_set_style_bg_color(ring, color, 0);
            lv_obj_set_style_bg_opa(ring, LV_OPA_COVER, 0);
        } else {                                                  /* dots caught up in it */
            static const signed char POS[3][2] = { { 37, -36 }, { 14, -42 }, { 42, -12 } };   /* % of size from centre */
            int d = size >= 24 ? size / 6 : 3;
            lv_obj_set_size(ring, d, d);
            lv_obj_align(ring, LV_ALIGN_CENTER, POS[i - 2][0] * size / 100, POS[i - 2][1] * size / 100);
            lv_obj_set_style_bg_color(ring, color, 0);
            lv_obj_set_style_bg_opa(ring, LV_OPA_COVER, 0);
        }
    }
}
