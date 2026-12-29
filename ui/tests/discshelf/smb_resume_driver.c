/* smb_resume_test.py: CONFIG NAME STOP_IN PHASE [continue]. Downloads NAME, stops it, and goes on as the Continue button does. */
#include "discshelf/shelf.h"
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

int sd_io_begin(void) { return 1; }
void sd_io_end(void) {}
int sd_io_allowed(void) { return 1; }

/* The Disc's FAT driver: no rename without replace, no hard links; and a card of about 10 MB/s */
int __wrap_linkat(int a, const char *b, int c, const char *d, int e) {
    (void)a, (void)b, (void)c, (void)d, (void)e;
    errno = EPERM;
    return -1;
}
long __real_syscall(long number, ...);
long __wrap_syscall(long number, ...) {
    va_list ap;
    va_start(ap, number);
    long a[6];
    for (int i = 0; i < 6; i++) a[i] = va_arg(ap, long);
    va_end(ap);
    if (number == SYS_renameat2) {
        errno = EINVAL;
        return -1;
    }
    return __real_syscall(number, a[0], a[1], a[2], a[3], a[4], a[5]);
}
ssize_t __real_write(int fd, const void *p, size_t n);
ssize_t __wrap_write(int fd, const void *p, size_t n) {
    static size_t written;
    const char *space = getenv("CARD_SPACE");             /* the card is full after so many bytes */
    if (n >= 16384) {
        usleep(n/10);
        if (space && written+n > strtoul(space, NULL, 10)) {
            errno = ENOSPC;
            return -1;
        }
        written += n;
    }
    return __real_write(fd, p, n);
}

static int busy(void) {
    pthread_mutex_lock(&ds_shared.mu);
    int b = ds_shared.busy;
    pthread_mutex_unlock(&ds_shared.mu);
    return b;
}
static void run(int command) {
    atomic_store(&ds_abort_job, 0);
    pthread_mutex_lock(&ds_shared.mu);
    ds_shared.command = command;
    ds_shared.req = (request_t){.view = SMB_BROWSER};
    ds_shared.busy = 1;
    ds_shared.done = 0;
    pthread_cond_signal(&ds_shared.wake);
    pthread_mutex_unlock(&ds_shared.mu);
}

int main(int argc, char **argv) {
    assert(argc >= 5);
    setenv("SHELF_TEST", "1", 1);
    assert(ds_backend_start(argv[1]));
    while (busy()) usleep(1000);
    run(1);
    while (busy()) usleep(1000);
    ds_shared.npicks = 0;
    for (int i = 0; i < ds_shared.count; i++)
        if (!strcmp(ds_shared.rows[i].name, argv[2])) ds_shared.picks[ds_shared.npicks++] = ds_shared.rows[i];
    assert(ds_shared.npicks == 1);
    ds_shared.byte_done = 0;
    run(2);
    char want[300];
    snprintf(want, sizeof want, "%s %s", argv[4], argv[3]);
    int saving = !strcmp(argv[4], "Saving");
    while (busy()) {
        pthread_mutex_lock(&ds_shared.mu);
        int hit = !strncmp(ds_shared.message, want, strlen(want)) && (saving || ds_shared.byte_done > ds_shared.byte_total/2);
        pthread_mutex_unlock(&ds_shared.mu);
        if (hit) {
            atomic_store(&ds_abort_job, 1);
            break;
        }
        usleep(200);
    }
    while (busy()) usleep(1000);
    printf("%s\nsaved=%d\n", ds_shared.message, ds_shared.saved);
    if (argc > 5) {
        ds_shared.resume = 1;
        ds_shared.saved = 0;
        run(2);
        while (busy()) usleep(1000);
        printf("%s\nsaved=%d\n", ds_shared.message, ds_shared.saved);
    }
    ds_backend_stop();
    while (!ds_backend_collect()) usleep(1000);
    return 0;
}
