/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "sdio.h"
#include <stdatomic.h>
/* First-run / rescan music scanner for diskOS.
 *
 * The stock V2.09 scanner (tag 0622) is a no-op - it never populates song.db from the SD.
 * So diskOS scans itself: walk the SD for audio files, read their tags, and rebuild the
 * SONG table of /usr/data/fiio/db/song.db (the same DB the library UI reads). Playlists,
 * favourites and resume state (CUSTOM_PLAYLIST/PLAYLIST_INFO/MY_LOVE/MEMORY_PLAY) are keyed
 * by PATH and left intact, so a rescan doesn't lose them.
 *
 * Tag support: see is_audio() - MP3 (ID3v2 + ID3v1), FLAC/OGG/OPUS (Vorbis comments), M4A/M4B (MP4 atoms), APE (APEv2),
 * AIFF (ID3 chunk, NAME/AUTH), DSF (ID3 block), WMA (ASF), AAC (leading ID3v2); WAV/DFF/DTS by filename. Anything
 * without usable tags falls back to the filename (minus extension) as the title.
 * External .cue sheets and SACD .iso images are expanded into one row per track, the way stock V2.57 writes them (see
 * cue_finish, iso_finish).
 *
 * Runs on a detached worker thread; progress is published under a mutex for the UI to poll.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>   /* usleep (scan_thread), before its first use */
#include <strings.h>
#include <stdint.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include "audiodur.h"   /* exact song lengths for SONG.DURATION (header-authoritative only) */
#include <limits.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <fcntl.h>
#include "sqlite3.h"
#include "scanner.h"
#include "musicdb.h"   /* DISKOS_AUDIOBOOKS gate: whether .m4b files are indexed */
#include <iconv.h>
#include <unistd.h>

#ifndef DB_PATH
#define DB_PATH   "/usr/data/fiio/db/song.db"
#endif
#ifndef SCAN_ROOT
#define SCAN_ROOT "/tmp/sdcard"
#endif
#define MAXPATH   1024
#define TAGLEN    256

/* ---- progress (published to the LVGL thread) ---- */
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static int g_active;          /* a scan is running */
static int g_done;            /* files inserted so far */
static int g_total;           /* files found (0 until the walk completes) */
static int g_finished_seq;    /* bumped when a scan finishes (UI edge-detect) */
static int g_no_sd;           /* last scan aborted because the SD wasn't mounted */
static int g_commit_decided;  /* worker passed the commit decision: a cancel is no longer accepted (under g_mu) */
#define OUT_NONE SCAN_OUT_NONE
#define OUT_COMMITTED SCAN_OUT_COMMITTED
#define OUT_CANCELLED SCAN_OUT_CANCELLED
#define OUT_FAILED SCAN_OUT_FAILED
#define OUT_NO_SD SCAN_OUT_NO_SD
static int g_outcome;         /* the finished scan's one terminal outcome (under g_mu) */
static int g_cancelled;       /* the user (not an SD revoke) asked to stop; under g_mu
                               * so the completion poll can say "Scan cancelled" */
static _Atomic int g_abort;   /* set from the UI thread to stop a running walk (SD revoked); atomic, not volatile: two threads */
static int g_scan_err;        /* worker-thread only: any I/O or DB-insert failure during the walk
                               * -> the rebuild is incomplete and must not commit over the library */
static int g_skipped_result; /* completed scan snapshot under g_mu */
static int g_skipped;         /* files skipped this scan (unstat-able junk / overlong path) - logged, not fatal */
static int g_unsupported;     /* audio-ish files present but not indexable (AAC/M4A/OGG/...) - drives a UI notice */
static int g_prune_blocked;   /* a path to keep could not be written down (mark_seen, keep_tree) -> the vanished-row prune
                               * must not run this scan. Anything the walk merely skips is kept by name and blocks nothing. */
static int g_cue_hold;        /* a CUE sheet could not be read -> don't turn the tracks of any sheet back into whole files */
/* the quiet scan (quiet_scan) */
static int g_quiet;           /* this scan, or the one that just finished, is a quiet one; under g_mu */
static int g_added, g_changed; /* songs that came into the library; writes that may have changed it; under g_mu */

int scanner_active(void) {
    pthread_mutex_lock(&g_mu);
    int a = g_active;
    pthread_mutex_unlock(&g_mu);
    return a;
}
void scanner_progress(int *done, int *total) {
    pthread_mutex_lock(&g_mu);
    if (done) *done = g_done;
    if (total) *total = g_total;
    pthread_mutex_unlock(&g_mu);
}
int scanner_take_finished(void) {
    pthread_mutex_lock(&g_mu);
    static int last = 0;
    int f = (g_finished_seq != last);
    last = g_finished_seq;
    pthread_mutex_unlock(&g_mu);
    return f;
}
/* 1 if the most recent scan did nothing because no SD was mounted (library was kept). */
int scanner_outcome(void) {
    pthread_mutex_lock(&g_mu);
    int v = g_outcome;
    pthread_mutex_unlock(&g_mu);
    return v;
}
int scanner_no_sd(void) {
    pthread_mutex_lock(&g_mu);
    int v = g_no_sd;
    pthread_mutex_unlock(&g_mu);
    return v;
}
int scanner_quiet(void) {
    pthread_mutex_lock(&g_mu);
    int v = g_quiet;
    pthread_mutex_unlock(&g_mu);
    return v;
}
int scanner_changes(int *added) {
    pthread_mutex_lock(&g_mu);
    int v = g_changed;
    if (added) *added = g_added;
    pthread_mutex_unlock(&g_mu);
    return v;
}
int scanner_skipped(void) {
    pthread_mutex_lock(&g_mu);
    int v = g_skipped_result;
    pthread_mutex_unlock(&g_mu);
    return v;
}
int scanner_unsupported(void) {
    pthread_mutex_lock(&g_mu);
    int v = g_unsupported;
    pthread_mutex_unlock(&g_mu);
    return v;
}

/* ---- helpers ---- */
static void str_trim(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t') p++;
    if (p != s) memmove(s, p, strlen(p)+1);
    int n = (int)strlen(s);
    while (n > 0 && (unsigned char)s[n-1] <= ' ') s[--n] = 0;
}
/* NAME_CODE/TITLE_CODE/... : first 4 chars packed big-endian, 31-bit (matches the stock DB) */
static int code4(const char *s) {
    char b[5] = "\0\0\0\0";
    int j = 0;
    for (const char *p = s ? s : ""; *p && j < 4; p++) b[j++] = (char)tolower((unsigned char)*p);
    unsigned v = 0;
    for (int i = 0; i < 4; i++) v = (v<<8)|((unsigned char)b[i]);
    return (int)(v & 0x7fffffff);
}
static int has_ext(const char *name, const char *ext) {
    size_t nl = strlen(name), el = strlen(ext);
    return nl > el && !strcasecmp(name+nl-el, ext);
}
/* Audio files diskOS indexes: stock V2.57's scanner list plus Ogg Opus. Real tags from MP3 (ID3), FLAC, OGG and
 * OPUS/OGA (Vorbis comments), M4A/M4B (MP4 atoms), APE (APEv2, ID3v1 fallback), AIFF (ID3 chunk, NAME/AUTH), DSF
 * (ID3 block), WMA (ASF) and a leading ID3v2 on AAC; WAV/DFF/DTS fall back to the filename. External .cue sheets become per-track rows after the
 * walk (cue_finish); SACD .iso images likewise become per-track rows (iso_finish). */
static int is_audio(const char *name) {
    if (has_ext(name, ".m4b")) return DISKOS_AUDIOBOOKS;   /* books indexed only when the audiobook feature is enabled */
    return has_ext(name, ".mp3") || has_ext(name, ".flac") || has_ext(name, ".wav")
        || has_ext(name, ".m4a")
        /* the rest of stock V2.57's scanner list (P257 extension table @0x6cb6ec..): the stock player decodes them */
        || has_ext(name, ".aac") || has_ext(name, ".ogg") || has_ext(name, ".ape") || has_ext(name, ".aif")
        || has_ext(name, ".aiff") || has_ext(name, ".wma") || has_ext(name, ".dsf") || has_ext(name, ".dff")
        || has_ext(name, ".dts")
        /* Ogg Opus: not in stock's scanner list, but stock V2.57's libavcodec is built with the ogg demuxer and the
         * opus decoder/parser (its embedded configure line). mq_player's extension classifier (0x4cee98) only
         * RECORDS the type on the play path (get_audio_mediainfo 0x44b604 -> start_local); an unknown extension is
         * not rejected there. Verified on a V2.57 Disc: .opus (unknown, 0 type) plays and seeks; .oga is untested. */
        || has_ext(name, ".opus") || has_ext(name, ".oga");
}
/* Audio-ish files we do not index yet (no parser). Counted during the walk so the UI can tell a user
 * whose library is all AAC/ALAC/etc why it looks empty, instead of a bare "No music found". */
static int is_unsupported_audio(const char *name) {
    /* not in stock V2.57's scanner list either (no .alac there; WavPack's decoder was dropped) */
    return has_ext(name, ".alac") || has_ext(name, ".wv");
}

/* ---- text encoding -> UTF-8 (bounded) ---- */
static void put_u8(char **o, char *end, unsigned cp) {
    char *p = *o;
    if (cp < 0x80) {
        if (p < end) *p++ = (char)cp;
    }
    else if (cp < 0x800) {
        if (p+1 < end) {
            *p++ = (char)(0xC0|(cp>>6));
            *p++ = (char)(0x80|(cp&0x3F));
        }
    }
    else {
        if (p+2 < end) {
            *p++ = (char)(0xE0|(cp>>12));
            *p++ = (char)(0x80|((cp>>6)&0x3F));
            *p++ = (char)(0x80|(cp&0x3F));
        }
    }
    *o = p;
}
/* Decode an ID3 text-frame body (enc byte already consumed by caller). enc: 0=Latin1,
 * 1=UTF-16 w/ BOM, 2=UTF-16BE, 3=UTF-8. Writes a NUL-terminated UTF-8 string into out. */
static void id3_decode(int enc, const unsigned char *in, int n, char *out, int cap) {
    char *o = out, *end = out+cap-1;
    if (enc == 0) {                                  /* Latin-1 */
        for (int i = 0; i < n && in[i]; i++) put_u8(&o, end, in[i]);
    } else if (enc == 3) {                           /* UTF-8 (copy, stop at NUL) */
        for (int i = 0; i < n && in[i]; i++) {
            if (o < end) *o++ = (char)in[i];
        }
    } else {                                     /* UTF-16 (1=BOM, 2=BE) */
        int be = (enc == 2), i = 0;
        if (enc == 1 && n >= 2) {
            if (in[0] == 0xFF && in[1] == 0xFE) be = 0;
            else if (in[0] == 0xFE && in[1] == 0xFF) be = 1;
            i = 2;
        }
        for (; i+1 < n; i += 2) {
            unsigned u = be ? (in[i]<<8|in[i+1]) : (in[i+1]<<8|in[i]);
            if (u == 0) break;
            if (u >= 0xD800 && u <= 0xDBFF && i+3 < n) {  /* surrogate pair */
                unsigned lo = be ? (in[i+2]<<8|in[i+3]) : (in[i+3]<<8|in[i+2]);
                if (lo >= 0xDC00 && lo <= 0xDFFF) {
                    u = 0x10000+((u-0xD800)<<10)+(lo-0xDC00);
                    i += 2;
                    char *p = o;
                    if (p+3 < end) {
                        *p++ = (char)(0xF0|(u>>18));
                        *p++ = (char)(0x80|((u>>12)&0x3F));
                        *p++ = (char)(0x80|((u>>6)&0x3F));
                        *p++ = (char)(0x80|(u&0x3F));
                    }
                    o = p;
                    continue;
                }
            }
            if (u >= 0xD800 && u <= 0xDFFF) continue;  /* lone surrogate */
            put_u8(&o, end, u);
        }
    }
    *o = 0;
    str_trim(out);
}
/* "(13)" or "13" style ID3 numeric genre -> leave as-is if it's plain text; we don't map the
 * 148 legacy IDs (rarely used in modern tags), just strip a leading "(N)" wrapper. */
static void genre_clean(char *g) {
    if (g[0] == '(' ) {
        char *e = strchr(g, ')');
        if (e && e[1]) memmove(g, e+1, strlen(e+1)+1);
    }
    str_trim(g);
}

/* unsigned shifts: p[0]<<24 with the byte >=128 would shift into the int sign bit (signed-overflow UB). */
static uint32_t be32(const unsigned char *p) {
    return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|(uint32_t)p[3];
}
static uint32_t synch32(const unsigned char *p) {
    return ((uint32_t)p[0]<<21)|((uint32_t)p[1]<<14)|((uint32_t)p[2]<<7)|(uint32_t)p[3];
}

/* leading positive integer of an ID3/Vorbis track/disc value ("5" or "5/12" -> 5, "01" -> 1). Returns 0
 * for junk, overflow, or a non-positive value, so a bogus tag can never store garbage or clobber a good
 * existing value (the UPDATE keeps the old value when this is 0). */
static int tag_int(const char *s) {
    if (!s) return 0;
    errno = 0;
    char *end;
    long v = strtol(s, &end, 10);
    if (end == s || errno == ERANGE || v <= 0 || v > INT_MAX) return 0;
    return (int)v;
}

/* The year in a date tag: the first four digits that stand together ("1997", "1997-05-21", "21.05.1997"). 0 = none. */
static int tag_year(const char *s) {
    for (int n = 0; *s; s++) {
        n = *s >= '0' && *s <= '9' ? n + 1 : 0;
        if (n < 4) continue;
        int y = (s[-3] - '0') * 1000 + (s[-2] - '0') * 100 + (s[-1] - '0') * 10 + (s[0] - '0');
        return y >= 1000 && y < 3000 ? y : 0;
    }
    return 0;
}

/* Undoes ID3 "unsynchronisation" (a 00 put after every FF, which also lands inside UTF-16 text) in place; returns the
 * new length. Some taggers set the flag without doing it: an FF with E0 or more behind it can't be there otherwise. */
static long id3_resync(unsigned char *b, long n) {
    for (long i = 0; i + 1 < n; i++) if (b[i] == 0xFF && b[i+1] >= 0xE0) return n;
    long w = 0;
    for (long i = 0; i < n; i++) {
        b[w++] = b[i];
        if (b[i] == 0xFF && i + 1 < n && b[i+1] == 0) i++;
    }
    return w;
}
/* Read ID3v2 text frames (TIT2/TPE1/TALB/TCON/TRCK/TPOS/TPE2/TDRC/TYER, or the v2.2 3-char ids). Returns 1 if the
 * header was present. Fields it doesn't find are left untouched. */
static int id3v2_read(FILE *f, char *title, char *artist, char *album, char *genre,
                      char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char h[10];
    if (fread(h, 1, 10, f) != 10) return 0;
    if (memcmp(h, "ID3", 3) != 0) return 0;
    int ver = h[3];
    int unsync = (h[5]&0x80) != 0, exthdr = (h[5]&0x40) != 0;
    long tagsize = synch32(h+6);
    if (tagsize <= 0) return 1;
    if (tagsize > 20*1024*1024) {
        if (rerr) *rerr = 1;
        return 1;
    }    /* beyond our bound: keep the stored tags, don't fall back to the filename */
    unsigned char *buf = malloc((size_t)tagsize);
    if (!buf) {
        if (rerr) *rerr = 1;
        return 1;
    }                                     /* OOM: signal a real read failure (ferror won't catch it) */
    if (fread(buf, 1, (size_t)tagsize, f) != (size_t)tagsize) {
        free(buf);
        return 1;
    }   /* short read: ferror() in tags_from_file catches a real IO error */
    if (unsync && ver < 4) tagsize = id3_resync(buf, tagsize);    /* the whole tag; in v2.4 it is done frame by frame */
    long p = 0;
    if (exthdr && ver >= 3 && tagsize >= 6) {           /* skip the extended header if present */
        if (ver >= 4) {
            long es = synch32(buf);
            if (es > 0 && es <= tagsize) p += es;
        }        /* v2.4: size incl itself */
        else      {
            long es = be32(buf);
            if (es > 0 && es <= tagsize-4) p += 4+es;
        }    /* v2.3: excl the 4 size bytes */
    }
    int idlen = (ver == 2) ? 3 : 4, fhdr = (ver == 2) ? 6 : 10;
    while (p + fhdr <= tagsize) {
        char id[5] = {0};
        memcpy(id, buf+p, idlen);
        if (id[0] == 0) break;                       /* padding */
        long fsize;
        if (ver == 2) fsize = (buf[p+3]<<16)|(buf[p+4]<<8)|buf[p+5];
        else if (ver == 4) fsize = synch32(buf+p+4);
        else fsize = be32(buf+p+4);
        if (fsize <= 0 || fsize > tagsize - p - fhdr) break;   /* overflow-safe (tagsize-p-fhdr >= 0) */
        unsigned char *body = buf+p+fhdr;
        long blen = fsize;
        if (ver == 4 && id[0] == 'T') {                 /* v2.4 frame flags: group byte, length field, unsynchronised, packed */
            int fl = buf[p+9], extra = ((fl & 0x40) ? 1 : 0) + ((fl & 0x01) ? 4 : 0);
            if ((fl & 0x0C) || extra >= blen) blen = 0;
            else {
                if ((fl & 0x02) || unsync) blen = id3_resync(body, blen);
                body += extra;
                blen -= extra;
            }
        }
        if (id[0] == 'T' && blen >= 1) {                /* text frame: enc byte + text */
            int enc = body[0];
            char val[TAGLEN];
            id3_decode(enc, body+1, (int)blen-1, val, sizeof val);
            if (val[0]) {
                const char *k = id;
                if (!strcmp(k, "TIT2") || !strcmp(k, "TT2")) snprintf(title, TAGLEN, "%s", val);
                else if (!strcmp(k, "TPE1") || !strcmp(k, "TP1")) snprintf(artist, TAGLEN, "%s", val);
                else if (!strcmp(k, "TALB") || !strcmp(k, "TAL")) snprintf(album, TAGLEN, "%s", val);
                else if (!strcmp(k, "TCON") || !strcmp(k, "TCO")) {
                    snprintf(genre, TAGLEN, "%s", val);
                    genre_clean(genre);
                }
                else if (!strcmp(k, "TRCK") || !strcmp(k, "TRK")) *track = tag_int(val);  /* "5" or "5/12" */
                else if (!strcmp(k, "TPOS") || !strcmp(k, "TPA")) *disc  = tag_int(val);  /* part-of-set */
                else if (!strcmp(k, "TDRC") || !strcmp(k, "TYER") || !strcmp(k, "TYE")) {   /* v2.4, v2.3, v2.2 */
                    if (!*year) *year = tag_year(val);
                }
                else if (!strcmp(k, "TPE2") || !strcmp(k, "TP2")) {
                    if (!album_artist[0]) snprintf(album_artist, TAGLEN, "%s", val);
                }
            }
        }
        p += fhdr + fsize;
    }
    free(buf);
    return 1;
}
/* ID3v1: last 128 bytes "TAG" + 30+30+30 title/artist/album + 4 year (Latin-1). Fallback only. */
static void id3v1_read(FILE *f, char *title, char *artist, char *album, int *year, int *rerr) {
    /* fseek does not set the stream error indicator, so ferror() won't catch a seek IO failure.
     * A file smaller than 128 bytes fails this seek with EINVAL (benign -> just no ID3v1); only a
     * real media error (EIO) should preserve the existing row. */
    if (fseek(f, -128, SEEK_END) != 0) {
        if (rerr && errno == EIO) *rerr = 1;
        return;
    }
    unsigned char t[128];
    if (fread(t, 1, 128, f) != 128) return;
    if (memcmp(t, "TAG", 3) != 0) return;
    char tmp[64];
    if (!title[0]) {
        id3_decode(0, t+3,  30, tmp, sizeof tmp);
        if (tmp[0]) snprintf(title, TAGLEN, "%s", tmp);
    }
    if (!artist[0]) {
        id3_decode(0, t+33, 30, tmp, sizeof tmp);
        if (tmp[0]) snprintf(artist, TAGLEN, "%s", tmp);
    }
    if (!album[0]) {
        id3_decode(0, t+63, 30, tmp, sizeof tmp);
        if (tmp[0]) snprintf(album, TAGLEN, "%s", tmp);
    }
    if (!*year) {
        id3_decode(0, t+93, 4, tmp, sizeof tmp);
        *year = tag_year(tmp);
    }
}

static uint32_t le32(const unsigned char *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}

/* One "KEY=value" Vorbis comment: fills only empty fields. */
static void vc_apply(char *kv, char *title, char *artist, char *album, char *genre, char *album_artist, int *track, int *disc, int *year) {
    char *eq = strchr(kv, '=');
    if (!eq) return;
    *eq = 0;
    const char *k = kv, *v = eq+1;
    if (!strcasecmp(k, "TITLE")  && !title[0])  snprintf(title, TAGLEN, "%s", v);
    else if (!strcasecmp(k, "ARTIST") && !artist[0]) snprintf(artist, TAGLEN, "%s", v);
    else if (!strcasecmp(k, "ALBUM")  && !album[0])  snprintf(album, TAGLEN, "%s", v);
    else if (!strcasecmp(k, "GENRE")  && !genre[0])  snprintf(genre, TAGLEN, "%s", v);
    else if (!strcasecmp(k, "TRACKNUMBER") && !*track) *track = tag_int(v);
    else if (!strcasecmp(k, "DISCNUMBER")  && !*disc)  *disc  = tag_int(v);
    else if ((!strcasecmp(k, "DATE") || !strcasecmp(k, "YEAR")) && !*year) *year = tag_year(v);
    else if ((!strcasecmp(k, "ALBUMARTIST") || !strcasecmp(k, "ALBUM ARTIST")) && !album_artist[0])
        snprintf(album_artist, TAGLEN, "%s", v);
}
/* A byte source for a Vorbis comment body that may be far larger than memory should hold (an embedded cover in
 * METADATA_BLOCK_PICTURE can be several MB): rd() reads exactly n bytes, sk() skips n; both return 1 on success. */
typedef struct vc_src {
    int (*rd)(struct vc_src *, unsigned char *, uint32_t);
    int (*sk)(struct vc_src *, uint32_t);
} vc_src;
/* Vendor length + vendor + count + "KEY=value" items (little-endian lengths). Short items are read, long ones (the
 * picture) skipped, so memory stays tiny whatever the cover size. Returns 1 when the whole body was walked. */
static int vc_stream(vc_src *s, char *title, char *artist, char *album, char *genre, char *album_artist, int *track, int *disc, int *year) {
    unsigned char b4[4];
    char kv[1088];
    if (!s->rd(s, b4, 4) || !s->sk(s, le32(b4)) || !s->rd(s, b4, 4)) return 0;
    uint32_t cnt = le32(b4);
    if (cnt > 65536) return 0;
    for (uint32_t i = 0; i < cnt; i++) {
        if (!s->rd(s, b4, 4)) return 0;
        uint32_t clen = le32(b4);
        if (clen < sizeof kv) {
            if (!s->rd(s, (unsigned char *)kv, clen)) return 0;
            kv[clen] = 0;
            vc_apply(kv, title, artist, album, genre, album_artist, track, disc, year);
        } else if (!s->sk(s, clen)) return 0;
    }
    return 1;
}
/* FLAC block source: bounded by the block length. */
typedef struct {
    vc_src s;
    FILE *f;
    uint32_t left;
} flac_src;
static int flac_rd(vc_src *v, unsigned char *b, uint32_t n) {
    flac_src *x = (flac_src *)v;
    if (n > x->left || (n && fread(b, 1, n, x->f) != n)) return 0;
    x->left -= n;
    return 1;
}
static int flac_sk(vc_src *v, uint32_t n) {
    flac_src *x = (flac_src *)v;
    if (n > x->left || (n && fseek(x->f, (long)n, SEEK_CUR) != 0)) return 0;
    x->left -= n;
    return 1;
}

/* FLAC: "fLaC" magic + metadata blocks; parse the VORBIS_COMMENT block (type 4) for
 * TITLE/ARTIST/ALBUM/GENRE (UTF-8, little-endian lengths). Bounded like the ID3 path. */
static void flac_read(FILE *f, char *title, char *artist, char *album, char *genre,
                      char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char magic[4];
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, "fLaC", 4) != 0) return;
    for (int guard = 0; guard < 256; guard++) {
        unsigned char h[4];
        if (fread(h, 1, 4, f) != 4) return;
        int last = h[0]&0x80, type = h[0]&0x7f;
        uint32_t len = ((uint32_t)h[1]<<16)|((uint32_t)h[2]<<8)|h[3];
        if (type == 4) {                                    /* VORBIS_COMMENT, streamed (no size limit, tiny memory) */
            flac_src x = { { flac_rd, flac_sk }, f, len };
            if (!vc_stream(&x.s, title, artist, album, genre, album_artist, track, disc, year) && rerr && len >= 8) *rerr = 1;   /* cut short: keep the stored tags */
            return;                                      /* got the comment block */
        }
        if (last) return;
        if (fseek(f, (long)len, SEEK_CUR) != 0) {
            if (rerr && errno == EIO) *rerr = 1;
            return;
        }   /* seek IO error (ferror won't catch it) */
    }
}

/* ---- MP4 / M4A (iTunes-style metadata) ----
 * Walk the atom tree moov -> udta -> meta -> ilst and read the text/number tag atoms. Fully bounded:
 * every atom size is validated against its parent before use, so a malformed/hostile file can't read
 * out of the buffer. The song length comes separately from audiodur.h (the audio track's mdhd). */

/* Find the first child atom of `type` in buf[pos..end). On success set cs/ce to its PAYLOAD range and
 * return 1. Handles 32-bit, 64-bit (size==1) and to-end (size==0) atoms; rejects anything that overruns. */
static int mp4_child(const unsigned char *buf, long pos, long end, const char *type, long *cs, long *ce) {
    while (pos + 8 <= end) {
        uint64_t sz = be32(buf + pos);
        long hdr = 8;
        if (sz == 1) {                                    /* 64-bit extended size */
            if (pos + 16 > end) break;
            sz = ((uint64_t)be32(buf + pos + 8) << 32) | be32(buf + pos + 12);
            hdr = 16;
        } else if (sz == 0) {                             /* runs to the end of the parent */
            sz = (uint64_t)(end - pos);
        }
        if (sz < (uint64_t)hdr) break;                   /* smaller than its own header */
        if (sz > (uint64_t)(end - pos)) break;           /* overruns the parent */
        if (memcmp(buf + pos + 4, type, 4) == 0) {
            *cs = pos + hdr;
            *ce = pos + (long)sz;
            return 1;
        }
        pos += (long)sz;
    }
    return 0;
}

static void mp4_str(const unsigned char *v, long vn, char *out) {
    long n = vn < TAGLEN - 1 ? vn : TAGLEN - 1;         /* iTunes text atoms are UTF-8 */
    if (n < 0) n = 0;
    memcpy(out, v, (size_t)n);
    out[n] = 0;
    str_trim(out);
}

/* `key` = the 4-byte ilst atom id; v/vn = the value inside its `data` atom (past the 8-byte type/flags). */
static void mp4_take(const unsigned char *key, const unsigned char *v, long vn,
                     char *title, char *artist, char *album, char *genre, char *album_artist, int *track, int *disc, int *year) {
    if (vn <= 0) return;
    if     (key[0] == 0xA9 && key[1] == 'n' && key[2] == 'a' && key[3] == 'm' && !title[0])        mp4_str(v, vn, title);
    else if (key[0] == 0xA9 && key[1] == 'A' && key[2] == 'R' && key[3] == 'T' && !artist[0])       mp4_str(v, vn, artist);
    else if (key[0] == 0xA9 && key[1] == 'a' && key[2] == 'l' && key[3] == 'b' && !album[0])        mp4_str(v, vn, album);
    else if (key[0] == 0xA9 && key[1] == 'g' && key[2] == 'e' && key[3] == 'n' && !genre[0])        mp4_str(v, vn, genre);
    else if (!memcmp(key, "aART", 4) && !album_artist[0])                                 mp4_str(v, vn, album_artist);
    else if (!memcmp(key, "trkn", 4) && vn >= 4) {
        int t = ((int)v[2]<<8)|v[3];
        if (t > 0) *track = t;
    }  /* binary: [2 rsv][2 num][2 tot] */
    else if (!memcmp(key, "disk", 4) && vn >= 4) {
        int d = ((int)v[2]<<8)|v[3];
        if (d > 0) *disc  = d;
    }
    else if (key[0] == 0xA9 && !memcmp(key + 1, "day", 3) && !*year) {
        char t[TAGLEN];
        mp4_str(v, vn, t);
        *year = tag_year(t);
    }
}

/* Stream-walk the atoms in the file range [start,end) looking for a child of `type`, WITHOUT reading
 * any atom body: siblings (a multi-MB mdat or a long book's trak sample tables) are seek-skipped, so
 * this costs a handful of 8-byte header reads no matter how big the file is. On success set *cpay (the
 * child's PAYLOAD file offset) + *cpsz (payload size) and return 1. Handles 32-bit, 64-bit (size==1)
 * and to-end (size==0) atoms; guards every offset against overflow/rewind so a hostile size can't loop
 * forever or rewind. fseek/ftell failures set rerr (ferror never catches those). */
/* off_t (64-bit on musl for every arch) + fseeko/ftello so a book >=2GiB is walked correctly instead of
 * failing the whole tag/chapter read on a 32-bit `long` file offset. */
static int mp4_find_child(FILE *f, off_t start, off_t end, const char *type,
                          off_t *cpay, uint64_t *cpsz, int *rerr) {
    if (fseeko(f, start, SEEK_SET) != 0) {
        if (rerr) *rerr = 1;
        return 0;
    }
    for (;;) {
        off_t here = ftello(f);
        if (here < 0) {
            if (rerr) *rerr = 1;
            return 0;
        }
        if (here >= end || end - here < 8) break;          /* no room for another header (end-here avoids here+8 overflow near the max) */
        unsigned char h[16];
        if (fread(h, 1, 8, f) != 8) break;                   /* clean EOF/short (ferror catches real IO) */
        uint64_t sz = be32(h);
        int hdr = 8;
        if (sz == 1) {
            if (end - here < 16 || fread(h+8, 1, 8, f) != 8) break;
            sz = ((uint64_t)be32(h+8)<<32)|be32(h+12);
            hdr = 16;
        }
        else if (sz == 0) sz = (uint64_t)(end - here);    /* runs to the end of the parent */
        if (sz < (uint64_t)hdr) break;                    /* smaller than its own header */
        if (sz > (uint64_t)(end - here)) break;           /* overruns the parent */
        if (memcmp(h+4, type, 4) == 0) {
            *cpay = here + hdr;
            *cpsz = sz - (uint64_t)hdr;
            return 1;
        }
        if (sz > (uint64_t)(INT64_MAX - here)) break;     /* next offset would overflow/rewind */
        if (fseeko(f, here + (off_t)sz, SEEK_SET) != 0) {
            if (rerr) *rerr = 1;
            return 0;
        }
    }
    return 0;
}

/* Locate moov/udta and load only the udta payload into a fresh malloc'd buffer (caller frees). All the
 * tags + chapters + cover live under udta; the multi-MB sample tables (trak) never touch RAM. This keeps
 * the allocation tiny (a few KB, plus an embedded cover if present) even for a 20-hour book, instead of
 * loading a whole many-MB moov on a ~19MB-free device. Returns 1 with out_buf + out_sz, else 0. */
static int mp4_load_udta(FILE *f, unsigned char **out_buf, uint64_t *out_sz, int *rerr) {
    if (fseeko(f, 0, SEEK_END) != 0) {
        if (rerr) *rerr = 1;
        return 0;
    }
    off_t fsz = ftello(f);
    if (fsz < 0) {
        if (rerr) *rerr = 1;
        return 0;
    }   /* ftello error -> a real IO failure, not "no metadata" */
    if (fsz < 8) return 0;
    off_t moov_pay;
    uint64_t moov_psz;
    if (!mp4_find_child(f, 0, fsz, "moov", &moov_pay, &moov_psz, rerr)) return 0;
    off_t moov_end = moov_pay + (off_t)moov_psz;         /* find_child already bounded moov to the file */
    off_t udta_pay;
    uint64_t udta_sz;
    if (!mp4_find_child(f, moov_pay, moov_end, "udta", &udta_pay, &udta_sz, rerr)) return 0;
    if (udta_sz == 0) return 0;                           /* genuinely no udta -> no tags (filename fallback is correct) */
    if (udta_sz > 4u*1024*1024) {
        if (rerr) *rerr = 1;
        return 0;
    }  /* too big to load (e.g. a music m4a with multi-MB cover art) -> a READ failure, not "no tags": preserve the existing row instead of clobbering good title/artist/album with the filename fallback */
    unsigned char *buf = malloc((size_t)udta_sz);
    if (!buf) {
        if (rerr) *rerr = 1;
        return 0;
    }            /* OOM: a real read failure (don't clobber the row) */
    if (fseeko(f, udta_pay, SEEK_SET) != 0) {
        if (rerr) *rerr = 1;
        free(buf);
        return 0;
    }
    if (fread(buf, 1, (size_t)udta_sz, f) != (size_t)udta_sz) {
        free(buf);
        return 0;
    }
    *out_buf = buf;
    *out_sz = udta_sz;
    return 1;
}

static void mp4_read(FILE *f, char *title, char *artist, char *album, char *genre,
                     char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char *buf;
    uint64_t udta_sz;
    if (!mp4_load_udta(f, &buf, &udta_sz, rerr)) return;
    long mts, mte, is, ie;
    if (mp4_child(buf, 0, (long)udta_sz, "meta", &mts, &mte) &&        /* buf IS the udta payload */
       /* the iTunes `meta` atom carries 4 version/flags bytes before its children; some writers omit them */
       (mp4_child(buf, mts+4, mte, "ilst", &is, &ie) || mp4_child(buf, mts, mte, "ilst", &is, &ie))) {
        long p = is;
        while (p + 8 <= ie) {
            uint64_t sz = be32(buf+p);
            long hdr = 8;
            if (sz == 1) {
                if (p+16 > ie) break;
                sz = ((uint64_t)be32(buf+p+8)<<32)|be32(buf+p+12);
                hdr = 16;
            }
            else if (sz == 0) sz = (uint64_t)(ie - p);
            if (sz < (uint64_t)hdr || sz > (uint64_t)(ie - p)) break;
            long dts, dte;
            if (mp4_child(buf, p+hdr, p+(long)sz, "data", &dts, &dte) && dte - dts >= 8)
                mp4_take(buf+p+4, buf+dts+8, dte-dts-8, title, artist, album, genre, album_artist, track, disc, year);
            p += (long)sz;
        }
    }
    free(buf);
}

/* Read Nero 'chpl' chapters (moov/udta/chpl) from an M4B/M4A into out[0..max); returns the count (0 if
 * none/unsupported/malformed). Handles chpl version 0 (count at payload+4) and version 1 (count at
 * payload+8); every field is bounds-checked against the atom. Start times are 100ns ticks -> ms. Titles
 * are length-prefixed UTF-8 (no NUL), truncated only at a code-point boundary; an empty title becomes
 * "Chapter N". QuickTime chapter-track chapters are not read here (a later stage). */
static int scan_read_chapters_leased(const char *path, chapter_t *out, int max) {
    if (!path || !out || max <= 0) return 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char *buf;
    uint64_t udta_sz;
    int rerr = 0;
    int ok = mp4_load_udta(f, &buf, &udta_sz, &rerr);
    fclose(f);
    if (!ok) return 0;
    int n = 0;
    long cs, ce;
    if (mp4_child(buf, 0, (long)udta_sz, "chpl", &cs, &ce) && ce - cs >= 5) {   /* buf IS the udta payload */
        int ver = buf[cs];
        long cnt_off = (ver == 1) ? 8 : (ver == 0) ? 4 : -1;   /* count position by version; reject others */
        if (cnt_off >= 0 && ce - cs > cnt_off) {
            int count = buf[cs + cnt_off];
            long q = cs + cnt_off + 1;
            int bad = 0;
            long prev_ms = -1;                                 /* chapters must be chronological */
            for (int i = 0; i < count; i++) {                    /* validate every declared entry */
                if (q + 9 > ce) {
                    bad = 1;
                    break;
                }              /* 8-byte start + 1-byte length */
                uint64_t ticks = ((uint64_t)be32(buf+q) << 32) | be32(buf+q+4);
                q += 8;
                int tl = buf[q];
                q += 1;
                if (q + tl > ce) {
                    bad = 1;
                    break;
                }
                uint64_t ms64 = ticks / 10000;                 /* 100ns ticks -> ms */
                if (ms64 > (uint64_t)LONG_MAX) {
                    bad = 1;
                    break;
                }  /* unrepresentable on a 32-bit long */
                if ((long)ms64 < prev_ms) {
                    bad = 1;
                    break;
                }    /* out-of-order start -> reject the whole list (the UI assumes ascending) */
                prev_ms = (long)ms64;
                if (n < max) {                                   /* store up to max, but keep validating the rest */
                    out[n].start_ms = (long)ms64;
                    int cl = tl;
                    if (cl > CHAP_TITLE - 1) {
                        cl = CHAP_TITLE - 1;
                        while (cl > 0 && (buf[q+cl] & 0xC0) == 0x80) cl--;
                    }  /* don't split UTF-8 */
                    memcpy(out[n].title, buf+q, (size_t)cl);
                    out[n].title[cl] = 0;
                    str_trim(out[n].title);
                    if (!out[n].title[0]) snprintf(out[n].title, CHAP_TITLE, "Chapter %d", n+1);
                    n++;
                }
                q += tl;
            }
            if (bad) n = 0;                                     /* a malformed/truncated list -> report none, not a partial one */
        }
    }
    free(buf);
    return n;
}

/* Read the narrator of an m4b into out[0..cap): the iTunes composer atom (©wrt), the near-universal
 * convention for an audiobook's narrator. Returns 1 if a non-empty value was found. Reuses the udta-only
 * loader + bounded ilst walk. */
static int scan_read_narrator_leased(const char *path, char *out, int cap) {
    if (!path || !out || cap <= 0) return 0;
    out[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char *buf;
    uint64_t udta_sz;
    int rerr = 0;
    int ok = mp4_load_udta(f, &buf, &udta_sz, &rerr);
    fclose(f);
    if (!ok) return 0;
    long mts, mte, is, ie;
    int found = 0;
    if (mp4_child(buf, 0, (long)udta_sz, "meta", &mts, &mte) &&
       (mp4_child(buf, mts+4, mte, "ilst", &is, &ie) || mp4_child(buf, mts, mte, "ilst", &is, &ie))) {
        long p = is;
        while (p + 8 <= ie) {
            uint64_t sz = be32(buf+p);
            long hdr = 8;
            if (sz == 1) {
                if (p+16 > ie) break;
                sz = ((uint64_t)be32(buf+p+8)<<32)|be32(buf+p+12);
                hdr = 16;
            }
            else if (sz == 0) sz = (uint64_t)(ie - p);
            if (sz < (uint64_t)hdr || sz > (uint64_t)(ie - p)) break;
            const unsigned char *key = buf + p + 4;
            if (key[0] == 0xA9 && key[1] == 'w' && key[2] == 'r' && key[3] == 't') {   /* ©wrt = composer = narrator */
                long dts, dte;
                if (mp4_child(buf, p+hdr, p+(long)sz, "data", &dts, &dte) && dte - dts >= 8) {
                    long vn = dte - dts - 8;
                    if (vn > cap-1) vn = cap-1;
                    if (vn < 0) vn = 0;
                    memcpy(out, buf+dts+8, (size_t)vn);
                    out[vn] = 0;
                    str_trim(out);
                    found = out[0] != 0;
                }
                break;
            }
            p += (long)sz;
        }
    }
    free(buf);
    return found;
}

/* ---- Ogg Vorbis / Ogg Opus ----
 * Pages ("OggS", 27-byte header + segment table). The comment header is the stream's SECOND packet
 * ("\x03vorbis" or "OpusTags" + a Vorbis comment body); it may span hundreds of pages when a cover is embedded, so it
 * is read as a stream across pages (long items skipped by seeking) instead of being collected in memory. Only the
 * first logical stream is read. Bounded at 16384 pages; running out of pages or file mid-packet is a read failure
 * (the stored tags are kept), never "this file has no tags". */
typedef struct {
    vc_src s;
    FILE *f;
    uint32_t serial;
    int have_serial, nseg, si, ended, pages, ioerr;
    uint32_t left;
    unsigned char seg[255];
} ogg_src;
static int ogg_page(ogg_src *o) {
    for (;;) {
        unsigned char h[27];
        if (++o->pages > 16384) return 0;
        if (fread(h, 1, 27, o->f) != 27 || memcmp(h, "OggS", 4) != 0 || h[4] != 0) return 0;
        uint32_t ser = le32(h+14);
        if (!o->have_serial) {
            o->serial = ser;
            o->have_serial = 1;
        }
        int nseg = h[26];
        if (fread(o->seg, 1, (size_t)nseg, o->f) != (size_t)nseg) return 0;
        if (ser != o->serial) {                                 /* another logical stream: skip its page body */
            long body = 0;
            for (int i = 0; i < nseg; i++) body += o->seg[i];
            if (fseek(o->f, body, SEEK_CUR) != 0) {
                if (errno == EIO) o->ioerr = 1;
                return 0;
            }
            continue;
        }
        o->nseg = nseg;
        o->si = 0;
        return 1;
    }
}
static int ogg_seg(ogg_src *o) {                               /* the next segment of the CURRENT packet */
    if (o->ended) return 0;
    while (o->si >= o->nseg) if (!ogg_page(o)) return 0;
    o->left = o->seg[o->si];
    o->ended = o->seg[o->si] < 255;
    o->si++;   /* a lacing value < 255 ends the packet */
    return 1;
}
static int ogg_move(ogg_src *o, unsigned char *b, uint32_t n) {
    while (n) {
        if (!o->left) {
            if (!ogg_seg(o)) return 0;
            continue;
        }
        uint32_t k = n < o->left ? n : o->left;
        if (b) {
            if (fread(b, 1, k, o->f) != k) return 0;
            b += k;
        }
        else if (fseek(o->f, (long)k, SEEK_CUR) != 0) {
            if (errno == EIO) o->ioerr = 1;
            return 0;
        }
        o->left -= k;
        n -= k;
    }
    return 1;
}
static int ogg_rd(vc_src *v, unsigned char *b, uint32_t n) {
    return ogg_move((ogg_src *)v, b, n);
}
static int ogg_sk(vc_src *v, uint32_t n) {
    return ogg_move((ogg_src *)v, NULL, n);
}
static void ogg_read(FILE *f, char *title, char *artist, char *album, char *genre,
                     char *album_artist, int *track, int *disc, int *year, int *rerr) {
    ogg_src o;
    memset(&o, 0, sizeof o);
    o.s.rd = ogg_rd;
    o.s.sk = ogg_sk;
    o.f = f;
    while (!(o.ended && !o.left)) {                             /* packet 1 (identification): skip it */
        if (o.left) {
            if (!ogg_sk(&o.s, o.left)) goto fail;
        }
        else if (!ogg_seg(&o)) goto fail;
    }
    o.ended = 0;
    o.left = 0;                                  /* packet 2: the comment header */
    unsigned char id[8];
    if (!ogg_rd(&o.s, id, 7)) goto fail;
    if (!(id[0] == 3 && !memcmp(id+1, "vorbis", 6))) {
        if (!ogg_rd(&o.s, id+7, 1) || memcmp(id, "OpusTags", 8)) return;   /* not Vorbis/Opus comments: nothing to read */
    }
    if (vc_stream(&o.s, title, artist, album, genre, album_artist, track, disc, year)) return;
    fail:
    if (rerr && (o.pages > 0 || o.ioerr)) *rerr = 1;             /* an Ogg file whose tags couldn't be read to the end */
}

/* ---- APE (APEv2 tag) ----
 * A 32-byte footer "APETAGEX" at the end of the file (or just before a 128-byte ID3v1 tag): version, tag size
 * (items + footer), item count. Items: value size (LE), flags (LE), NUL-terminated key, UTF-8 value.
 * Bounded: tag <= 1 MiB, <= 512 items; binary items (flags bits 1-2 != 0) are skipped. */
static void ape_read(FILE *f, char *title, char *artist, char *album, char *genre,
                     char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char ft[32];
    long ends[2] = { -32, -32-128 };
    for (int k = 0; k < 2; k++) {
        if (fseek(f, ends[k], SEEK_END) != 0) {
            if (rerr && errno == EIO) *rerr = 1;
            return;
        }
        if (fread(ft, 1, 32, f) != 32) return;
        if (memcmp(ft, "APETAGEX", 8) != 0) continue;
        uint32_t size = le32(ft+12), items = le32(ft+16);
        if (size < 32 || size > 1024*1024 || items > 512) return;
        uint32_t blen = size - 32;                                  /* the items, before the footer */
        if (fseek(f, ends[k] - (long)blen, SEEK_END) != 0) {
            if (rerr && errno == EIO) *rerr = 1;
            return;
        }
        unsigned char *b = malloc(blen ? blen : 1);
        if (!b) {
            if (rerr) *rerr = 1;
            return;
        }
        if (fread(b, 1, blen, f) != blen) {
            free(b);
            return;
        }
        uint32_t off = 0;
        for (uint32_t i = 0; i < items && off + 8 <= blen; i++) {
            uint32_t vlen = le32(b+off), flags = le32(b+off+4);
            off += 8;
            uint32_t kend = off;
            while (kend < blen && b[kend]) kend++;
            if (kend >= blen) break;                                  /* key must be NUL-terminated inside */
            const char *key = (const char *)b+off;
            off = kend + 1;
            if (vlen > blen - off) break;                             /* overflow-safe */
            if (((flags >> 1) & 3) == 0) {                             /* UTF-8 text item */
                char v[TAGLEN];
                uint32_t n = vlen < sizeof v - 1 ? vlen : (uint32_t)sizeof v - 1;
                memcpy(v, b+off, n);
                v[n] = 0;
                if (v[0]) {
                    if (!strcasecmp(key, "Title") && !title[0]) snprintf(title, TAGLEN, "%s", v);
                    else if (!strcasecmp(key, "Artist") && !artist[0]) snprintf(artist, TAGLEN, "%s", v);
                    else if (!strcasecmp(key, "Album") && !album[0]) snprintf(album, TAGLEN, "%s", v);
                    else if (!strcasecmp(key, "Genre") && !genre[0]) {
                        snprintf(genre, TAGLEN, "%s", v);
                        genre_clean(genre);
                    }
                    else if (!strcasecmp(key, "Track") && !*track) *track = tag_int(v);
                    else if (!strcasecmp(key, "Disc") && !*disc) *disc = tag_int(v);
                    else if (!strcasecmp(key, "Year") && !*year) *year = tag_year(v);
                    else if ((!strcasecmp(key, "Album Artist") || !strcasecmp(key, "AlbumArtist")) && !album_artist[0])
                        snprintf(album_artist, TAGLEN, "%s", v);
                }
            }
            off += vlen;
        }
        free(b);
        return;
    }
}

/* ---- AIFF / AIFF-C ----
 * "FORM" <size BE> "AIFF"/"AIFC", then chunks (id, size BE, data, padded to even). Tags come from an "ID3 "
 * chunk (an embedded ID3v2, read by id3v2_read) and, as a fallback, the NAME / AUTH text chunks.
 * Bounded: at most 256 chunks; text chunks copied up to TAGLEN. */
/* the file's size (64-bit off_t on the Disc's musl and on hosts), -1 if it can't be read */
static off_t file_size(FILE *f) {
    off_t here = ftello(f);
    if (here < 0 || fseeko(f, 0, SEEK_END) != 0) return -1;
    off_t sz = ftello(f);
    if (fseeko(f, here, SEEK_SET) != 0) return -1;
    return sz;
}
/* An ID3v2 tag starting at the current position that fits entirely in `room` bytes (so an embedded tag can never read
 * into the chunks after it): read it with id3v2_read; else skip it. */
static void id3v2_read_bounded(FILE *f, off_t room, char *title, char *artist, char *album, char *genre,
                               char *album_artist, int *track, int *disc, int *year, int *rerr) {
    off_t at = ftello(f);
    unsigned char h[10];
    if (at < 0 || room < 10 || fread(h, 1, 10, f) != 10) return;
    if (memcmp(h, "ID3", 3) != 0 || ((h[6]|h[7]|h[8]|h[9]) & 0x80)) return;
    off_t need = 10 + (off_t)synch32(h+6);
    if (need > room) return;                                   /* claims more than its chunk: not read */
    if (fseeko(f, at, SEEK_SET) != 0) {
        if (rerr && errno == EIO) *rerr = 1;
        return;
    }
    id3v2_read(f, title, artist, album, genre, album_artist, track, disc, year, rerr);
}
static void aiff_read(FILE *f, char *title, char *artist, char *album, char *genre,
                      char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "FORM", 4) != 0 || (memcmp(h+8, "AIFF", 4) != 0 && memcmp(h+8, "AIFC", 4) != 0)) return;
    off_t fsz = file_size(f);
    if (fsz < 0) {
        if (rerr) *rerr = 1;
        return;
    }
    char name[TAGLEN] = "", auth[TAGLEN] = "";
    for (int guard = 0; guard < 256; guard++) {
        unsigned char c[8];
        if (fread(c, 1, 8, f) != 8) break;
        off_t here = ftello(f);
        if (here < 0) {
            if (rerr) *rerr = 1;
            break;
        }
        off_t len = (off_t)be32(c+4);
        if (len > fsz - here) break;                           /* checked before any arithmetic: a chunk inside the file */
        if (!memcmp(c, "ID3 ", 4) || !memcmp(c, "id3 ", 4)) {
            id3v2_read_bounded(f, len, title, artist, album, genre, album_artist, track, disc, year, rerr);
        } else if ((!memcmp(c, "NAME", 4) || !memcmp(c, "AUTH", 4)) && len > 0) {
            char *dst = !memcmp(c, "NAME", 4) ? name : auth;
            size_t n = len < TAGLEN - 1 ? (size_t)len : TAGLEN - 1;
            unsigned char t[TAGLEN];
            if (fread(t, 1, n, f) != n) break;
            id3_decode(0, t, (int)n, dst, TAGLEN);               /* plain text (Latin-1 per the spec) */
        }
        if (len >= fsz - here) break;                          /* this chunk (pad byte aside) runs to the end: nothing follows */
        off_t next = here + len + (len & 1);                  /* no overflow: len < fsz - here, so here+len+1 <= fsz */
        if (next >= fsz) break;
        if (fseeko(f, next, SEEK_SET) != 0) {
            if (rerr && errno == EIO) *rerr = 1;
            break;
        }
    }
    if (!title[0] && name[0]) snprintf(title, TAGLEN, "%s", name);
    if (!artist[0] && auth[0]) snprintf(artist, TAGLEN, "%s", auth);
}

/* ---- DSF (DSD stream file) ----
 * "DSD " chunk: size (8 LE, = 28), total file size (8 LE), pointer to the metadata chunk (8 LE, 0 = none). The
 * metadata chunk is an ID3v2 tag, read by id3v2_read at that offset (only when it lies inside the file). */
static void dsf_read(FILE *f, char *title, char *artist, char *album, char *genre,
                     char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char h[28];
    if (fread(h, 1, 28, f) != 28 || memcmp(h, "DSD ", 4) != 0) return;
    uint64_t meta  = (uint64_t)le32(h+20) | (uint64_t)le32(h+24) << 32;
    off_t fsz = file_size(f);                                /* the real size, not the header's claim */
    if (fsz < 0) {
        if (rerr) *rerr = 1;
        return;
    }
    if (meta < 28 || meta >= (uint64_t)fsz) return;           /* 0 = no metadata; must lie inside the file */
    if (fseeko(f, (off_t)meta, SEEK_SET) != 0) {
        if (rerr && errno == EIO) *rerr = 1;
        return;
    }
    id3v2_read_bounded(f, fsz-(off_t)meta, title, artist, album, genre, album_artist, track, disc, year, rerr);
}

/* ---- WMA (ASF) ----
 * Header Object (GUID 75B22630-...) holds sub-objects: Content Description (75B22633-...: title, author as
 * UTF-16LE with a 5 x u16 length table) and Extended Content Description (D2D0A440-...: named attributes such
 * as WM/AlbumTitle, WM/AlbumArtist, WM/Genre, WM/TrackNumber, WM/PartOfSet, WM/Year). The header is read whole
 * (bounded to 1 MiB) and every object/field length is checked against it. */
static const unsigned char ASF_HDR[16]  = {0x30, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
static const unsigned char ASF_CD[16]   = {0x33, 0x26, 0xB2, 0x75, 0x8E, 0x66, 0xCF, 0x11, 0xA6, 0xD9, 0x00, 0xAA, 0x00, 0x62, 0xCE, 0x6C};
static const unsigned char ASF_ECD[16]  = {0x40, 0xA4, 0xD0, 0xD2, 0x07, 0xE3, 0xD2, 0x11, 0x97, 0xF0, 0x00, 0xA0, 0xC9, 0x5E, 0xA8, 0x50};
static void utf16le_decode(const unsigned char *in, uint32_t n, char *out, int cap) {
    unsigned char tmp[2 + 2*TAGLEN];                       /* id3_decode wants a BOM for little-endian UTF-16 */
    uint32_t m = n < 2*TAGLEN ? n : 2*TAGLEN;
    tmp[0] = 255;
    tmp[1] = 254;
    memcpy(tmp+2, in, m);        /* the UTF-16LE byte-order mark FF FE */
    id3_decode(1, tmp, (int)(m+2), out, cap);
}
static void wma_read(FILE *f, char *title, char *artist, char *album, char *genre,
                     char *album_artist, int *track, int *disc, int *year, int *rerr) {
    unsigned char h[30];
    if (fread(h, 1, 30, f) != 30 || memcmp(h, ASF_HDR, 16) != 0) return;
    uint64_t hsize = (uint64_t)le32(h+16) | (uint64_t)le32(h+20) << 32;
    uint32_t nobj = le32(h+24);
    if (hsize <= 30 || hsize > 1024*1024 || nobj > 1024) return;
    uint32_t blen = (uint32_t)hsize - 30;
    unsigned char *b = malloc(blen);
    if (!b) {
        if (rerr) *rerr = 1;
        return;
    }
    if (fread(b, 1, blen, f) != blen) {
        free(b);
        return;
    }
    uint32_t off = 0;
    for (uint32_t o = 0; o < nobj && off + 24 <= blen; o++) {
        uint64_t osz = (uint64_t)le32(b+off+16) | (uint64_t)le32(b+off+20) << 32;
        if (osz < 24 || osz > blen - off) break;
        const unsigned char *d = b + off + 24;
        uint32_t dl = (uint32_t)osz - 24;
        if (!memcmp(b+off, ASF_CD, 16) && dl >= 10) {
            uint32_t tl = d[0]|d[1]<<8, al = d[2]|d[3]<<8, cl = d[4]|d[5]<<8, dsl = d[6]|d[7]<<8, rl = d[8]|d[9]<<8;
            (void)cl;
            (void)dsl;
            (void)rl;
            uint32_t p = 10;
            if (tl <= dl - p) {
                if (!title[0]) utf16le_decode(d+p, tl, title, TAGLEN);
                p += tl;
            } else p = dl;
            if (al <= dl - p) {
                if (!artist[0]) utf16le_decode(d+p, al, artist, TAGLEN);
            }
        } else if (!memcmp(b+off, ASF_ECD, 16) && dl >= 2) {
            uint32_t cnt = d[0]|d[1]<<8, p = 2;
            for (uint32_t i = 0; i < cnt && i < 512 && p + 2 <= dl; i++) {
                uint32_t nl = d[p]|d[p+1]<<8;
                p += 2;
                if (nl > dl - p) break;
                char nm[64];
                utf16le_decode(d+p, nl, nm, sizeof nm);
                p += nl;
                if (p + 4 > dl) break;
                uint32_t vt = d[p]|d[p+1]<<8, vl = d[p+2]|d[p+3]<<8;
                p += 4;
                if (vl > dl - p) break;
                const unsigned char *v = d+p;
                char val[TAGLEN] = "";
                if (vt == 0) utf16le_decode(v, vl, val, TAGLEN);                        /* Unicode string */
                else if (vt == 3 && vl >= 4) snprintf(val, sizeof val, "%u", (unsigned)le32(v));   /* DWORD */
                else if (vt == 5 && vl >= 2) snprintf(val, sizeof val, "%u", (unsigned)(v[0]|v[1]<<8)); /* WORD */
                if (val[0]) {
                    if (!strcmp(nm, "WM/AlbumTitle") && !album[0]) snprintf(album, TAGLEN, "%s", val);
                    else if (!strcmp(nm, "WM/AlbumArtist") && !album_artist[0]) snprintf(album_artist, TAGLEN, "%s", val);
                    else if (!strcmp(nm, "WM/Genre") && !genre[0]) {
                        snprintf(genre, TAGLEN, "%s", val);
                        genre_clean(genre);
                    }
                    else if (!strcmp(nm, "WM/TrackNumber") && !*track) *track = tag_int(val);
                    else if (!strcmp(nm, "WM/PartOfSet") && !*disc) *disc = tag_int(val);
                    else if (!strcmp(nm, "WM/Year") && !*year) *year = tag_year(val);
                }
                p += vl;
            }
        }
        off += (uint32_t)osz;
    }
    free(b);
}

/* Read tags + fill a filename fallback. Return code drives how the caller writes the row:
 *   1  = tags read (or a no-tag container like WAV) -> safe to INSERT a new row OR UPDATE in place.
 *   0  = a tag-bearing file that could not be OPENED (transient I/O) -> preserve any existing row and
 *        do not insert a new one (title..genre are left empty; a file we can't open at all is skipped).
 *  -1  = OPENED but its tags could not be LOADED (a mid-read I/O error, or oversized/hostile atoms):
 *        title..genre are filled with the filename fallback. The caller must not overwrite an existing
 *        row (never clobber good tags), but may INSERT a fallback row when the path is new so the file
 *        is still playable. */
static int tags_from_file(const char *path, const char *fname,
                          char *title, char *artist, char *album, char *genre,
                          char *album_artist, int *track, int *disc, int *year, long long *dur_ms) {
    title[0] = artist[0] = album[0] = genre[0] = album_artist[0] = 0;
    *track = 0;
    *disc = 0;
    *year = 0;
    *dur_ms = 0;
    int rerr = 0;
    FILE *f = fopen(path, "rb");
    if (!f && (has_ext(fname, ".flac") || has_ext(fname, ".mp3") || has_ext(fname, ".m4a") || has_ext(fname, ".m4b")
              || has_ext(fname, ".ogg") || has_ext(fname, ".opus") || has_ext(fname, ".oga") || has_ext(fname, ".ape")
              || has_ext(fname, ".aif") || has_ext(fname, ".aiff") || has_ext(fname, ".wma") || has_ext(fname, ".dsf")
              || has_ext(fname, ".aac")))
        return 0;   /* can't even open a tag-bearing file -> skip it entirely (preserve existing, no insert) */
    if (f) {
        if (has_ext(fname, ".flac")) flac_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
        else if (has_ext(fname, ".mp3")) {
            id3v2_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
            id3v1_read(f, title, artist, album, year, &rerr);
        }
        else if (has_ext(fname, ".m4a") || has_ext(fname, ".m4b")) mp4_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
        else if (has_ext(fname, ".ogg") || has_ext(fname, ".opus") || has_ext(fname, ".oga"))
            ogg_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
        else if (has_ext(fname, ".ape")) {
            ape_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
            if (!title[0] && fseek(f, 0, SEEK_SET) == 0) id3v1_read(f, title, artist, album, year, &rerr);
        }
        else if (has_ext(fname, ".aif") || has_ext(fname, ".aiff")) aiff_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
        else if (has_ext(fname, ".dsf")) dsf_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
        else if (has_ext(fname, ".wma")) wma_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);
        else if (has_ext(fname, ".aac")) id3v2_read(f, title, artist, album, genre, album_artist, track, disc, year, &rerr);  /* ADTS may lead with ID3v2 */
        /* .wav/.dff/.dts (and any other accepted container) -> filename fallback below; no tag probing,
         * so a WAV whose last 128 bytes happen to start with "TAG" isn't misread as ID3v1. */
        if (ferror(f)) rerr = 1;   /* Any stream IO error during tag reads (headers/seeks/body) -> a read failure,
                                 * not "no tags" (feof/clean EOF does not set this, so a short valid file still
                                 * falls back to filename). Catches the header/seek paths rerr doesn't. */
        *dur_ms = audio_duration_ms(f, fname);   /* After the ferror check: its clearerr can't hide a tag read error;
                                                  * -1 = the length couldn't be READ (keep the stored one) */
        fclose(f);
    }
    str_trim(album_artist);   /* whitespace-only album-artist -> empty, so it never overwrites a good value */
    if (!title[0]) {                               /* filename (minus extension) */
        snprintf(title, TAGLEN, "%s", fname);
        char *dot = strrchr(title, '.');
        if (dot) *dot = 0;
        str_trim(title);
    }
    if (!artist[0]) snprintf(artist, TAGLEN, "%s", "Unknown artist");
    if (!album[0])  snprintf(album, TAGLEN, "%s", "Unknown album");
    if (!genre[0])  snprintf(genre, TAGLEN, "%s", "Unknown genre");
    return rerr ? -1 : 1;   /* -1: fallback-only (preserve existing, insert-if-new); 1: normal upsert */
}

/* ---- SQLite: schema + insert ---- */
static const char *SCHEMA_SONG =
    "CREATE TABLE IF NOT EXISTS SONG (ID INTEGER PRIMARY KEY autoincrement, PATH TEXT, NAME TEXT,"
    "TITLE TEXT, ALBUM TEXT, ARTIST TEXT, GENRE TEXT, DISC INT, TRACK INT, IS_CUE INT, IS_ISO INT,"
    "IS_DSD INT, OFFSET BIGINT, DURATION BIGINT, NAME_CODE INT, TITLE_CODE INT, ALBUM_CODE INT,"
    "ARTIST_CODE INT, GENRE_CODE INT, ADD_TIME INT8, SAMPLE_RATE INT, BIT_PER_SAMPLE INT, CHANNELS INT,"
    "BIT_RATE INT, SONG_MIMETYPE TEXT, SONG_PRODUCTION_YEAR TEXT, IS_SELECT INT, ALBUM_ARTIST TEXT,"
    /* IS_M3U/M3U_PATH match the V2.28 stock SONG superset (its playback SQL SELECTs them); ACCENT is
     * our private per-song art-accent cache. TEXT for ALBUM_ARTIST matches stock (was wrongly INT). */
    "ALBUM_ARTIST_CODE INT, IS_M3U INT DEFAULT 0, M3U_PATH TEXT DEFAULT '', ACCENT INTEGER DEFAULT 0);";
static const char *INS_SONG =
    "INSERT INTO SONG (PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,DISC,TRACK,IS_CUE,IS_ISO,IS_DSD,OFFSET,"
    "DURATION,NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,GENRE_CODE,ADD_TIME,SAMPLE_RATE,"
    "BIT_PER_SAMPLE,CHANNELS,BIT_RATE,SONG_MIMETYPE,SONG_PRODUCTION_YEAR,IS_SELECT,ALBUM_ARTIST,"
    /* Explicit ?N params so the existing bind_tags indices are unchanged: 1=PATH, 2..6=tags, 7..11=codes,
     * 12=ADD_TIME; 13=DISC, 14=TRACK, 15=ALBUM_ARTIST (NULL when absent), 16=ALBUM_ARTIST_CODE. DISC/TRACK/
     * ALBUM_ARTIST were hardcoded 0/0/NULL before (the 2026-09-05 audit flagged the missing metadata).
     * IS_M3U/M3U_PATH/ACCENT are omitted so they take their schema DEFAULTs. 17=DURATION (ms, 0 = unknown), 18=year. */
    "ALBUM_ARTIST_CODE) VALUES (?1,?2,?3,?4,?5,?6,?13,?14,0,0,0,0,?17,?7,?8,?9,?10,?11,?12,0,0,0,0,'',CASE WHEN ?18>0 THEN ?18 ELSE '' END,0,?15,?16);";
/* MERGE (not delete+reinsert): UPDATE an existing PATH's metadata in place so its ID and ACCENT are
 * preserved - MEMORY_PLAY.MUSIC_ID (resume) and MY_LOVE.ID (favourites) are ID-keyed, so a delete+
 * reinsert with fresh autoincrement IDs used to break resume + favourites and wipe the art-accent cache
 * on every rescan. ADD_TIME is intentionally left untouched here (keep the original add time). */
static const char *UPD_SONG =
    /* Explicit ?N: 1..5=tags, 6..10=codes, 11=PATH (WHERE); 12=DISC, 13=TRACK, 14=ALBUM_ARTIST,
     * 15=ALBUM_ARTIST_CODE. Now re-populates disc/track/album-artist on every rescan too (was omitted,
     * so existing rows never gained the metadata). */
    "UPDATE SONG SET NAME=?1,TITLE=?2,ALBUM=?3,ARTIST=?4,GENRE=?5,"
    "NAME_CODE=?6,TITLE_CODE=?7,ALBUM_CODE=?8,ARTIST_CODE=?9,GENRE_CODE=?10,"
    /* Only FILL IN disc/track/album-artist we actually extracted; keep any existing (e.g. stock-written)
     * value when our read yields nothing, so a rescan never clobbers richer metadata with 0/NULL. */
    "DISC=CASE WHEN ?12>0 THEN ?12 ELSE DISC END,"
    "TRACK=CASE WHEN ?13>0 THEN ?13 ELSE TRACK END,"
    "ALBUM_ARTIST=CASE WHEN ?14 IS NOT NULL THEN ?14 ELSE ALBUM_ARTIST END,"
    "ALBUM_ARTIST_CODE=CASE WHEN ?14 IS NOT NULL THEN ?15 ELSE ALBUM_ARTIST_CODE END,"
    /* this scan's reading of the file's length replaces the old one, even when it is "unknown" (0): the file may have
     * been replaced by one whose length isn't stated. Only a READ error (-1) keeps the old value. */
    "SONG_PRODUCTION_YEAR=CASE WHEN ?17>0 THEN ?17 ELSE SONG_PRODUCTION_YEAR END,"
    "DURATION=CASE WHEN ?16>=0 THEN ?16 ELSE DURATION END "
    "WHERE PATH=?11;";
/* per-connection temp table of PATHs seen this scan; drives the post-walk delete of vanished songs. */
static const char *SEEN_DDL = "CREATE TEMP TABLE IF NOT EXISTS seen(PATH TEXT PRIMARY KEY);"
    "CREATE TEMP TABLE IF NOT EXISTS kept_dir(P BLOB PRIMARY KEY); DELETE FROM kept_dir;"
    "CREATE TEMP TABLE IF NOT EXISTS unreadable(PATH TEXT PRIMARY KEY); DELETE FROM unreadable;";   /* listed but unstat-able audio: a CUE it backs cannot be rewritten, so its rows must not be retired */
/* true for a row under something the walk could not or would not look into (keep_tree) */
#define UNDER_KEPT "EXISTS (SELECT 1 FROM kept_dir WHERE substr(CAST(PATH AS BLOB),1,length(P))=P)"
static const char *SEEN_INS = "INSERT OR IGNORE INTO seen(PATH) VALUES(?);";
/* Books whose tags were SUCCESSFULLY read this scan (tags_from_file rc==1). The BOOKS relocate refreshes an
 * existing book's metadata only for these paths, so a later good read fixes stale/fallback tags while a read
 * FAILURE (filename fallback) never clobbers previously-good metadata. */
static const char *BOOKOK_DDL = "CREATE TEMP TABLE IF NOT EXISTS book_ok(PATH TEXT PRIMARY KEY);";
static const char *BOOKOK_INS = "INSERT OR IGNORE INTO book_ok(PATH) VALUES(?);";
/* Books whose LENGTH was read without an I/O error this scan (0 = read fine, length unknown). Only these may replace a
 * book's stored length; a read failure keeps the old one. */
static const char *DUROK_DDL = "CREATE TEMP TABLE IF NOT EXISTS book_dur_ok(PATH TEXT PRIMARY KEY);";
static const char *DUROK_INS = "INSERT OR IGNORE INTO book_dur_ok(PATH) VALUES(?);";

static sqlite3 *g_db;
static sqlite3_stmt *g_ins, *g_upd, *g_seen, *g_cuechk, *g_bookok, *g_durok;
/* a CUE/ISO backing file (e.g. one .flac holding many virtual tracks) has DB rows that share its
 * PATH but carry IS_CUE=1/IS_ISO=1 + per-track TITLE/TRACK/OFFSET. A rescan must not overwrite those
 * (UPDATE ... WHERE PATH=? would hit them) nor add a duplicate plain row - so we skip such a path. */
static const char *CUE_CHECK =
    "SELECT 1 FROM SONG WHERE PATH=?1 AND (COALESCE(IS_CUE,0)=1 OR COALESCE(IS_ISO,0)=1) LIMIT 1;";

/* True iff SONG has column `col`. Used to PROVE the V2.28-required columns really exist after the
 * migration ALTERs before we rebuild the library - a silently-failed ALTER (SQLITE_BUSY/FULL/IOERR)
 * must not produce a library the stock V2.28 player can't query. PRAGMA table_info is universally
 * supported (no dependency on the pragma-function feature). */
static int song_has_col(sqlite3 *db, const char *col) {
    sqlite3_stmt *st = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(db, "PRAGMA table_info(SONG);", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const unsigned char *n = sqlite3_column_text(st, 1);   /* col 1 = name */
            if (n && strcmp((const char *)n, col) == 0) {
                found = 1;
                break;
            }
        }
        sqlite3_finalize(st);
    }
    return found;
}

/* bind the 5 text tags + their 5 codes (fname/title/album/artist/genre) to a prepared stmt starting at
 * parameter index `p0` (used for both the UPDATE's SET list and the INSERT's value list). */
static void bind_tags(sqlite3_stmt *s, int p0, const char *fname, const char *title,
                      const char *album, const char *artist, const char *genre) {
    sqlite3_bind_text(s, p0+0, fname, -1, SQLITE_TRANSIENT);   /* NAME = filename */
    sqlite3_bind_text(s, p0+1, title, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, p0+2, album, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, p0+3, artist, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(s, p0+4, genre, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int (s, p0+5, code4(fname));
    sqlite3_bind_int (s, p0+6, code4(title));
    sqlite3_bind_int (s, p0+7, code4(album));
    sqlite3_bind_int (s, p0+8, code4(artist));
    sqlite3_bind_int (s, p0+9, code4(genre));
}
/* bind DISC, TRACK, ALBUM_ARTIST, ALBUM_ARTIST_CODE at params d0..d0+3. Album-artist absent -> NULL. */
static void bind_meta(sqlite3_stmt *s, int d0, int disc, int track, const char *aa) {
    sqlite3_bind_int(s, d0+0, disc);
    sqlite3_bind_int(s, d0+1, track);
    if (aa && aa[0]) {
        sqlite3_bind_text(s, d0+2, aa, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(s, d0+3, code4(aa));
    }
    else          {
        sqlite3_bind_null(s, d0+2);
        sqlite3_bind_int(s, d0+3, 0);
    }
}
/* Record a path in `seen` WITHOUT touching its row - used to PRESERVE an existing row for a file we
 * couldn't index this pass (ENOENT / unreadable), so the vanished-row prune doesn't delete it. If we
 * can't even record it, block the prune (conservative: never delete a file we failed to preserve). */
static void mark_seen(const char *path) {
    if (!g_seen) {
        g_prune_blocked = 1;
        return;
    }
    sqlite3_reset(g_seen);
    sqlite3_clear_bindings(g_seen);
    sqlite3_bind_text(g_seen, 1, path, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(g_seen) != SQLITE_DONE) g_prune_blocked = 1;
}
/* The walk skips `path` (a hidden folder, a name it can't resolve or that is too long): whatever the library has under it
 * stays, and everything else can still be pruned. One such folder (.Trashes, .Spotlight-V100...) used to stop every
 * deleted song on the card from leaving the library. whole = 0: `path` was cut off, it is only the start of a name. */
static void keep_tree(const char *path, int whole) {
    sqlite3_stmt *st = NULL;
    char p[MAXPATH + 1];
    int n = snprintf(p, sizeof p, "%s%s", path, whole ? "/" : "");
    if (whole) mark_seen(path);
    if (sqlite3_prepare_v2(g_db, "INSERT OR IGNORE INTO kept_dir(P) VALUES(?1);", -1, &st, NULL) != SQLITE_OK
        || sqlite3_bind_blob(st, 1, p, n, SQLITE_TRANSIENT) != SQLITE_OK || sqlite3_step(st) != SQLITE_DONE) g_prune_blocked = 1;
    sqlite3_finalize(st);
}
/* Where computers put deleted files (at the top of the card): never music, and nothing in it is kept in the library. */
static int is_trash(const char *name) {
    return !strcasecmp(name, "$RECYCLE.BIN") || !strcmp(name, ".Trashes")
        || !strcmp(name, ".Trash") || !strncmp(name, ".Trash-", 7);
}
/* Merge one file into SONG: record it as seen, then UPDATE the existing PATH in place (preserving ID +
 * ACCENT), or INSERT a new row if the PATH is new. Any DB error sets g_scan_err (blocks the commit). */
typedef struct {
    char title[TAGLEN], artist[TAGLEN], album[TAGLEN], genre[TAGLEN], album_artist[TAGLEN];
    int track, disc, year, got;                            /* got: what tags_from_file returned */
    long long dur_ms;
} tags_t;
static void tags_read(const char *path, const char *fname, tags_t *t) {
    t->track = t->disc = t->year = 0;
    t->dur_ms = 0;
    t->got = tags_from_file(path, fname, t->title, t->artist, t->album, t->genre, t->album_artist, &t->track, &t->disc, &t->year, &t->dur_ms);
}
static void count_change(int added) {
    pthread_mutex_lock(&g_mu);
    g_changed++;
    g_added += added;
    pthread_mutex_unlock(&g_mu);
}
static void song_write(const char *path, const char *fname, const tags_t *t) {
    if (g_scan_err) return;   /* an earlier write failed -> don't add writes to a possibly rolled-back txn */
    const char *title = t->title, *artist = t->artist, *album = t->album, *genre = t->genre, *album_artist = t->album_artist;
    int track = t->track, disc = t->disc, tst = t->got;
    long long dur_ms = t->dur_ms;
    if (tst == 0) {
        mark_seen(path);   /* couldn't open this pass -> keep any existing row; don't clobber good tags */
        g_skipped++;
        return;
    }
    /* record as seen (drives the post-walk delete of paths that vanished from the SD) */
    sqlite3_reset(g_seen);
    sqlite3_clear_bindings(g_seen);
    sqlite3_bind_text(g_seen, 1, path, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(g_seen) != SQLITE_DONE) {
        g_scan_err = 1;
        return;
    }
    /* Track books we read real tags for this scan (rc==1), so the post-walk relocate can refresh their
     * BOOKS metadata without a fallback read ever clobbering previously-good tags. */
    if (tst == 1 && has_ext(fname, ".m4b") && g_bookok) {
        sqlite3_reset(g_bookok);
        sqlite3_clear_bindings(g_bookok);
        sqlite3_bind_text(g_bookok, 1, path, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(g_bookok) != SQLITE_DONE) {
            g_scan_err = 1;
            return;
        }
    }
    if (dur_ms >= 0 && has_ext(fname, ".m4b") && g_durok) {
        sqlite3_reset(g_durok);
        sqlite3_clear_bindings(g_durok);
        sqlite3_bind_text(g_durok, 1, path, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(g_durok) != SQLITE_DONE) {
            g_scan_err = 1;
            return;
        }
    }
    /* if this path already backs stock CUE/ISO virtual tracks, leave them entirely alone (marked
     * seen above so they survive the prune) - do not overwrite their per-track metadata via UPDATE, and
     * do not insert a duplicate plain row. */
    sqlite3_reset(g_cuechk);
    sqlite3_clear_bindings(g_cuechk);
    if (sqlite3_bind_text(g_cuechk, 1, path, -1, SQLITE_TRANSIENT) != SQLITE_OK) {
        g_scan_err = 1;
        return;
    }
    int cchk = sqlite3_step(g_cuechk);
    sqlite3_reset(g_cuechk);   /* a statement left on a row would hold the database's read lock between the quiet scan's writes */
    if (cchk == SQLITE_ROW) {
        pthread_mutex_lock(&g_mu);
        g_done++;
        pthread_mutex_unlock(&g_mu);
        return;
    }  /* CUE/ISO backing -> preserve */
    if (cchk != SQLITE_DONE) {
        g_scan_err = 1;
        return;
    }   /* query error -> fail closed, never risk the UPDATE on unknown state */
    if (tst < 0) {
        /* tags could not be LOADED (oversized/hostile atoms, mid-read IO) but the fallback is filled:
         * never overwrite an existing row's good tags. Insert a filename-fallback row only when the path
         * is new, so a new file (e.g. an m4a with an oversized embedded cover) is still indexed + playable. */
        sqlite3_stmt *chk = NULL;
        int exists = 0;
        if (sqlite3_prepare_v2(g_db, "SELECT 1 FROM SONG WHERE PATH=?1 LIMIT 1;", -1, &chk, NULL) != SQLITE_OK) {
            g_scan_err = 1;
            return;
        }
        if (sqlite3_bind_text(chk, 1, path, -1, SQLITE_TRANSIENT) != SQLITE_OK) {
            sqlite3_finalize(chk);
            g_scan_err = 1;
            return;
        }
        int erc = sqlite3_step(chk);
        sqlite3_finalize(chk);
        if (erc == SQLITE_ROW) exists = 1;
        else if (erc != SQLITE_DONE) {
            g_scan_err = 1;
            return;
        }   /* query error -> fail closed; never risk a duplicate INSERT on unknown state */
        if (exists) {
            /* keep its tags, but the LENGTH is read independently of the tags: this scan's reading replaces the old
             * one (a replaced file), unless the length itself could not be read (-1) */
            if (dur_ms >= 0) {
                sqlite3_stmt *du = NULL;
                if (sqlite3_prepare_v2(g_db, "UPDATE SONG SET DURATION=?2 WHERE PATH=?1 AND COALESCE(IS_CUE,0)=0 "
                                            "AND COALESCE(IS_ISO,0)=0;", -1, &du, NULL) != SQLITE_OK) {
                    g_scan_err = 1;
                    return;
                }
                sqlite3_bind_text(du, 1, path, -1, SQLITE_TRANSIENT);
                sqlite3_bind_int64(du, 2, (sqlite3_int64)dur_ms);
                int urc = sqlite3_step(du);
                sqlite3_finalize(du);
                if (urc != SQLITE_DONE) {
                    g_scan_err = 1;
                    return;
                }
            }
            pthread_mutex_lock(&g_mu);
            g_done++;
            pthread_mutex_unlock(&g_mu);
            return;   /* preserve the existing tags */
        }
        /* new path -> fall through to the shared INSERT below with the filename fallback */
    } else {
        /* tst == 1: UPDATE in place (keeps ID/ACCENT/ADD_TIME). params 1..10 = tags, 11 = PATH (WHERE). */
        sqlite3_reset(g_upd);
        sqlite3_clear_bindings(g_upd);
        bind_tags(g_upd, 1, fname, title, album, artist, genre);
        sqlite3_bind_text(g_upd, 11, path, -1, SQLITE_TRANSIENT);
        bind_meta(g_upd, 12, disc, track, album_artist);
        sqlite3_bind_int64(g_upd, 16, (sqlite3_int64)dur_ms);
        sqlite3_bind_int(g_upd, 17, t->year);
        if (sqlite3_step(g_upd) != SQLITE_DONE) {
            g_scan_err = 1;
            return;
        }
        if (sqlite3_changes(g_db) > 0) {                     /* existing PATH updated in place */
            count_change(0);
            pthread_mutex_lock(&g_mu);
            g_done++;
            pthread_mutex_unlock(&g_mu);
            return;
        }
    }
    /* new PATH -> INSERT (new autoincrement ID, ACCENT = schema default 0). params: 1=PATH, 2..11 tags, 12=ADD_TIME */
    sqlite3_reset(g_ins);
    sqlite3_clear_bindings(g_ins);
    sqlite3_bind_text(g_ins, 1, path, -1, SQLITE_TRANSIENT);
    bind_tags(g_ins, 2, fname, title, album, artist, genre);
    sqlite3_bind_int64(g_ins, 12, (sqlite3_int64)time(NULL));   /* ADD_TIME = now (new rows only; UPDATE keeps the original) */
    bind_meta(g_ins, 13, disc, track, album_artist);
    sqlite3_bind_int(g_ins, 18, t->year);
    sqlite3_bind_int64(g_ins, 17, (sqlite3_int64)(dur_ms > 0 ? dur_ms : 0));   /* new row: a read error is just unknown */
    if (sqlite3_step(g_ins) == SQLITE_DONE) {
        count_change(1);
        pthread_mutex_lock(&g_mu);
        g_done++;
        pthread_mutex_unlock(&g_mu);
    }
    else g_scan_err = 1;   /* insert failure (disk full, DB corruption) must block the commit */
}
static void upsert_song(const char *path, const char *fname) {
    if (g_scan_err) return;
    tags_t t;
    tags_read(path, fname, &t);
    song_write(path, fname, &t);
}

/* ---- file stamps and the quiet scan ----
 * DISKOS_FILES remembers size and date of every file the library was made from, under a hash of its path. Rescan Library
 * reads every file and writes it anew. The quiet scan (Rescan When Charging) reads only files that are new or have changed
 * by it, so with nothing new it writes nothing at all. While Rescan Library runs, nobody else can write to song.db, and the
 * player has to: it keeps its queue there, so no music could be started. The quiet scan reads the tags of up to BATCH
 * files first and then writes them in one short transaction. What it has written stays when it is stopped, and the
 * next one goes on from there; only the clean-up at the end (songs that are gone, CUE sheets) is all or nothing. */
#define BATCH 32
typedef struct {
    char path[MAXPATH];
    sqlite3_int64 key, stamp;
    tags_t t;
} pending_t;
static pending_t *g_pend;     /* quiet scan only; NULL = a full scan */
static int g_npend;
static sqlite3_stmt *g_stamp_get, *g_stamp_put;
static sqlite3_int64 *g_keys; /* the files whose stamp is right as it is stored */
static int g_nkeys, g_keys_cap;
typedef struct {
    sqlite3_int64 key, stamp;
} sheet_t;
static sheet_t *g_sheets;     /* CUE sheets and disc images: stamped once their rows are written */
static int g_nsheets, g_sheets_cap, g_sheets_new;

static uint64_t fnv(uint64_t h, const void *p, size_t n) {
    for (const unsigned char *c = p; n--; c++) h = (h ^ *c) * 1099511628211ull;
    return h;
}
static void stamp_of(const char *path, const struct stat *st, sqlite3_int64 *key, sqlite3_int64 *stamp) {
    /* the 1: count it up when the scanner learns to read something new, and the next quiet scan reads every file once more */
    long long v[3] = { (long long)st->st_size, (long long)st->st_mtime, 1 };
    *key = (sqlite3_int64)fnv(1469598103934665603ull, path, strlen(path));
    *stamp = (sqlite3_int64)fnv(1469598103934665603ull, v, sizeof v);
}
/* room for one more, doubling; 0 = no memory */
static int grow(void **v, int n, int *cap, size_t size) {
    if (n < *cap) return 1;
    int nc = *cap ? *cap * 2 : 256;
    void *p = realloc(*v, (size_t)nc * size);
    if (!p) {
        g_scan_err = 1;
        return 0;
    }
    *v = p;
    *cap = nc;
    return 1;
}
static void key_ok(sqlite3_int64 key) {
    if (g_pend && grow((void **)&g_keys, g_nkeys, &g_keys_cap, sizeof *g_keys)) g_keys[g_nkeys++] = key;
}
static void stamp_put(sqlite3_int64 key, sqlite3_int64 stamp) {
    sqlite3_reset(g_stamp_put);
    sqlite3_bind_int64(g_stamp_put, 1, key);
    sqlite3_bind_int64(g_stamp_put, 2, stamp);
    if (sqlite3_step(g_stamp_put) != SQLITE_DONE) g_scan_err = 1;
    else key_ok(key);
}
/* is this file as the library knows it? path: also ask that the library still has it */
static int stamp_same(sqlite3_int64 key, sqlite3_int64 stamp, const char *path) {
    sqlite3_reset(g_stamp_get);
    sqlite3_bind_int64(g_stamp_get, 1, key);
    sqlite3_bind_int64(g_stamp_get, 2, stamp);
    if (path) sqlite3_bind_text(g_stamp_get, 3, path, -1, SQLITE_TRANSIENT);
    else sqlite3_bind_null(g_stamp_get, 3);
    int same = sqlite3_step(g_stamp_get) == SQLITE_ROW;
    sqlite3_reset(g_stamp_get);
    return same;
}
/* A stamp that no file has: the clean-up at the end is still to be done, by this quiet scan or the next. It goes with it. */
static void cleanup_owed(void) {
    if (sqlite3_exec(g_db, "INSERT OR REPLACE INTO DISKOS_FILES(KEY,STAMP) VALUES(0,0);", 0, 0, 0) != SQLITE_OK) g_scan_err = 1;
}
static int books_move(void);
static void batch_write(void) {
    if (!g_npend) return;
    int books = 0, before = scanner_changes(NULL);
    if (g_scan_err || atomic_load(&g_abort) || sqlite3_exec(g_db, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) g_scan_err = 1;
    else {
        for (int i = 0; i < g_npend && !g_scan_err; i++) {
            pending_t *p = &g_pend[i];
            const char *name = strrchr(p->path, '/') + 1;
            song_write(p->path, name, &p->t);
            if (p->t.got == 1 && !g_scan_err) stamp_put(p->key, p->stamp);
            books |= has_ext(name, ".m4b");
        }
        if (books && DISKOS_AUDIOBOOKS && !g_scan_err && !books_move()) g_scan_err = 1;   /* a book is never in SONG for others to see */
        if (!g_scan_err && scanner_changes(NULL) > before) cleanup_owed();
        if (g_scan_err || sqlite3_exec(g_db, "COMMIT;", 0, 0, 0) != SQLITE_OK) {
            g_scan_err = 1;
            sqlite3_exec(g_db, "ROLLBACK;", 0, 0, 0);
        }
    }
    g_npend = 0;
}
/* the walk found a song */
static void song_found(const char *path, const char *fname, const struct stat *st) {
    if (g_scan_err) return;
    sqlite3_int64 key, stamp;
    stamp_of(path, st, &key, &stamp);
    if (!g_pend) {
        tags_t t;
        tags_read(path, fname, &t);
        song_write(path, fname, &t);
        if (t.got == 1 && !g_scan_err) stamp_put(key, stamp);
        return;
    }
    if (stamp_same(key, stamp, path)) {
        mark_seen(path);
        key_ok(key);
        pthread_mutex_lock(&g_mu);
        g_done++;
        pthread_mutex_unlock(&g_mu);
        return;
    }
    pending_t *p = &g_pend[g_npend++];
    snprintf(p->path, sizeof p->path, "%s", path);
    p->key = key;
    p->stamp = stamp;
    tags_read(path, fname, &p->t);
    if (g_npend == BATCH) batch_write();
}
/* the walk found a CUE sheet or a disc image */
static void sheet_found(const char *path, const struct stat *st) {
    if (!grow((void **)&g_sheets, g_nsheets, &g_sheets_cap, sizeof *g_sheets)) return;
    sheet_t *s = &g_sheets[g_nsheets++];
    stamp_of(path, st, &s->key, &s->stamp);
    if (g_pend && !stamp_same(s->key, s->stamp, NULL)) g_sheets_new = 1;
}

/* ---- CUE sheets (L16) ----
 * Stock V2.57's scanner turns an EXTERNAL .cue sheet into one SONG row per track (add_cue_song, P257 0x443160;
 * internal RE notes) and drops the whole-file row of the audio it describes; the player then plays a row
 * from OFFSET for DURATION (both ms). diskOS writes the same rows: PATH = the audio file the sheet names, TRACK = the
 * sheet's track number, IS_CUE=1, DISC=0x7fffffff, ALBUM_ARTIST NULL; TITLE / PERFORMER / REM GENRE from the sheet,
 * else the audio file's own tags. Deliberate differences from stock: frames are 1/75 s (stock reads them as 10 ms),
 * NAME is the file name without its extension (stock cuts 4 characters), and sort codes use diskOS's code4 like
 * every other row. A sheet is skipped - the file keeps its ordinary row - when it names no usable file, has a track
 * without INDEX 01, offsets that don't increase or run past the file, or when the file's length is unknown (the last
 * track's length is file length - its offset). Embedded sheets are not read (stock keeps the ordinary row there too).
 * Sheets are processed after the walk, inside the scan transaction; rows keep their IDs across rescans (matched on
 * PATH + TRACK), and the file's ordinary row BECOMES the first track (same ID: resume and favourites keep pointing at
 * it). Files diskOS expanded are listed in DISKOS_CUE_FILES: when no sheet writes such a file any more (deleted, or now
 * unusable) its first track turns back into the ordinary row and the other tracks go. CUE rows stock wrote are left
 * alone, with one exception: when a sheet diskOS reads describes a file whose only rows are stock CUE rows (stock's
 * external-sheet shape), that sheet is the source of truth - its tracks update the stock rows in place (same IDs),
 * tracks it no longer lists go, and the file becomes diskOS's. A file with stock CUE rows BESIDE its ordinary row
 * (stock's embedded-sheet shape) is never touched by an external sheet. A sheet may only name a file the walk itself indexed (no "..", no absolute path; "." and empty parts
 * are dropped), so symlinks and paths outside the card are never reached. A sheet that cannot be READ (I/O error)
 * blocks this cleanup and the prune, like any unreadable entry. Sheets for .m4b audiobooks and sheets with non-AUDIO
 * tracks are ignored. Work is bounded: 256 KB per sheet, 32 MB of sheets per scan. */
#define CUE_MAX_BYTES  (256 * 1024)
#define CUE_MAX_TRACKS 99
#define CUE_MAX_FILES  64
#define CUE_MAX_SHEETS 4096
#define CUE_MAX_TOTAL  (32LL * 1024 * 1024)   /* sheet bytes read per scan; the rest wait for the next one */
static long long g_cue_bytes;
static sqlite3_stmt *g_cue_up, *g_cue_in, *g_cue_seen;   /* prepared once per scan (cue_finish) */
typedef struct {
    int num;
    long long ms;
    char title[TAGLEN], perf[TAGLEN];
} cue_track_t;
typedef struct {
    char name[MAXPATH];
    int first, ntr;
} cue_file_t;   /* its tracks: tr[first .. first+ntr) */
typedef struct {
    char title[TAGLEN], perf[TAGLEN], genre[TAGLEN];
    int year;
    int nfiles, ntr, bad;
    cue_file_t f[CUE_MAX_FILES];
    cue_track_t tr[CUE_MAX_TRACKS];
} cue_sheet_t;   /* ~120 KB, one per scan */
static char (*g_cues)[MAXPATH];   /* .cue paths seen by the walk (processed after it) */
static int g_ncues, g_cues_cap;

static void cue_note(const char *path) {
    if (g_ncues >= CUE_MAX_SHEETS) {
        g_cue_hold = 1;
        return;
    }   /* can't track it -> never delete rows it may own */
    if (g_ncues == g_cues_cap) {
        int nc = g_cues_cap ? g_cues_cap * 2 : 64;
        if (nc > CUE_MAX_SHEETS) nc = CUE_MAX_SHEETS;
        void *p = realloc(g_cues, (size_t)nc * sizeof *g_cues);
        if (!p) {
            g_cue_hold = 1;
            return;
        }
        g_cues = p;
        g_cues_cap = nc;
    }
    snprintf(g_cues[g_ncues++], MAXPATH, "%s", path);
}
/* 1 if s[0..n) is well-formed UTF-8 (no overlongs/surrogates) */
static int utf8_ok(const unsigned char *s, size_t n) {
    for (size_t i = 0; i < n; ) {
        unsigned c = s[i];
        if (c < 0x80) {
            i++;
            continue;
        }
        int k = (c >= 0xC2 && c <= 0xDF) ? 1 : (c >= 0xE0 && c <= 0xEF) ? 2 : (c >= 0xF0 && c <= 0xF4) ? 3 : -1;
        if (k < 0 || i + (size_t)k >= n) return 0;          /* the continuation bytes must all be inside s */
        unsigned cp = c & (0x3F >> k);
        for (int j = 1; j <= k; j++) {
            if ((s[i + j] & 0xC0) != 0x80) return 0;
            cp = (cp << 6) | (s[i + j] & 0x3F);
        }
        if ((k == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) || (k == 3 && (cp < 0x10000 || cp > 0x10FFFF))) return 0;
        i += (size_t)k + 1;
    }
    return 1;
}
/* a sheet value: "quoted" (to the closing quote) or the rest of the word run, trimmed; UTF-8 in */
static void cue_value(const char *p, char *out, int cap) {
    while (*p == ' ' || *p == '\t') p++;
    int n = 0;
    if (*p == '"') {
        p++;
        while (*p && *p != '"' && n < cap - 1) out[n++] = *p++;
    }
    else {
        while (*p && n < cap - 1) out[n++] = *p++;
    }
    out[n] = 0;
    str_trim(out);
}
/* "mm:ss:ff" (ff = 1/75 s frames) -> ms, -1 if malformed */
static long long cue_time(const char *p) {
    while (*p == ' ' || *p == '\t') p++;
    long long v[3] = {0, 0, 0};
    for (int k = 0; k < 3; k++) {
        int nd = 0;
        while (*p >= '0' && *p <= '9' && nd < 6) {
            v[k] = v[k] * 10 + (*p - '0');
            p++;
            nd++;
        }
        if (nd == 0) return -1;
        if (k < 2) {
            if (*p != ':') return -1;
            p++;
        }
    }
    if (v[1] > 59 || v[2] > 74) return -1;
    return (v[0] * 60 + v[1]) * 1000 + v[2] * 1000 / 75;
}
static int kw(const char *p, const char *k) {
    size_t n = strlen(k);
    return !strncasecmp(p, k, n) && (p[n] == ' ' || p[n] == '\t');
}
/* parse UTF-8 sheet text into *cs (bounded); cs->bad = 1 on a structural error */
static void cue_parse(char *text, cue_sheet_t *cs) {
    memset(cs, 0, sizeof *cs);
    cue_file_t *f = NULL;
    cue_track_t *t = NULL;
    for (char *line = text, *next; line && *line; line = next) {
        next = strpbrk(line, "\r\n");
        if (next) {
            *next++ = 0;
            while (*next == '\r' || *next == '\n') next++;
        }
        char *p = line;
        while (*p == ' ' || *p == '\t') p++;
        if (kw(p, "FILE")) {
            if (cs->nfiles >= CUE_MAX_FILES) {
                cs->bad = 1;
                return;
            }
            f = &cs->f[cs->nfiles++];
            t = NULL;
            f->first = cs->ntr;
            f->ntr = 0;
            char v[MAXPATH];
            cue_value(p + 4, v, sizeof v);
            if (strchr(p + 4, '"') == NULL) {                /* unquoted: FILE name TYPE -> drop the type word */
                char *sp = strrchr(v, ' ');
                if (sp) *sp = 0;
            }
            snprintf(f->name, sizeof f->name, "%s", v);
        } else if (kw(p, "TRACK")) {
            if (!f || cs->ntr >= CUE_MAX_TRACKS) {
                cs->bad = 1;
                return;
            }
            t = &cs->tr[cs->ntr++];
            f->ntr++;
            char *q = p + 5;
            while (*q == ' ' || *q == '\t') q++;
            t->num = atoi(q);
            t->ms = -1;
            if (t->num < 1 || t->num > CUE_MAX_TRACKS) {
                cs->bad = 1;
                return;
            }
            while (*q >= '0' && *q <= '9') q++;
            while (*q == ' ' || *q == '\t') q++;
            if (strncasecmp(q, "AUDIO", 5) != 0) {
                cs->bad = 1;
                return;
            }   /* a data track (mixed-mode disc): not handled */
        } else if (kw(p, "INDEX")) {
            char *q = p + 5;
            while (*q == ' ' || *q == '\t') q++;
            if (t && atoi(q) == 1) {
                while (*q >= '0' && *q <= '9') q++;
                t->ms = cue_time(q);
            }
        } else if (kw(p, "TITLE")) {
            cue_value(p + 5, t ? t->title : cs->title, TAGLEN);
        } else if (kw(p, "PERFORMER")) {
            cue_value(p + 9, t ? t->perf : cs->perf, TAGLEN);
        } else if (kw(p, "REM") && !t) {
            char *q = p + 3;
            while (*q == ' ' || *q == '\t') q++;
            if (kw(q, "GENRE")) cue_value(q + 5, cs->genre, TAGLEN);
            else if (kw(q, "DATE")) cs->year = tag_year(q + 4);
        }
    }
}
/* 1 if the walk indexed exactly this path this scan (in `seen`) */
static int cue_seen(const char *path) {
    sqlite3_reset(g_cue_seen);
    sqlite3_clear_bindings(g_cue_seen);
    sqlite3_bind_text(g_cue_seen, 1, path, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(g_cue_seen);
    if (rc != SQLITE_ROW && rc != SQLITE_DONE) g_scan_err = 1;
    return rc == SQLITE_ROW;
}
/* the audio file a FILE line names, relative to the sheet's folder: no absolute path, no ".." part; "." and empty parts
 * are dropped so the path matches the walk's spelling, and the walk must have indexed it. When it isn't there, the same
 * name with another audio extension (a sheet written for a .wav that was converted to .flac). */
static int cue_backing_ex(const char *cue_path, const char *name, char *out, int cap, int (*seen)(const char *)) {
    if (!name[0] || name[0] == '/' || name[0] == '\\') return 0;
    char dir[MAXPATH];
    snprintf(dir, sizeof dir, "%s", cue_path);
    char *sl = strrchr(dir, '/');
    if (!sl) return 0;
    *sl = 0;
    char rel[MAXPATH];
    int rl = 0;
    for (const char *p = name; *p; ) {
        const char *e = p;
        while (*e && *e != '/' && *e != '\\') e++;
        size_t n = (size_t)(e - p);
        if (n == 2 && p[0] == '.' && p[1] == '.') return 0;
        if (n && !(n == 1 && p[0] == '.')) {
            if (rl + (int)n + 2 >= (int)sizeof rel) return 0;
            if (rl) rel[rl++] = '/';
            memcpy(rel + rl, p, n);
            rl += (int)n;
        }
        p = *e ? e + 1 : e;
    }
    rel[rl] = 0;
    if (!rl) return 0;
    if (snprintf(out, cap, "%s/%s", dir, rel) < cap && is_audio(out) && seen(out)) return 1;
    static const char *const EXT[] = { ".flac", ".wav", ".ape", ".m4a", ".mp3", ".wma", ".ogg", ".aiff", ".aif", ".dsf" };
    char *dot = strrchr(rel, '.');
    char *rs = strrchr(rel, '/');
    if (!dot || (rs && dot < rs)) return 0;
    *dot = 0;
    for (unsigned i = 0; i < sizeof EXT / sizeof EXT[0]; i++)
        if (snprintf(out, cap, "%s/%s%s", dir, rel, EXT[i]) < cap && is_audio(out) && seen(out)) return 1;
    return 0;
}
static int cue_backing(const char *cue_path, const char *name, char *out, int cap) {
    return cue_backing_ex(cue_path, name, out, cap, cue_seen);
}
static const char *CUE_UPD =
    "UPDATE SONG SET NAME=?3,TITLE=?4,ALBUM=?5,ARTIST=?6,GENRE=?7,OFFSET=?8,DURATION=?9,NAME_CODE=?10,TITLE_CODE=?11,"
    "ALBUM_CODE=?12,ARTIST_CODE=?13,GENRE_CODE=?14,"
    "SONG_PRODUCTION_YEAR=CASE WHEN ?16>0 THEN ?16 ELSE SONG_PRODUCTION_YEAR END WHERE PATH=?1 AND TRACK=?2 AND COALESCE(IS_CUE,0)=1;";
static const char *CUE_INS =
    "INSERT INTO SONG (PATH,TRACK,NAME,TITLE,ALBUM,ARTIST,GENRE,OFFSET,DURATION,NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,"
    "GENRE_CODE,ADD_TIME,DISC,IS_CUE,IS_ISO,IS_DSD,SAMPLE_RATE,BIT_PER_SAMPLE,CHANNELS,BIT_RATE,SONG_MIMETYPE,"
    "SONG_PRODUCTION_YEAR,IS_SELECT,ALBUM_ARTIST,ALBUM_ARTIST_CODE) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,"
    "?15,2147483647,1,0,0,0,0,0,0,NULL,CASE WHEN ?16>0 THEN ?16 END,0,NULL,2147483647);";
static int db_exec_path(const char *sql, const char *path, const char *extra) {
    sqlite3_stmt *s = NULL;
    if (sqlite3_prepare_v2(g_db, sql, -1, &s, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(s, 1, path, -1, SQLITE_TRANSIENT);
    if (extra) sqlite3_bind_text(s, 2, extra, -1, SQLITE_TRANSIENT);
    int rc = sqlite3_step(s);
    sqlite3_finalize(s);
    return (rc == SQLITE_DONE || rc == SQLITE_ROW) ? 0 : -1;
}
/* write one FILE of a sheet as CUE rows; 1 done, 0 skipped (the file keeps its ordinary row), -1 DB error */
static int cue_write_file(const cue_sheet_t *cs, const cue_file_t *f, const char *audio) {
    if (f->ntr < 1) return 0;
    const cue_track_t *tr = cs->tr + f->first;
    {
        sqlite3_stmt *q = NULL;
        int claimed = 0;           /* another sheet already described this file */
        if (sqlite3_prepare_v2(g_db, "SELECT 1 FROM cue_claimed WHERE PATH=?1;", -1, &q, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_text(q, 1, audio, -1, SQLITE_TRANSIENT);
        int rc = sqlite3_step(q);
        sqlite3_finalize(q);
        if (rc == SQLITE_ROW) claimed = 1;
        else if (rc != SQLITE_DONE) return -1;
        if (claimed) return 0;
    }
    const char *base = strrchr(audio, '/');
    base = base ? base + 1 : audio;
    char title[TAGLEN], artist[TAGLEN], album[TAGLEN], genre[TAGLEN], aa[TAGLEN];
    int trk = 0, disc = 0, year = 0;
    long long dur = 0;
    int tst = tags_from_file(audio, base, title, artist, album, genre, aa, &trk, &disc, &year, &dur);
    if (tst == 0 || dur <= 0) return 0;                  /* can't open it, or its length is unknown -> ordinary row */
    if (has_ext(audio, ".m4b")) return 0;                /* an audiobook: never a CUE row in the music table */
    {
        sqlite3_stmt *sh = NULL;
        int shape = -1;          /* stock embedded shape: CUE rows + ordinary row, not ours */
        if (sqlite3_prepare_v2(g_db, "SELECT EXISTS(SELECT 1 FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=1) AND "
              "EXISTS(SELECT 1 FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=0 AND COALESCE(IS_ISO,0)=0) AND NOT "
              "EXISTS(SELECT 1 FROM DISKOS_CUE_FILES WHERE PATH=?1);", -1, &sh, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_text(sh, 1, audio, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(sh) == SQLITE_ROW) shape = sqlite3_column_int(sh, 0);
        sqlite3_finalize(sh);
        if (shape < 0) return -1;
        if (shape) return 0;
    }
    for (int i = 0; i < f->ntr; i++) {                    /* offsets present, increasing, inside the file; numbers unique */
        if (tr[i].ms < 0 || tr[i].ms >= dur) return 0;
        if (i && (tr[i].ms <= tr[i - 1].ms || tr[i].num <= tr[i - 1].num)) return 0;
    }
    char name[MAXPATH];
    snprintf(name, sizeof name, "%s", base);
    char *dot = strrchr(name, '.');
    if (dot && dot != name) *dot = 0;
    sqlite3_stmt *up = g_cue_up, *in = g_cue_in;
    /* the ordinary row becomes the first track (keeps its ID) unless that track already exists */
    {
        sqlite3_stmt *cv = NULL;
        if (sqlite3_prepare_v2(g_db, "UPDATE SONG SET IS_CUE=1,IS_ISO=0,TRACK=?2,DISC=2147483647,ALBUM_ARTIST=NULL,"
              "ALBUM_ARTIST_CODE=2147483647 WHERE ID=(SELECT MIN(ID) FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=0 "
              "AND COALESCE(IS_ISO,0)=0) AND NOT EXISTS (SELECT 1 FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=1 "
              "AND TRACK=?2);", -1, &cv, NULL) != SQLITE_OK) return -1;
        sqlite3_bind_text(cv, 1, audio, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(cv, 2, tr[0].num);
        int crc = sqlite3_step(cv);
        sqlite3_finalize(cv);
        if (crc != SQLITE_DONE) return -1;
    }
    int rc = 1;
    char keep[CUE_MAX_TRACKS * 4 + 8] = "";
    int kl = 0;
    for (int i = 0; i < f->ntr && rc == 1; i++) {
        const cue_track_t *t = &tr[i];
        long long len = (i + 1 < f->ntr ? tr[i + 1].ms : dur) - t->ms;
        char tt[TAGLEN], ta[TAGLEN], tb[TAGLEN], tg[TAGLEN];
        snprintf(tt, sizeof tt, "%.*s", TAGLEN - 1, t->title[0] ? t->title : name);   /* tags are TAGLEN, like every row */
        snprintf(tb, sizeof tb, "%s", cs->title[0] ? cs->title : album);
        snprintf(ta, sizeof ta, "%s", t->perf[0] ? t->perf : cs->perf[0] ? cs->perf : artist);
        snprintf(tg, sizeof tg, "%s", cs->genre[0] ? cs->genre : genre);
        for (int pass = 0; pass < 2 && rc == 1; pass++) {
            sqlite3_stmt *s = pass ? in : up;
            sqlite3_reset(s);
            sqlite3_clear_bindings(s);
            sqlite3_bind_text(s, 1, audio, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(s, 2, t->num);
            sqlite3_bind_text(s, 3, name, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 4, tt, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 5, tb, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 6, ta, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 7, tg, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(s, 8, (sqlite3_int64)t->ms);
            sqlite3_bind_int64(s, 9, (sqlite3_int64)len);
            sqlite3_bind_int(s, 10, code4(name));
            sqlite3_bind_int(s, 11, code4(tt));
            sqlite3_bind_int(s, 12, code4(tb));
            sqlite3_bind_int(s, 13, code4(ta));
            sqlite3_bind_int(s, 14, code4(tg));
            sqlite3_bind_int(s, 16, cs->year ? cs->year : year);
            if (pass) sqlite3_bind_int64(s, 15, (sqlite3_int64)time(NULL));
            if (sqlite3_step(s) != SQLITE_DONE) {
                rc = -1;
                break;
            }
            if (!pass && sqlite3_changes(g_db) > 0) break;   /* existing row updated in place (keeps its ID) */
        }
        kl += snprintf(keep + kl, sizeof keep - (size_t)kl, "%s%d", kl ? "," : "", t->num);
    }
    if (rc != 1) return rc;
    char sql[sizeof keep + 128];                        /* tracks the sheet no longer lists (keep = digits and commas) */
    snprintf(sql, sizeof sql, "DELETE FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=1 AND TRACK NOT IN (%s);", keep);
    if (db_exec_path(sql, audio, NULL) != 0) return -1;
    if (db_exec_path("DELETE FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=0 AND COALESCE(IS_ISO,0)=0;", audio, NULL) != 0) return -1;
    if (db_exec_path("INSERT OR IGNORE INTO cue_claimed(PATH) VALUES(?1);", audio, NULL) != 0) return -1;
    if (db_exec_path("INSERT OR IGNORE INTO DISKOS_CUE_FILES(PATH) VALUES(?1);", audio, NULL) != 0) return -1;
    return 1;
}
enum { CR_OK, CR_ENOENT, CR_OPEN_ERR, CR_IOERR, CR_SKIP, CR_OOM };
/* Read and parse one sheet (<= CUE_MAX_BYTES, UTF-8 or Latin-1, BOM dropped) into *cs. *nread = bytes read (budget). */
static int cue_read_sheet(const char *cue_path, cue_sheet_t *cs, size_t *nread) {
    *nread = 0;
    FILE *fp = fopen(cue_path, "rb");
    if (!fp) return errno == ENOENT ? CR_ENOENT : CR_OPEN_ERR;
    char *raw = malloc(CUE_MAX_BYTES + 1);
    if (!raw) {
        fclose(fp);
        return CR_OOM;
    }
    size_t n = fread(raw, 1, CUE_MAX_BYTES + 1, fp);
    int err = ferror(fp);
    fclose(fp);
    *nread = n;
    if (err) {
        free(raw);
        return CR_IOERR;
    }
    if (n > CUE_MAX_BYTES) {
        free(raw);
        return CR_SKIP;
    }         /* not a sheet we read */
    size_t off = (n >= 3 && (unsigned char)raw[0] == 0xEF && (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF) ? 3 : 0;
    char *text;
    if (memchr(raw + off, 0, n - off)) {
        free(raw);
        return CR_SKIP;
    }   /* binary / UTF-16: not handled */
    if (utf8_ok((unsigned char *)raw + off, n - off)) {
        raw[n] = 0;
        text = raw + off;
    }
    else {                                              /* legacy 8-bit sheet: read as Latin-1 */
        text = malloc((n - off) * 2 + 1);
        if (!text) {
            free(raw);
            return CR_OOM;
        }
        size_t o = 0;
        for (size_t i = off; i < n; i++) {
            unsigned char c = (unsigned char)raw[i];
            if (c < 0x80) text[o++] = (char)c;
            else {
                text[o++] = (char)(0xC0 | (c >> 6));
                text[o++] = (char)(0x80 | (c & 0x3F));
            }
        }
        text[o] = 0;
        free(raw);
        raw = text;
    }
    cue_parse(text, cs);
    free(raw);
    return CR_OK;
}
/* Browse Files: the audio files a sheet names, resolved exactly like the scan does (same bounds, same path
 * normalisation and traversal guard); `seen(path)` says whether a candidate file is in the library. Writes up to `max`
 * distinct MAXPATH-sized paths to `out`; returns the count (0 = unreadable, not a usable sheet, or nothing resolved). */
int scan_cue_files(const char *cue_path, char (*out)[MAXPATH], int max, int (*seen)(const char *)) {
    if (!cue_path || !out || max <= 0 || !seen) return 0;
    cue_sheet_t *cs = malloc(sizeof *cs);
    if (!cs) return 0;
    size_t n;
    int n_out = 0;
    if (cue_read_sheet(cue_path, cs, &n) == CR_OK && !cs->bad) {
        for (int i = 0; i < cs->nfiles && n_out < max; i++) {
            char audio[MAXPATH];
            int dup = 0;
            if (!cue_backing_ex(cue_path, cs->f[i].name, audio, sizeof audio, seen)) continue;
            for (int j = 0; j < n_out; j++) if (!strcmp(out[j], audio)) dup = 1;
            if (!dup) snprintf(out[n_out++], MAXPATH, "%s", audio);
        }
    }
    free(cs);
    return n_out;
}
static void cue_process(const char *cue_path, cue_sheet_t *cs) {
    if (g_cue_bytes >= CUE_MAX_TOTAL) {
        g_cue_hold = 1;
        return;
    }   /* over budget: its rows wait, untouched */
    size_t n;
    int rc = cue_read_sheet(cue_path, cs, &n);
    g_cue_bytes += (long long)n;
    if (rc == CR_ENOENT || rc == CR_SKIP) return;
    if (rc == CR_OPEN_ERR || rc == CR_IOERR) {
        g_cue_hold = 1;
        return;
    }   /* unreadable sheet: its rows must not be dropped */
    if (rc == CR_OOM) {
        g_scan_err = 1;
        return;
    }
    if (cs->bad) return;
    for (int i = 0; i < cs->nfiles && !g_scan_err; i++) {
        char audio[MAXPATH];
        if (!cue_backing(cue_path, cs->f[i].name, audio, sizeof audio)) continue;
        if (cue_write_file(cs, &cs->f[i], audio) < 0) g_scan_err = 1;
    }
}
/* after the walk: write every sheet's rows, then retire rows of sheets that are gone */
static void cue_finish(void) {
    if (sqlite3_exec(g_db, "CREATE TEMP TABLE IF NOT EXISTS cue_claimed(PATH TEXT PRIMARY KEY); DELETE FROM cue_claimed;"
                          "CREATE TABLE IF NOT EXISTS DISKOS_CUE_FILES(PATH TEXT PRIMARY KEY);", 0, 0, 0) != SQLITE_OK) {
        g_scan_err = 1;
        return;
    }
    g_cue_bytes = 0;
    g_cue_up = g_cue_in = g_cue_seen = NULL;
    cue_sheet_t *cs = malloc(sizeof *cs);
    if (!cs || sqlite3_prepare_v2(g_db, CUE_UPD, -1, &g_cue_up, NULL) != SQLITE_OK
           || sqlite3_prepare_v2(g_db, CUE_INS, -1, &g_cue_in, NULL) != SQLITE_OK
           || sqlite3_prepare_v2(g_db, "SELECT 1 FROM seen WHERE PATH=?1;", -1, &g_cue_seen, NULL) != SQLITE_OK) g_scan_err = 1;
    for (int i = 0; i < g_ncues && !g_scan_err && !atomic_load(&g_abort); i++) cue_process(g_cues[i], cs);
    free(cs);
    sqlite3_finalize(g_cue_up);
    sqlite3_finalize(g_cue_in);
    sqlite3_finalize(g_cue_seen);
    g_cue_up = g_cue_in = g_cue_seen = NULL;
    if (g_scan_err || g_prune_blocked || g_cue_hold) return;           /* a sheet we know of was not read: keep all rows */
    /* files diskOS expanded that no sheet wrote this scan (deleted or now unusable): the first track turns back into the
     * ordinary row (same ID) and the other tracks go (only DISKOS_CUE_FILES - rows stock wrote are never removed here).
     * At most CUE_MAX_SHEETS per scan; the rest follow on the next one. */
    sqlite3_stmt *q = NULL;
    if (sqlite3_prepare_v2(g_db, "SELECT PATH FROM DISKOS_CUE_FILES WHERE PATH LIKE '" SCAN_ROOT "/%' "
                                "AND PATH NOT IN (SELECT PATH FROM cue_claimed) AND PATH NOT IN (SELECT PATH FROM unreadable) "
                                "AND NOT " UNDER_KEPT " LIMIT 4096;", -1, &q, NULL) != SQLITE_OK) {
        g_scan_err = 1;
        return;
    }
    char (*gone)[MAXPATH] = NULL;
    int ng = 0, cap = 0, rc;
    while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
        const unsigned char *p = sqlite3_column_text(q, 0);
        if (!p) continue;
        if (ng == cap) {
            int nc = cap ? cap * 2 : 16;
            void *m = realloc(gone, (size_t)nc * sizeof *gone);
            if (!m) {
                rc = SQLITE_NOMEM;
                break;
            }
            gone = m;
            cap = nc;
        }
        snprintf(gone[ng++], MAXPATH, "%s", (const char *)p);
    }
    sqlite3_finalize(q);
    if (rc != SQLITE_DONE) {
        free(gone);
        g_scan_err = 1;
        return;
    }
    for (int i = 0; i < ng && !g_scan_err; i++) {
        if (atomic_load(&g_abort)) {
            g_scan_err = 1;
            break;
        }   /* cancel: stop per item */
        if (db_exec_path("UPDATE SONG SET IS_CUE=0,TRACK=0,DISC=0,OFFSET=0,ALBUM_ARTIST_CODE=0 WHERE ID=(SELECT MIN(ID) FROM SONG WHERE PATH=?1 "
                        "AND COALESCE(IS_CUE,0)=1) AND NOT EXISTS (SELECT 1 FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=0 "
                        "AND COALESCE(IS_ISO,0)=0);", gone[i], NULL) != 0
           || db_exec_path("DELETE FROM SONG WHERE PATH=?1 AND COALESCE(IS_CUE,0)=1;", gone[i], NULL) != 0
           || db_exec_path("DELETE FROM DISKOS_CUE_FILES WHERE PATH=?1;", gone[i], NULL) != 0) {
            g_scan_err = 1;
            break;
        }
        struct stat st;
        const char *b = strrchr(gone[i], '/');
        if (lstat(gone[i], &st) == 0 && S_ISREG(st.st_mode) && b && is_audio(b + 1)) upsert_song(gone[i], b + 1);
    }
    free(gone);
}

/* ---- SACD disc images (L17) ----
 * Stock V2.57's scanner turns a SACD .iso into one SONG row per track of its first readable area (add_iso_song, P257
 * 0x443894; parser 0x621140..; internal RE notes), and the player re-opens the image and plays a row by its
 * TRACK (OFFSET is 0; the image itself never gets an ordinary row). diskOS writes the same rows from the same
 * structures: 2048-byte sectors; Master TOC "SACDMTOC" at LSN 510 (version <= 1.20; area 1 start/size at +64/+84,
 * area 2 at +72/+86); an area's "TWOCHTOC"/"MULCHTOC" TOC (track count at +69, text locale charset at +90), then its
 * "SACDTTxt" (per-track TITLE item 1 / PERFORMER item 2), "SACD_IGL" (2 sectors), "SACD_ACC" (32), "SACDTRL1" and
 * "SACDTRL2" (per-track duration min/sec/frame at +8+4*255+4*i). An image whose track list (SACDTRL1) points past its end
 * (cut short) gets no rows - stock doesn't check, but those tracks could not play. Rows: PATH = the image, NAME = its file name without
 * the extension, TRACK 1..n, IS_ISO=1, OFFSET 0, DISC 0x7fffffff, ALBUM_ARTIST NULL. Differences from stock, on
 * purpose: DURATION counts frames as 1/75 s (stock 10 ms), ALBUM/ARTIST fall back to the disc's own album title and
 * artist (Master Text +16/+18; stock always writes "unknown album"), and text in the disc's charset (Shift-JIS,
 * EUC-KR, GB2312, Big5) is converted to UTF-8 with iconv. A missing TITLE is "Track N". The rows come from the
 * STEREO area when the disc has one (the player plays that area; stock's scanner takes the first readable area, which
 * on a multichannel-first disc lists tracks that don't match playback), else the first readable area. An image that
 * reads fine but is no longer a usable SACD image loses its rows. Rows keep their IDs across
 * rescans (PATH + TRACK); tracks the image no longer has go; an unreadable image keeps its rows (the walk marked it
 * seen) and a deleted one is pruned with the other formats. */
#define ISO_MAX 1024
#define ISO_SECT 2048
static char (*g_isos)[MAXPATH];
static int g_nisos, g_isos_cap;
static void iso_note(const char *path) {
    if (g_nisos >= ISO_MAX) return;                          /* not read this time; the walk marked it seen, so its rows stay */
    if (g_nisos == g_isos_cap) {
        int nc = g_isos_cap ? g_isos_cap * 2 : 16;
        if (nc > ISO_MAX) nc = ISO_MAX;
        void *p = realloc(g_isos, (size_t)nc * sizeof *g_isos);
        if (!p) return;
        g_isos = p;
        g_isos_cap = nc;
    }
    snprintf(g_isos[g_nisos++], MAXPATH, "%s", path);
}
/* one sector: 1 read, 0 not in the file (structure problem), -1 I/O error (musl's fseeko does not set the stream error
 * flag on a failed seek, so it is reported here, not left to ferror) */
static int g_iso_ioerr;
static int iso_read(FILE *f, off_t fsz, long lsn, unsigned char *buf) {
    off_t at = (off_t)lsn * ISO_SECT;
    if (lsn < 0 || at + ISO_SECT > fsz) return 0;
    if (fseeko(f, at, SEEK_SET) != 0 || fread(buf, 1, ISO_SECT, f) != ISO_SECT) {
        g_iso_ioerr = 1;
        return -1;
    }
    return 1;
}
static unsigned be16u(const unsigned char *p) {
    return (unsigned)p[0] << 8 | p[1];
}
static unsigned long be32u(const unsigned char *p) {
    return (unsigned long)p[0] << 24 | (unsigned long)p[1] << 16 | (unsigned long)p[2] << 8 | p[3];
}
/* disc text (NUL-terminated within the sector, from byte `off`) -> UTF-8 in out, by the locale's charset byte */
static void iso_text(const unsigned char *sec, unsigned off, int charset, char *out, int cap) {
    out[0] = 0;
    if (off < 8 || off >= ISO_SECT) return;
    size_t n = 0;
    while (off + n < ISO_SECT && sec[off + n]) n++;
    if (!n) return;
    static const char *const CS[8] = { NULL, NULL, NULL, "SHIFT_JIS", "EUC-KR", "GB2312", "BIG5", NULL };
    const char *cs = CS[charset & 7];
    if (cs) {
        iconv_t cd = iconv_open("UTF-8", cs);
        if (cd != (iconv_t)-1) {
            char in[ISO_SECT];
            memcpy(in, sec + off, n);
            char *ip = in, *op = out;
            size_t il = n, ol = (size_t)cap - 1;
            size_t r = iconv(cd, &ip, &il, &op, &ol);
            iconv_close(cd);
            if (r != (size_t)-1) {
                *op = 0;
                str_trim(out);
                return;
            }
        }
    }
    if (utf8_ok(sec + off, n)) {
        snprintf(out, cap, "%.*s", (int)n, (const char *)sec + off);
        str_trim(out);
        return;
    }
    char *o = out, *end = out + cap - 1;                /* ISO 646 / 8859-1 (1, 2, 7) or undecodable: Latin-1 */
    for (size_t i = 0; i < n; i++) put_u8(&o, end, sec[off + i]);
    *o = 0;
    str_trim(out);
}
typedef struct {
    int n;
    long long dur[255];
    char title[255][TAGLEN], perf[255][TAGLEN];
    char album[TAGLEN], artist[TAGLEN];
} iso_disc_t;
/* 1 = parsed into *d, 0 = not a SACD image / unsupported, -1 = I/O error */
static int iso_parse(const char *path, iso_disc_t *d) {
    memset(d, 0, sizeof *d);
    FILE *f = fopen(path, "rb");
    if (!f) return errno == ENOENT ? 0 : -1;
    off_t fsz = file_size(f);
    unsigned char m[ISO_SECT], t[ISO_SECT], s[ISO_SECT];
    int ok = 0;
    g_iso_ioerr = 0;
    if (fsz < 0) {
        fclose(f);
        return -1;
    }
    if (iso_read(f, fsz, 510, m) != 1 || memcmp(m, "SACDMTOC", 8) || m[8] > 1 || m[9] > 20) goto out;   /* stock's limits */
    {
        unsigned char mt[ISO_SECT];                       /* the disc's own album title / artist (Master Text) */
        if (iso_read(f, fsz, 511, mt) == 1 && !memcmp(mt, "SACDText", 8)) {
            iso_text(mt, be16u(mt + 16), m[138], d->album, TAGLEN);
            iso_text(mt, be16u(mt + 18), m[138], d->artist, TAGLEN);
        }
    }
    /* The player PLAYS the stereo area (it stores that area's index), stock's scanner lists the first area it can read.
     * Prefer the stereo area so the rows are the tracks that actually play; else the first readable one. */
    for (int pass = 0; pass < 2 && !ok && !g_iso_ioerr; pass++)           /* pass 0: stereo areas, pass 1: the others */
        for (int area = 0; area < 2 && !ok && !g_iso_ioerr; area++) {
            long start = (long)be32u(m + (area ? 72 : 64));
            if (!start || iso_read(f, fsz, start, t) != 1) continue;
            if ((memcmp(t, "TWOCHTOC", 8) && memcmp(t, "MULCHTOC", 8)) || t[8] > 1 || t[9] > 20) continue;
            int stereo = t[32] == 2 && t[33] == 0;                            /* channel count 2, speaker config 0 */
            if (stereo != (pass == 0)) continue;
            unsigned size = be16u(t + 10);                                    /* the area's own sector count (stock) */
            int n = t[69], charset = t[90];
            if (n < 1 || size < 1 || size > 4096) continue;
            memset(d->title, 0, sizeof d->title);
            memset(d->perf, 0, sizeof d->perf);
            memset(d->dur, 0, sizeof d->dur);
            int have_trl2 = 0, have_trl1 = 0, got_text = 0;
            for (long lsn = start + 1; lsn < start + (long)size; lsn++) {   /* the area's other sectors, in order */
                if (atomic_load(&g_abort)) {
                    g_scan_err = 1;
                    break;
                }   /* user cancel inside a long image read */
                if (iso_read(f, fsz, lsn, s) != 1) break;
                if (!memcmp(s, "SACDTTxt", 8)) {
                    if (!got_text) {
                        for (int i = 0; i < n; i++) {
                            unsigned off = be16u(s + 8 + 2 * i);
                            if (off < 8 || off + 4 >= ISO_SECT) continue;
                            int items = s[off];
                            unsigned p = off + 4;
                            for (int k = 0; k < items && p + 2 < ISO_SECT; k++) {
                                int type = s[p];
                                p += 2;
                                char txt[TAGLEN];
                                iso_text(s, p, charset, txt, sizeof txt);
                                if (type == 1) snprintf(d->title[i], TAGLEN, "%s", txt);
                                else if (type == 2) snprintf(d->perf[i], TAGLEN, "%s", txt);
                                while (p < ISO_SECT && s[p]) p++;                 /* past the text */
                                while (p < ISO_SECT && !s[p]) p++;                /* and its padding */
                            }
                        }
                        got_text = 1;
                    }
                } else if (!memcmp(s, "SACD_IGL", 8)) lsn += 1;
                else if (!memcmp(s, "SACD_ACC", 8)) lsn += 31;
                else if (!memcmp(s, "SACDTRL1", 8)) {                         /* every track's audio must be in the file */
                    unsigned long long total = (unsigned long long)(fsz / ISO_SECT);
                    for (int i = 0; i < n; i++) {
                        unsigned long long st0 = be32u(s + 8 + 4 * i), ln = be32u(s + 8 + 4 * 255 + 4 * i);
                        if (!ln || st0 < (unsigned long long)start || st0 > total || ln > total - st0) {
                            have_trl1 = -1;
                            break;
                        }
                    }
                    if (have_trl1 == 0) have_trl1 = 1;
                }
                else if (!memcmp(s, "SACDTRL2", 8)) {
                    for (int i = 0; i < n; i++) {
                        const unsigned char *r = s + 8 + 4 * 255 + 4 * i;
                        if (r[1] > 59 || r[2] > 74) {
                            have_trl2 = 0;
                            break;
                        }
                        d->dur[i] = ((long long)r[0] * 60 + r[1]) * 1000 + r[2] * 1000 / 75;
                        have_trl2 = 1;
                    }
                } else break;                                                     /* unknown sector: the area ends */
            }
            if (!have_trl2 || have_trl1 != 1) continue;     /* no track list, or audio cut off: not a playable image */
            d->n = n;
            ok = 1;
        }
    out:
    {
        int err = ferror(f) || g_iso_ioerr;
        fclose(f);
        if (err) return -1;
    }   /* any I/O error: never "not an image" */
    return ok;
}
static void iso_write(const char *path, const iso_disc_t *d) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    char name[MAXPATH];
    snprintf(name, sizeof name, "%s", base);
    char *dot = strrchr(name, '.');
    if (dot && dot != name) *dot = 0;
    static const char *UPD =
        "UPDATE SONG SET NAME=?3,TITLE=?4,ALBUM=?5,ARTIST=?6,GENRE=?7,DURATION=?8,NAME_CODE=?9,TITLE_CODE=?10,ALBUM_CODE=?11,"
        "ARTIST_CODE=?12,GENRE_CODE=?13 WHERE PATH=?1 AND TRACK=?2 AND COALESCE(IS_ISO,0)=1;";
    static const char *INS =
        "INSERT INTO SONG (PATH,TRACK,NAME,TITLE,ALBUM,ARTIST,GENRE,DURATION,NAME_CODE,TITLE_CODE,ALBUM_CODE,ARTIST_CODE,"
        "GENRE_CODE,ADD_TIME,DISC,IS_CUE,IS_ISO,IS_DSD,OFFSET,SAMPLE_RATE,BIT_PER_SAMPLE,CHANNELS,BIT_RATE,SONG_MIMETYPE,"
        "SONG_PRODUCTION_YEAR,IS_SELECT,ALBUM_ARTIST,ALBUM_ARTIST_CODE) VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,"
        "2147483647,0,1,0,0,0,0,0,0,NULL,NULL,0,NULL,2147483647);";
    sqlite3_stmt *up = NULL, *in = NULL;
    if (sqlite3_prepare_v2(g_db, UPD, -1, &up, NULL) != SQLITE_OK || sqlite3_prepare_v2(g_db, INS, -1, &in, NULL) != SQLITE_OK) {
        sqlite3_finalize(up);
        g_scan_err = 1;
        return;
    }
    for (int i = 0; i < d->n && !g_scan_err; i++) {
        char tt[TAGLEN], ta[TAGLEN];
        if (d->title[i][0]) snprintf(tt, sizeof tt, "%s", d->title[i]);
        else snprintf(tt, sizeof tt, "Track %d", i + 1);
        snprintf(ta, sizeof ta, "%s", d->perf[i][0] ? d->perf[i] : d->artist[0] ? d->artist : "Unknown artist");
        const char *al = d->album[0] ? d->album : "Unknown album", *ge = "Unknown genre";
        for (int pass = 0; pass < 2; pass++) {
            sqlite3_stmt *s = pass ? in : up;
            sqlite3_reset(s);
            sqlite3_clear_bindings(s);
            sqlite3_bind_text(s, 1, path, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(s, 2, i + 1);
            sqlite3_bind_text(s, 3, name, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 4, tt, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 5, al, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 6, ta, -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(s, 7, ge, -1, SQLITE_TRANSIENT);
            sqlite3_bind_int64(s, 8, (sqlite3_int64)d->dur[i]);
            sqlite3_bind_int(s, 9, code4(name));
            sqlite3_bind_int(s, 10, code4(tt));
            sqlite3_bind_int(s, 11, code4(al));
            sqlite3_bind_int(s, 12, code4(ta));
            sqlite3_bind_int(s, 13, code4(ge));
            if (pass) sqlite3_bind_int64(s, 14, (sqlite3_int64)time(NULL));
            if (sqlite3_step(s) != SQLITE_DONE) {
                g_scan_err = 1;
                break;
            }
            if (!pass && sqlite3_changes(g_db) > 0) break;      /* updated in place: same ID */
        }
        if (!g_scan_err) {
            pthread_mutex_lock(&g_mu);
            g_done++;
            pthread_mutex_unlock(&g_mu);
        }   /* a card of only images still commits */
    }
    sqlite3_finalize(up);
    sqlite3_finalize(in);
    if (g_scan_err) return;
    sqlite3_stmt *del = NULL;                               /* tracks the image no longer has */
    if (sqlite3_prepare_v2(g_db, "DELETE FROM SONG WHERE PATH=?1 AND COALESCE(IS_ISO,0)=1 AND TRACK>?2;", -1, &del, NULL) != SQLITE_OK) {
        g_scan_err = 1;
        return;
    }
    sqlite3_bind_text(del, 1, path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(del, 2, d->n);
    if (sqlite3_step(del) != SQLITE_DONE) g_scan_err = 1;
    sqlite3_finalize(del);
}
static void iso_finish(void) {
    iso_disc_t *d = malloc(sizeof *d);
    if (!d) {
        if (g_nisos) g_scan_err = 1;
        return;
    }
    for (int i = 0; i < g_nisos && !g_scan_err && !atomic_load(&g_abort); i++) {
        int r = iso_parse(g_isos[i], d);
        if (r > 0) iso_write(g_isos[i], d);
        else if (r == 0) {                                  /* r < 0, not readable: its rows stay (the walk marked it seen). 0: read fine but no longer a usable SACD image: its rows go */
            pthread_mutex_lock(&g_mu);
            g_done++;
            pthread_mutex_unlock(&g_mu);   /* a card read in full: the removal commits */
            sqlite3_stmt *del = NULL;
            if (sqlite3_prepare_v2(g_db, "DELETE FROM SONG WHERE PATH=?1 AND COALESCE(IS_ISO,0)=1;", -1, &del, NULL) != SQLITE_OK) {
                g_scan_err = 1;
                break;
            }
            sqlite3_bind_text(del, 1, g_isos[i], -1, SQLITE_TRANSIENT);
            if (sqlite3_step(del) != SQLITE_DONE) g_scan_err = 1;
            sqlite3_finalize(del);
        }
    }
    free(d);
}

/* recursive walk; inserts every audio file found under dir. lstat (not stat) so symlinks
 * are never followed, + a depth cap, so a hostile/looping tree can't run away. */
static void walk(const char *dir, int depth) {
    if (depth > 24) {
        g_scan_err = 1;
        return;
    }   /* absurdly deep -> treat as incomplete, don't commit */
    DIR *d = opendir(dir);
    if (!d) {
        g_scan_err = 1;
        return;
    }           /* the SD is exFAT/vfat (no perms): a failed opendir means
                                               * I/O error or the card was pulled -> incomplete scan */
    struct dirent *e;
    char path[MAXPATH];
    for (errno = 0; (e = readdir(d)); errno = 0) {    /* errno reset before each readdir so we can detect a read error */
        if (g_scan_err) break;                 /* an earlier write failed (may have auto-rolled-back the txn): stop issuing writes */
        if (atomic_load(&g_abort)) {
            g_scan_err = 1;
            break;
        }  /* SD access revoked mid-walk: stop reading the card at once
                                                * (g_scan_err also blocks the commit, keeping the library) */
        if (e->d_name[0] == '.') {
            if (e->d_name[1] == 0 || (e->d_name[1] == '.' && e->d_name[2] == 0)) continue;   /* . / .. */
            /* our own art cache holds no songs. Only at the top: a user's ".diskos" deeper down may */
            if (depth == 0 && (strcmp(e->d_name, ".diskos") == 0 || is_trash(e->d_name))) continue;
            /* another hidden entry: not indexed, but a hidden FOLDER may hold songs that the library already has (the
             * stock scanner's), and one we can't stat may be a folder: what is under it stays */
            int wl = snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
            struct stat ds;
            if (wl < 0) g_prune_blocked = 1;
            else if (wl >= (int)sizeof path) keep_tree(path, 0);
            else if (lstat(path, &ds) != 0 || S_ISDIR(ds.st_mode)) keep_tree(path, 1);
            continue;
        }
        if (depth == 0 && is_trash(e->d_name)) continue;
        int w = snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (w < 0 || w >= (int)sizeof path) {
            g_skipped++;
            if (w < 0) g_prune_blocked = 1;
            else keep_tree(path, 0);                          /* overlong: only the start of its name is known */
            if (has_ext(e->d_name, ".cue")) g_cue_hold = 1;
            continue;
        }
        struct stat st;
        /* Failing the whole scan on any per-file lstat error was the killer bug: every real exFAT SD
         * has entries that readdir lists but lstat can't resolve (ENOENT) - orphaned entries and, on
         * this device, real files whose special-character names don't round-trip through the mount's
         * encoding. Those always set g_scan_err=1, so the commit gate rolled back a fully-successful
         * index -> empty library (why the DB had to be hand-built). Skip only the benign ENOENT case
         * (the file can't be opened to index anyway); any OTHER errno (EIO/EACCES = the card going bad)
         * stays fatal so we never commit a silently-incomplete library over a good one. */
        if (lstat(path, &st) != 0) {
            if (errno == ENOENT) {
                if (is_audio(e->d_name)) {
                    mark_seen(path);   /* audio file: preserve its existing row (special-char names) */
                    if (db_exec_path("INSERT OR IGNORE INTO unreadable(PATH) VALUES(?1);", path, NULL) != 0) g_prune_blocked = 1;
                }
                else {
                    if (has_ext(e->d_name, ".cue")) g_cue_hold = 1;   /* the tracks it made stay tracks */
                    /* an image, or maybe a FOLDER whose songs we never walked: its rows stay */
                    if (e->d_type != DT_REG || has_ext(e->d_name, ".iso")) keep_tree(path, 1);
                }
                g_skipped++;
                continue;                     /* unresolvable entry -> skip, best-effort */
            }
            g_scan_err = 1;
            continue;                        /* real I/O/access error -> don't commit a partial index */
        }
        if (S_ISDIR(st.st_mode)) walk(path, depth+1);
        else if (S_ISREG(st.st_mode) && is_audio(e->d_name)) song_found(path, e->d_name, &st);
        else if (S_ISREG(st.st_mode) && has_ext(e->d_name, ".cue")) {
            cue_note(path);   /* written after the walk (cue_finish) */
            sheet_found(path, &st);
        }
        else if (S_ISREG(st.st_mode) && has_ext(e->d_name, ".iso")) {
            mark_seen(path);
            iso_note(path);
            sheet_found(path, &st);
        }   /* SACD image (iso_finish) */
        else if (S_ISREG(st.st_mode) && is_unsupported_audio(e->d_name)) {  /* AAC/M4A/OGG/... not indexed yet */
            pthread_mutex_lock(&g_mu);
            g_unsupported++;
            pthread_mutex_unlock(&g_mu);
        }
    }
    if (errno) g_scan_err = 1;                   /* readdir error -> this directory listing was incomplete */
    closedir(d);
}

/* 0 when the card no longer answers. Pulled out during the walk it can still be "mounted" for some seconds, and FAT then
 * lists folders as empty instead of failing, which would look like deleted songs. So read a block past every cache.
 * Whatever can't be checked (no block device behind the mount) counts as fine. */
static int card_answers(void) {
    struct stat st;
    char p[112], line[128], dev[96] = "";
    if (stat(SCAN_ROOT, &st) != 0) return 0;
    if (major(st.st_dev) == 0 || access("/sys/dev/block", F_OK) != 0) return 1;
    snprintf(p, sizeof p, "/sys/dev/block/%u:%u/uevent", major(st.st_dev), minor(st.st_dev));
    FILE *f = fopen(p, "r");
    if (!f) return errno != ENOENT;
    while (fgets(line, sizeof line, f)) if (sscanf(line, "DEVNAME=%90s", dev) == 1) break;
    fclose(f);
    if (!dev[0]) return 1;
    snprintf(p, sizeof p, "/dev/%s", dev);
    int fd = open(p, O_RDONLY | O_DIRECT | O_CLOEXEC);
    if (fd < 0) return errno != ENXIO && errno != ENODEV && errno != ENOMEDIUM;
    void *b = NULL;
    int ok = 1;
    if (posix_memalign(&b, 4096, 4096) == 0 && read(fd, b, 4096) < 0) ok = errno == EINVAL;
    free(b);
    close(fd);
    return ok;
}

/* True only when SCAN_ROOT is a real, readable mountpoint (its st_dev differs from its
 * parent's). A missing/late SD, or a bare placeholder /tmp/sdcard dir, returns 0 - so we
 * never wipe the live library rebuilding from an unmounted card. */
static int scan_root_ready(void) {
    struct stat sroot, sparent;
    if (stat(SCAN_ROOT, &sroot) != 0 || !S_ISDIR(sroot.st_mode)) return 0;
    char parent[MAXPATH];
    if (snprintf(parent, sizeof parent, "%s/..", SCAN_ROOT) >= (int)sizeof parent) return 0;
    if (stat(parent, &sparent) != 0) return 0;
    if (sroot.st_dev == sparent.st_dev) return 0;   /* not a separate mount -> SD not mounted */
    DIR *d = opendir(SCAN_ROOT);
    if (!d) return 0;
    closedir(d);
    return 1;
}

/* The worker's one decision point: commit (want=1) or fail. Taken under g_mu together with cancel acceptance, so a
 * cancel is either accepted before it (=> cancelled, no commit) or refused after it (the outcome stays committed or
 * failed). *go = 1 only if the worker may COMMIT. */
static void scan_decide(int want, int *go) {
    pthread_mutex_lock(&g_mu);
    *go = 0;
    if (!g_cancelled) {
        g_commit_decided = 1;
        *go = want && !atomic_load(&g_abort);
    }
    pthread_mutex_unlock(&g_mu);
#ifdef SCAN_HOOK_AFTER_DECISION
    SCAN_HOOK_AFTER_DECISION();   /* host tests only: pause the worker right after the decision */
#endif
}
static int scan_busy(void *p, int n) {
    (void)p;
    if (atomic_load(&g_abort) || n >= 800) return 0;   /* give up: cancelled, or ~8 s of waiting */
    usleep(10000);
    return 1;
}
/* The tables the scan needs, inside the caller's transaction. */
static void schema_make(void) {
    sqlite3_exec(g_db, SCHEMA_SONG, 0, 0, 0);
    /* Bring an EXISTING (older diskOS or stock) SONG table up to the V2.28 superset before the
     * scan transaction, so the stock player's playback SQL (which SELECTs IS_M3U/M3U_PATH) always
     * finds the columns instead of depending on the player winning a startup migration race.
     * ALTERs are idempotent here - a duplicate column just errors harmlessly. */
    sqlite3_exec(g_db, "ALTER TABLE SONG ADD COLUMN IS_M3U INT DEFAULT 0;", 0, 0, 0);
    sqlite3_exec(g_db, "ALTER TABLE SONG ADD COLUMN M3U_PATH TEXT DEFAULT '';", 0, 0, 0);
    sqlite3_exec(g_db, "ALTER TABLE SONG ADD COLUMN ACCENT INTEGER DEFAULT 0;", 0, 0, 0);
    /* Non-unique index on SONG(PATH): every scanned file looks its path up (UPDATE ... WHERE PATH=?, the
     * cue check, the insert-if-new check), which without it is a full-table scan per file - quadratic, and
     * all inside the scan's write transaction. Non-unique on purpose: stock rows may repeat a PATH (cue/iso
     * tracks). Checked (sampled, not exhaustive) not to change the order of the stock player's queries, on the
     * firmware's own SQLite over a real library plus duplicate cue/iso paths (tools/path_index_order_check.py:
     * V2.40 + V2.57, 3,493 queries, 0 differences); the player's joins on SONG.PATH use it instead of building
     * a temporary index each time. Best effort: without it a scan is only slower. */
    sqlite3_exec(g_db, "CREATE INDEX IF NOT EXISTS diskos_song_path ON SONG(PATH);", 0, 0, 0);
    /* PROVE the required columns exist (a duplicate-column ALTER error is fine, but a real
     * failure - BUSY/FULL/IOERR/corruption - is not). If any is missing, flag a scan error so
     * the commit gate below rolls back and keeps the existing library rather than rebuilding one
     * the stock V2.28 player can't query (its playback SQL SELECTs IS_M3U/M3U_PATH). */
    if (!song_has_col(g_db, "IS_M3U") || !song_has_col(g_db, "M3U_PATH") || !song_has_col(g_db, "ACCENT")) {
        g_scan_err = 1;
        fprintf(stderr, "scanner: SONG schema migration incomplete -> keeping existing library\n");
    }
    /* Audiobooks live in their own table, never SONG (the player queues all of SONG for
     * music, so a book in SONG would leak into Play-All/shuffle). */
    sqlite3_exec(g_db, "CREATE TABLE IF NOT EXISTS BOOKS (ID INTEGER PRIMARY KEY autoincrement,"
        "PATH TEXT UNIQUE, NAME TEXT, TITLE TEXT, ARTIST TEXT, ALBUM TEXT, GENRE TEXT,"
        "DURATION BIGINT, ADD_TIME INT8);", 0, 0, 0);
    sqlite3_exec(g_db, "CREATE TABLE IF NOT EXISTS DISKOS_FILES(KEY INTEGER PRIMARY KEY, STAMP INTEGER NOT NULL);", 0, 0, 0);
}
static int statements_make(void) {
    return sqlite3_prepare_v2(g_db, INS_SONG, -1, &g_ins,  NULL) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, UPD_SONG, -1, &g_upd,  NULL) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, CUE_CHECK, -1, &g_cuechk, NULL) == SQLITE_OK
        && sqlite3_exec(g_db, SEEN_DDL, 0, 0, 0) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, SEEN_INS, -1, &g_seen, NULL) == SQLITE_OK
        && sqlite3_exec(g_db, BOOKOK_DDL, 0, 0, 0) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, BOOKOK_INS, -1, &g_bookok, NULL) == SQLITE_OK
        && sqlite3_exec(g_db, DUROK_DDL, 0, 0, 0) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, DUROK_INS, -1, &g_durok, NULL) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, "INSERT OR REPLACE INTO DISKOS_FILES(KEY,STAMP) VALUES(?1,?2);", -1, &g_stamp_put, NULL) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, "SELECT 1 FROM DISKOS_FILES WHERE KEY=?1 AND STAMP=?2 AND (?3 IS NULL "
            "OR EXISTS(SELECT 1 FROM SONG WHERE PATH=?3) OR EXISTS(SELECT 1 FROM BOOKS WHERE PATH=?3));", -1, &g_stamp_get, NULL) == SQLITE_OK;
}
static void statements_end(void) {
    sqlite3_stmt **st[] = { &g_ins, &g_upd, &g_cuechk, &g_seen, &g_bookok, &g_durok, &g_stamp_put, &g_stamp_get };
    for (size_t i = 0; i < sizeof st / sizeof *st; i++) {
        sqlite3_finalize(*st[i]);
        *st[i] = NULL;
    }
}
/* Relocate the .m4b rows the walk indexed into BOOKS, then remove them from SONG, all
 * inside this txn so the player never sees a book in the music queue. Only SEEN (present)
 * books move (never lose a book under a prune-blocked skipped dir); vanished books are
 * pruned from BOOKS only when pruning is unblocked. */
static int books_move(void) {
    return sqlite3_exec(g_db,
      /* Insert new books; for an EXISTING book, refresh NAME/TITLE/ARTIST/ALBUM/GENRE
       * ONLY when this scan actually read its tags (PATH in book_ok) - so a good re-read
       * fixes stale/fallback metadata, while a read FAILURE (filename fallback) never
       * clobbers previously-good tags. ADD_TIME is left out of the SET (kept on conflict).
       * DURATION is set by the separate UPDATE below from this scan's reading whenever the
       * length was READ (book_dur_ok), even if unknown (0) and even if the tags failed; a
       * read error keeps the old length. CUE/ISO virtual rows of an .m4b are never relocated
       * or deleted (the player times those by OFFSET+DURATION). */
      "INSERT INTO BOOKS(PATH,NAME,TITLE,ARTIST,ALBUM,GENRE,DURATION,ADD_TIME) "
      "SELECT PATH,NAME,TITLE,ARTIST,ALBUM,GENRE,DURATION,ADD_TIME FROM SONG "
      "WHERE lower(PATH) LIKE '%.m4b' AND PATH IN (SELECT PATH FROM seen) "
      "AND COALESCE(IS_CUE,0)=0 AND COALESCE(IS_ISO,0)=0 "
      "ON CONFLICT(PATH) DO UPDATE SET "
      "NAME=excluded.NAME,TITLE=excluded.TITLE,ARTIST=excluded.ARTIST,"
      "ALBUM=excluded.ALBUM,GENRE=excluded.GENRE "
      "WHERE BOOKS.PATH IN (SELECT PATH FROM book_ok);", 0, 0, 0) == SQLITE_OK
    /* the LENGTH, independently of the tags: every book whose length was READ this scan */
    && sqlite3_exec(g_db,
      "UPDATE BOOKS SET DURATION=(SELECT MAX(0,IFNULL(S.DURATION,0)) FROM SONG S WHERE S.PATH=BOOKS.PATH "
      "AND COALESCE(S.IS_CUE,0)=0 AND COALESCE(S.IS_ISO,0)=0 LIMIT 1) "
      "WHERE PATH IN (SELECT PATH FROM book_dur_ok) AND EXISTS (SELECT 1 FROM SONG S WHERE "
      "S.PATH=BOOKS.PATH AND COALESCE(S.IS_CUE,0)=0 AND COALESCE(S.IS_ISO,0)=0);", 0, 0, 0) == SQLITE_OK
    && sqlite3_exec(g_db,
      "DELETE FROM SONG WHERE lower(PATH) LIKE '%.m4b' AND PATH IN (SELECT PATH FROM seen) "
      "AND COALESCE(IS_CUE,0)=0 AND COALESCE(IS_ISO,0)=0;", 0, 0, 0) == SQLITE_OK;
}
/* Takes what is gone from the card out of the library, and moves the audiobooks; 0 = failed, roll back. */
static int prune(void) {
    /* Prune vanished songs: rows under this mount (never another source's) that the walk did not see
     * and that don't lie under something it skipped (keep_tree). */
    static const char *DEL_ABSENT =
        "DELETE FROM SONG WHERE (lower(PATH) LIKE '%.mp3' OR lower(PATH) LIKE '%.flac'"
        " OR lower(PATH) LIKE '%.wav' OR lower(PATH) LIKE '%.m4a' OR lower(PATH) LIKE '%.m4b'"
        " OR lower(PATH) LIKE '%.aac' OR lower(PATH) LIKE '%.ogg' OR lower(PATH) LIKE '%.ape'"
        " OR lower(PATH) LIKE '%.aif' OR lower(PATH) LIKE '%.aiff' OR lower(PATH) LIKE '%.wma'"
        " OR lower(PATH) LIKE '%.dsf' OR lower(PATH) LIKE '%.dff' OR lower(PATH) LIKE '%.dts' OR lower(PATH) LIKE '%.iso'"
        " OR lower(PATH) LIKE '%.opus' OR lower(PATH) LIKE '%.oga')"
        " AND PATH LIKE '" SCAN_ROOT "/%' "
        "AND PATH NOT IN (SELECT PATH FROM seen) AND NOT " UNDER_KEPT ";";
    int del_ok = (g_prune_blocked) ? 1
                                   : (sqlite3_exec(g_db, DEL_ABSENT, 0, 0, 0) == SQLITE_OK);
    if (g_prune_blocked) fprintf(stderr, "scanner: deleted songs were not looked for\n");
    else if (del_ok) fprintf(stderr, "scanner: removed %d song(s) that are no longer on the card\n", sqlite3_changes(g_db));
    if (del_ok && DISKOS_AUDIOBOOKS) {
        int r = books_move();
        if (r && !g_prune_blocked)
            r = sqlite3_exec(g_db,
                "DELETE FROM BOOKS WHERE PATH LIKE '" SCAN_ROOT "/%' AND PATH NOT IN (SELECT PATH FROM seen) "
                "AND NOT " UNDER_KEPT ";", 0, 0, 0) == SQLITE_OK;
        if (!r) del_ok = 0;   /* relocate failed -> roll back the whole scan */
    }
    return del_ok;
}
/* the stamps of the CUE sheets and images, whose rows are written now */
static void sheets_stamp(void) {
    if (!g_cue_hold) for (int i = 0; i < g_nsheets && !g_scan_err; i++) stamp_put(g_sheets[i].key, g_sheets[i].stamp);
    if (g_prune_blocked) cleanup_owed();
}
static int db_count(const char *sql) {
    sqlite3_stmt *st = NULL;
    int n = -1;
    if (sqlite3_prepare_v2(g_db, sql, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return n;
}
/* stamps of files that are gone go too */
static int stamps_prune(void) {
    sqlite3_stmt *in = NULL;
    int ok = sqlite3_exec(g_db, "CREATE TEMP TABLE IF NOT EXISTS stamped(KEY INTEGER PRIMARY KEY); DELETE FROM stamped;", 0, 0, 0) == SQLITE_OK
        && sqlite3_prepare_v2(g_db, "INSERT OR IGNORE INTO stamped VALUES(?1);", -1, &in, NULL) == SQLITE_OK;
    for (int i = 0; ok && i < g_nkeys; i++) {
        sqlite3_reset(in);
        sqlite3_bind_int64(in, 1, g_keys[i]);
        ok = sqlite3_step(in) == SQLITE_DONE;
    }
    sqlite3_finalize(in);
    return ok && sqlite3_exec(g_db, "DELETE FROM DISKOS_FILES WHERE KEY NOT IN (SELECT KEY FROM stamped);", 0, 0, 0) == SQLITE_OK;
}
/* Looks for new, changed and deleted files; see "file stamps and the quiet scan". 1 = everything on the card is in the library. */
static int quiet_scan(void) {
    int ok = 0, go = 0, ready;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 10);          /* this thread only: the music and the screen go first */
    sqlite3_exec(g_db, "PRAGMA temp_store=MEMORY;", 0, 0, 0);       /* no journal file for each path that is noted */
    ready = db_count("SELECT COUNT(*) FROM sqlite_master WHERE name IN ('SONG','BOOKS','DISKOS_FILES','diskos_song_path');") == 4;
    if (!ready) {
        if (sqlite3_exec(g_db, "BEGIN IMMEDIATE;", 0, 0, 0) != SQLITE_OK) return 0;
        schema_make();
        ready = !g_scan_err && sqlite3_exec(g_db, "COMMIT;", 0, 0, 0) == SQLITE_OK;
        if (!ready) sqlite3_exec(g_db, "ROLLBACK;", 0, 0, 0);
    }
    g_npend = 0;
    if (!ready || !(g_pend = malloc(BATCH * sizeof *g_pend))) return 0;
    if (statements_make()) {
        int found, stamps;
        walk(SCAN_ROOT, 0);
        batch_write();
        pthread_mutex_lock(&g_mu);
        found = g_done;
        pthread_mutex_unlock(&g_mu);
        stamps = db_count("SELECT COUNT(*) FROM DISKOS_FILES;");
        int known = g_nkeys + g_nsheets;                               /* what the card has of them */
        if (found > 0 && stamps >= 0 && !g_scan_err && !atomic_load(&g_abort) && scan_root_ready() && card_answers()) {
            if (!g_sheets_new && stamps == known) ok = 1;                 /* nothing new, nothing gone */
            else if (sqlite3_exec(g_db, "BEGIN IMMEDIATE;", 0, 0, 0) == SQLITE_OK) {
                cue_finish();
                if (!g_scan_err) iso_finish();
                int done = !g_scan_err && !atomic_load(&g_abort) && prune();
                if (done) sheets_stamp();
                if (done && !g_scan_err && !g_prune_blocked && !stamps_prune()) done = 0;
                scan_decide(done && !g_scan_err, &go);
                ok = go && sqlite3_exec(g_db, "COMMIT;", 0, 0, 0) == SQLITE_OK;
                if (ok) count_change(0);
                else sqlite3_exec(g_db, "ROLLBACK;", 0, 0, 0);
            }
        }
        fprintf(stderr, "scanner: quiet scan %s: %d songs, %d changes, scan_err=%d\n", ok ? "done" : "not finished", found, scanner_changes(NULL), g_scan_err);
    }
    if (!go) scan_decide(0, &go);                                      /* from here on a cancel comes too late */
    free(g_pend);
    g_pend = NULL;
    return ok;
}
static void *scan_thread(void *arg) {
    (void)arg;
    int ok = 0, found = 0;
    /* Guard: if the SD isn't actually mounted at SCAN_ROOT, do not open a transaction or
     * DELETE anything - keep the existing library intact. This is the #1 data-loss guard:
     * an absent/late mount must never commit an empty SONG table. */
    if (!scan_root_ready()) {
        pthread_mutex_lock(&g_mu);
        g_no_sd = 1;
        g_total = 0;
        g_outcome = OUT_NO_SD;      /* 0 => library kept; g_no_sd lets the UI say "insert SD" */
        g_active = 0;
        g_finished_seq++;
        pthread_mutex_unlock(&g_mu);
        sd_io_end();
        return NULL;
    }
    if (sqlite3_open_v2(DB_PATH, &g_db, SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX, NULL) == SQLITE_OK) {
        sqlite3_busy_handler(g_db, scan_busy, NULL);   /* up to 8 s, but gives up at once when a cancel/abort lands */
        g_ncues = g_nisos = g_nkeys = g_nsheets = g_sheets_new = 0;
        g_prune_blocked = g_cue_hold = 0;
        if (g_quiet) {                                 /* set before this thread started */
            ok = quiet_scan();
            statements_end();
            goto finished;
        }
        /* Everything that can change song.db (schema migration, index, scratch tables) runs INSIDE the scan
         * transaction, so a cancelled or failed scan rolls back to a byte-identical file. */
        int in_txn = (sqlite3_exec(g_db, "BEGIN IMMEDIATE;", 0, 0, 0) == SQLITE_OK);
        if (!in_txn) g_scan_err = 1;
        if (in_txn) {
            schema_make();
        }   /* in_txn */
        int decided = 0;
        /* a required column still missing: roll back and finish now, no walk (retried on the next scan) */
        if (in_txn && !g_scan_err && statements_make()) {
            /* One atomic transaction: the whole MERGE (UPDATE existing / INSERT new / DELETE vanished)
             * commits together, or ROLLBACK on any failure - a failed/partial scan can never corrupt or
             * wipe the library. MERGE (not delete+reinsert) so existing rows KEEP their ID + ACCENT,
             * preserving resume (MEMORY_PLAY.MUSIC_ID) + favourites (MY_LOVE.ID) + art-accent across a
             * rescan. Only mp3/flac/wav rows are ever removed; m4a/ape/dsf/... are never touched. */
            {
                g_skipped = 0;
                g_prune_blocked = 0;
                g_cue_hold = 0;
                sqlite3_exec(g_db, "DELETE FROM seen;", 0, 0, 0);   /* start from an empty seen-set */
                sqlite3_exec(g_db, "DELETE FROM book_ok;", 0, 0, 0);   /* and an empty real-tags-book set */
                if (sqlite3_exec(g_db, "DELETE FROM DISKOS_FILES;", 0, 0, 0) != SQLITE_OK) g_scan_err = 1;   /* written anew with every file */
                walk(SCAN_ROOT, 0);
                if (!g_scan_err) cue_finish();   /* CUE sheets found by the walk -> per-track rows */
                if (!g_scan_err) iso_finish();   /* SACD images -> per-track rows */
                pthread_mutex_lock(&g_mu);
                found = g_done;
                pthread_mutex_unlock(&g_mu);
                /* observability: one concise line per scan */
                fprintf(stderr, "scanner: merged %d songs, skipped %d unreadable file(s), scan_err=%d\n",
                        found, g_skipped, g_scan_err);
                /* Commit only if the walk found audio AND the SD is still mounted afterwards (guards a
                 * card pulled / gone-I/O mid-scan; zero-found rolls back too). Then delete scanned-format
                 * rows whose PATH vanished from the SD - inside the txn, so it rolls back on any failure. */
                if (found > 0 && !g_scan_err && !atomic_load(&g_abort) && scan_root_ready() && card_answers()) {
                    int del_ok = prune();
                    if (del_ok) sheets_stamp();
                    if (g_scan_err) del_ok = 0;
                    /* A cancellation that lands after the walk (or during the pruning SQL) must still keep the
                     * library as it was: check again immediately before COMMIT, and roll back instead. */
                    /* The commit decision and a cancel's acceptance are one transition under g_mu: once the worker
                     * decides to commit, scanner_cancel() is refused, so a "Cancelling" toast is never followed by a
                     * committed scan. */
                    int go = 0;
                    scan_decide(del_ok, &go);
                    decided = 1;
                    if (go) ok = (sqlite3_exec(g_db, "COMMIT;", 0, 0, 0) == SQLITE_OK);
                    else ok = 0;
                }
            }
        }
        if (!decided) {
            int go_;
            scan_decide(0, &go_);
        }   /* a failure before the commit gate is decided too */
        if (in_txn && !ok) sqlite3_exec(g_db, "ROLLBACK;", 0, 0, 0);   /* also covers a failed prepare / walk error */
        statements_end();
    }
finished:
    sqlite3_close(g_db);
    g_db = NULL;   /* close even on a failed open: sqlite3_open_v2 may still return a handle */
    pthread_mutex_lock(&g_mu);
    g_skipped_result = g_skipped;
    g_outcome = ok ? OUT_COMMITTED : (g_cancelled ? OUT_CANCELLED : OUT_FAILED);
    g_total = ok ? g_done : 0;    /* committed count; 0 signals a failed rebuild (library kept) */
    g_active = 0;
    g_finished_seq++;
    pthread_mutex_unlock(&g_mu);
    sd_io_end();
    return NULL;
}

/* Stop a running walk. The scan holds a single lease for its whole run, so closing admission alone
 * cannot stop it - without this, revoking SD access left the scanner traversing the card. */
void scanner_abort(void) {
    atomic_store(&g_abort, 1);
}
/* User cancel: same stop as scanner_abort (the walk sets g_scan_err, so nothing commits and the txn rolls
 * back), but remembered so the UI reports "Scan cancelled" rather than a failure. */
int scanner_cancel(void) {
    pthread_mutex_lock(&g_mu);
    int accepted = g_active && !g_commit_decided;   /* refused once the worker has decided to commit */
    if (accepted) g_cancelled = 1;
    pthread_mutex_unlock(&g_mu);
    if (accepted) atomic_store(&g_abort, 1);
    return accepted;
}
static int start(int quiet) {
    if (!sd_io_begin()) return -1;
    pthread_mutex_lock(&g_mu);
    /* Refuse an overlapping start before touching the cancellation flag: clearing it first erased a
     * cancellation aimed at the scan that is already running. */
    if (g_active) {
        pthread_mutex_unlock(&g_mu);
        sd_io_end();
        return -1;
    }   /* already scanning */
    atomic_store(&g_abort, 0);
    g_active = 1;
    g_done = 0;
    g_total = 0;
    g_no_sd = 0;
    g_cancelled = 0;
    g_commit_decided = 0;
    g_outcome = OUT_NONE;
    g_skipped = 0;
    g_skipped_result = 0;
    g_scan_err = 0;
    g_unsupported = 0;
    g_quiet = quiet;
    g_added = g_changed = 0;
    pthread_mutex_unlock(&g_mu);
    pthread_t th;
    if (pthread_create(&th, NULL, scan_thread, NULL) != 0) {
        pthread_mutex_lock(&g_mu);
        g_active = 0;
        pthread_mutex_unlock(&g_mu);
        sd_io_end();
        return -1;
    }
    pthread_detach(th);
    return 0;
}

int scanner_start(void) {
    return start(0);
}
int scanner_start_quiet(void) {
    return start(1);
}
int scanner_yield(void) {
    if (!scanner_active()) return 1;
    if (!scanner_quiet()) return 0;
    scanner_abort();
    for (int i = 0; i < 200 && scanner_active(); i++) usleep(10000);   /* it stops after the file it is reading */
    return !scanner_active();
}

/* ===================== [isolated test harness] =========================== */
#ifdef SCANNER_TEST
int main(int argc, char **argv) {
    fprintf(stderr, "scan test -> %s (root %s)\n", DB_PATH, SCAN_ROOT);
    if ((argc > 1 && !strcmp(argv[1], "quiet") ? scanner_start_quiet() : scanner_start()) != 0) {
        fprintf(stderr, "start failed\n");
        return 1;
    }
    int done, total;
    while (scanner_active()) {
        scanner_progress(&done, NULL);
        fprintf(stderr, "  %d...\r", done);
        if (argc > 2 && done >= atoi(argv[2])) scanner_abort();
        usleep(20000);
    }
    int added, changes = scanner_changes(&added);
    scanner_progress(&done, &total);
    fprintf(stderr, "\nDONE: %d songs\n", total);
    printf("%d %d %d\n", scanner_outcome(), changes, added);
    return 0;
}
#endif

int scan_read_chapters(const char *path, chapter_t *out, int max) {
    if (!sd_io_begin()) return 0;
    int result = scan_read_chapters_leased(path, out, max);
    sd_io_end();
    return result;
}

int scan_read_narrator(const char *path, char *out, int cap) {
    if (!sd_io_begin()) return 0;
    int result = scan_read_narrator_leased(path, out, cap);
    sd_io_end();
    return result;
}
