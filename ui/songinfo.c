/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "screenmgr.h"
#include "screens.h"
#include "theme.h"
#include "braun.h"
#include "theme_kit.h"
#include "zune_dial.h"
#include <math.h>
#include <stdlib.h>
LV_FONT_DECLARE(font_zune_regular_13)
LV_FONT_DECLARE(font_zune_regular_16)
#include "musicdb.h"
#include <sys/stat.h>
#include <string.h>
#include "musicdb.h"   /* mdb_is_book_path: this page doubles as "Book details" for an audiobook */
#include "scanner.h"   /* scan_read_narrator */
#include <stdio.h>
#include <strings.h>
#include <ctype.h>
#include <stdint.h>
#include <fcntl.h>
#include <unistd.h>
#include <pthread.h>

/* Song Info: a metadata detail page (title/artist/album/genre/format/rate/depth/bitrate/channels/duration/size/folder/
 * file). Opened by tapping the Now Playing album art; back-swipe / back returns. Populated from the live track_state_t
 * via songinfo_set(). Stock's page (V2.57 mq_ui icons nowplaying/name, artist, album, genre, sample, bit_depth, time,
 * file_byte) carries the same facts; its value wording is UNVERIFIED so the text here follows diskOS style. The rate
 * comes from the player's a2 frame. The rest is read once per track by a worker (a bounded file-header read, a stat and
 * one DB lookup) so the UI thread never waits on the SD card; a row shows only once its value is known.
 * For an audiobook the page relabels to "Book details" and shows reading progress. */

enum { F_TITLE, F_ARTIST, F_NARRATOR, F_ALBUM, F_GENRE, F_FORMAT, F_OUTPUT, F_RATE, F_DEPTH, F_BITRATE, F_CHANNELS, F_DURATION, F_SIZE, F_FOLDER, F_FILE, F_COUNT };
static const char *NULL_KEYS[F_COUNT] = {"TITLE", "ARTIST", "VOICE", "ALBUM", "GENRE", "FORMAT", "OUTPUT", "RATE", "DEPTH", "BITRATE", "CHANS", "LENGTH", "SIZE", "FOLDER", "FILE"};
static const char *KEYS[F_COUNT] = { "Title", "Artist", "Narrated by", "Album", "Genre", "Format", "Output", "Sample Rate", "Bit Depth", "Bit Rate", "Channels", "Duration", "File Size", "Folder", "File" };
static lv_obj_t *g_val[F_COUNT];
static lv_obj_t *g_key[F_COUNT];
static lv_obj_t *g_cell[F_COUNT];   /* whole rows, so a not-applicable one (e.g. Narrated by for music) can be hidden */
static lv_obj_t *g_header;
static int g_pinned;
static char g_pin_path[256];   /* another song's details are pinned until Song Info opens for the playing track */
static lv_obj_t *g_ring, *g_cover, *g_cover_img, *g_cover_note, *g_title, *g_artist;   /* the header: cover in its ring, title, artist */

/* ---- value formatting (pure; ASCII only) ---------------------------------------------------------------------- */
typedef struct {
    int  ok;             /* the worker finished for this track */
    int  bits;           /* source bit depth (0 = unknown / lossy) */
    int  channels;       /* 0 = unknown */
    int  kbps;           /* real bit rate in kbit/s (0 = unknown) */
    int  dsd_hz;         /* DSD sampling rate read from the file (0 = unknown) */
    long long size;      /* file size in bytes (0 = unknown) */
    char genre[64];
} si_tech_t;

/* "44.1 kHz" / "96 kHz"; "-" when unknown */
static void si_fmt_rate(char *o, size_t n, int hz) {
    if (hz <= 0) {
        snprintf(o, n, "-");
        return;
    }
    int khz = hz / 1000, frac = (hz % 1000) / 100;
    if (frac) snprintf(o, n, "%d.%d kHz", khz, frac);
    else snprintf(o, n, "%d kHz", khz);
}
static void si_fmt_bits(char *o, size_t n, int bits) {
    if (bits > 0) snprintf(o, n, "%d-bit", bits);
    else snprintf(o, n, "-");
}
__attribute__((unused)) static void si_fmt_kbps(char *o, size_t n, int kbps) {
    if (kbps > 0) snprintf(o, n, "%d kbps", kbps);
    else snprintf(o, n, "-");
}
static void si_fmt_channels(char *o, size_t n, int ch) {
    if (ch == 1) snprintf(o, n, "Mono");
    else if (ch == 2) snprintf(o, n, "Stereo");
    else if (ch > 2) snprintf(o, n, "%d channels", ch);
    else snprintf(o, n, "-");
}
/* "812 B" / "640 KB" / "12.3 MB" / "1.25 GB" (binary units, the way file managers show them) */
static void si_fmt_size(char *o, size_t n, long long b) {
    if (b <= 0) {
        snprintf(o, n, "-");
        return;
    }
    if (b < 1024) snprintf(o, n, "%d B", (int)b);
    else if (b < 1024LL * 1024) snprintf(o, n, "%d KB", (int)(b / 1024));
    else if (b < 1024LL * 1024 * 1024) {
        long long t = b * 10 / (1024 * 1024);
        snprintf(o, n, "%d.%d MB", (int)(t / 10), (int)(t % 10));
    }
    else {
        long long t = b * 100 / (1024LL * 1024 * 1024);
        snprintf(o, n, "%d.%02d GB", (int)(t / 100), (int)(t % 100));
    }
}
/* The Format row. Container from the extension (an m4a may hold AAC or ALAC and the extension can't say which, so it is
 * shown as the container name). DSD gets its rate class: "DSD64" = 2.8224 MHz, x2 per step; the hz comes from the
 * file when it was read, else from the player's rate (which may be the 16x smaller DoP carrier rate). */
static void si_fmt_format(char *o, size_t n, const char *path, int is_dsd, int dsd_hz, int player_hz) {
    if (is_dsd) {
        long long hz = dsd_hz > 0 ? dsd_hz : player_hz;
        if (hz > 0 && hz < 1000000) hz *= 16;            /* DoP carrier rate -> DSD rate */
        int mult = hz > 0 ? (int)((hz + 1411200) / 2822400) : 0;   /* nearest 64x step (also folds the 48k family) */
        if (mult == 1 || mult == 2 || mult == 4 || mult == 8 || mult == 16) snprintf(o, n, "DSD%d", 64 * mult);
        else snprintf(o, n, "DSD");
        return;
    }
    char fmt[12] = "-";
    const char *ext = path ? strrchr(path, '.') : NULL, *sl = path ? strrchr(path, '/') : NULL;
    if (ext && (!sl || ext > sl) && ext[1]) {   /* dot must follow the last '/' + have a suffix, else it's a dir dot */
        ext++;
        size_t i;
        for (i = 0; i < sizeof(fmt) - 1 && ext[i]; i++) fmt[i] = toupper((unsigned char)ext[i]);
        fmt[i] = 0;
    }
    snprintf(o, n, "%s", fmt);
}
/* Folder row: the directory of the file, without the SD mount prefix ("Music/Album"); "" for a file at the card root. */
static void si_fmt_folder(char *o, size_t n, const char *path) {
    static const char root[] = "/tmp/sdcard/";
    o[0] = 0;
    if (!path) return;
    const char *p = strncmp(path, root, sizeof root - 1) == 0 ? path + sizeof root - 1 : path;
    const char *sl = strrchr(p, '/');
    if (!sl || sl == p) return;
    size_t len = (size_t)(sl - p);
    if (len >= n) len = n - 1;
    memcpy(o, p, len);
    o[len] = 0;
}

/* ---- file-header probe (bounded, worker thread only) ----------------------------------------------------------- */
static unsigned si_le32(const unsigned char *b) {
    return (unsigned)b[0] | (unsigned)b[1] << 8 | (unsigned)b[2] << 16 | (unsigned)b[3] << 24;
}
static int si_rd(int fd, long long off, unsigned char *buf, int n) {
    int got = 0;
    while (got < n) {
        ssize_t r = pread(fd, buf + got, (size_t)(n - got), (off_t)(off + got));
        if (r <= 0) break;
        got += (int)r;
    }
    return got;
}
/* MPEG audio: first frame after an ID3v2 tag. bitrate only when the stream is constant-rate ("Info" tag or none); a VBR
 * header ("Xing"/"VBRI") means the first frame's rate is not the file's, so it stays unknown rather than wrong. */
static int si_probe_mp3(int fd, si_tech_t *t) {
    static const short BR1[3][15] = {   /* MPEG1 L1, L2, L3 kbit/s */
        {0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448}, {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384},
        {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320} };
    static const short BR2[2][15] = {   /* MPEG2/2.5 L1, L2+L3 */
        {0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256}, {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160} };
    unsigned char h[10], b[4096];
    long long off = 0;
    if (si_rd(fd, 0, h, 10) != 10) return 0;
    if (!memcmp(h, "ID3", 3)) {
        if ((h[6] | h[7] | h[8] | h[9]) & 0x80) return 0;
        off = 10 + ((long long)h[6] << 21 | (long long)h[7] << 14 | (long long)h[8] << 7 | h[9]);
        if (off > 8LL * 1024 * 1024) return 0;   /* an enormous tag: not worth a scan */
    }
    int n = si_rd(fd, off, b, (int)sizeof b);
    for (int i = 0; i + 4 <= n; i++) {
        if (b[i] != 0xFF || (b[i+1] & 0xE0) != 0xE0) continue;
        int ver = (b[i+1] >> 3) & 3, lay = (b[i+1] >> 1) & 3, bri = b[i+2] >> 4, sri = (b[i+2] >> 2) & 3;
        if (ver == 1 || lay == 0 || bri == 0 || bri == 15 || sri == 3) continue;     /* not a real frame header */
        int mono = ((b[i+3] >> 6) & 3) == 3;
        t->channels = mono ? 1 : 2;
        int kbps = ver == 3 ? BR1[3 - lay][bri] : BR2[lay == 3 ? 0 : 1][bri];
        int vbr = 0, unsure = 0;                         /* a Xing/VBRI tag sits at a fixed offset inside the first frame */
        int side = ver == 3 ? (mono ? 17 : 32) : (mono ? 9 : 17);
        int pos[2] = { 4 + side, 36 };                   /* Xing/Info, VBRI */
        for (int k = 0; k < 2; k++) {
            unsigned char tag[4];
            if (i + pos[k] + 4 <= n) memcpy(tag, b + i + pos[k], 4);              /* inside the buffer */
            else if (si_rd(fd, off + i + pos[k], tag, 4) != 4) {
                unsure = 1;
                continue;
            }   /* past it: its own bounded read */
            if (!memcmp(tag, k ? "VBRI" : "Xing", 4)) vbr = 1;
        }
        if (!vbr && !unsure) t->kbps = kbps;              /* a tag that can't be checked leaves the rate unknown */
        return 1;
    }
    return 0;
}
static int si_probe_flac(int fd, si_tech_t *t) {
    unsigned char b[42];
    if (si_rd(fd, 0, b, 42) != 42 || memcmp(b, "fLaC", 4) || (b[4] & 0x7F) != 0) return 0;   /* first block must be STREAMINFO */
    t->channels = ((b[20] >> 1) & 7) + 1;
    t->bits = (((b[20] & 1) << 4) | (b[21] >> 4)) + 1;
    return 1;
}
static int si_probe_wav(int fd, si_tech_t *t) {
    unsigned char b[24];
    long long off = 12;
    if (si_rd(fd, 0, b, 12) != 12 || memcmp(b, "RIFF", 4) || memcmp(b + 8, "WAVE", 4)) return 0;
    for (int step = 0; step < 8; step++) {                 /* a few chunks at most: fmt is normally first */
        if (si_rd(fd, off, b, 24) < 8) return 0;
        unsigned sz = si_le32(b + 4);
        if (!memcmp(b, "fmt ", 4)) {
            if (sz < 16 || si_rd(fd, off, b, 24) < 24) return 0;
            t->channels = b[10] | b[11] << 8;
            t->bits = b[22] | b[23] << 8;
            unsigned byterate = si_le32(b + 16);
            if (t->bits > 0 && byterate) t->kbps = (int)(((long long)byterate * 8 + 500) / 1000);
            return 1;
        }
        off += 8 + (long long)sz + (sz & 1);
        if (off > 4096) return 0;
    }
    return 0;
}
static int si_probe_dsf(int fd, si_tech_t *t) {
    unsigned char b[64];
    if (si_rd(fd, 0, b, 64) != 64 || memcmp(b, "DSD ", 4) || memcmp(b + 28, "fmt ", 4)) return 0;
    t->channels = (int)si_le32(b + 52);
    t->dsd_hz = (int)si_le32(b + 56);
    t->bits = 1;
    return 1;
}
/* Everything the worker learns about one file. Never blocks on more than a few small reads. */
static void si_probe(const char *path, int track, si_tech_t *t) {
    memset(t, 0, sizeof *t);
    struct stat sb;
    int reg = stat(path, &sb) == 0 && S_ISREG(sb.st_mode);
    if (reg) t->size = (long long)sb.st_size;
    /* never open anything but a regular file (a FIFO or device would block), and confirm on the descriptor itself */
    int fd = reg ? open(path, O_RDONLY | O_NONBLOCK) : -1;
    if (fd >= 0 && (fstat(fd, &sb) != 0 || !S_ISREG(sb.st_mode))) {
        close(fd);
        fd = -1;
    }
    if (fd >= 0) {
        const char *ext = strrchr(path, '.');
        ext = ext ? ext + 1 : "";
        if (!strcasecmp(ext, "flac")) si_probe_flac(fd, t);
        else if (!strcasecmp(ext, "wav")) si_probe_wav(fd, t);
        else if (!strcasecmp(ext, "mp3")) si_probe_mp3(fd, t);
        else if (!strcasecmp(ext, "dsf")) si_probe_dsf(fd, t);
        close(fd);
    }
    mdb_song_genre(path, track, t->genre, (int)sizeof t->genre);
    t->ok = 1;
}

/* ---- per-track worker: the result is applied by songinfo_set on a later tick ---------------------------------- */
static pthread_mutex_t g_si_mu = PTHREAD_MUTEX_INITIALIZER;
static char      g_si_path[256];        /* the track the page is showing (under g_si_mu) ... */
static int       g_si_track;            /* ... and its CUE/ISO sub-track (0 = a plain file) */
static unsigned  g_si_gen;              /* bumps when the (path, track) identity changes */
static int       g_si_running;
static si_tech_t g_si_res;
static unsigned g_si_res_gen;
static int g_si_applied = 1;
static void *si_worker(void *arg) {
    (void)arg;
    for (;;) {
        char path[256];
        int track;
        unsigned gen;
        si_tech_t t;
        pthread_mutex_lock(&g_si_mu);
        snprintf(path, sizeof path, "%s", g_si_path);
        track = g_si_track;
        gen = g_si_gen;
        pthread_mutex_unlock(&g_si_mu);
        si_probe(path, track, &t);
        pthread_mutex_lock(&g_si_mu);
        if (gen == g_si_gen) {
            g_si_res = t;
            g_si_res_gen = gen;
            g_si_applied = 0;
            g_si_running = 0;
            pthread_mutex_unlock(&g_si_mu);
            return NULL;
        }
        pthread_mutex_unlock(&g_si_mu);                 /* the track changed while reading: go again for the new one */
    }
}
/* Called with the current track identity (path + sub-track) each tick. Returns 1 and fills *out once when a finished
 * result for it is waiting. A worker that could not be started is retried on the next poll. */
static int si_poll(const char *path, int track, si_tech_t *out, int *changed) {
    int got = 0;
    *changed = 0;
    pthread_mutex_lock(&g_si_mu);
    if (strcmp(g_si_path, path) != 0 || g_si_track != track) {
        snprintf(g_si_path, sizeof g_si_path, "%s", path);
        g_si_track = track;
        g_si_gen++;
        g_si_applied = 1;
        *changed = 1;
    }
    if (!g_si_running && g_si_res_gen != g_si_gen) {      /* nobody is working on this identity and it has no result yet */
        pthread_t th;
        if (pthread_create(&th, NULL, si_worker, NULL) == 0) {
            pthread_detach(th);
            g_si_running = 1;
        }
    }
    if (!g_si_applied && g_si_res_gen == g_si_gen) {
        *out = g_si_res;
        g_si_applied = 1;
        got = 1;
    }
    pthread_mutex_unlock(&g_si_mu);
    return got;
}

static void zsi_build(lv_obj_t *root, lv_obj_t *list);
static void sleeve_back_cb(lv_event_t *e) {
    (void)e;
    screen_back();
}
static void autotag_button(lv_obj_t *root, int y);   /* below */
void songinfo_create(lv_obj_t *root)
{
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);

    g_header = th_disco_family() ? NULL : ui_header(root, "Song Info");
    if (g_header) lv_obj_add_flag(g_header, LV_OBJ_FLAG_HIDDEN);
    /* the cover inside its progress ring, then title and artist */
    g_ring = lv_arc_create(root);
    lv_obj_remove_style(g_ring, NULL, LV_PART_KNOB);
    lv_obj_clear_flag(g_ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(g_ring, 104, 104);
    lv_obj_align(g_ring, LV_ALIGN_TOP_MID, 0, 34);
    lv_arc_set_rotation(g_ring, 270);
    lv_arc_set_bg_angles(g_ring, 0, 360);
    lv_arc_set_range(g_ring, 0, 1000);
    lv_obj_set_style_arc_width(g_ring, 3, LV_PART_MAIN);
    lv_obj_set_style_arc_color(g_ring, TC(CONTROL_TRACK), LV_PART_MAIN);
    lv_obj_set_style_arc_width(g_ring, 3, LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g_ring, true, LV_PART_INDICATOR);
    g_cover = lv_obj_create(root);
    lv_obj_remove_style_all(g_cover);
    lv_obj_set_size(g_cover, 88, 88);
    lv_obj_align(g_cover, LV_ALIGN_TOP_MID, 0, 42);
    lv_obj_set_style_radius(g_cover, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(g_cover, true, 0);
    lv_obj_set_style_bg_opa(g_cover, LV_OPA_COVER, 0);
    lv_obj_clear_flag(g_cover, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    g_cover_note = lv_label_create(g_cover);
    lv_label_set_text(g_cover_note, LV_SYMBOL_AUDIO);
    lv_obj_set_style_text_font(g_cover_note, TF(UI_20), 0);
    lv_obj_set_style_text_color(g_cover_note, TC(TEXT_PRIMARY), 0);
    lv_obj_center(g_cover_note);
    g_cover_img = lv_image_create(g_cover);
    lv_obj_add_flag(g_cover_img, LV_OBJ_FLAG_HIDDEN);
    g_title = lv_label_create(root);
    lv_obj_set_width(g_title, 240);
    lv_label_set_long_mode(g_title, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(g_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_title, ui_font_cjk(18), 0);
    lv_obj_set_style_text_color(g_title, TC(TEXT_PRIMARY), 0);
    lv_obj_align(g_title, LV_ALIGN_TOP_MID, 0, 144);
    g_artist = lv_label_create(root);
    lv_obj_set_width(g_artist, 220);
    lv_label_set_long_mode(g_artist, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_set_style_text_align(g_artist, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_artist, ui_font_cjk(14), 0);
    lv_obj_set_style_text_color(g_artist, TC(TEXT_SECONDARY), 0);
    lv_obj_align(g_artist, LV_ALIGN_TOP_MID, 0, 166);

    lv_obj_t *list = lv_obj_create(root);
    lv_obj_remove_style_all(list);
    lv_obj_set_pos(list, 58, 190);
    lv_obj_set_size(list, 244, 118);   /* inside the wide part of the circle; scrolls */
    lv_obj_set_style_bg_opa(list, LV_OPA_TRANSP, 0);
    lv_obj_set_style_pad_bottom(list, 30, 0);
    lv_obj_set_style_pad_row(list, 9, 0);
    lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);   /* cells on the centre line */
    lv_obj_set_scroll_dir(list, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_flag(list, LV_OBJ_FLAG_SCROLL_MOMENTUM);

    for (int i = 0; i < F_COUNT; i++) {
        lv_obj_t *cell = lv_obj_create(list);
        lv_obj_remove_style_all(cell);
        lv_obj_set_width(cell, 244);
        lv_obj_set_height(cell, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(cell, LV_FLEX_FLOW_ROW);                 /* key | value, on one line */
        lv_obj_set_style_pad_column(cell, 10, 0);
        lv_obj_clear_flag(cell, LV_OBJ_FLAG_SCROLLABLE);
        g_cell[i] = cell;

        lv_obj_t *k = lv_label_create(cell);
        lv_label_set_text(k, th_null() ? NULL_KEYS[i] : KEYS[i]);
        lv_obj_set_width(k, 78);
        lv_obj_set_style_text_align(k, LV_TEXT_ALIGN_RIGHT, 0);
        lv_obj_set_style_text_font(k, TF(UI_12), 0);
        lv_obj_set_style_text_color(k, TC(TEXT_DISABLED), 0);
        g_key[i] = k;

        lv_obj_t *v = lv_label_create(cell);
        lv_obj_set_width(v, 156);
        lv_label_set_long_mode(v, LV_LABEL_LONG_SCROLL_CIRCULAR);
        lv_obj_set_style_text_font(v, ui_font_cjk(14), 0);   /* CJK titles/artist/album via Source Han Sans fallback (was montserrat_16 -> boxes) */
        lv_obj_set_style_text_color(v, TC(TEXT_PRIMARY), 0);
        lv_label_set_text(v, "-");
        g_val[i] = v;
        if (i == F_TITLE || i == F_ARTIST) lv_obj_add_flag(cell, LV_OBJ_FLAG_HIDDEN);   /* shown in the header instead */
    }
    if (th_zune()) {
        zsi_build(root, list);
        return;
    }
    if (th_classic()) {   /* Classic: under the title bar, a square cover stamp beside the title and artist, then the fields */
        lv_obj_add_flag(g_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_size(g_cover, 52, 52);
        lv_obj_align(g_cover, LV_ALIGN_TOP_LEFT, 58, 80);
        lv_obj_set_style_radius(g_cover, 0, 0);
        lv_obj_set_style_border_width(g_cover, 2, 0);
        lv_obj_set_style_border_color(g_cover, TC(TEXT_PRIMARY), 0);
        lv_obj_set_width(g_title, 178);
        lv_obj_set_style_text_font(g_title, TF(UI_18), 0);
        lv_obj_set_style_text_align(g_title, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(g_title, LV_ALIGN_TOP_LEFT, 122, 82);
        lv_obj_set_width(g_artist, 178);
        lv_obj_set_style_text_font(g_artist, TF(UI_14), 0);
        lv_obj_set_style_text_align(g_artist, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(g_artist, LV_ALIGN_TOP_LEFT, 122, 108);
        lv_obj_set_pos(list, 58, 142);
        lv_obj_set_size(list, 244, 160);
        autotag_button(root, 306);
        return;
    }
    if (th_disco_family()) {
        /* Album back sleeve: a compact artwork stamp and a roomy metadata panel.
         * The existing metadata worker and pinned-track handling stay shared. */
        lv_obj_add_flag(g_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_t *back = lv_button_create(root);
        lv_obj_remove_style_all(back);
        lv_obj_set_size(back, 136, 34);
        lv_obj_align(back, LV_ALIGN_TOP_MID, 0, 14);   /* higher, a little smaller */
        lv_obj_set_style_radius(back, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(back, TC(SURFACE), 0);
        lv_obj_set_style_bg_opa(back, 170, 0);
        lv_obj_set_style_bg_color(back, TC(SURFACE_RAISED), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(back, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_t *arrow = lv_label_create(back);
        lv_label_set_text(arrow, LV_SYMBOL_LEFT);
        lv_obj_set_style_text_font(arrow, TF(UI_18), 0);
        lv_obj_set_style_text_color(arrow, TC(TEXT_PRIMARY), 0);
        lv_obj_align(arrow, LV_ALIGN_LEFT_MID, 14, 0);
        g_header = lv_label_create(back);
        lv_label_set_text(g_header, "Song Info");
        lv_obj_set_style_text_font(g_header, TF(UI_18), 0);
        lv_obj_set_style_text_color(g_header, TC(TEXT_PRIMARY), 0);
        lv_obj_align(g_header, LV_ALIGN_CENTER, 10, 0);
        lv_obj_add_event_cb(back, sleeve_back_cb, LV_EVENT_CLICKED, NULL);
        lv_obj_t *sleeve = lv_obj_create(root);
        lv_obj_remove_style_all(sleeve);
        lv_obj_set_pos(sleeve, 44, 56);
        lv_obj_set_size(sleeve, 272, 244);
        lv_obj_set_style_radius(sleeve, 20, 0);
        lv_obj_set_style_bg_color(sleeve, TC(SURFACE), 0);
        lv_obj_set_style_bg_opa(sleeve, 205, 0);
        lv_obj_set_style_border_width(sleeve, th_dunkel() ? 0 : 1, 0);   /* Dunkel: flat, text on black */
        lv_obj_set_style_border_color(sleeve, TC(BORDER), 0);
        if (th_dunkel()) lv_obj_set_style_bg_opa(sleeve, LV_OPA_TRANSP, 0);
        lv_obj_clear_flag(sleeve, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_move_to_index(sleeve, lv_obj_get_index(g_cover));
        lv_obj_set_size(g_cover, 52, 52);
        lv_obj_align(g_cover, LV_ALIGN_TOP_LEFT, 58, 68);
        lv_obj_set_style_radius(g_cover, 8, 0);
        lv_obj_set_width(g_title, 178);
        lv_obj_set_style_text_font(g_title, ui_font_cjk(20), 0);
        lv_obj_set_style_text_align(g_title, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(g_title, LV_ALIGN_TOP_LEFT, 122, 68);
        lv_obj_set_width(g_artist, 178);
        lv_obj_set_style_text_font(g_artist, ui_font_cjk(16), 0);
        lv_obj_set_style_text_align(g_artist, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(g_artist, LV_ALIGN_TOP_LEFT, 122, 96);
        lv_obj_t *rule = lv_obj_create(root);
        lv_obj_remove_style_all(rule);
        lv_obj_set_pos(rule, 58, 128);
        lv_obj_set_size(rule, 244, 1);
        lv_obj_set_style_bg_color(rule, TC(BORDER), 0);
        lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
        lv_obj_clear_flag(rule, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_pos(list, 58, 134);
        lv_obj_set_size(list, 244, 160);
        lv_obj_set_style_pad_row(list, th_simple() ? 2 : 4, 0);
        lv_obj_set_style_pad_bottom(list, 6, 0);
        autotag_button(root, 308);
        for (int i = 0; i < F_COUNT; i++) {
            lv_obj_set_style_pad_bottom(g_cell[i], th_simple() ? 4 : 5, 0);
            lv_obj_set_style_border_width(g_cell[i], 1, 0);
            lv_obj_set_style_border_side(g_cell[i], LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_color(g_cell[i], TC(BORDER), 0);
            lv_obj_set_style_border_opa(g_cell[i], 100, 0);
            lv_obj_set_style_text_font(g_key[i], th_simple() ? TF(UI_16) : TF(UI_14), 0);
            lv_obj_set_style_text_color(g_key[i], TC(TEXT_SECONDARY), 0);
            lv_obj_set_style_text_font(g_val[i], ui_font_cjk(18), 0);
            lv_label_set_long_mode(g_val[i], LV_LABEL_LONG_WRAP);
        }
    }
    if (th_null()) {
        lv_obj_add_flag(g_ring, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_header, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_header, THEME_TITLE_STEPPED);
        lv_obj_set_size(g_header, 232, 44);
        lv_obj_set_pos(g_header, 88, 28);
        lv_obj_set_style_text_font(g_header, TF(HEADER), 0);
        lv_obj_t *back = lv_obj_get_child(root, lv_obj_get_index(g_header)-1);
        if (back) lv_obj_set_x(back, 42);
        lv_obj_set_size(g_cover, 56, 56);
        lv_obj_align(g_cover, LV_ALIGN_TOP_LEFT, 50, 82);
        lv_obj_set_style_radius(g_cover, 0, 0);
        lv_obj_set_width(g_title, 190);
        lv_obj_set_style_text_font(g_title, TF(UI_24), 0);
        lv_obj_set_style_text_align(g_title, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(g_title, LV_ALIGN_TOP_LEFT, 118, 83);
        lv_obj_set_width(g_artist, 190);
        lv_obj_set_style_text_font(g_artist, TF(UI_16), 0);
        lv_obj_set_style_text_align(g_artist, LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_align(g_artist, LV_ALIGN_TOP_LEFT, 118, 113);
        lv_obj_set_pos(list, 46, 150);
        lv_obj_set_size(list, 268, 154);
        lv_obj_set_style_pad_row(list, 0, 0);
        autotag_button(root, 308);
        for (int i = 0; i < F_COUNT; i++) {
            lv_obj_set_width(g_cell[i], 268);
            lv_obj_set_style_pad_ver(g_cell[i], 7, 0);
            lv_obj_set_style_border_side(g_cell[i], LV_BORDER_SIDE_BOTTOM, 0);
            lv_obj_set_style_border_width(g_cell[i], 1, 0);
            lv_obj_set_style_border_color(g_cell[i], TC(BORDER), 0);
            lv_obj_set_width(g_key[i], 74);
            lv_obj_set_style_text_align(g_key[i], LV_TEXT_ALIGN_LEFT, 0);
            lv_obj_set_style_text_font(g_key[i], TF(UI_14), 0);
            lv_obj_set_style_text_color(g_key[i], TC(TEXT_SECONDARY), 0);
            lv_obj_set_width(g_val[i], 178);
            lv_obj_set_style_text_font(g_val[i], TF(UI_16), 0);
            lv_label_set_long_mode(g_val[i], LV_LABEL_LONG_WRAP);
        }
    }
    if (th_braun_family()) {                                               /* Braun: the grille; details on the lower segment */
        br_face(root);
        lv_obj_move_to_index(br_segment(root, 186), 1);
        lv_obj_set_style_text_color(g_title, TC(TEXT_PRIMARY), 0);
        lv_obj_set_style_text_font(g_title, br_font(18, 1), 0);
        lv_obj_set_style_text_color(g_artist, TC(TEXT_SECONDARY), 0);
        lv_obj_set_style_arc_color(g_ring, TC(SURFACE), LV_PART_MAIN);
        for (int i = 0; i < F_COUNT; i++) {
            if (g_key[i]) {
                lv_obj_set_style_text_color(g_key[i], TC(TEXT_DISABLED), 0);
                lv_obj_set_style_text_font(g_key[i], br_font(12, 0), 0);
            }
            if (g_val[i]) lv_obj_set_style_text_color(g_val[i], TC(TEXT_PRIMARY), 0);
        }
        if (th_braun2()) {   /* Braun 2.0: a rounded artwork tile with no ring around it, and readable details */
            lv_obj_add_flag(g_ring, LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_size(g_cover, 96, 96);
            lv_obj_align(g_cover, LV_ALIGN_TOP_MID, 0, 36);
            lv_obj_set_style_radius(g_cover, 20, 0);
            lv_obj_set_style_bg_color(g_cover, TC(SURFACE_STRONG), 0);
            lv_obj_set_style_text_font(g_title, br_font(22, 1), 0);
            lv_obj_set_style_text_font(g_artist, br_font(16, 0), 0);
            lv_obj_align(g_title, LV_ALIGN_TOP_MID, 0, 140);
            lv_obj_align(g_artist, LV_ALIGN_TOP_MID, 0, 168);
            lv_obj_set_pos(list, 56, 196);
            lv_obj_set_size(list, 248, 124);
            for (int i = 0; i < F_COUNT; i++) {
                if (g_key[i]) {
                    lv_obj_set_style_text_color(g_key[i], TC(TEXT_SECONDARY), 0);
                    lv_obj_set_style_text_font(g_key[i], br_font(14, 0), 0);
                }
                if (g_val[i]) lv_obj_set_style_text_font(g_val[i], br_font(16, 0), 0);
            }
            kit_keep(g_cover);
            kit_keep(g_title);
            kit_keep(g_artist);
        }
    }
    if (!th_disco_family() && !th_null()) {   /* Ring, Braun, Braun 2.0, Stone (Zune and Graphite left above) */
        lv_obj_set_height(list, 308 - lv_obj_get_style_y(list, 0) - 4);
        autotag_button(root, 312);
    }
    if (!th_null()) {   /* the key column fits its longest name ("Sample Rate" stayed on two lines); the value gives way */
        int need = 0;
        for (int i = 0; i < F_COUNT; i++) {
            const char *t = lv_label_get_text(g_key[i]);
            int w = lv_text_get_width(t, strlen(t), lv_obj_get_style_text_font(g_key[i], 0), lv_obj_get_style_text_letter_space(g_key[i], 0));
            if (w > need) need = w;
        }
        if (need > (th_simple() ? 108 : 100)) need = th_simple() ? 108 : 100;                                      /* a long translation still wraps, the value keeps room */
        for (int i = 0; i < F_COUNT; i++) {
            int kw = lv_obj_get_style_width(g_key[i], 0);
            if (need <= kw) continue;
            int cw = lv_obj_get_style_width(g_cell[i], 0), gap = lv_obj_get_style_pad_column(g_cell[i], 0);
            lv_obj_set_width(g_key[i], need);
            lv_obj_set_width(g_val[i], cw - need - gap);
        }
    }
}

/* ---- Zune (Figma 14): "info" as a pivot header; every fact as a small grey label over its value, the rows stepping
 * in and out with the round glass as they scroll, fading at the bottom. ---- */
static lv_obj_t *g_zlist;
static void zsi_layout(void) {
    if (!g_zlist) return;
    lv_area_t la;
    lv_obj_get_coords(g_zlist, &la);
    for (int i = 0; i < F_COUNT; i++) {
        if (!g_cell[i] || lv_obj_has_flag(g_cell[i], LV_OBJ_FLAG_HIDDEN)) continue;
        char *k = lv_label_get_text(g_key[i]);                     /* labels in lower case, as the rest of Zune */
        int up = 0;
        for (char *c = k; *c; c++) if (*c >= 'A' && *c <= 'Z') up = 1;
        if (up) {
            char b[48];
            int n = 0;
            for (char *c = k; *c && n < 47; c++) b[n++] = (char)tolower((unsigned char)*c);
            b[n] = 0;
            lv_label_set_text(g_key[i], b);
        }
        lv_area_t a;
        lv_obj_get_coords(g_cell[i], &a);
        int y = (a.y1 + a.y2) / 2;
        int d = y - 180;
        if (d > 175) d = 175;
        if (d < -175) d = -175;
        int x = (int)lroundf(180.0f - sqrtf(32400.0f - (float)(d * d))) + 26;
        if (lv_obj_get_style_translate_x(g_cell[i], 0) != x) lv_obj_set_style_translate_x(g_cell[i], x, 0);
        int w = 300 - x - (int)lroundf(180.0f - sqrtf(32400.0f - (float)(d * d)));
        if (w < 120) w = 120;
        if (lv_obj_get_style_width(g_val[i], 0) != w) lv_obj_set_width(g_val[i], w);
    }
}
static int g_zsi_pending;
static void zsi_async(void *u) {
    (void)u;
    g_zsi_pending = 0;
    zsi_layout();
}
static void zsi_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_SCROLL) {
        zsi_layout();
        return;
    }
    if (!g_zsi_pending) {
        g_zsi_pending = 1;
        lv_async_call(zsi_async, NULL);
    }   /* after the layout pass, never inside it */
}
static void zsi_build(lv_obj_t *root, lv_obj_t *list) {
    lv_obj_t *hide[] = { g_ring, g_cover, g_title, g_artist, g_header };
    for (unsigned i = 0; i < sizeof hide / sizeof hide[0]; i++) if (hide[i]) lv_obj_add_flag(hide[i], LV_OBJ_FLAG_HIDDEN);
    for (uint32_t i = 0; g_header && i < lv_obj_get_child_count(root); i++) {       /* the stock header's back control too */
        lv_obj_t *c = lv_obj_get_child(root, i);
        if (c != list && c != g_ring && c != g_cover && c != g_title && c != g_artist) lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
    }
    zune_pivot(root, "info", NULL);
    zune_status(root, SCR_SONGINFO);
    g_zlist = list;
    kit_keep(list);
    lv_obj_set_pos(list, 0, 100);
    lv_obj_set_size(list, 360, 260);
    lv_obj_set_style_pad_row(list, 14, 0);
    lv_obj_set_style_pad_top(list, 6, 0);
    lv_obj_set_style_pad_bottom(list, 90, 0);
    lv_obj_set_flex_align(list, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    for (int i = 0; i < F_COUNT; i++) {
        lv_obj_set_width(g_cell[i], 320);
        lv_obj_set_flex_flow(g_cell[i], LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(g_cell[i], 2, 0);
        lv_obj_set_width(g_key[i], LV_SIZE_CONTENT);
        lv_obj_set_style_text_align(g_key[i], LV_TEXT_ALIGN_LEFT, 0);
        lv_obj_set_style_text_font(g_key[i], zune_font(&font_zune_regular_16), 0);
        lv_obj_set_style_text_color(g_key[i], TC(TEXT_MUTED), 0);
        lv_obj_set_style_text_font(g_val[i], zune_font(&font_zune_regular_16), 0);
        lv_obj_set_style_text_color(g_val[i], TC(TEXT_PRIMARY), 0);
        lv_label_set_long_mode(g_val[i], LV_LABEL_LONG_DOT);
        lv_obj_set_height(g_val[i], lv_font_get_line_height(&font_zune_regular_16));
        kit_keep(g_cell[i]);
        kit_keep(g_key[i]);
        kit_keep(g_val[i]);
        if (i == F_TITLE || i == F_ARTIST) lv_obj_remove_flag(g_cell[i], LV_OBJ_FLAG_HIDDEN);   /* no header shows them here */
    }
    lv_obj_t *f = lv_obj_create(root);
    lv_obj_remove_style_all(f);
    kit_keep(f);              /* fade at the bottom */
    lv_obj_set_size(f, 360, 64);
    lv_obj_align(f, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_set_style_bg_color(f, TC(CANVAS), 0);
    lv_obj_set_style_bg_grad_color(f, TC(CANVAS), 0);
    lv_obj_set_style_bg_grad_dir(f, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(f, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_main_opa(f, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_grad_opa(f, LV_OPA_COVER, 0);
    lv_obj_remove_flag(f, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(list, zsi_cb, LV_EVENT_SCROLL, NULL);
    lv_obj_add_event_cb(list, zsi_cb, LV_EVENT_LAYOUT_CHANGED, NULL);
    lv_obj_add_event_cb(list, zsi_cb, LV_EVENT_SIZE_CHANGED, NULL);
}

/* Another song's details (from a long-press menu): shown until Song Info is opened for the playing track. */
static void header_update(const track_state_t *st) {         /* cover (the playing track's), ring, title, artist */
    if (!g_ring) return;
    int current = !g_pinned;
    if (th_null()) {
        char up[192];
        theme_upper(up, sizeof up, st->title[0] ? st->title : "Untitled");
        lv_label_set_text(g_title, up);
    }
    else lv_label_set_text(g_title, st->title[0] ? st->title : "Untitled");
    lv_label_set_text(g_artist, st->artist);
    int v = (current && st->duration_ms > 0) ? (int)((long long)st->position_ms * 1000 / st->duration_ms) : 0;
    lv_arc_set_value(g_ring, v > 1000 ? 1000 : v);
    lv_obj_set_style_arc_color(g_ring, ui_media_accent(), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(g_cover, th_braun2() ? TC(SURFACE_STRONG) : current ? ui_media_accent() : TC(SURFACE_RAISED), 0);
    const void *dsc = current ? ui_current_cover_dsc() : NULL;
    lv_image_set_src(g_cover_img, NULL);
    if (dsc) {
        const lv_image_dsc_t *d = dsc;
        lv_image_set_src(g_cover_img, dsc);
        if (d->header.w > 0) lv_image_set_scale(g_cover_img, (uint32_t)((th_braun2() ? 96 : (th_disco_family() || th_null()) ? (th_null() ? 56 : 52) : 88) * 256 / d->header.w) + 2);
        lv_obj_center(g_cover_img);
        lv_obj_remove_flag(g_cover_img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_cover_note, LV_OBJ_FLAG_HIDDEN);
    }
    else {
        lv_obj_add_flag(g_cover_img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_cover_note, LV_OBJ_FLAG_HIDDEN);
    }
}
void songinfo_unpin(void) {
    g_pinned = 0;
}
void songinfo_show_song(const track_state_t *st) {
    screen_need(SCR_SONGINFO);
    if (!st) return;
    g_pinned = 0;
    songinfo_set(st);
    g_pinned = 1;
    snprintf(g_pin_path, sizeof g_pin_path, "%s", st->path);
    screen_show(SCR_SONGINFO);
}
static track_state_t g_si_st;   /* the song shown, for Auto-tag */
static void autotag_cb(lv_event_t *e) {
    if (lv_event_get_code(e) != LV_EVENT_CLICKED || !g_si_st.have_track || !g_si_st.path[0]) return;
    tagfix_song(g_si_st.path, g_si_st.title, g_si_st.artist, g_si_st.album, g_si_st.duration_ms);   /* lyrics + artwork it is missing */
}
/* Auto-tag: a pill at the foot of the screen (every theme but Zune, whose menus list Tags) */
static void autotag_button(lv_obj_t *root, int y) {
    lv_obj_t *b = lv_button_create(root);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, 132, 36);
    lv_obj_align(b, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_radius(b, th_null() ? 0 : LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE), 0);
    lv_obj_set_style_bg_opa(b, th_null() ? 0 : 205, 0);
    lv_obj_set_style_border_width(b, th_dunkel() ? 0 : 1, 0);
    lv_obj_set_style_border_color(b, th_null() ? TC(TEXT_PRIMARY) : TC(BORDER), 0);
    if (th_dunkel()) lv_obj_set_style_bg_opa(b, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(b, TC(SURFACE_RAISED), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, 6);
    lv_obj_add_event_cb(b, autotag_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, th_null() ? "AUTO-TAG" : LV_SYMBOL_DOWNLOAD "  Auto-tag");
    lv_obj_set_style_text_font(l, TF(UI_16), 0);
    lv_obj_set_style_text_color(l, th_null() ? TC(TEXT_PRIMARY) : TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
}
/* Output row: "Bluetooth \xC2\xB7 LDAC" with the codec the headphones are really running (BlueALSA's word, read in the
 * background by bt.c), plain "Bluetooth" until that is known; hidden for the Disc's own output. Called on every main
 * loop pass while Song Info is visible, so the codec lands without a track change; the label is only touched when the
 * text changes. */
void songinfo_output_tick(void)
{
    if (!g_cell[F_OUTPUT]) return;
    static char shown[40];
    char codec[16], txt[40] = "";
    if (ui_route_mac()[0]) {
        if (ui_bt_live_codec(codec, sizeof codec)) snprintf(txt, sizeof txt, "Bluetooth \xC2\xB7 %s", codec);
        else snprintf(txt, sizeof txt, "Bluetooth");
    }
    int vis = !lv_obj_has_flag(g_cell[F_OUTPUT], LV_OBJ_FLAG_HIDDEN);
    if (!strcmp(txt, shown) && vis == (txt[0] != 0)) return;
    snprintf(shown, sizeof shown, "%s", txt);
    if (txt[0]) {
        lv_label_set_text(g_val[F_OUTPUT], txt);
        lv_obj_remove_flag(g_cell[F_OUTPUT], LV_OBJ_FLAG_HIDDEN);
    }
    else lv_obj_add_flag(g_cell[F_OUTPUT], LV_OBJ_FLAG_HIDDEN);
    if (th_zune() && !g_zsi_pending) {
        g_zsi_pending = 1;
        lv_async_call(zsi_async, NULL);
    }   /* rows moved: re-curve them */
}
void songinfo_set(const track_state_t *st)
{
    if (g_pinned && st && strcmp(st->path, g_pin_path)) return;   /* showing another song: ignore the live updates */
    if (st && st->have_track) g_si_st = *st;
    if (st) header_update(st);
    if (!g_val[0]) return;
    if (!st || !st->have_track) {
        for (int i = 0; i < F_COUNT; i++) if (g_val[i]) lv_label_set_text(g_val[i], "-");
        if (g_cell[F_NARRATOR]) lv_obj_add_flag(g_cell[F_NARRATOR], LV_OBJ_FLAG_HIDDEN);
        static const int optional[] = { F_OUTPUT, F_GENRE, F_DEPTH, F_BITRATE, F_CHANNELS, F_SIZE, F_FOLDER };
        for (size_t i = 0; i < sizeof optional/sizeof *optional; i++) if (g_cell[optional[i]]) lv_obj_add_flag(g_cell[optional[i]], LV_OBJ_FLAG_HIDDEN);
        return;
    }

    lv_label_set_text(g_val[F_TITLE],  st->title[0] ? st->title : "Untitled");
    lv_label_set_text(g_val[F_ARTIST], st->artist[0] ? st->artist : "-");
    lv_label_set_text(g_val[F_ALBUM],  st->album[0] ? st->album : "-");

    /* tech rows: the rate is the player's own (a2 frame); the rest comes from the worker (bounded header read + stat +
     * DB genre), applied when it lands. A row with no known value stays hidden rather than showing a dash. */
    si_tech_t tech;
    int changed = 0;
    /* which CUE/ISO track is playing: the queue row (a2 pos_id) names it; re-asked only when the row or file changes */
    static char tk_path[256];
    static int tk_pos = -1, tk_track;
    if (tk_pos != st->pos_id || strcmp(tk_path, st->path) != 0) {
        int trk = 0;
        tk_track = mdb_song_subtrack(st->path, st->pos_id, &trk, NULL, NULL) ? trk : 0;
        tk_pos = st->pos_id;
        snprintf(tk_path, sizeof tk_path, "%s", st->path);
    }
    int have = si_poll(st->path, tk_track, &tech, &changed);
    static si_tech_t cur;                                  /* this track's worker result so far (zeros until it lands) */
    if (changed) memset(&cur, 0, sizeof cur);
    if (have) cur = tech;

    char fmt[16];
    si_fmt_format(fmt, sizeof fmt, st->path, st->is_dsd, cur.dsd_hz, st->sample_rate);
    lv_label_set_text(g_val[F_FORMAT], fmt);

    songinfo_output_tick();

    char rate[24];
    si_fmt_rate(rate, sizeof rate, (st->is_dsd && cur.dsd_hz > 0) ? cur.dsd_hz : st->sample_rate);
    lv_label_set_text(g_val[F_RATE], rate);
    int avg_kbps = 0;
    {   /* bitrate: the scanner's value when it has one, else the file's average (size / length) */
        int br = 0, sr = 0;
        char b[32] = "-";
        mdb_song_rates(st->path, &br, &sr);
        if (br <= 0 && st->duration_ms > 0) {
            struct stat fs;
            if (stat(st->path, &fs) == 0) br = (int)((long long)fs.st_size * 8000 / st->duration_ms);
        }
        if (br > 0) {
            snprintf(b, sizeof b, "%d kbps", (br + 500) / 1000);
            avg_kbps = (br + 500) / 1000;
        }
        if (st->sample_rate <= 0 && sr > 0) {
            char r2[24];
            snprintf(r2, sizeof r2, "%d.%d kHz", sr / 1000, (sr % 1000) / 100);
            lv_label_set_text(g_val[F_RATE], r2);
        }
        lv_label_set_text(g_val[F_BITRATE], b);
    }

    char vb[48];
    if (cur.genre[0]) {
        lv_label_set_text(g_val[F_GENRE], cur.genre);
        lv_obj_remove_flag(g_cell[F_GENRE], LV_OBJ_FLAG_HIDDEN);
    }
    else lv_obj_add_flag(g_cell[F_GENRE], LV_OBJ_FLAG_HIDDEN);
    si_fmt_bits(vb, sizeof vb, cur.bits);
    if (cur.bits > 0) {
        lv_label_set_text(g_val[F_DEPTH], vb);
        lv_obj_remove_flag(g_cell[F_DEPTH], LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(g_cell[F_DEPTH], LV_OBJ_FLAG_HIDDEN);
    int kbps = cur.kbps > 0 ? cur.kbps : avg_kbps;                   /* the stream's own rate, else the file's average */
    lv_obj_add_flag(g_cell[F_BITRATE], LV_OBJ_FLAG_HIDDEN);           /* shown beside the file size instead */
    si_fmt_channels(vb, sizeof vb, cur.channels);
    if (cur.channels > 0) {
        lv_label_set_text(g_val[F_CHANNELS], vb);
        lv_obj_remove_flag(g_cell[F_CHANNELS], LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(g_cell[F_CHANNELS], LV_OBJ_FLAG_HIDDEN);
    si_fmt_size(vb, sizeof vb, cur.size);
    if (cur.size > 0 && kbps > 0) {
        size_t l = strlen(vb);
        snprintf(vb + l, sizeof vb - l, " \xC2\xB7 %d kbps", kbps);
    }   /* "32.1 MB \xC2\xB7 1012 kbps" */
    if (cur.size > 0) {
        lv_label_set_text(g_val[F_SIZE], vb);
        lv_obj_remove_flag(g_cell[F_SIZE], LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(g_cell[F_SIZE], LV_OBJ_FLAG_HIDDEN);
    char folder[128];
    si_fmt_folder(folder, sizeof folder, st->path);
    if (folder[0]) {
        lv_label_set_text(g_val[F_FOLDER], folder);
        lv_obj_remove_flag(g_cell[F_FOLDER], LV_OBJ_FLAG_HIDDEN);
    } else lv_obj_add_flag(g_cell[F_FOLDER], LV_OBJ_FLAG_HIDDEN);

    char dur[20] = "-";
    if (st->duration_ms > 0) {
        long t = st->duration_ms/1000, h = t/3600, m = (t/60)%60, s = t%60;
        if (h > 0) snprintf(dur, sizeof dur, "%ld:%02ld:%02ld", h, m, s);   /* long books: H:MM:SS */
        else    snprintf(dur, sizeof dur, "%ld:%02ld", m, s);
    }
    lv_label_set_text(g_val[F_DURATION], dur);

    /* file basename */
    const char *base = strrchr(st->path, '/');
    base = base ? base+1 : st->path;
    lv_label_set_text(g_val[F_FILE], base[0] ? base : "-");

    /* Audiobook: relabel to "Book details" and turn the Album slot into reading progress. */
    int book = mdb_is_book_path(st->path);
    if (g_header) {
        if (th_null()) {
            lv_label_set_text(g_header, book ? "BOOK INFO" : "TRACK INFO");
            lv_obj_set_style_text_font(g_header, TF(HEADER), 0);
        } else theme_title_text(g_header, book ? "Book details" : "Song Info");
    }
    lv_label_set_text(g_key[F_ARTIST],   th_null() ? (book ? "AUTHOR" : "ARTIST") : (book ? "Author" : "Artist"));
    lv_label_set_text(g_key[F_ALBUM],    th_null() ? (book ? "READ" : "ALBUM") : (book ? "Progress" : "Album"));
    lv_label_set_text(g_key[F_DURATION], th_null() ? "LENGTH" : (book ? "Total length" : "Duration"));
    if (book) {
        char pg[56] = "-";
        if (st->duration_ms > 0) {
            long pos = st->position_ms < 0 ? 0 : st->position_ms;
            if (pos > st->duration_ms) pos = st->duration_ms;
            int pct = (int)((long long)pos*100/st->duration_ms);
            long rem = (st->duration_ms-pos)/1000, rh = rem/3600, rm = (rem/60)%60;
            if (rh > 0) snprintf(pg, sizeof pg, "%d%%  \xC2\xB7  %ldh %02ldm left", pct, rh, rm);
            else     snprintf(pg, sizeof pg, "%d%%  \xC2\xB7  %ldm left", pct, rm > 0 ? rm : 1);
        }
        lv_label_set_text(g_val[F_ALBUM], pg);
    } else {
        lv_label_set_text(g_val[F_ALBUM], st->album[0] ? st->album : "-");   /* restore album for music */
    }

    /* Narrated by: only for a book that actually names a narrator (composer tag); load once per book. */
    if (book) {
        static char narr_path[512];
        static char narr[128];
        if (strcmp(narr_path, st->path) != 0) {
            if (!scan_read_narrator(st->path, narr, sizeof narr)) narr[0] = 0;
            snprintf(narr_path, sizeof narr_path, "%s", st->path);
        }
        if (narr[0]) {
            lv_label_set_text(g_val[F_NARRATOR], narr);
            lv_obj_remove_flag(g_cell[F_NARRATOR], LV_OBJ_FLAG_HIDDEN);
        }
        else       {
            lv_obj_add_flag(g_cell[F_NARRATOR], LV_OBJ_FLAG_HIDDEN);
        }
    } else {
        lv_obj_add_flag(g_cell[F_NARRATOR], LV_OBJ_FLAG_HIDDEN);
    }
}
