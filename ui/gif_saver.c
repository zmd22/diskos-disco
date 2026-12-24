/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* GIF screensaver: Disco's own mirror ball or a GIF from the card's Screensavers folder, with the time on top. It lies over whatever screensaver
 * the theme has and exists only while that is open, so no theme knows about it. The file is read into memory first: the
 * card stays free to be removed, and decoding from memory takes half the time of reading byte by byte.
 * If anything is wrong with the file, the theme's own screensaver is what shows. */
#include "gif_saver.h"
#include "config.h"
#include "i18n.h"
#include "sdio.h"
#include "theme.h"
#include "theme_kit.h"
#include "lvgl/src/libs/gif/lv_gif.h"
#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef GIF_SAVER_DIR
#define GIF_SAVER_DIR "/tmp/sdcard/Screensavers"
#endif
#ifndef SAVER_DIR
#define SAVER_DIR "assets/saver"
#endif
/* the mirror ball, carried inside mq_ui (drawn by tools/gen_disco_gif.py). The names must be .global: C reaches them as
 * extern, and for a name that is local after all the Disc's processor gets only the start of its 64 KB page, silently. */
__asm__(
    ".section .rodata\n"
    ".balign 4\n"
    ".global gif_saver_ball, gif_saver_ball_end\n"
    "gif_saver_ball: .incbin \"" SAVER_DIR "/disco-ball.gif\"\n"
    "gif_saver_ball_end:\n"
    ".previous\n");
extern const uint8_t gif_saver_ball[], gif_saver_ball_end[];
#define BALL "*disco-ball"                           /* its saved name: no file on the card can be called that */

#define GIF_MAX_SIDE  360
#define GIF_MAX_BYTES (4 * 1024 * 1024)

const char *gif_saver_names[GIF_SAVER_MAX] = { "Off", "Disco ball" };
#define OWN 2                                        /* "Off" and the ball; the files come after them */
static char g_file[GIF_SAVER_MAX][128] = { "", BALL };
static int g_count = OWN;

static lv_obj_t *g_box, *g_gif, *g_time;
static uint8_t *g_data;
static lv_image_dsc_t g_src;
static char g_now[16];

static const char *chosen(void) {
    return cfg_get_str("saver_gif", "");
}
int gif_saver_chosen(void) {
    return chosen()[0] != 0;
}

/* ---- choosing ---- */
static int by_name(const void *a, const void *b) {
    return strcasecmp(a, b);
}
void gif_saver_scan(void) {
    int n = OWN;
    if (sd_io_begin()) {
        DIR *d = opendir(GIF_SAVER_DIR);
        struct dirent *e;
        while (d && n < GIF_SAVER_MAX && (e = readdir(d))) {
            const char *dot = strrchr(e->d_name, '.');
            if (e->d_name[0] == '.' || !dot || strcasecmp(dot, ".gif") || strlen(e->d_name) >= sizeof g_file[0]) continue;
            memcpy(g_file[n++], e->d_name, strlen(e->d_name) + 1);
        }
        if (d) closedir(d);
        sd_io_end();
    }
    qsort(g_file[OWN], (size_t)(n - OWN), sizeof g_file[0], by_name);
    const char *c = chosen();                        /* the chosen one stays in the list without its card: it can be switched off */
    int have = !c[0];
    for (int i = 1; i < n && !have; i++) have = !strcmp(g_file[i], c);
    if (!have) {
        if (n == GIF_SAVER_MAX) n--;
        snprintf(g_file[n++], sizeof g_file[0], "%s", c);
    }
    for (int i = OWN; i < n; i++) gif_saver_names[i] = g_file[i];
    g_count = n;
}
int gif_saver_count(void) {
    return g_count;
}
int gif_saver_get(void) {
    const char *c = chosen();
    if (!c[0]) return 0;
    for (int i = 1; i < g_count; i++) if (!strcmp(g_file[i], c)) return i;
    gif_saver_scan();
    for (int i = 1; i < g_count; i++) if (!strcmp(g_file[i], c)) return i;
    return 0;
}

/* Opens the file and looks at its first bytes; on success *fd and *size are set. */
static const char *open_gif(const char *name, int *fd, size_t *size) {
    char path[sizeof GIF_SAVER_DIR + 130];
    unsigned char h[10];
    struct stat st;
    snprintf(path, sizeof path, GIF_SAVER_DIR "/%s", name);
    *fd = open(path, O_RDONLY | O_CLOEXEC);
    if (*fd < 0) return "Couldn't read the GIF";
    const char *why = NULL;
    if (fstat(*fd, &st) || !S_ISREG(st.st_mode) || pread(*fd, h, sizeof h, 0) != (ssize_t)sizeof h) why = "Couldn't read the GIF";
    else if (memcmp(h, "GIF8", 4)) why = "This isn't a GIF";
    else if (h[6] + 256 * h[7] > GIF_MAX_SIDE || h[8] + 256 * h[9] > GIF_MAX_SIDE) why = "This GIF is larger than 360 x 360";
    else if (st.st_size > GIF_MAX_BYTES) why = "This GIF is larger than 4 MB";
    if (why) {
        close(*fd);
        return why;
    }
    *size = (size_t)st.st_size;
    return NULL;
}
const char *gif_saver_set(int i) {
    if (i < 0 || i >= g_count) return NULL;
    if (i >= OWN) {
        int fd;
        size_t size;
        const char *why = "Couldn't read the GIF";
        if (sd_io_begin()) {
            why = open_gif(g_file[i], &fd, &size);
            if (!why) close(fd);
            sd_io_end();
        }
        if (why) return why;
    }
    return cfg_set_str("saver_gif", i ? g_file[i] : "") < 0 ? "Couldn't save settings" : NULL;
}

/* ---- showing ---- */
/* Why the theme's own screensaver shows instead: to the boot log, once for each reason. */
static void not_shown(const char *why) {
    static char last[200];
    char now[sizeof last];
    snprintf(now, sizeof now, "%s: %s", chosen(), why);
    if (!strcmp(now, last)) return;
    memcpy(last, now, sizeof last);
    fprintf(stderr, "saver gif: not shown, %s\n", now);
}
static uint8_t *load(size_t *size) {
    if (!sd_io_begin()) {
        not_shown("no card");
        return NULL;
    }
    int fd;
    uint8_t *b = NULL;
    const char *why = open_gif(chosen(), &fd, size);
    if (!why) {
        b = malloc(*size);
        size_t got = 0;
        while (b && got < *size) {
            ssize_t r = read(fd, b + got, *size - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        close(fd);
        if (b && got != *size) {
            free(b);
            b = NULL;
        }
        if (!b) why = "reading it failed";
    }
    sd_io_end();
    if (why) not_shown(why);
    return b;
}
int gif_saver_on(void) {
    return g_box != NULL;
}
void gif_saver_hide(void) {
    if (g_box) lv_obj_delete(g_box);                 /* the GIF object frees its frames and its timer */
    g_box = g_gif = g_time = NULL;
    free(g_data);
    g_data = NULL;
}
void gif_saver_clock(const char *t) {
    snprintf(g_now, sizeof g_now, "%s", t ? t : "");
    if (!g_box) return;
    if (lv_gif_get_status(g_gif) < 0) {              /* damaged further in: the theme's screensaver takes over */
        not_shown("damaged");
        gif_saver_hide();
        return;
    }
    if (g_time && strcmp(lv_label_get_text(g_time), g_now)) lv_label_set_text(g_time, g_now);
}
void gif_saver_show(lv_obj_t *root) {
    gif_saver_hide();
    if (!root || !gif_saver_chosen()) return;
    size_t size = (size_t)(gif_saver_ball_end - gif_saver_ball);
    int own = !strcmp(chosen(), BALL);
    if (!own) g_data = load(&size);
    if (!own && !g_data) return;
    memset(&g_src, 0, sizeof g_src);
    g_src.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_src.data = own ? gif_saver_ball : g_data;
    g_src.data_size = (uint32_t)size;

    g_box = lv_obj_create(root);
    lv_obj_remove_style_all(g_box);
    kit_bare(g_box);
    lv_obj_set_size(g_box, 360, 360);
    lv_obj_set_style_bg_color(g_box, TC(FIXED_MEDIA_BLACK), 0);
    lv_obj_set_style_bg_opa(g_box, LV_OPA_COVER, 0);     /* nothing below is drawn */
    lv_obj_remove_flag(g_box, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    g_gif = lv_gif_create(g_box);
    lv_gif_set_src(g_gif, &g_src);
    if (!lv_gif_is_loaded(g_gif) || lv_gif_get_status(g_gif) < 0) {
        char why[64];
        snprintf(why, sizeof why, "%s, %u bytes", lv_gif_is_loaded(g_gif) ? "damaged" : "couldn't be opened", (unsigned)size);
        not_shown(why);
        gif_saver_hide();
        return;
    }
    lv_gif_set_loop_count(g_gif, 0);                     /* for ever, whatever the file says */
    lv_obj_center(g_gif);
    if (cfg_get_int("saver_gif_clock", 1)) {
        g_time = lv_label_create(g_box);
        lv_label_set_text(g_time, g_now);
        lv_obj_set_style_text_font(g_time, TF(UI_28), 0);
        lv_obj_set_style_text_color(g_time, TC(FIXED_MEDIA_WHITE), 0);
        lv_obj_set_style_bg_color(g_time, TC(FIXED_MEDIA_BLACK), 0);   /* readable on any picture */
        lv_obj_set_style_bg_opa(g_time, LV_OPA_50, 0);
        lv_obj_set_style_radius(g_time, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_pad_hor(g_time, 14, 0);
        lv_obj_set_style_pad_ver(g_time, 4, 0);
        lv_obj_align(g_time, LV_ALIGN_BOTTOM_MID, 0, -26);
    }
}
