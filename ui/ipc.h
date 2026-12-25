/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef IPC_H
#define IPC_H
typedef struct {
    char title[160];
    char artist[160];
    char album[160];
    char playing_num[24];
    char work_mode[24];
    char path[256];
    long duration_ms;
    long position_ms;
    int  state;       /* RAW A2 metadata when returned by ipc_get_state() - UNRELIABLE (reports 0 while
                       * playing); never test it for play-state. The main loop overwrites ITS LOCAL copy
                       * with the normalized 2=playing / 1=paused inference (and publishes g_playing). */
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

int  ipc_start(void);                  /* open queues + start thread; 0=ok */
void ipc_get_state(track_state_t *out);
void ipc_seed_state(const track_state_t *s);  /* startup resume-state seed */
void ipc_set_external(const char *title, const char *artist, const char *album, const char *path,
                      long dur_ms, long pos_ms, long long pos_at_ms, int speed);   /* MA Sendspin's track (pos at CLOCK_MONOTONIC ms) */
void ipc_clear_external(void);
int  ipc_external_active(void);
int  ipc_send_cmd(const char *frame);  /* e.g. "0201000C0000" play/pause; 0=queued, -1=failed */
int  ipc_send_probe(const char *frame);/* background send (state-sync/health): silent, no toast */
int  ipc_send_quiet(const char *frame);/* background command that retries itself: waits in line, never toasts */
void ipc_set_rx_notify(void (*cb)(void));   /* called on the receive thread after each player frame (set before ipc_start) */
void ipc_tx_pump(void);                /* main loop: deliver frames waiting for a busy player (in order) */
int  ipc_tx_waiting(void);             /* frames still waiting for the player */
int  ipc_drop_queued(const char *prefix);   /* withdraw waiting frames with this prefix (cancelled operations) */
int  ipc_is_ready(void);               /* 1 once the /ui receive queue is open */
void ipc_quiet_begin(void);           /* sends until ipc_quiet_end() are silent (no toast) */
int  ipc_quiet_end(void);             /* ends it; returns how many sends failed inside */
int  ipc_take_send_error(void);        /* 1 (and clears) if a recent send failed */
void ipc_health_check(void);           /* ~30s: detect player-restart queue recreation (fstat identity) */
int  ipc_take_reconnected(void);       /* 1 (and clears) after a recovery reattach -> caller resyncs */
unsigned ipc_rx_frames(void);          /* count of /ui frames received from the player (>0 => player up) */
int  ipc_player_mode(void);            /* last a607 player mode this gen: -1=none, 8=LOCALPLAYER (v2.40 oracle) */
#ifdef DISKOS_DISCFW
/* The queue (queue.c) on discfw: the player link holds the waiting songs and lines them up behind the current one. */
typedef struct {
    int uid;          /* names this entry; never 0 */
    int track, cue, iso;                                   /* which song of the file; track -1 = any */
    char path[256];
} ipc_qsong_t;
void ipc_queue_set(const ipc_qsong_t *q, int n);           /* all waiting songs, in play order */
int  ipc_queue_play(int uid);                              /* this one now; those before it are skipped. 0=sent */
int  ipc_queue_took(void);                                 /* the last waiting song that was started or passed over */
enum { IPC_STOP_OFF, IPC_STOP_SONG, IPC_STOP_ALBUM };
void ipc_stop_after(int what);                             /* sleep timer: playback pauses by itself when the song / album ends */
int  ipc_take_stopped(void);                               /* 1 once, after it did */
void ipc_set_crossfade(int seconds);                       /* 0 = off; the songs of an album always run on without one */
#endif
unsigned ipc_generation(void);         /* bumps on each /ui reattach (player restart) - v2.40 one-shot re-arm */
#endif
