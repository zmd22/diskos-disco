/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef DISKOS_MODES_H
#define DISKOS_MODES_H

/* Output route (stock: Settings > SPDIF, Working Mode > USB AUDIO). See modes.c. USB Audio output is available in Zune; SPDIF remains test-only.
 * USB waits for a stable playback device and rebinds it before resuming. Hardware compatibility remains
 * device-unverified; the internal route keeps the original playback preamble. */
enum { OUT_INTERNAL = 0, OUT_SPDIF = 1, OUT_USB = 2 };

int modes_current(void);                 /* like ui_get_source_mode(), 6 while Sendspin plays here, 7 while it sends (discfw) */
const char *modes_glyph(int mode);     /* the working mode's icon, the same in every theme */
void modes_usb_poll(void);             /* retry disconnected USB output fallback on the status poll */
int  modes_output_route(void);          /* the route diskOS last set this player generation (else OUT_INTERNAL) */
int  modes_output_switch(int target);   /* Settings SPDIF toggle: pause -> silent -> 0666 -> 0657 8 -> resume; 0 = started, -1 = refused */
int  modes_output_mode_switch(int target); /* Working Mode entry (adds 0642 + stock's 65 ms) */
void modes_output_reset(void);          /* another path (source change, BT route) put the player back on the internal DAC */
int  modes_output_busy(void);           /* 1 while a switch waits for silence or recovers: play/next/source/BT must refuse */
int  modes_local_init(int with_gadget); /* route-aware local init: 0642/0666/0657 for the current route; -1 if a send failed */

/* main.c: NULL when an output switch may run now, else a short reason for the toast */
const char *ui_output_blocked(void);

#endif
