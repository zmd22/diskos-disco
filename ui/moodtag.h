/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Every mood tag, held in memory (moodtag.c): the lists' dots, the menus and SongSphere ask here, not the database. */
#ifndef MOODTAG_H
#define MOODTAG_H
#define MOOD_SPOTS 9          /* the eight moods (0 Bright, then anticlockwise in steps of 45 degrees), 8 = Balanced */
#define MOOD_REPS  5
/* kind: 0 song (key = path), 1 album, 2 artist. 1 = tagged, x and y set. */
int  mood_get(int kind, const char *key, float *x, float *y);
void mood_set(int kind, const char *key, float x, float y);   /* keep step with a save (the database is written elsewhere) */
void mood_clear(int kind, const char *key);
void mood_forget(void);                                       /* read the file again when next asked */
int  mood_spot(float x, float y);                             /* 0 .. 8 */
void mood_spot_xy(int spot, float *x, float *y);              /* where a tap on a mood's name puts it */
/* the whole library: songs in each mood, and up to MOOD_REPS songs of different albums (0 = none) for their covers */
void mood_scan(int songs[MOOD_SPOTS], int reps[MOOD_SPOTS][MOOD_REPS]);
const char *mood_db_path(void);                               /* the file the tags are in now */
#endif
