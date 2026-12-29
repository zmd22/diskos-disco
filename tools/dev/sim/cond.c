// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 diskOS contributors
/* simple sequence-count condition variables, to rule out glibc bug 25847 (lost wakeups) in the test machine's libc */
#define _GNU_SOURCE
#include <pthread.h>
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <stdatomic.h>
static int w(pthread_cond_t *c, pthread_mutex_t *m, clockid_t k, const struct timespec *t) {
    _Atomic int *s = (void *)c;
    int v = atomic_load(s);
    pthread_mutex_unlock(m);
    long r = syscall(SYS_futex, s, FUTEX_WAIT_BITSET | FUTEX_PRIVATE_FLAG | (k == CLOCK_REALTIME ? FUTEX_CLOCK_REALTIME : 0), v, t, 0,
                     FUTEX_BITSET_MATCH_ANY);
    int e = r < 0 ? errno : 0;
    pthread_mutex_lock(m);
    return e == ETIMEDOUT ? ETIMEDOUT : 0;
}
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) {
    clockid_t k = CLOCK_REALTIME;
    if (a) pthread_condattr_getclock(a, &k);
    ((int *)c)[0] = 0;
    ((int *)c)[1] = k;
    return 0;
}
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m) { return w(c, m, CLOCK_MONOTONIC, 0); }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t) { return w(c, m, ((int *)c)[1], t); }
int pthread_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m, clockid_t k, const struct timespec *t) { return w(c, m, k, t); }
int pthread_cond_signal(pthread_cond_t *c) {
    atomic_fetch_add((_Atomic int *)c, 1);
    syscall(SYS_futex, c, FUTEX_WAKE_PRIVATE, 1 << 30);
    return 0;
}
int pthread_cond_broadcast(pthread_cond_t *c) { return pthread_cond_signal(c); }
int pthread_cond_destroy(pthread_cond_t *c) {
    (void)c;
    return 0;
}
