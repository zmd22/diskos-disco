/* SPDX-License-Identifier: GPL-3.0-or-later */
/* tools/disco shots --still: every clock on the screen stands at the same minute, so two builds can be compared pixel by pixel. */
#include <time.h>
time_t time(time_t *t) {
    if (t) *t = 1798456260;
    return 1798456260;
}
