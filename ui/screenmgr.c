/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "simple_theme.h"
#include "onboarding.h"
#include "azjump.h"
#include "discshelf.h"
#include "zune_dial.h"
#include "null_theme.h"
#include "lvgl/src/indev/lv_indev_private.h"   /* long_pr_sent: was the press that sent this click a long press? */
#include "screens.h"
#include "npshade.h"
#include "quicksettings.h"
#include "ma.h"
#include "theme_kit.h"
#include "theme.h"
#include "folderbrowser.h"
#include "books.h"
#include "anim.h"
#include "config.h"
#include "disco.h"
#include "fb_pan.h"
#include "main.h"
#include "screenmgr.h"
#include "search.h"
#include <unistd.h>

#define SCR_W 360

static lv_obj_t *s_roots[SCR_COUNT];
static lv_obj_t *s_scrim;        /* depth overlay dimming the screen beneath the moving panel */
static int s_current = SCR_HOME;
static int s_popping;
static int s_stack[16];
static int s_sp = 0;
#define PUSH_MS (th_simple()?180:th_null()?200:th_zune()?200:300) //   /* entrance (cubic ease-out: covers distance fast, settles gently) */
#define POP_MS (th_simple()?140:th_null()?180:th_zune()?160:240) //   /* exit faster than entrance - a premium-motion reflex */
static int s_anim = 1;   /* slide transitions; disabled by /usr/data/anim_off */
static int s_skip;       /* the next change shows at once: the caller animates it itself (Disco immersive) */

static lv_obj_t *screen_make_root(lv_obj_t *parent)
{
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(root, 0, 0);
    lv_obj_set_style_bg_color(root, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    /* full black square; the physical round bezel masks the shape. Clipping to a
     * circle here just exposed the lighter screen behind at the corners. */
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    /* Slide is the only GPU-less-smooth transition (a blit, not a resample). Each root carries a
     * 1px leading-edge hairline so the sliding boundary reads as a card edge. */
    anim_panel_shadow(root);
    return root;
}

/* Reset a root to its rest state (x=0, full opacity, 100% scale) - used by the up-front cleanup and
 * the completion callbacks so a screen left mid-zoom by an interrupt is always normalized. */
static void root_rest(lv_obj_t *o)
{
    lv_obj_set_x(o, 0);
    lv_obj_set_style_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_transform_scale_x(o, 256, 0);
    lv_obj_set_style_transform_scale_y(o, 256, 0);
}


static void show_raw(int which)
{
    if (which < 0 || which >= SCR_COUNT) return;

    for (int i = 0; i < SCR_COUNT; i++) {
        if (s_roots[i]) lv_obj_add_flag(s_roots[i], LV_OBJ_FLAG_HIDDEN);
    }

    if (s_roots[which]) {
        lv_obj_clear_flag(s_roots[which], LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_roots[which]);
    }
}

/* hide + reset the depth scrim (transition finished or was interrupted). Delete any live scrim
 * fade first: with the anim-cap snap path a fade can still be alive here and would otherwise
 * rewrite the opacity back to 36 after this reset, breaking the hidden-rest invariant. */
static void scrim_off(void)
{
    if (s_scrim) {
        lv_anim_delete(s_scrim, NULL);
        lv_obj_add_flag(s_scrim, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(s_scrim, LV_OPA_TRANSP, 0);
    }
}

static void anim_done_hide(lv_anim_t *a)
{
    lv_obj_t *o = (lv_obj_t *)a->var;
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    root_rest(o);        /* it faded/scaled out - restore rest state for next time it's shown */
    scrim_off();
}

/* Forward-push completion: the incoming screen finished sliding in on top, so hide the screen it
 * now fully covers (tracked in s_push_hide). lv_anim_delete never fires a completed-cb, so an
 * interrupted push leaves the stale index unused until the next push overwrites it - and the
 * up-front straggler cleanup hides any covered root in that case. */
static int s_push_hide = -1;
static void anim_done_push(lv_anim_t *a)
{
    (void)a;
    int h = s_push_hide;
    s_push_hide = -1;
    if (h >= 0 && h < SCR_COUNT && s_roots[h]) {
        lv_obj_add_flag(s_roots[h], LV_OBJ_FLAG_HIDDEN);
        root_rest(s_roots[h]);
    }
    scrim_off();
}

/* Slide between screens. dir = +1 push (new from right), -1 pop (new from left). */
static void transition_core(int from, int to, int dir);
static void transition(int from, int to, int dir)
{
    if (from != to && npshade_active()) npshade_dismiss();   /* the Shade belongs to the screen it was pulled over (saver, Home...) */
    if (th_zune() && from != to) {
        zune_overlays_close();
        zsaver_set_visible(to == SCR_SAVER);
        quicksettings_zune_visible(to == SCR_QUICK && !ui_display_is_off());
    }
    if (from == SCR_NOWPLAYING && to != SCR_NOWPLAYING) ui_imm_control_cancel();
    if (to != SCR_NOWPLAYING && ui_np_fsart_active()) {            /* Immersive left open under Queue/Search/QS: once Back can't */
        int keep = 0;
        for (int i = 0; i < s_sp; i++) if (s_stack[i] == SCR_NOWPLAYING) keep = 1;   /* reach it any more, end it */
        if (!keep) ui_np_fsart_drop();
    }
    azjump_close_active();
    albumwall_visible(to == SCR_ALBUMWALL);
    crash_crumb(to);
    if (!th_disco_family() && !th_null()) disco_editor_back();
    if (th_null()) null_screen_leaving();
    if (th_null() && to == SCR_QUICK) {
        npmenu_close_transients();
        songmenu_close();
        fileops_close();
        ui_np_close_overlays();
        quicksettings_build();
        lv_obj_remove_flag(s_roots[to], LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_roots[to]);
        null_qs_slide(1);
        null_screen_entered(to);
        return;
    }
    if (th_null() && from == SCR_QUICK) {
        s_skip = 1;
        transition_core(from, to, dir);
        root_rest(s_roots[from]);
        lv_obj_remove_flag(s_roots[from], LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(s_roots[from]);
        null_qs_slide(0);
        null_screen_entered(to);
        return;
    }                             /* the crash recorder's trail of screens */
    if (th_disco_family()) disco_screen_entering(to);   /* picker visibility first: the lists curve around it */
    transition_core(from, to, dir);
    if (th_disco_family() || th_null()) onboarding_screen(to, 0);
    if (th_null()) null_screen_entered(to);
    if (th_disco_family()) disco_screen_entered(to, (to >= 0 && to < SCR_COUNT) ? s_roots[to] : NULL);   /* backdrop, glass, picker on top */
}
static void transition_core(int from, int to, int dir)
{
    lv_obj_t *nw = (to >= 0 && to < SCR_COUNT) ? s_roots[to] : NULL;
    lv_obj_t *od = (from >= 0 && from < SCR_COUNT) ? s_roots[from] : NULL;

    /* Any screen change dismisses transient lv_layer_top popups (e.g. the duplicate-add
     * confirm dialog) so they can't survive onto another screen and act on stale state. */
    npmenu_close_transients();
    songmenu_close();
    fileops_close();
    eqcustom_pad_close();   /* hold menu, its confirms and the EQ number pad too */
    ui_np_close_overlays();   /* dismiss the sleep-timer popover so it can't float onto another screen */

    /* Re-sync screens built once, on every entry incl. back-navigation (screen_back also
     * routes through here - screen_show alone missed the back case, leaving stale labels
     * e.g. after editing Custom EQ / a setting detail page). */
    if (to == SCR_SETTINGS) settings_refresh_list();
    else if (to == SCR_SEARCH) {
        search_zune_enter();
    }
    else if (to == SCR_SETLIST) setlist_refresh();          /* one category's rows, rebuilt per entry */
    else if (to == SCR_SETTING_DETAIL) setting_detail_refresh();  /* stay live if changed elsewhere (e.g. drawer EQ) */
    else if (to == SCR_QSCONFIG) qsconfig_refresh();        /* tile picker, rebuilt per entry */
    else if (to == SCR_QUICK) quicksettings_build();        /* drawer rebuilt from config on every open */
    else if (to == SCR_EQ) eqpreset_refresh();
    else if (to == SCR_EQ_EDITOR) eqcustom_refresh();              /* re-resolve edited USER slot */
    else if (to == SCR_ALBUMWALL) albumwall_refresh();      /* cover-flow album browser */
    else if (to == SCR_USAGE) usage_refresh();              /* battery & usage dial */
    else if (to == SCR_QUEUE) queue_refresh();              /* the up-next queue */
    else if (to == SCR_MODEINFO) modeinfo_refresh();         /* the active working mode */
    else if (to == SCR_MA) ma_refresh();                     /* Music Assistant */
    else if (to == SCR_SCCONFIG) shortcuts_config_refresh();   /* Settings > Display > Shortcuts */
    else if (to == SCR_NPMENU) npmenu_refresh_art();        /* the cover in the menu's hub */
    else if (to == SCR_TUNE)  tune_refresh();
    else if (to == SCR_UPNEXT) upnext_refresh();   /* the live queue, read on every entry */
    else if (to == SCR_DATETIME) datetime_refresh();   /* starts from the current time on every entry */
    else if (to == SCR_NPHUB) nphub_refresh();   /* book-aware hub (Chapters for audiobooks) */
    else if (to == SCR_SAVER) saver_show_sync();
    else if (to == SCR_NOWPLAYING) ui_np_rescroll();   /* long titles scroll a while, then settle */
    else if (to == SCR_PLVIEW) plview_refresh();   /* fresh song list every entry (no stale tap positions) */
    else if (to == SCR_LIBRARY) library_refresh(); /* pick up playlists created (NP New Playlist) or imported
                                                    * (Settings) elsewhere, without needing a restart */

    kit_pass(nw);   /* the active theme styles anything new on the incoming screen (no-op for Default) */
    if (th_zune()) zune_status_entering(to);
    if (th_zune() && (to == SCR_STATS || to == SCR_LASTFM || to == SCR_APPS || to == SCR_ROULETTE || to == SCR_APPLAND || to == SCR_APPSHELF
                     || to == SCR_SPHERE || to == SCR_ROULETTE_SPIN || to == SCR_MA || to == SCR_TUNE || to == SCR_APPPICK || to == SCR_SCCONFIG
                     || to == SCR_QSCONFIG || to == SCR_DEBUG || to == SCR_CHAPTERS)) {
        zune_retype(nw);          /* stock screens without a Zune layout: at least the Zune type */
    }

    /* Cancel any in-flight animation on both screens + reset their offset up front, so a
     * stale anim_done_hide from a prior fast transition can't fire later and hide the new
     * current screen. Covers every path below incl. show_raw and the NP/hub special case. */
    if (nw) {
        lv_anim_delete(nw, NULL);
        root_rest(nw);
    }
    if (od) {
        lv_anim_delete(od, NULL);
        root_rest(od);
    }

    /* Also normalize any OTHER root a prior interrupted transition left mid-flight (e.g. a screen
     * still scaling/fading on top): delete its anim, hide it, restore rest state. Runs before every
     * path below so a stray root can never linger over - or steal input from - the new screen. */
    for (int i = 0; i < SCR_COUNT; i++) {
        if (i == to || i == from || !s_roots[i]) continue;
        lv_anim_delete(s_roots[i], NULL);
        lv_obj_add_flag(s_roots[i], LV_OBJ_FLAG_HIDDEN);
        root_rest(s_roots[i]);
        if (i == SCR_PLVIEW) plview_release();       /* fully hidden now: drop its song details (rebuilt on entry) */
    }
    if (s_scrim) {
        lv_anim_delete(s_scrim, NULL);
        scrim_off();
    }   /* scrim unused by zoom; keep clear */

    if (s_skip) {
        s_skip = 0;
        show_raw(to);
        return;
    }
    if (!nw || to == from || !s_anim) {
        show_raw(to);
        return;
    }
    /* Full-screen overlays (screensaver, quick-settings pulldown) are takeovers, not hierarchical
     * navigation - show/hide instantly. */
    if (to == SCR_SAVER || from == SCR_SAVER) {
        show_raw(to);
        return;
    }
    if (to == SCR_QUICK || from == SCR_QUICK) {
        show_raw(to);
        return;
    }

    if (th_simple() && fbpan_glide(dir > 0 ? FBPAN_PUSH : FBPAN_POP, 0, 0, dir > 0 ? 130 : 100)) {
        show_raw(to);                               /* the same slide, moved as finished pictures (fb_pan.c) */
        return;
    }
    if (th_zune() && fbpan_glide(dir > 0 ? FBPAN_PUSH : FBPAN_POP, 0, -1, dir > 0 ? PUSH_MS : POP_MS)) {
        show_raw(to);                               /* likewise; Zune never dims the covered screen */
        return;
    }
    /* ---- UNIFIED push/pop - one motion language for the whole UI ----------------------------
     * The top screen SLIDES horizontally over a STATIC screen beneath (a blit - the only smooth
     * motion on this GPU-less renderer; scale/zoom resamples and stutters). Leading-edge hairline
     * + a subtle depth scrim on the covered screen. Only one screen moves, so the heavy scene
     * underneath (NP arc / Home's blurred art) is never re-rendered mid-slide. Expo-out easing;
     * exit faster than entrance. Forward: new screen in from the right. Back: current out to the
     * right, revealing the previous. */
    if (dir > 0) {                                  /* FORWARD: `nw` slides in over static `od` */
        if (od) {
            lv_obj_set_x(od, 0);
            lv_obj_clear_flag(od, LV_OBJ_FLAG_HIDDEN);
        }
        if (s_scrim && od && !th_zune()) {          /* dim the covered screen: recedes into depth (Zune: pure black already -
                                                     * a fading scrim there only repaints the whole covered screen every frame) */
            lv_obj_set_style_opa(s_scrim, LV_OPA_TRANSP, 0);
            lv_obj_clear_flag(s_scrim, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_scrim);        /* scrim above od, below nw */
            anim_scrim_fade(s_scrim, 1, PUSH_MS);
        }
        lv_obj_set_x(nw, SCR_W);
        lv_obj_clear_flag(nw, LV_OBJ_FLAG_HIDDEN);
        lv_obj_move_foreground(nw);                 /* incoming on top: gets input */
        s_push_hide = (od && from != to) ? from : -1;   /* hide the covered screen when the slide ends */
        anim_page_slide(nw, SCR_W, 0, PUSH_MS, anim_done_push);
    } else {                                        /* BACK: `od` slides out, revealing static `nw` */
        lv_obj_set_x(nw, 0);
        lv_obj_clear_flag(nw, LV_OBJ_FLAG_HIDDEN);
        if (s_scrim && !th_zune()) {                /* revealed screen lifts out of depth */
            lv_obj_set_style_opa(s_scrim, 36, 0);
            lv_obj_clear_flag(s_scrim, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(s_scrim);        /* scrim above nw, below od */
            anim_scrim_fade(s_scrim, 0, POP_MS);
        }
        if (od) {
            lv_obj_set_x(od, 0);
            lv_obj_clear_flag(od, LV_OBJ_FLAG_HIDDEN);
            lv_obj_move_foreground(od);             /* outgoing on top slides away to the right */
            anim_page_slide(od, 0, SCR_W, POP_MS, anim_done_hide);
        } else {
            lv_obj_move_foreground(nw);
        }
    }
}

void screen_show(int which)
{
    if (which < 0 || which >= SCR_COUNT) return;
    /* A copy owns Shelf's UI/SD lifetime. Only temporary system overlays may leave it. */
    if (discshelf_navigation_locked() && which != SCR_SHELF && which != SCR_SAVER && which != SCR_QUICK) return;
    if ((th_disco_family() || th_null()) && which == SCR_NOWPLAYING && !disco_np_wanted()) {
        screen_home();
        return;
    }   /* Disco/Null: ordinary playback routes to Music; only explicit Immersive enters the shared NP root. */
    int from = s_current;
    if (which == SCR_HOME) s_sp = 0;   /* Home is the root: reaching it any way (swipe up, the QS cover, the Shade) drops the
                                        * history, as screen_home() does - Back on Home must not reopen what was left */
    else if (which != s_current) {
        int cap = (int)(sizeof(s_stack)/sizeof(s_stack[0]));
        if (s_sp >= cap) {            /* full: keep the root (s_stack[0]) so Back still
                                       * reaches Home; drop the 2nd-oldest instead */
            for (int i = 2; i < cap; i++) s_stack[i-1] = s_stack[i];
            s_sp = cap - 1;
        }
        s_stack[s_sp++] = s_current;
    }
    s_current = which;
    transition(from, which, +1);
}

/* 1 while handling a click whose press was held past the long-press time (LVGL still sends CLICKED on release). */
int screen_press_was_long(void)
{
    lv_indev_t *i = lv_indev_active();
    return i && i->long_pr_sent;
}

/* Straight to Home, dropping the whole back stack. */
void screen_home(void)
{
    if (discshelf_navigation_locked()) return;
    if (th_zune()) zhome_focus_now_playing();
    if (s_current == SCR_HOME) {
        s_sp = 0;
        return;
    }
    int from = s_current;
    s_sp = 0;
    s_current = SCR_HOME;
    transition(from, SCR_HOME, -1);
}

/* Pop the nav stack (swipe / back gesture). Home is the root: no-op.
 * A long press on any back control (header arrow, orbit hub, ...) goes straight Home instead: every such control
 * ends up here from its CLICKED handler, after its own clean-up has run. Swipes and timers call this outside an
 * input event, so they always step back one screen. */
void screen_back(void)
{
    /* Before long-press Home and other generic handlers: never tear down an active copy. */
    if (s_current == SCR_SHELF && discshelf_navigation_locked()) {
        discshelf_back_consumed();
        return;
    }
    if (th_zune() && zune_overlay_back()) return;
    if (azjump_close_active()) return;
    if (th_simple() && simple_nav_is_open()) {
        simple_nav_open(0);
        return;
    }
    if (disco_editor_back()) return;
    if (disco_track_overlay_visible()) {
        dhome_overlay_close();
        return;
    }
    if (s_current != SCR_SAVER && screen_press_was_long()) {
        screen_home();
        return;
    }
    if (s_current == SCR_SEARCH && (search_back_consumed() || search_back_to_landing())) return;   /* results page -> back to the keyboard */
    if (s_current == SCR_SETLIST && settings_back_consumed()) return;
    if (s_current == SCR_STATS && stats_back_consumed()) return;
    if (s_current == SCR_SHELF && discshelf_back_consumed()) return;
    if (s_current == SCR_SPHERE && sphere_ui_back_consumed()) return;   /* SongSphere: up one page */          /* Stats: Wrapped / top 15 -> the list */   /* Disco Options -> Display */
    if (s_sp <= 0) return;
    int from = s_current;
    int prev = s_stack[--s_sp];
    if (prev == SCR_ROULETTE_SPIN && s_sp > 0) prev = s_stack[--s_sp];   /* a finished spin: back to its landing page */
    s_current = prev;
    s_popping = 1;
    transition(from, prev, -1);
    s_popping = 0;
}
/* A back swipe here would do nothing: Home at the bottom of the history with nothing open on top of it (the Squash
 * launcher and Disco's track overlay close on Back). The back-swipe arrow stays hidden then, in every theme. */
int screen_back_leads_nowhere(void) {
    if (s_current != SCR_HOME || s_sp > 0) return 0;
    if (th_simple() && simple_nav_is_open()) return 0;
    if (disco_track_overlay_visible()) return 0;
    return 1;
}
int screen_popping(void) {
    return s_popping;
}   /* 1 inside screen_back's transition (Disco: Search keeps its results) */

lv_obj_t *screen_get_root(int which)
{
    if (which < 0 || which >= SCR_COUNT) return NULL;
    return s_roots[which];
}

int screen_current(void) {
    return s_current;
}

/* fork (Disco menu picker): jump to a section's top screen. The back stack becomes Music -> section, so Back (and a
 * hold on the picker) always lands on Music. dir: +1 slides in from the right, -1 from the left. */
void screen_section(int which, int dir)
{
    if (which < 0 || which >= SCR_COUNT) return;
    if (which == SCR_HOME) {
        screen_home();
        return;
    }
    int from = s_current;
    s_sp = 0;
    s_stack[s_sp++] = SCR_HOME;
    s_current = which;
    transition(from, which, dir < 0 ? -1 : +1);
}

void screens_init(void)
{
    if (s_roots[SCR_HOME]) {
        screen_show(SCR_HOME);
        return;
    }

    s_anim = simple_cfg_get_int("anim", 1);
    if (access("/usr/data/anim_off", 0) == 0) s_anim = 0;   /* legacy override */

    kit_install();                                   /* the theme's styling pass, before any screen is shown */
    lv_obj_t *parent = lv_screen_active();
    lv_obj_set_style_bg_color(parent, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    /* The screen container must not scroll: during a slide, the incoming screen sits off-screen
     * to the right (x=+360), which overflows the parent and makes LVGL draw a horizontal
     * scrollbar along the bottom that slides in with it. Fixed container -> no stray bar. */
    lv_obj_clear_flag(parent, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);

    s_roots[SCR_HOME] = screen_make_root(parent);
    s_roots[SCR_LIBRARY] = screen_make_root(parent);
    s_roots[SCR_NOWPLAYING] = screen_make_root(parent);
    s_roots[SCR_SETTINGS] = screen_make_root(parent);
    s_roots[SCR_SETTING_DETAIL] = screen_make_root(parent);
    s_roots[SCR_SEARCH] = screen_make_root(parent);
    s_roots[SCR_SAVER] = screen_make_root(parent);
    s_roots[SCR_QUICK] = screen_make_root(parent);
    s_roots[SCR_SONGINFO] = screen_make_root(parent);
    s_roots[SCR_NPMENU] = screen_make_root(parent);
    s_roots[SCR_TUNE] = screen_make_root(parent);
    s_roots[SCR_EQ] = screen_make_root(parent);
    s_roots[SCR_EQ_EDITOR] = screen_make_root(parent);
    s_roots[SCR_APPS] = screen_make_root(parent);
    s_roots[SCR_NPHUB] = screen_make_root(parent);
    s_roots[SCR_PLPICK] = screen_make_root(parent);
    s_roots[SCR_PLVIEW] = screen_make_root(parent);
    s_roots[SCR_WIFI] = screen_make_root(parent);
    s_roots[SCR_WIFI_INFO] = screen_make_root(parent);
    s_roots[SCR_BT] = screen_make_root(parent);
    s_roots[SCR_BT_INFO] = screen_make_root(parent);
    s_roots[SCR_WEATHER] = screen_make_root(parent);
    s_roots[SCR_LYRICS] = screen_make_root(parent);
    s_roots[SCR_COLORPICK] = screen_make_root(parent);
    s_roots[SCR_LASTFM] = screen_make_root(parent);
    s_roots[SCR_WORKMODE] = screen_make_root(parent);
    s_roots[SCR_DEBUG] = screen_make_root(parent);
    s_roots[SCR_FOLDER] = screen_make_root(parent);
    s_roots[SCR_BOOKS] = screen_make_root(parent);
    s_roots[SCR_CHAPTERS] = screen_make_root(parent);
    s_roots[SCR_SETLIST] = screen_make_root(parent);
    s_roots[SCR_QSCONFIG] = screen_make_root(parent);
    s_roots[SCR_ALBUMWALL] = screen_make_root(parent);
    s_roots[SCR_USAGE]     = screen_make_root(parent);
    s_roots[SCR_QUEUE]     = screen_make_root(parent);
    s_roots[SCR_SCCONFIG]  = screen_make_root(parent);
    s_roots[SCR_MODEINFO]  = screen_make_root(parent);
    s_roots[SCR_MA]        = screen_make_root(parent);
    s_roots[SCR_ROULETTE]  = screen_make_root(parent);
    s_roots[SCR_ROULETTE_SPIN] = screen_make_root(parent);
    s_roots[SCR_APPLAND]   = screen_make_root(parent);
    s_roots[SCR_STATS]     = screen_make_root(parent);
    s_roots[SCR_APPSHELF]  = screen_make_root(parent);
    s_roots[SCR_APPPICK]   = screen_make_root(parent);
    s_roots[SCR_SPHERE]    = screen_make_root(parent);
    s_roots[SCR_SHELF] = screen_make_root(parent);
    s_roots[SCR_RUNNER] = screen_make_root(parent);
    s_roots[SCR_UPNEXT] = screen_make_root(parent);
    s_roots[SCR_DATETIME] = screen_make_root(parent);

    /* depth scrim: a full-screen translucent-black overlay, created last so it sits above the
     * roots in sibling order; re-parented in z during a transition to dim the screen beneath the
     * moving panel. Hidden at rest. */
    s_scrim = lv_obj_create(parent);
    lv_obj_remove_style_all(s_scrim);
    lv_obj_set_size(s_scrim, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_scrim, 0, 0);
    lv_obj_set_style_bg_color(s_scrim, TC(CANVAS), 0);
    lv_obj_set_style_bg_opa(s_scrim, LV_OPA_COVER, 0);   /* object opacity (animated) gates visibility */
    lv_obj_set_style_opa(s_scrim, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(s_scrim, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(s_scrim, LV_OBJ_FLAG_HIDDEN);

    home_create(s_roots[SCR_HOME]);
    weather_app_create(s_roots[SCR_WEATHER]);
    lyrics_create(s_roots[SCR_LYRICS]);
    boot_step("home, weather, lyrics");
    library_create(s_roots[SCR_LIBRARY]);
    boot_step("library");
    ui_create(s_roots[SCR_NOWPLAYING]);
    boot_step("now playing");
    settings_create(s_roots[SCR_SETTINGS]);
    setting_detail_create(s_roots[SCR_SETTING_DETAIL]);
    setlist_create(s_roots[SCR_SETLIST]);
    qsconfig_create(s_roots[SCR_QSCONFIG]);
    albumwall_create(s_roots[SCR_ALBUMWALL]);
    usage_create(s_roots[SCR_USAGE]);
    queue_create(s_roots[SCR_QUEUE]);
    shortcuts_config_create(s_roots[SCR_SCCONFIG]);
    modeinfo_create(s_roots[SCR_MODEINFO]);
    ma_create(s_roots[SCR_MA]);
    roulette_create(s_roots[SCR_ROULETTE]);
    roulette_spin_create(s_roots[SCR_ROULETTE_SPIN]);
    applanding_create(s_roots[SCR_APPLAND]);
    stats_create(s_roots[SCR_STATS]);
    appshelf_create(s_roots[SCR_APPSHELF]);
    appshelf_pick_create(s_roots[SCR_APPPICK]);
    sphere_ui_create(s_roots[SCR_SPHERE]);
    discshelf_create(s_roots[SCR_SHELF]);
    runner_create(s_roots[SCR_RUNNER]);
    boot_step("settings, apps");
    search_create(s_roots[SCR_SEARCH]);
    saver_create(s_roots[SCR_SAVER]);
    quicksettings_create(s_roots[SCR_QUICK]);
    songinfo_create(s_roots[SCR_SONGINFO]);
    npmenu_create(s_roots[SCR_NPMENU]);
    tune_create(s_roots[SCR_TUNE]);
    eqpreset_create(s_roots[SCR_EQ]);
    eqcustom_create(s_roots[SCR_EQ_EDITOR]);
    colorpick_create(s_roots[SCR_COLORPICK]);
    modes_create(s_roots[SCR_WORKMODE]);
    debug_create(s_roots[SCR_DEBUG]);
    folderbrowser_create(s_roots[SCR_FOLDER]);
    books_create(s_roots[SCR_BOOKS]);
    chapters_create(s_roots[SCR_CHAPTERS]);
    upnext_create(s_roots[SCR_UPNEXT]);
    datetime_create(s_roots[SCR_DATETIME]);
    apps_create(s_roots[SCR_APPS]);
    nphub_create(s_roots[SCR_NPHUB]);
    plpick_create(s_roots[SCR_PLPICK]);
    plview_create(s_roots[SCR_PLVIEW]);
    wifi_create(s_roots[SCR_WIFI]);
    wifi_info_create(s_roots[SCR_WIFI_INFO]);
    bt_create(s_roots[SCR_BT]);
    bt_info_create(s_roots[SCR_BT_INFO]);
    lastfm_create(s_roots[SCR_LASTFM]);
    fbpan_glide_enable(th_simple() || th_zune());
    if (th_null()) null_init(parent);
    if (th_disco_family()) disco_init(parent);   /* the cover backdrops, the sheen and the menu picker */

    screen_show(SCR_HOME);
}

void screen_set_anim(int on) {
    s_anim = on ? 1 : 0;
}

int  screen_get_anim(void) {
    return s_anim;
}
void screen_skip_anim_once(void) {
    s_skip = 1;
}
