/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MA_H
#define MA_H
#include "lvgl/lvgl.h"
enum { MA_OFF, MA_CONNECTING, MA_READY, MA_PLAYING, MA_ERROR, MA_WAITING };
/* what Music Assistant last said, read from the helper on every call (main thread) */
typedef struct {
    int state;                       /* MA_... */
    int wifi, paired;
    int shown;                       /* Music and the cover are Music Assistant's now, not the Disc's own song */
    const char *server, *msg, *title, *artist;
    long dur, pos;                   /* ms */
} ma_view_t;
const ma_view_t *ma_view(void);
void ma_create(lv_obj_t *root);      /* SCR_MA (ma_screen.c) */
void ma_entering(void);
void ma_start_tick(void);
void ma_refresh(void);
int  ma_is_on(void);
int  ma_playing(void);           /* Music Assistant is playing (keeps the Disc awake) */
void ma_set_on(int on);
void ma_edit_server(void);
void ma_edit_name(void);
void ma_settings_load(void);
void ma_unpaired_changed(void);     /* Settings: Allow Unpaired switched */
void ma_pair_code(void);
void ma_show_token(void);            /* Settings: the Pairing PSK token as a QR code */
int  ma_token_close(void);           /* 1 if it was open */
void ma_forget_servers(void);        /* Settings: drop every pairing (asks first) */
int  ma_pairing_shown(void);         /* a pairing code is on screen: keep it lit */
void ma_restart(void);               /* new settings: restart the helper if it runs */
void ma_delay_changed(void);         /* Sync Delay moved: restart once it settles */
void ma_mode_leaving(void);          /* another working mode was picked */
int  ma_controls(void);              /* Music's buttons go to Music Assistant */
void ma_yield(void);                 /* discfw: a local song is about to play; returns once the output is free */
void ma_send(const char *cmd);       /* toggle | play | pause | next | previous | seek <ms> */
int  ma_seek(long ms);
/* the Disc's own sound to Music Assistant (ma_send.c). Receiving and sending exclude each other: switching one on ends the other. */
int  ma_send_supported(void);        /* 0 hides everything about it */
int  ma_send_is_on(void);
void ma_send_set_on(int on);
void ma_send_tick(void);             /* follows a change of the output */
void ma_send_volume_seen(void);      /* discsys reported a level or an output; on its link's thread */
int  ma_send_state(char *who, int cap);   /* 0 off, 1 connecting, 2 ready, nobody listens, 3 sending, 4 error, 5 not allowed yet;
                                           * who: the reason (4), else empty; for the main thread */
int  ma_send_unlimited(void);        /* Max Volume doesn't count now */
void ma_send_boot(void);
void ma_helper(int run);             /* start or stop the helper, for ma_send.c */
int  ma_helper_state(char *why, int cap);
void ma_boot(void);                  /* start it again after boot if it was on */
void ma_test_state(int s);           /* host renders: 0 off, 1 connecting, 2 ready, 3 playing, 4 error */
extern char g_ma_server_lbl[48], g_ma_name_lbl[48], g_ma_pairs_lbl[24];
#endif
