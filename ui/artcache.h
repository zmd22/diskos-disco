/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef ARTCACHE_H
#define ARTCACHE_H
#include <stdint.h>
/* Persistent decoded-art cache on the SD card, keyed by a file fingerprint
 * (path + size + mtime). Lets covers survive reboots and re-decode (ffmpeg) only
 * once per file, ever - so song-switching is instant once a song has been seen.
 * Keyed by file identity (not album/title), so it works regardless of metadata. */

/* Satisfy a request from cache: copies the cached cover/thumb/backdrop BMPs to the
 * given output paths. Returns 0 on a full hit (all three written), -1 on miss. */
int  artcache_get(const char *track, const char *cover_out, const char *thumb_out, const char *bg_out);
/* Optional full-size sharp picture; old three-file entries remain valid. */
int artcache_get_sharp(const char *track, const char *out);
void artcache_put_sharp_if(const char *track, const char *fingerprint, const char *source);

/* Store freshly-decoded BMPs into the cache for this track (atomic, best-effort).
 * No-op if the SD is nearly full. */
/* The cache key for the track as it is now (track + sidecar covers). Capture it before decoding and insert with
 * artcache_put_if, which stores nothing if the key changed meanwhile. 0 on success. */
int  artcache_key(const char *track, char *out, int cap);
void artcache_put_if(const char *track, const char *fp_before, const char *cover, const char *thumb, const char *bg);

/* 1 if this track already has a complete cache entry (cover+thumb+backdrop). */
int  artcache_has(const char *track);

/* Which albums the background job is done with (cover cached, or none to be had), kept in the cache so that a start looks only at
 * new ones: with 4,000 albums, checking each anew read the card for minutes after every start. The key names an album; a cover
 * that changes later is found when it is shown. artcache_album_flush() writes what is new to the card. */
uint64_t artcache_album_key(const char *name, int song);
int  artcache_album_done(uint64_t key, int albums);   /* albums: how many there are, so that a list full of old ones is dropped */
void artcache_album_add(uint64_t key);
void artcache_album_flush(void);

/* Copy JUST the cached 42px thumb to thumb_out (fast, no ffmpeg). Used by the Books
 * list, which only needs the small cover. Returns 0 on hit, -1 if the thumb isn't cached. */
int  artcache_get_thumb(const char *track, const char *thumb_out);
int  artcache_get_cover(const char *track, const char *cover_out);   /* just the 148px cover (Album Wall) */
int  artcache_cover_path(const char *track, char *out, int cap);     /* native path of the cached cover (no copy) */

/* Monotonic counter bumped each time a new cover is written to the cache (any decoder). The cover
 * flow polls this to re-bake placeholder albums the moment their art becomes available. */
unsigned artcache_gen(void);

/* SD-write ownership guard (implemented in main.c). artcache_put brackets its SD writes with
 * begin()/end() so they never race the player's Storage-mode export of /dev/mmcblk0. begin()
 * returns 0 (skip) when the card is host-owned or an export is in progress. */
int  sd_write_begin(void);
void sd_write_end(void);


#endif
