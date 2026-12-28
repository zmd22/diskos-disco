/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "smb_publish.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static int unsupported(int error) {
    return error == ENOSYS || error == EINVAL || error == EOPNOTSUPP;
}

static int leaf(const char *name) {
    return name && name[0] && strcmp(name, ".") && strcmp(name, "..") &&
           !strchr(name, '/');
}

/* Still our own empty claim? Anything else under that name belongs to someone else. */
static int claimed(int dir, const char *name, const struct stat *claim) {
    struct stat now;
    return !fstatat(dir, name, &now, AT_SYMLINK_NOFOLLOW) && S_ISREG(now.st_mode) &&
           now.st_dev == claim->st_dev && now.st_ino == claim->st_ino && now.st_size == 0;
}

int ds_smb_publish_new(int dir, const char *tmp, const char *name) {
    if (!leaf(tmp) || !leaf(name) || !strcmp(tmp, name)) {
        errno = EINVAL;
        return 0;
    }
#ifdef SYS_renameat2
    if (!syscall(SYS_renameat2, dir, tmp, dir, name, 1u)) return 1;
    if (!unsupported(errno)) return 0;
#endif
    if (!linkat(dir, tmp, dir, name, 0)) {
        unlinkat(dir, tmp, 0);
        return 1;
    }
    if (!unsupported(errno) && errno != EPERM) return 0;

    struct stat claim;
    int fd = openat(dir, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) return 0;
    int known = !fstat(fd, &claim), error = errno;
    /* The fd stays open until the rename is done, so the claim's inode number can't be reused. */
    if (known) {
        if (!claimed(dir, name, &claim)) error = EEXIST;
        else if (!renameat(dir, tmp, dir, name)) {
            close(fd);
            return 1;
        } else error = errno;
        if (claimed(dir, name, &claim)) unlinkat(dir, name, 0);
    }
    close(fd);
    errno = error;
    return 0;
}
