/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "shelf.h"
#include "connection.h"
#include "md5.h"
#include "net.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
extern char **environ;
char ds_server[1024], ds_username[256], ds_password[256], ds_download_root[1024],
        ds_state_dir[1100];
static int net_test;
void ds_status_text(const char *fmt, ...) {
    pthread_mutex_lock(&ds_shared.mu);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ds_shared.message, sizeof ds_shared.message, fmt, ap);
    va_end(ap);
    pthread_mutex_unlock(&ds_shared.mu);
}
void ds_url_encode(const char *s, char *out, size_t cap) {
    const char *hex = "0123456789ABCDEF";
    size_t n = 0;
    for (const unsigned char *p = (void *)s; *p; p++) {
        int plain = (*p >= 'A' && *p <= 'Z') || (*p >= 'a' && *p <= 'z') ||
                                (*p >= '0' && *p <= '9') || strchr("-_.~", *p);
        if (n + (plain ? 1 : 3) >= cap) {
            out[0] = 0;
            return;
        }
        if (plain)
            out[n++] = *p;
        else {
            out[n++] = '%';
            out[n++] = hex[*p >> 4];
            out[n++] = hex[*p & 15];
        }
    }
    out[n] = 0;
}
int ds_available_memory(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f)
        return 0;
    char line[200];
    unsigned long n;
    int ok = 0;
    while (fgets(line, sizeof line, f))
        if (sscanf(line, "MemAvailable: %lu", &n) == 1) {
            ok = n >= 8192;
            break;
        }
    fclose(f);
    return ok;
}
static int space_ok(const char *path, uint64_t extra) {
    struct statvfs s;
    return !statvfs(path, &s) &&
                  (uint64_t)s.f_bavail * s.f_frsize >= 64ULL * 1024 * 1024 + extra;
}
int ds_storage_headroom(uint64_t extra) {
    return space_ok(ds_state_dir, extra);
}
static time_t mono(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec;
}
/* Coalesce wget's small pipe packets into SD-friendly writes. Heap-backed:
 * the worker has a deliberately bounded 256 KiB stack. */
#define TRANSFER_BUFFER (128u * 1024u)
static uint64_t mono_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
static int transfer_write(int fd, const unsigned char *data, size_t count) {
    while (count) {
        if (atomic_load(&ds_stopping) || atomic_load(&ds_abort_job)) return 0;
        ssize_t n = write(fd, data, count);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        data += n;
        count -= (size_t)n;
    }
    return 1;
}
/* Starts writing what is new every 2 MB and waits for the 2 MB before that, so the card is never far behind: unwritten
 * data fills the Disc's little memory, and a song that is only flushed at its end keeps the network waiting there. */
void ds_card_flush(int fd, uint64_t *flushed, uint64_t pos) {
#ifdef SYNC_FILE_RANGE_WRITE
    if (pos-*flushed < 2*1024*1024) return;
    sync_file_range(fd, 0, *flushed, SYNC_FILE_RANGE_WAIT_BEFORE|SYNC_FILE_RANGE_WRITE|SYNC_FILE_RANGE_WAIT_AFTER);
    posix_fadvise(fd, 0, *flushed, POSIX_FADV_DONTNEED);   /* nobody reads it now; the memory keeps the playing song instead */
    sync_file_range(fd, *flushed, pos-*flushed, SYNC_FILE_RANGE_WRITE);
    *flushed = pos;
#else
    (void)fd; (void)flushed; (void)pos;
#endif
}
static int magic_ok(const unsigned char *b, size_t n) {
    return n >= 12 &&
                  (!memcmp(b, "fLaC", 4) || !memcmp(b, "ID3", 3) ||
                    (b[0] == 255 && (b[1] & 0xe0) == 0xe0) || !memcmp(b, "OggS", 4) ||
                    !memcmp(b, "RIFF", 4) || !memcmp(b, "FORM", 4) ||
                    !memcmp(b + 4, "ftyp", 4) || !memcmp(b, "MAC ", 4) ||
                    !memcmp(b, "DSD ", 4) || !memcmp(b, "FRM8", 4) ||
                    !memcmp(b, "wvpk", 4) ||
                    (b[0] == 0x30 && b[1] == 0x26 && b[2] == 0xb2 && b[3] == 0x75));
}
int ds_api_fetch(const char *endpoint, const char *args, const char *path,
                            int64_t max, int64_t expected, int media) {
    if (atomic_load(&ds_stopping) || atomic_load(&ds_abort_job) || !shelf_sd_ready())
        return 0;
    char u[800], salt[33], token[33], secret[290], url[4096];
    unsigned char random[16];
    ds_url_encode(ds_username, u, sizeof u);
    if (!u[0]) return 0;
    int rng = open("/dev/urandom", O_RDONLY|O_CLOEXEC);
    size_t used = 0;
    if (rng < 0) return 0;
    while (used < sizeof random) {
        ssize_t got = read(rng, random+used, sizeof random-used);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        used += got;
    }
    close(rng);
    if (used != sizeof random) return 0;
    for (size_t i = 0; i < sizeof random; i++) snprintf(salt+2*i, 3, "%02x", random[i]);
    snprintf(secret, sizeof secret, "%s%s", ds_password, salt);
    md5_hex(secret, strlen(secret), token);
    ds_secret_clear(secret, sizeof secret);
    ds_secret_clear(random, sizeof random);
    int len = snprintf(url, sizeof url, "%s/rest/%s.view?u=%s&t=%s&s=%s&v=1.16.1&c=DiscShelf&f=json%s%s", ds_server, endpoint, u, token, salt, args && *args ? "&" : "", args ? args : "");
    if (len < 0 || len >= (int)sizeof url)
        return 0;
    if (!ds_available_memory() ||
            !space_ok(ds_state_dir, expected > 0 ? (uint64_t)expected : 0)) {
        ds_status_text("Not enough RAM or SD space (64 MiB reserve).");
        return 0;
    }
    int fd =
            open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return 0;
    unsigned char *buffer = malloc(TRANSFER_BUFFER);
    if (!buffer) {
        close(fd);
        unlink(path);
        return 0;
    }
    int pipes[2];
    if (pipe2(pipes, O_CLOEXEC)) {
        free(buffer);
        close(fd);
        unlink(path);
        return 0;
    }
    fcntl(pipes[0], F_SETPIPE_SZ, 512*1024);   /* receiving goes on while the card is busy; the usual 64 KB last 10 ms */
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, pipes[1], 1);
    posix_spawn_file_actions_addopen(&actions, 2, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addclose(&actions, pipes[0]);
    posix_spawn_file_actions_addclose(&actions, pipes[1]);
    char parent[32];
    snprintf(parent, sizeof parent, "%ld", (long)getpid());
    char *app_av[] = {"disc-shelf", "--shelf-fetch", parent, url, NULL};
    char *test_av[] = {"wget", "-q", "-O", "-", "-T", "15", url, NULL};
    pid_t child;
    int rc = net_test
                              ? posix_spawnp(&child, "wget", &actions, NULL, test_av, environ)
                              : posix_spawn(&child, "/proc/self/exe", &actions, NULL, app_av,
                                                          environ);
    posix_spawn_file_actions_destroy(&actions);
    close(pipes[1]);
    if (rc) {
        free(buffer);
        close(pipes[0]);
        close(fd);
        unlink(path);
        ds_status_text("wget unavailable: cannot connect.");
        return 0;
    }
    unsigned char head[16];
    size_t hn = 0, pending = 0;
    uint64_t flushed = mono_ms(), reported = flushed, on_card = 0;
    int64_t total = 0, checked = 0;
    pthread_mutex_lock(&ds_shared.mu);
    ds_shared.transfer_serial++;
    ds_shared.byte_done = 0;
    ds_shared.byte_total = expected;
    pthread_mutex_unlock(&ds_shared.mu);
    int ok = 1, status = 0, reaped = 0;
    time_t last = mono(), began = last;
    for (;;) {
        if (atomic_load(&ds_stopping) || atomic_load(&ds_abort_job) ||
                mono() - last > 20 || (!media && mono() - began > 120)) {
            ok = 0;
            break;
        }
        struct pollfd pollfd = {pipes[0], POLLIN, 0};
        int pr = poll(&pollfd, 1, 100);
        if (pr < 0) {
            if (errno == EINTR)
                continue;
            ok = 0;
            break;
        }
        int eof = 0;
        if (pr) {
            ssize_t n = read(pipes[0], buffer + pending, TRANSFER_BUFFER - pending);
            if (n < 0) {
                if (errno == EINTR) continue;
                ok = 0;
                break;
            }
            eof = !n;
            if (n) {
                last = mono();
                if (n > max - total || (expected > 0 && n > expected - total)) {
                    ok = 0;
                    break;
                }
                if (hn < sizeof head) {
                    size_t take = (size_t)n < sizeof head - hn ? (size_t)n : sizeof head - hn;
                    memcpy(head + hn, buffer + pending, take);
                    hn += take;
                }
                if (total - checked >= 1024 * 1024 || !total) {
                    if (!shelf_sd_ready() || !space_ok(ds_state_dir, 0) || !ds_available_memory()) {
                        ok = 0;
                        ds_status_text("Stopped: SD unavailable or resources low.");
                        break;
                    }
                    checked = total;
                }
                pending += (size_t)n;
                total += n;
            }
        }
        /* Flush a partial buffer even if the sender stalls; never wait for a full
     * batch before responding to cancellation or updating saved-byte progress. */
        uint64_t now = mono_ms();
        if (pending && (pending == TRANSFER_BUFFER || eof || now - flushed >= 250)) {
            if (!transfer_write(fd, buffer, pending)) {
                ok = 0;
                break;
            }
            pending = 0;
            flushed = now;
            ds_card_flush(fd, &on_card, total);
            if (eof || total == expected || now - reported >= 200) {
                pthread_mutex_lock(&ds_shared.mu);
                ds_shared.byte_done = total;
                pthread_mutex_unlock(&ds_shared.mu);
                reported = now;
            }
        }
        if (eof) {
            pthread_mutex_lock(&ds_shared.mu);
            ds_shared.byte_done = total;
            pthread_mutex_unlock(&ds_shared.mu);
            break;
        }
    }
    free(buffer);
    close(pipes[0]);
    if (!ok)
        kill(child, SIGKILL);
    for (int i = 0; i < 300; i++) {
        pid_t r = waitpid(child, &status, WNOHANG);
        if (r == child) {
            reaped = 1;
            break;
        }
        if (r < 0 && errno != EINTR) {
            ok = 0;
            break;
        }
        usleep(10000);
    }
    if (!reaped) {
        kill(child, SIGKILL);
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {
        }
        ok = 0;
    }
    ok = ok && WIFEXITED(status) && WEXITSTATUS(status) == 0 && total > 0 &&
              (expected <= 0 || total == expected) &&
              (!media ||
                (media == 1 ? magic_ok(head, hn)
                                        : (hn >= 8 && ((head[0] == 255 && head[1] == 216) ||
                                                                      !memcmp(head, "\211PNG\r\n\032\n", 8)))));
    if (ok && fsync(fd))
        ok = 0;
    if (close(fd))
        ok = 0;
    if (!ok)
        unlink(path);
    return ok;
}
int ds_config_read(const char *path, int test, char *err, size_t cap) {
    net_test = test;
    ds_settings_t c;
    if (!ds_settings_load(path, &c)) {
        snprintf(err, cap, "Open Server to choose and configure a source.");
        ds_secret_clear(&c, sizeof c);
        return 0;
    }
    atomic_store(&ds_source, c.source);
    {
        const ds_profile_t *q = &c.profile[c.source];
        if (q->server[0] && q->user[0] && !q->password[0]) {   /* saved without "Remember password": say so, not "Set server..." */
            snprintf(err, cap, "Password not saved. Open Server.");
            ds_secret_clear(&c, sizeof c);
            return 0;
        }
    }
    if (!ds_settings_validate(&c, test, err, cap)) {
        ds_secret_clear(&c, sizeof c);
        return 0;
    }
    ds_profile_t *p = &c.profile[c.source];
    strcpy(ds_server, p->server);
    strcpy(ds_username, p->user);
    strcpy(ds_password, p->password);
    strcpy(ds_download_root, p->dest);
    strcpy(ds_smb_share, p->share);
    strcpy(ds_smb_domain, p->domain);
    size_t n = strlen(ds_server);
    if (c.source == DS_NAVIDROME) while (n && ds_server[n-1] == '/') ds_server[--n] = 0;
    ds_secret_clear(&c, sizeof c);
    return 1;
}
