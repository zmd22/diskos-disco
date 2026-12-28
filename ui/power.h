/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Idle power-off, the sleep timer and a shutdown that is safe for the SD card.
 *
 * discfw switches the Disc off, but it knows nothing of what Disco is writing: a library scan, covers, listening stats,
 * downloads. FiiO's idle power-off cost a card its data that way (2026-09-21). So Disco has its own idle timer (discfw's
 * is off, OWNED[] in discfw.c), closes its writers and syncs the card first, and only then asks discfw to power off. */
#ifndef DISKOS_POWER_H
#define DISKOS_POWER_H
#include <stddef.h>
#include <stdint.h>

/* ---- option tables (pure) ---- */
#define POWER_IDLE_N 7
int  power_idle_secs(int idx);                      /* option index -> seconds (0 = off), -1 if out of range */
/* Temperature state from the fuel gauge's tenths of a degree: 0 normal, 1 too high (>= 55.1 C), 2 too low (< 0 C). */
int  power_temp_state(int tenths_c);
const char *power_temp_msg(int state);

/* ---- idle power-off, ---- */
/* Idle = not playing AND no touch/key input for limit_secs. Call often. Returns 1 exactly once per idle period, when the
 * period ends; `request` (power_shutdown_request in the product) is then called, and if it fails (-1) the period restarts
 * so it is tried again later. `last_input_ms` is a lv_tick timestamp of the latest touch or key. */
int  power_idle_tick(uint32_t now_ms, uint32_t limit_secs, int playing, uint32_t last_input_ms, int (*request)(void));
void power_idle_reset(void);
/* ---- sleep timer expiry decision (pure) ---- */
#define POWER_SLEEP_PAUSE 0
#define POWER_SLEEP_SHUTDOWN 1
typedef enum { PW_SLEEP_WAIT, PW_SLEEP_PAUSE, PW_SLEEP_DISARM, PW_SLEEP_SHUTDOWN } pw_sleep_act_t;
/* armed_ms 0 = not armed. `guarded` = a recent seek makes the play state unreliable: it only holds a PAUSE back (a pause is
 * a toggle), never a shutdown. A shutdown fires whether or not audio is playing. */
pw_sleep_act_t power_sleep_decide(uint32_t armed_ms, uint32_t elapsed_ms, int guarded, int playing, int action);

/* ---- SD-safe shutdown ---- */
/* PW_PROTECTED: discfw was told to power off and the Disc is still on. That can't be taken back and may still happen, so
 * the card stays CLOSED and every shutdown request is refused, until MPD has been restarted (then discfw isn't switching
 * off after all) or the Disc reboots. */
typedef enum { PW_OFF, PW_DRAIN, PW_SYNC, PW_HANDOFF, PW_PROTECTED } pw_phase_t;
typedef struct power_ops {
    void     (*quiesce_begin)(void *ctx);        /* close SD admission (new writers/leases refused), stop scans and decoders */
    int      (*drained)(void *ctx);              /* 1 once every admitted reader and writer has finished */
    void     (*quiesce_end)(void *ctx);          /* reopen SD admission */
    int      (*sync_start)(void *ctx);           /* start `sync`; 0 ok, -1 could not */
    int      (*sync_poll)(void *ctx);            /* 0 still running, 1 exited 0, -1 failed */
    void     (*sync_kill)(void *ctx);
    int      (*poweroff)(void *ctx);             /* ask discfw to power off; 0 = sent */
    uint32_t (*now_ms)(void *ctx);
    void     (*toast)(void *ctx, const char *msg);
    void     *ctx;
    /* Optional idle-only cancellation check: handoff=1 immediately before poweroff.
     * NULL retains explicit/manual/sleep shutdown semantics. Never called after handoff. */
    int      (*allow_shutdown)(void *ctx, int handoff);
} power_ops_t;
#define POWER_DRAIN_MS   8000u    /* writers get this long to finish */
#define POWER_SYNC_MS   15000u
#define POWER_HANDOFF_MS 20000u   /* after discfw is told to power off, this long before we call it failed */
int  power_shutdown_begin(const power_ops_t *ops);   /* 0 started, -1 already running or ops incomplete */
pw_phase_t power_shutdown_tick(void);                /* call often; PW_OFF when idle or finished-with-failure */
pw_phase_t power_shutdown_phase(void);
void power_shutdown_new_generation(void);            /* a new connection to MPD: clears PW_PROTECTED, reopens the card */

#ifndef POWER_CORE_ONLY
/* product wiring (main.c / settings.c): real SD quiesce, `sync` child, discfw, toast */
int  power_shutdown_request(void);
void power_tick(uint32_t last_input_ms, int playing);   /* main loop: shutdown state machine, idle timer, temperature notice */
void power_note_input(void);    /* a physical key was pressed (volume) */
#endif
#endif
