/* SPDX-License-Identifier: GPL-3.0-or-later */
/* scan_prune_test.py: the real scanner on a pretend card. lstat is wrapped: names with "GHOST" are listed but can't be
 * resolved (ENOENT), names with "BROKEN" give an I/O error. SLOW_US in the environment makes every file take that long. Also for
 * scan_quiet_test.py. */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
int sd_io_begin(void) { return 1; }
void sd_io_end(void) { }
int __real_lstat(const char *p, struct stat *st);
int __wrap_lstat(const char *p, struct stat *st) {
    if (strstr(p, "GHOST")) { errno = ENOENT; return -1; }
    if (strstr(p, "BROKEN")) { errno = EIO; return -1; }
    if (getenv("SLOW_US")) usleep((useconds_t)atoi(getenv("SLOW_US")));
    return __real_lstat(p, st);
}
