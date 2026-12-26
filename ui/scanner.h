/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef SCANNER_H
#define SCANNER_H
/* diskOS music scanner - walks the SD, reads ID3 tags, rebuilds song.db's SONG table.
 * All calls are safe from the LVGL/main thread; the scan itself runs on a worker thread. */
void scanner_abort(void);                     /* stop a running walk (SD access revoked) */
int  scanner_cancel(void);                    /* user cancel: 1 = accepted (stops within ~1 s, DB rolled back), 0 = refused (not scanning / already committing) */
enum { SCAN_OUT_NONE, SCAN_OUT_COMMITTED, SCAN_OUT_CANCELLED, SCAN_OUT_FAILED, SCAN_OUT_NO_SD };
int  scanner_outcome(void);                   /* the finished scan's terminal outcome (SCAN_OUT_*) */
int  scanner_start(void);                     /* begin a rescan; 0 = started, -1 = busy/failed */
/* Rescan When Charging: reads only new and changed files, in the background and without keeping the player from song.db. What it
 * has read so far stays when it is stopped (scanner_abort, scanner_cancel). */
int  scanner_start_quiet(void);
int  scanner_quiet(void);                     /* the running scan, or the one that just finished, is a quiet one */
int  scanner_changes(int *added);             /* 0 = that scan left the library as it was; *added: songs new in it */
int  scanner_yield(void);                     /* 1 = no scan runs now; stops a quiet one for it, but not the user's own */
int  scanner_active(void);                    /* 1 while a scan is running */
void scanner_progress(int *done, int *total); /* files done so far; total is 0 until finished */
int  scanner_take_finished(void);             /* returns 1 exactly once after a scan finishes */
int  scanner_no_sd(void);                     /* 1 if the last scan aborted: no SD mounted (library kept) */
int  scanner_skipped(void);                   /* unreadable/overlong files from the completed scan */
int  scanner_unsupported(void);               /* count of audio files present but not indexable (AAC/M4A/OGG/...) */

/* Audiobook chapters (Nero 'chpl' in an M4B/M4A). */
#define CHAP_TITLE 128
typedef struct {
    long start_ms;
    char title[CHAP_TITLE];
} chapter_t;
int  scan_read_chapters(const char *path, chapter_t *out, int max);   /* count read (0 if none); chpl only */
int  scan_cue_files(const char *cue_path, char (*out)[1024], int max, int (*seen)(const char *));   /* Browse Files: the library files a .cue sheet names (the scanner's bounded resolver); count */
int  scan_read_narrator(const char *path, char *out, int cap);        /* 1 if the m4b names a narrator (composer/©wrt) */
#endif
