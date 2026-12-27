/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Smart Playlists: songs that sound alike, without the internet. diskos-sonic (../sonic), with the analysis of bliss,
 * the library behind blissify, turns each song into 23 numbers; close numbers mean a similar sound. This file runs it in the
 * background, keeps the numbers and picks the playlists. Off by default (cfg "smart_on"). */
#ifndef SONIC_H
#define SONIC_H

enum { SONIC_OFF, SONIC_RUNNING, SONIC_PAUSED, SONIC_CHARGER, SONIC_LIBRARY, SONIC_CARD, SONIC_MODE, SONIC_MEMORY, SONIC_DONE, SONIC_BROKEN };
typedef struct {
    int state;               /* SONIC_* */
    int done, total;         /* songs heard (or found unreadable), and in the library */
    int unreadable;
    int left_s;              /* time the rest takes at the speed measured so far; -1 = not known yet */
} sonic_status_t;

int  sonic_enabled(void);
/* about once a second: starts the scan, and stops it when it may not run. card: the music can be read; plugged: usage_plugged_in(); other: the Disc is
 * doing something else than playing its own music (a working mode, Sendspin) */
void sonic_tick(int card, int plugged, int other);
void sonic_stop(void);                              /* the card is about to go away, or the Disc: ends the helper at once, until sonic_tick(1, ..) */
void sonic_pause(int on);                           /* the user's own pause; kept over a restart */
int  sonic_paused(void);
void sonic_status(sonic_status_t *s);
void sonic_status_text(char *state, int sn, char *detail, int dn);   /* "Scan: 9 h left", "8,412 of 27,922" */

enum { SONIC_LIKE, SONIC_JOURNEY, SONIC_ALBUMS, SONIC_MIX };
enum { PICK_IDLE, PICK_BUSY, PICK_READY, PICK_FEW, PICK_NO_SONG, PICK_UNREADABLE, PICK_FAILED };
/* Make a playlist from the song with this SONG.ID. It is ready some seconds later; ask with sonic_pick_state. LIKE and JOURNEY
 * give song IDs, the song itself first; ALBUMS gives one song ID per album, closest first, without its own album.
 * MIX is LIKE, and with "smart_follow" on it goes by what the last songs that were let play have in common.
 * LIKE, MIX and JOURNEY come out a little different each time and keep clear of songs heard lately. */
int  sonic_pick_start(int kind, int song_id, int want);
int  sonic_pick_state(void);
int  sonic_pick_take(int *ids, int cap);            /* the result, once */
int *sonic_pick_songs(int *ends);                   /* ALBUMS, before sonic_pick_take: the song IDs of album 0, then 1, ..; album i ends before ends[i] (128 places). Caller frees. */
const char *sonic_pick_error(int state);            /* what to tell the user when it isn't PICK_READY */
int  sonic_count(void);                             /* songs per list, as set by the user */

#endif
