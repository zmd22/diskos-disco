/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
#include "sysconfig.h"
#include "sqlite3.h"
#include <stdio.h>

int sysconfig_get(const char *column) {
    sqlite3 *c = NULL;
    sqlite3_stmt *st = NULL;
    char sql[96];
    int v = -1;
    snprintf(sql, sizeof sql, "SELECT %s FROM SYSCONFIG WHERE ID=1;", column);
    if (sqlite3_open_v2(SYSCONFIG_DB, &c, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK && sqlite3_busy_timeout(c, 200) == SQLITE_OK &&
        sqlite3_prepare_v2(c, sql, -1, &st, NULL) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW && sqlite3_column_type(st, 0) == SQLITE_INTEGER)
        v = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    sqlite3_close(c);
    return v;
}
int sysconfig_set(const char *column, int v) {
    sqlite3 *c = NULL;
    char sql[128];
    int ok = 0;
    snprintf(sql, sizeof sql, "UPDATE SYSCONFIG SET %s=%d WHERE ID=1 AND %s IS NOT %d;", column, v, column, v);   /* no write when it is so already */
    if (sqlite3_open_v2(SYSCONFIG_DB, &c, SQLITE_OPEN_READWRITE, NULL) == SQLITE_OK) {
        sqlite3_busy_timeout(c, 1500);
        ok = sqlite3_exec(c, sql, NULL, NULL, NULL) == SQLITE_OK;
        if (!ok) fprintf(stderr, "settings: %s\n", sqlite3_errmsg(c));
    }
    sqlite3_close(c);
    return ok ? 0 : -1;
}
