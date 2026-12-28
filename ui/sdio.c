/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sdio.h"
#include <pthread.h>
#include <assert.h>

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_users;
static int g_allowed;
static int (*g_media_local)(void);

void sd_io_init(int (*media_local)(void)) {
    pthread_mutex_lock(&g_mu);
    assert(g_users == 0);
    g_media_local = media_local;
    g_allowed = 0;
    pthread_mutex_unlock(&g_mu);
}
int sd_io_begin(void) {
    pthread_mutex_lock(&g_mu);
    int ok = g_allowed && g_media_local && g_media_local();
    if (ok) g_users++;
    pthread_mutex_unlock(&g_mu);
    return ok;
}
void sd_io_end(void) {
    pthread_mutex_lock(&g_mu);
    assert(g_users > 0);
    g_users--;
    pthread_mutex_unlock(&g_mu);
}
void sd_io_hold(void) {
    pthread_mutex_lock(&g_mu);
    g_allowed = 0;
    pthread_mutex_unlock(&g_mu);
}
unsigned sd_io_active(void) {
    pthread_mutex_lock(&g_mu);
    unsigned n = g_users;
    pthread_mutex_unlock(&g_mu);
    return n;
}
int sd_io_resume(void) {
    pthread_mutex_lock(&g_mu);
    int ok = g_users == 0 && g_media_local && g_media_local();
    if (ok) g_allowed = 1;
    pthread_mutex_unlock(&g_mu);
    return ok;
}
int sd_io_allowed(void) {
    pthread_mutex_lock(&g_mu);
    int ok = g_allowed;
    pthread_mutex_unlock(&g_mu);
    return ok;
}
