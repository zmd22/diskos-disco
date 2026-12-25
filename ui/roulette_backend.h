/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Album Roulette: which albums are on the wheel, and their covers (roulette_backend.c). */
#pragma once
#include <stdatomic.h>
#include <stdint.h>
#define WHEEL_MAX 37                /* pockets of a full wheel */
#define DRAW_MAX (WHEEL_MAX * 4)    /* albums drawn from the library for one visit */
#define MIN_TRACKS 4
#define COVER 224                   /* the cover in the middle, RGB565 */
#define TILE_W 32                   /* its picture in a pocket: upright, the top at the rim */
#define TILE_H 40
enum { POCKET_WAIT, POCKET_READY };
typedef uint16_t tile_t[TILE_W * TILE_H];
/* One visit. The UI thread and the worker each hold it; the last one to let go frees it, so leaving never waits for a
 * cover still being decoded, and coming back never waits for the visit before. */
typedef struct {
    int n;                          /* pockets with an album of their own, 1..WHEEL_MAX */
    int total;                      /* albums in the library that could have been drawn */
    atomic_int id[WHEEL_MAX];       /* the album: one of its songs */
    atomic_int state[WHEEL_MAX];    /* POCKET_* */
    tile_t *tile;                   /* WHEEL_MAX of them */
    uint16_t *front, *winner;       /* covers that belong to the UI thread: the one shown, and the winner's */
    struct roulette_work *work;     /* the worker's side */
} roulette_t;
roulette_t *roulette_open(const char **error);   /* NULL and why: no albums, no memory */
void roulette_close(roulette_t *r);
int  roulette_ready(const roulette_t *r);        /* pockets with their cover */
int  roulette_draw_winner(roulette_t *r);        /* the next album by chance; its pocket. Its cover follows */
int  roulette_winner_ready(roulette_t *r);       /* 1: r->winner is its cover */
void roulette_spinning(roulette_t *r, int on);   /* 1: only the covers asked for, no decoding on the side */
void roulette_want(roulette_t *r, int pocket);   /* this one in the middle, soon; the newest wish counts */
int  roulette_take(roulette_t *r);               /* its pocket once r->front is a new cover, else -1 */
extern atomic_int roulette_visits;               /* how many are in memory (tests) */
uint32_t random_below(uint32_t n);
