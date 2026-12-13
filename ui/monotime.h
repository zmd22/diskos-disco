/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* Milliseconds on the monotonic clock: for timeouts and intervals, unaffected by changes to the wall clock.
 * 64-bit, so it does not wrap (a 32-bit count would after ~24.9 days of uptime). */
#ifndef MONOTIME_H
#define MONOTIME_H
#include <time.h>

static inline long long mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

#endif
