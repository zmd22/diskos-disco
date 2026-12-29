/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DISKOS_SDIO_H
#define DISKOS_SDIO_H

/* A lease covers the lifetime of every SD handle, decoders included.
 * Closing admission and counting existing leases use the same mutex. */
void sd_io_init(int (*media_local)(void));
int sd_io_begin(void);
void sd_io_end(void);
void sd_io_hold(void);
unsigned sd_io_active(void);
int sd_io_resume(void);
int sd_io_allowed(void);

#endif
