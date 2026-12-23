/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* bt.c: functions used by other modules. */
#ifndef BT_H
#define BT_H

int bt_codec_upgrade_pending(void);   /* an AAC/LDAC switch is still to come for this route */
void bt_autoroute_reset(void);
int bt_audio_running(void);

#endif
