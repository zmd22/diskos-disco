#!/usr/bin/env python3
"""Exercise the actual SMB publication helper with old-FAT syscall failures.

Linux linker wrappers inject errors; all writes stay in a temporary directory.
No SMB server, device, mounted card or privileged filesystem setup is needed.
"""
from pathlib import Path
import os
import subprocess
import tempfile

ui = Path(__file__).resolve().parents[2]
driver = r'''
#include "discshelf/smb_publish.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

static const char *mode;
static int directory;
int __real_linkat(int, const char *, int, const char *, int);
int __real_openat(int, const char *, int, ...);
int __real_renameat(int, const char *, int, const char *);
long __real_syscall(long, ...);

static int is(const char *value) { return !strcmp(mode, value); }
static void put(const char *name, const char *text) {
    int f = __real_openat(directory, name, O_WRONLY | O_CREAT | O_EXCL, 0600);
    assert(f >= 0 && write(f, text, strlen(text)) == (ssize_t)strlen(text) && !close(f));
}
static void holds(const char *name, const char *text) {
    char b[32] = "";
    int f = __real_openat(directory, name, O_RDONLY | O_NOFOLLOW);
    assert(f >= 0 && read(f, b, sizeof b-1) == (ssize_t)strlen(text) && !strcmp(b, text) && !close(f));
}
static int there(const char *name) {
    struct stat st;
    return !fstatat(directory, name, &st, AT_SYMLINK_NOFOLLOW);
}
long __wrap_syscall(long number, ...) {
    va_list ap;
    va_start(ap, number);
    int olddir = va_arg(ap, int);
    const char *oldname = va_arg(ap, const char *);
    int newdir = va_arg(ap, int);
    const char *newname = va_arg(ap, const char *);
    unsigned flags = va_arg(ap, unsigned);
    va_end(ap);
    assert(number == SYS_renameat2 && flags == 1);
    if (!strncmp(mode, "native", 6)) return __real_syscall(number, olddir, oldname, newdir, newname, flags);
    errno = is("rename-io") ? EIO : is("enosys") ? ENOSYS : EINVAL;
    return -1;
}
int __wrap_linkat(int olddir, const char *oldname, int newdir, const char *newname, int flags) {
    if (!strncmp(mode, "link", 4) && !is("link-io")) return __real_linkat(olddir, oldname, newdir, newname, flags);
    errno = is("link-io") ? EIO : is("notsup") ? EOPNOTSUPP : EPERM;
    return -1;
}
int __wrap_openat(int dir, const char *name, int flags, ...) {
    va_list ap;
    va_start(ap, flags);
    int permissions = flags & O_CREAT ? va_arg(ap, int) : 0;
    va_end(ap);
    assert(!strcmp(name, "final") && (flags & (O_CREAT | O_EXCL | O_NOFOLLOW)) == (O_CREAT | O_EXCL | O_NOFOLLOW));
    if (is("create-race")) put("final", "KEEP");
    int fd = __real_openat(dir, name, flags, permissions);
    if (fd >= 0 && is("replace-race")) {                      /* someone takes the name right after the claim */
        assert(!unlinkat(directory, "final", 0));
        put("final", "KEEP");
    }
    return fd;
}
int __wrap_renameat(int olddir, const char *oldname, int newdir, const char *newname) {
    if (is("move-io") || is("move-io-race")) {
        if (is("move-io-race")) {
            assert(!unlinkat(directory, "final", 0));
            put("final", "KEEP");
        }
        errno = EIO;
        return -1;
    }
    return __real_renameat(olddir, oldname, newdir, newname);
}
int main(int argc, char **argv) {
    assert(argc == 3);
    mode = argv[1];
    directory = open(argv[2], O_RDONLY | O_DIRECTORY);
    assert(directory >= 0);
    put("source.part", "song");
    int taken = strstr(mode, "collision") != NULL;
    if (taken) put("final", "KEEP");
    if (is("symlink")) assert(!symlinkat("source.part", directory, "final"));
    if (is("directory")) assert(!mkdirat(directory, "final", 0700));
    int ok = ds_smb_publish_new(directory, "source.part", is("bad-name") ? "../final" : "final"), error = errno;
    if (is("native") || is("link") || is("fallback") || is("enosys") || is("notsup")) {
        assert(ok);
        holds("final", "song");
        assert(!there("source.part"));
    } else {
        assert(!ok);
        holds("source.part", "song");
        int race = is("create-race") || is("replace-race") || is("move-io-race");
        assert(error == (is("bad-name") ? EINVAL : strstr(mode, "-io") ? EIO : EEXIST));
        if (taken || race) holds("final", "KEEP");
        else assert(there("final") == (is("symlink") || is("directory")));   /* no empty claim stays behind */
    }
    printf("PASS %s\n", mode);
    return 0;
}
'''

cases = ["native", "native-collision", "link", "link-collision", "fallback", "enosys", "notsup", "collision",
         "create-race", "replace-race", "symlink", "directory", "rename-io", "link-io", "move-io", "move-io-race", "bad-name"]
with tempfile.TemporaryDirectory(prefix="shelf-publish-") as temporary:
    root = Path(temporary)
    source = root / "driver.c"
    source.write_text(driver)
    exe = root / "test"
    subprocess.run(["cc", "-g", "-O1", "-Wall", "-Wextra", "-Werror", "-D_GNU_SOURCE",
                    "-fsanitize=address,undefined", "-I" + str(ui), str(source),
                    str(ui / "discshelf/smb_publish.c"),
                    *["-Wl,--wrap=" + name for name in ("syscall", "linkat", "openat", "renameat")],
                    "-o", str(exe)], check=True)
    for case in cases:
        directory = root / case
        directory.mkdir()
        subprocess.run([str(exe), case, str(directory)], check=True, timeout=10)
print("PASS SMB publication: old-FAT rename behind an exclusive claim, races and failures")
