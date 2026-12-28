/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* The settings table that FiiO's firmware and Disco share (one row in sysconfig.db). Disco keeps the few settings there
 * that FiiO's own interface has too, so they survive going back to it. Everything else is in config.c. */
#ifndef SYSCONFIG_H
#define SYSCONFIG_H

#ifndef DISCFW_DATA                /* the tests use their own folder */
#define DISCFW_DATA  "/usr/data"
#endif
#define SYSCONFIG_DB DISCFW_DATA "/fiio/db/sysconfig.db"

/* `column` is always a name from the code: it goes into the statement as it is. Any thread. */
int sysconfig_get(const char *column);             /* the value, -1 when it can't be read or isn't a number */
int sysconfig_set(const char *column, int v);      /* 0 = stored (or already so), -1 = not */
#endif
