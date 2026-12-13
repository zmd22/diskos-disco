/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#ifndef VOLUME_OVERLAY_H
#define VOLUME_OVERLAY_H

/* Immersive passes touches through the overlay's layer; this puts the normal input routing back. */
void imm_volume_input_restore(void);

#endif
