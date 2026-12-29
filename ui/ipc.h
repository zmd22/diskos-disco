/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef IPC_H
#define IPC_H
#include <stdint.h>
#define TRACK_PATH 512    /* a song's path: 256 cut the names of files in scripts that take 2 or 3 bytes a letter */
typedef struct {
    char title[160];
    char artist[160];
    char album[160];
    char playing_num[24];
    char work_mode[24];
    char path[TRACK_PATH];
    long duration_ms;
    long position_ms;
    int  state;       /* 2 = playing, 1 = paused or stopped, as MPD says */
    int  have_track;
    int  pos_id;      /* the current row of the player queue (LIST_SONG_0.ID, from a2 song.pos_id); 0 = unknown */
    int  queued;      /* discfw: the queued song that plays (its uid, -1 after a restart); 0 = a song of the list. pos_id is then 0 */
    int  list_id;     /* discfw: the row of the list (LIST_SONG_0.ID) playback is on, or goes on after once the queue is done */
    int  sample_rate; /* Hz, from song_sample_rate */
    int  is_dsd;      /* DSD stream */
    int  is_favorite; /* outer "love" flag */
    int  volume;      /* 0..VOL_MAX, from a714 frames */
    unsigned volume_seq; /* bumps on each volume update (drives the on-screen bar) */
    unsigned seq;
    unsigned path_seq;   /* value of seq when path last CHANGED (a track-identity epoch) */
    unsigned pos_seq;    /* value of seq when position was last reported (an a1 frame). pos_seq > path_seq
                          * means the current position was reported after the current track loaded, i.e. it
                          * belongs to this track and not a stale one - used to gate audiobook checkpoints. */
} track_state_t;

#define VOL_MAX 120   /* device MAX_VOL (sysconfig); a714 VV is on this same 0..120 scale */

int  ipc_start(void);                  /* start the player thread, which finds MPD by itself; 0=ok */
void ipc_get_state(track_state_t *out);
void ipc_seed_state(const track_state_t *s);  /* startup resume-state seed */
void ipc_set_external(const char *title, const char *artist, const char *album, const char *path,
                      long dur_ms, long pos_ms, long long pos_at_ms, int speed);   /* MA Sendspin's track (pos at CLOCK_MONOTONIC ms) */
void ipc_clear_external(void);
int  ipc_external_active(void);
/* What the player is asked to do. The requests stand in line for the player's thread, which does them in order, because
 * each may need what the one before it left behind (a toggle, a skip in a new list). 0 = in line, -1 = the line is full. */
typedef enum { PLAYER_TOGGLE = 1, PLAYER_NEXT, PLAYER_PREV } player_key_t;   /* from 1: also passed as event user data, where 0 is "none" */
int  ipc_transport(player_key_t key);
int  ipc_seek(long ms);
int  ipc_play_list(int type, int start, const char *name);   /* build a list and start with its song `start` (from 0). type: 1 all songs, 2 artist, 3 album, 4 folder, 5 the reserved slot, 6 favourites, 7 album of an artist, 10 genre */
int  ipc_play_at(int index);           /* a song of the list as it is, by its place (from 0) */
/* A pause that isn't the user's, while Bluetooth headphones set up their sound (bt_discfw.h). Anything the user or another
 * app starts, stops or pauses ends it, so that ending it never starts music somebody has paused. */
enum { IPC_HELD_ASKED = 1, IPC_HELD_ERROR };               /* asked for here / MPD paused because the output broke down */
int  ipc_hold(void);                                       /* only does something while music plays; from any thread */
int  ipc_hold_end(int play);                               /* over: go on playing, or stay paused */
int  ipc_held(uint32_t *ms);                               /* 0 = not held; ms: for how long (may be NULL) */
int  ipc_play_mode(int mode);          /* 0 in order, 1 shuffle, 2 repeat one, 3 repeat all, 4 single */
int  ipc_favourite(int on);            /* the song playing now */
/* The volume belongs to discfw and goes there at once. 0 = sent, -1 = no link to discfw. */
int  ipc_volume(int v);                /* 0..VOL_MAX */
void ipc_volume_max(int v);            /* a ceiling on the same scale; discfw's own maximum would stretch the whole scale instead */
void ipc_set_rx_notify(void (*cb)(void));   /* called when the state changed, on the thread that saw it (set before ipc_start) */
int  ipc_take_send_error(void);        /* 1 (and clears) if a request found the line full */
int  ipc_take_reconnected(void);       /* 1 (and clears) after MPD was (re)connected -> caller sends its settings */
/* The queue (queue.c) on discfw: the player link holds the waiting songs and lines them up behind the current one. */
typedef struct {
    int uid;          /* names this entry; never 0 */
    int track, cue, iso;                                   /* which song of the file; track -1 = any */
    char path[TRACK_PATH];
} ipc_qsong_t;
void ipc_queue_set(const ipc_qsong_t *q, int n);           /* all waiting songs, in play order */
int  ipc_queue_play(int uid);                              /* this one now; those before it are skipped. 0=sent */
int  ipc_queue_took(void);                                 /* the last waiting song that was started or passed over */
int  ipc_list_follow(int start);                           /* the reserved slot becomes the list and the playing song goes on as its song `start` (from 0) */
unsigned ipc_list_rev(void);                               /* bumps when that is done */
unsigned ipc_generation(void);         /* goes up with every connection to MPD */
#endif
