/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef DISKOS_MODES_H
#define DISKOS_MODES_H

int modes_current(void);                /* like ui_get_source_mode(), 6 while Sendspin plays here, 7 while it sends */
const char *modes_glyph(int mode);     /* the working mode's icon, the same in every theme */

#endif
