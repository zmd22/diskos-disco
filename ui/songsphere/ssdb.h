/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SS_DB_H
#define SS_DB_H
/* SongSphere's own small database (its folder on the Disc), and read-only use of the library. */
enum { SS_SONG = 0, SS_ALBUM = 1, SS_ARTIST = 2 };
typedef struct {
    char name[128], sub[128];
    int songs, plays, placed;
    float x, y;
} ss_item_t;

void ssdb_paths(const char *lib, const char *ss);   /* before ssdb_open: other files (mq_ui keeps its own) */
int  ssdb_open(void);                       /* 1 = ready (the library is readable; our file opens or is created) */
void ssdb_close(void);
int  ssdb_items(int kind, ss_item_t **out); /* albums or artists, most played first; caller frees; count (-1 error) */
int  ssdb_get(int kind, const char *key, float *x, float *y);   /* 1 = placed */
int  ssdb_put(int kind, const char *key, float x, float y);     /* 1 = saved */
int  ssdb_del(int kind, const char *key);
void ssdb_batch(int begin);                 /* several puts as one write: 1 before, 0 after */
/* the most played albums that have no mood yet (cb: album, artist, one song's ID); returns how many */
int  ssdb_top(int want, void (*cb)(const char *album, const char *owner, int id, void *ud), void *ud);
int  ssdb_coverage(int *placed, int *albums);
/* the playlist for a spot: up to `want` song IDs (malloc'd), a few per album/artist, near first, recent plays
 * less likely; keep (may be NULL) says which spots count at all. *radius_out = how far it had to look (0..2). Returns the count, 0 if nothing is placed near enough. */
int  ssdb_pick(float x, float y, int want, int (*keep)(float x, float y), int **ids, float *radius_out);
#endif
