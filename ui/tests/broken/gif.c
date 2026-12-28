/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The GIF screensaver: LVGL's decoder, with the limits gif_saver.c sets before it. */
#include "lvgl/src/libs/gif/gifdec.c"
#include "broken.h"
void *lv_malloc(size_t n) { return malloc(n); }
void *lv_realloc(void *p, size_t n) { return realloc(p, n); }
void lv_free(void *p) { free(p); }
lv_fs_res_t lv_fs_open(lv_fs_file_t *f, const char *p, lv_fs_mode_t m) { (void)f; (void)p; (void)m; return LV_FS_RES_NOT_EX; }
lv_fs_res_t lv_fs_close(lv_fs_file_t *f) { (void)f; return LV_FS_RES_OK; }
lv_fs_res_t lv_fs_read(lv_fs_file_t *f, void *b, uint32_t n, uint32_t *r) { (void)f; (void)b; (void)n; (void)r; return LV_FS_RES_UNKNOWN; }
lv_fs_res_t lv_fs_seek(lv_fs_file_t *f, uint32_t p, lv_fs_whence_t w) { (void)f; (void)p; (void)w; return LV_FS_RES_UNKNOWN; }
lv_fs_res_t lv_fs_tell(lv_fs_file_t *f, uint32_t *p) { (void)f; (void)p; return LV_FS_RES_UNKNOWN; }
static void feed(const char *path, const uint8_t *d, size_t n) {
    (void)path;
    if (n < 10 || memcmp(d, "GIF8", 4) || d[6] + 256 * d[7] > 360 || d[8] + 256 * d[9] > 360) return;
    gd_GIF *g = gd_open_gif_data(d, (uint32_t)n);
    if (!g) return;
    for (int i = 0; i < 12 && gd_get_frame(g) > 0; i++) gd_render_frame(g, g->canvas);
    gd_rewind(g);
    if (gd_get_frame(g) > 0) gd_render_frame(g, g->canvas);
    gd_close_gif(g);
}
