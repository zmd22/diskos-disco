/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Album Roulette, the game behind the vinyl landing page (SCR_ROULETTE_SPIN).
 *
 *   I feel lucky! -> up to 37 albums take their places on the wheel, each cover a pocket -> the ball runs against the
 *   turning wheel, the middle shows the album it passes -> it drops into a pocket, the wheel brings that one to the top.
 *   Play or a tap on the cover: the album plays in track order and its cover opens into Music.
 *   The arrows or a held cover: another spin. Back: the landing page.
 *
 * Which album wins is decided before the ball starts, with the same chance for every album in the library
 * (roulette_backend.c); the ball is only steered there. The drawing is roulette_table.c. Everything a visit needs, about
 * half a megabyte, is allocated when it starts and freed once the screen is out of sight. */
#include "roulette_backend.h"
#include "roulette_table.h"
#include "config.h"
#include "disco_home.h"
#include "musicdb.h"
#include "own_theme.h"
#include "screenmgr.h"
#include "screens.h"
#include "theme.h"
#include "theme_module.h"
#include "theme_kit.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { LEFT, FAILED, DEALING, SPINNING, LANDED, SHOWING, WINNER, REWINDING, OPENING };
enum { FRAME_MS = 33, REST_MS = 200, SPIN_MS = 6400, SHOW_MS = 750, REWIND_MS = 320, OPEN_MS = 420, DEAL_MS = 220, SWAP_MS = 110 };
#define WIN_Y 122                                    /* the winner's cover */
#define WIN_R 60
#define MID 180

static struct {
    int stage;
    uint32_t t0, opened, swapped;                    /* when the stage, the visit and the last cover began */
    roulette_t *r;
    table_t t;
    lv_timer_t *timer;
    lv_obj_t *root, *dealing, *count, *result, *title, *artist, *cover;
    uint32_t dealt[TABLE_POCKETS];                   /* when a pocket got its cover, 0 = not yet */
    int win, target;                                 /* the winner: its place in r, and the pocket the ball falls into */
    float turn0, turn1, rel0, rel1;                  /* wheel and ball at the start and at the end of a stage */
    int asked;                                       /* the pocket last wanted in the middle */
} S;

static float clamp01(float p) {
    return p < 0 ? 0 : p > 1 ? 1 : p;
}
static float smooth(float p) {                       /* no jerk at either end */
    p = clamp01(p);
    return p * p * p * (p * (p * 6 - 15) + 10);
}
static float bounce(float p) {                       /* falls, and hops twice */
    if (p < 0.5f) return 4 * p * p;
    if (p < 0.8f) return 1 - 0.36f * (1 - (p - 0.65f) * (p - 0.65f) / 0.0225f);
    if (p < 1) return 1 - 0.10f * (1 - (p - 0.9f) * (p - 0.9f) / 0.01f);
    return 1;
}
static float at(int ms) {
    return (float)lv_tick_elaps(S.t0) / (float)ms;
}
static void go(int stage, int period) {
    S.stage = stage;
    S.t0 = lv_tick_get();
    lv_timer_set_period(S.timer, (uint32_t)period);
}
static void opa(lv_obj_t *o, float p) {
    ot_show(o, p > 0);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) lv_obj_set_style_opa(lv_obj_get_child(o, (int32_t)i), (lv_opa_t)(255 * clamp01(p)), 0);
}

/* ---- pieces of a frame ---- */
/* covers that have come in since: 1 = one is still moving */
static int deal(int gently) {
    int moving = 0;
    for (int k = 0; k < S.t.pockets; k++) {
        pocket_t *p = &S.t.p[k];
        if (p->in == 255 || atomic_load(&S.r->state[k % S.r->n]) != POCKET_READY) continue;
        if (!S.dealt[k]) S.dealt[k] = lv_tick_get() | 1;
        float e = gently ? 1 : clamp01((float)lv_tick_elaps(S.dealt[k]) / DEAL_MS);
        p->in = (uint8_t)(255 * (1 - (1 - e) * (1 - e)));
        moving |= p->in < 255;
        float a = (S.t.turn + (float)k / (float)S.t.pockets) * 6.2831853f, m = (RIM_R + POCKET_R) / 2;
        table_dirty_disc(&S.t, MID + m * sinf(a), MID - m * cosf(a), 27);
    }
    return moving;
}
static void ball_to(float turns, float r, float tail) {
    float x, y;
    for (int i = 0; i < 2; i++) {                    /* where it was, and where it is now */
        for (int k = 0; k <= 4; k++) {
            float a = (S.t.ball - S.t.tail * k / 4) * 6.2831853f;
            x = MID + S.t.ball_r * sinf(a);
            y = MID - S.t.ball_r * cosf(a);
            table_dirty_disc(&S.t, x, y, BALL_R + (S.t.tail != 0 ? 5 : 0));
        }
        S.t.ball = turns;
        S.t.ball_r = r;
        S.t.tail = tail;
    }
}
static void cover_to(float y, float r) {
    float big = r > S.t.cr ? r : S.t.cr;
    table_dirty_disc(&S.t, S.t.cx, S.t.cy, S.t.cr);
    S.t.cx = MID;
    S.t.cy = y;
    S.t.cr = r;
    table_dirty_disc(&S.t, S.t.cx, S.t.cy, big);
}
static void show_cover(const uint16_t *px) {
    S.t.cover = px;
    table_dirty_disc(&S.t, S.t.cx, S.t.cy, S.t.cr);
}

/* ---- the stages ---- */
static void spin(void) {
    int n = S.t.pockets;
    S.win = roulette_draw_winner(S.r);
    S.target = S.win + S.r->n * (int)random_below((uint32_t)(n / S.r->n));
    roulette_spinning(S.r, 1);
    S.asked = -1;
    S.turn0 = S.t.turn;
    S.turn1 = S.turn0 + 0.75f + (float)random_below(1000) / 4000;
    S.rel0 = S.t.ball - S.t.turn;                    /* the ball, seen from the wheel, runs the other way */
    float slack = (float)(int)random_below(400) / 1000 - 0.2f;   /* not always the middle of the pocket */
    float end = ((float)S.target + slack) / (float)n;
    S.rel1 = end - 7 + ceilf(S.rel0 - end);
    ot_show(S.dealing, 0);
    opa(S.result, 0);
    go(SPINNING, FRAME_MS);
}
static void spinning(void) {
    float p = clamp01(at(SPIN_MS)), q = 1 - p, was = S.t.ball;
    float rel = S.rel1 + (S.rel0 - S.rel1) * q * q * q, turn = S.turn1 + (S.turn0 - S.turn1) * q * q;
    float tail = (rel + turn - was) * 1.6f;
    if (tail < -0.13f) tail = -0.13f;
    if (tail > -0.012f) tail = 0;
    S.t.turn = turn;
    S.t.ball = rel + turn;
    S.t.ball_r = TRACK_R + (POCKET_R - TRACK_R) * bounce(clamp01((p - 0.8f) / 0.2f));
    S.t.tail = tail;
    table_dirty_ring(&S.t);
    /* the middle: the album at the ball, as fast as they can be read */
    int n = S.t.pockets, k = (int)floorf(rel * (float)n + 0.5f) % n;
    if (k < 0) k += n;
    if (roulette_take(S.r) >= 0) show_cover(S.r->front);
    if (S.t.cover && S.t.cr < COVER / 2) cover_to(MID, fminf(COVER / 2, S.t.cr + 28));
    if (k == S.target && p > 0.6f && roulette_winner_ready(S.r)) {
        if (S.t.cover != S.r->winner) show_cover(S.r->winner);
    } else if (k != S.asked && lv_tick_elaps(S.swapped) >= SWAP_MS && atomic_load(&S.r->state[k % S.r->n]) == POCKET_READY) {
        roulette_want(S.r, k % S.r->n);
        S.asked = k;
        S.swapped = lv_tick_get();
    }
    if (p >= 1) go(LANDED, FRAME_MS);
}
/* the winner's name: as large as it fits, up to 2 steps smaller, then it runs through three times */
static void name(lv_obj_t *l, const char *s, const lv_font_t *f, int w, int scroll) {
    char up[MDB_STR * 2];
    if (blocks()) s = theme_upper(up, sizeof up, s);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    for (int i = 0;; i++) {
        lv_point_t z;
        const lv_font_t *next = theme_font_smaller(f);
        lv_text_get_size(&z, s, f, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        if (z.x <= w || i == 2 || !next || next == f) break;
        f = next;
    }
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_size(l, w, lv_font_get_line_height(f));
    lv_label_set_text(l, s);
    if (scroll) lv_obj_set_style_anim(l, disco_scroll5(), 0);
    lv_label_set_long_mode(l, scroll ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
}
static void landed(void) {
    if (!roulette_winner_ready(S.r) || at(160) < 1) return;
    if (S.t.cover != S.r->winner) show_cover(S.r->winner);
    if (S.t.cr < COVER / 2) {
        cover_to(MID, fminf(COVER / 2, S.t.cr + 28));
        return;
    }
    const mdb_row_t *s = mdb_song_by_id(atomic_load(&S.r->id[S.win]));
    name(S.title, s ? s->album : "", TF(USER_20), 224, 1);
    name(S.artist, s && s->artist_group[0] ? s->artist_group : "Unknown artist", TF(USER_16), 196, 0);
    lv_obj_align(S.title, LV_ALIGN_TOP_MID, 0, 201 - lv_obj_get_style_height(S.title, 0) / 2);
    lv_obj_align(S.artist, LV_ALIGN_TOP_MID, 0, 227 - lv_obj_get_style_height(S.artist, 0) / 2);
    S.turn0 = S.t.turn;
    S.turn1 = S.turn0 + table_wrap(-(S.turn0 + (float)S.target / (float)S.t.pockets));   /* the short way to the top */
    S.rel0 = table_wrap(S.t.ball - S.t.turn - (float)S.target / (float)S.t.pockets);     /* and the ball to the middle of its pocket */
    S.t.lifted = S.target;
    go(SHOWING, FRAME_MS);
}
/* dimmed: how far the winner stands out, 0..1; light: a flash running round the ring from the winner, 0..1 or -1 */
static void ring_light(float dimmed, float light) {
    int n = S.t.pockets;
    for (int k = 0; k < n; k++) {
        pocket_t *p = &S.t.p[k];
        float d = fabsf(table_wrap((float)(k - S.target) / (float)n)) * 2;    /* 0 at the winner .. 1 across from it */
        float past = light < 0 ? 1 : light * 1.5f - d, glow = light < 0 || past < 0 || past > 0.4f ? 0 : sinf(past / 0.4f * 3.1415927f);
        p->glow = (uint8_t)(150 * glow);
        p->dim = k == S.target ? 0 : (uint8_t)(174 * dimmed * clamp01(past / 0.35f));
    }
}
static void showing(void) {
    float p = clamp01(at(SHOW_MS)), e = smooth(p);
    S.t.turn = S.turn0 + (S.turn1 - S.turn0) * e;
    S.t.ball = S.t.turn + (float)S.target / (float)S.t.pockets + S.rel0 * (1 - e);
    S.t.ball_r = POCKET_R;
    S.t.lift = 4 * e;
    ring_light(1, p < 1 ? p : -1);
    table_dirty_ring(&S.t);
    cover_to(MID + (WIN_Y - MID) * e, COVER / 2 + (WIN_R - COVER / 2) * e);
    float in = clamp01((p - 0.55f) / 0.45f);
    opa(S.result, in);
    lv_obj_set_style_translate_y(S.result, (int)(14 * (1 - smooth(in))), 0);
    if (p < 1) return;
    S.t.turn = table_wrap(S.t.turn);
    S.t.ball = table_wrap(S.t.ball);
    roulette_spinning(S.r, 0);                       /* the pockets still empty fill up now */
    go(WINNER, REST_MS);
}
static void again(void) {
    if (S.stage != WINNER) return;
    uint16_t *t = S.r->front;                        /* the next winner's cover is written over this one's */
    S.r->front = S.r->winner;
    S.r->winner = t;
    S.t.cover = S.r->front;
    opa(S.result, 0);
    S.t.lifted = -1;
    go(REWINDING, FRAME_MS);
}
static void rewinding(void) {
    float p = clamp01(at(REWIND_MS)), e = smooth(p);
    ring_light(1 - e, -1);
    cover_to(WIN_Y + (MID - WIN_Y) * e, WIN_R + (COVER / 2 - WIN_R) * e);
    S.t.ball_r = POCKET_R + (TRACK_R - POCKET_R) * e;
    table_dirty_ring(&S.t);
    if (p >= 1) spin();
}
/* The winner, in track order. ui_play_plan says so itself when it can't. */
static int play_winner(void) {
    const mdb_row_t *s = mdb_song_by_id(atomic_load(&S.r->id[S.win]));
    mdb_plan_t plan;
    if (!s || !mdb_scope_album_plan(MDB_SCOPE_OWNER, s->artist_group, s->album, &plan)) {
        ui_toast("That album is gone. Spin again.");
        return 0;
    }
    cfg_set_int("work_mode", 0);
    ui_set_workmode(0);                              /* in order, as an album should */
    int ok = plan.count > 0 && ui_play_plan(&plan, plan.ids[0]);
    mdb_plan_free(&plan);
    return ok;
}
static void play(void) {
    if (S.stage != WINNER || !play_winner()) return;
    opa(S.result, 0);
    S.t.ball_on = 0;
    go(OPENING, FRAME_MS);
}
static void left(void) {
    S.stage = LEFT;                                  /* the timer lets go of the memory once the screen is out of sight */
    if (S.title) lv_label_set_long_mode(S.title, LV_LABEL_LONG_CLIP);
    lv_timer_set_period(S.timer, 100);
}
static void opening(void) {
    float p = clamp01(at(OPEN_MS)), e = smooth(p);
    S.t.cover_fade = (int)(256 * smooth((p - 0.45f) / 0.55f));
    cover_to(WIN_Y + (MID - WIN_Y) * e, WIN_R + (186 - WIN_R) * e);
    if (p < 1) return;
    left();
    screen_skip_anim_once();
    screen_show(SCR_NOWPLAYING);
}
static void dealing(void) {
    int ready = roulette_ready(S.r), all = S.r->n, ms = (int)lv_tick_elaps(S.opened);
    int moving = deal(0);
    ball_to(-(float)(ms % 2600) / 2600, TRACK_R, -0.05f);
    char s[32];
    snprintf(s, sizeof s, "%d of %d", ready, all);
    ot_put(S.count, s);
    /* a slow card or large covers: start with what is there, the rest comes while the ball is still */
    if (!moving && ms > 1400 && (ready == all || (ms > 5000 && ready * 3 >= all * 2) || (ms > 10000 && ready * 3 >= all) || (ms > 16000 && ready))) spin();
}
static void release(void) {
    table_release(&S.t);
    if (S.t.obj) lv_obj_invalidate(S.t.obj);
    roulette_close(S.r);
    S.r = NULL;
}
static void tick(lv_timer_t *t) {
    (void)t;
    if (S.stage != LEFT && screen_current() != SCR_ROULETTE_SPIN) left();
    switch (S.stage) {
    case LEFT:                                       /* the screen can still be sliding out */
        if (!lv_obj_has_flag(S.root, LV_OBJ_FLAG_HIDDEN)) return;
        release();
        lv_timer_pause(S.timer);
        break;
    case DEALING: dealing(); break;
    case SPINNING: spinning(); break;
    case LANDED: landed(); break;
    case SHOWING: showing(); break;
    case WINNER: deal(1); break;
    case REWINDING: rewinding(); break;
    case OPENING: opening(); break;
    default: break;
    }
}

/* ---- the screen ---- */
static void cover_cb(lv_event_t *e) {                /* SHORT_CLICKED: letting go after a hold must not play */
    if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) play();
    else if (lv_event_get_code(e) == LV_EVENT_LONG_PRESSED) again();
}
static void play_cb(lv_event_t *e) {
    (void)e;
    play();
}
static void again_cb(lv_event_t *e) {
    (void)e;
    again();
}
static void back_cb(lv_event_t *e) {
    (void)e;
    screen_back();
}
static lv_obj_t *button(lv_obj_t *p, const char *text, int x, int y, int w, int h, int main, lv_event_cb_t cb) {
    lv_obj_t *b = lv_button_create(p);
    lv_obj_remove_style_all(b);
    lv_obj_set_pos(b, x, y);
    lv_obj_set_size(b, w, h);
    lv_obj_set_ext_click_area(b, 4);
    lv_obj_set_style_radius(b, blocks() ? 0 : h / 2, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(b, main ? TC(ACCENT_PRIMARY) : TC(SURFACE_RAISED), 0);
    lv_obj_set_style_bg_color(b, main ? TC(PRIMARY_PRESSED) : TC(SURFACE_PRESSED), LV_STATE_PRESSED);
    if (!main) {
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, TC(BORDER), 0);
    }
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    kit_bare(b);                                     /* filled in every theme: it lies on the wheel */
    lv_obj_t *l = ot_text(b, text, main ? TF(UI_18) : theme_font_default(THEME_FONT_UI_20));   /* its arrows sit in the middle */
    lv_obj_set_style_text_color(l, main ? theme_on_color(TC(ACCENT_PRIMARY)) : TC(TEXT_PRIMARY), 0);
    lv_obj_center(l);
    return b;
}
static lv_obj_t *line(lv_obj_t *p, int y, int w, const char *s, const lv_font_t *f, lv_color_t c) {
    lv_obj_t *l = ot_text(p, s, f);
    lv_obj_set_style_text_color(l, c, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(l, w);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, y);
    return l;
}
void roulette_spin_create(lv_obj_t *root) {
    S.root = root;
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
}
/* made anew for each visit, so it always wears the current theme */
static void build(void) {
    lv_obj_clean(S.root);
    lv_obj_set_style_bg_color(S.root, TC(CANVAS), 0);
    kit_keep(S.root);
    if (!table_create(&S.t, S.root)) return;
    char up[64];
    S.dealing = ot_plain(S.root, 0, 0, 360, 360);
    const char *head = "Laying out\nyour albums";
    lv_obj_t *l = line(S.dealing, 0, 220, blocks() ? theme_upper(up, sizeof up, head) : head, TF(UI_24), TC(TEXT_PRIMARY));
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -18);
    S.count = line(S.dealing, 214, 200, "", TF(UI_16), TC(TEXT_SECONDARY));
    S.result = ot_plain(S.root, 0, 0, 360, 360);
    S.cover = ot_plain(S.result, MID - WIN_R, WIN_Y - WIN_R, 2 * WIN_R, 2 * WIN_R);
    lv_obj_add_flag(S.cover, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(S.cover, cover_cb, LV_EVENT_SHORT_CLICKED, NULL);
    lv_obj_add_event_cb(S.cover, cover_cb, LV_EVENT_LONG_PRESSED, NULL);
    S.title = line(S.result, 190, 224, "", TF(USER_20), TC(TEXT_PRIMARY));
    S.artist = line(S.result, 217, 196, "", TF(USER_16), TC(TEXT_SECONDARY));
    button(S.result, blocks() ? "PLAY" : "Play", 103, 246, 104, 42, 1, play_cb);
    button(S.result, LV_SYMBOL_REFRESH, 215, 246, 42, 42, 0, again_cb);
    ot_show(S.result, 0);
}
static void failed(const char *why) {
    lv_obj_t *l = line(S.root, 0, 270, why, TF(UI_18), TC(TEXT_PRIMARY));
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -30);
    button(S.root, "Back", 128, 220, 104, 42, 1, back_cb);
    if (S.dealing) ot_show(S.dealing, 0);
}
void roulette_spin_open(void) {
    const char *why;
    screen_need(SCR_ROULETTE_SPIN);
    release();                                       /* the visit before, if it was still sliding out */
    S.dealing = S.count = S.result = S.title = S.artist = S.cover = NULL;
    memset(S.dealt, 0, sizeof S.dealt);
    if (!S.timer) S.timer = lv_timer_create(tick, FRAME_MS, NULL);
    lv_timer_resume(S.timer);
    build();
    S.opened = lv_tick_get();
    S.r = roulette_open(&why);
    if (S.r && S.t.arc) {
        S.t.tile = (const tile_t *)S.r->tile;
        S.t.albums = S.r->n;
        S.t.pockets = S.r->n * ((23 + S.r->n) / S.r->n);   /* a small library goes round more than once */
        S.t.ball_on = 1;
        S.t.cx = S.t.cy = MID;
        go(DEALING, FRAME_MS);
    } else {
        if (S.r) why = "Not enough memory.\nTry again in a moment.";
        release();
        failed(why);
        go(FAILED, REST_MS);
    }
    screen_show(SCR_ROULETTE_SPIN);
}
