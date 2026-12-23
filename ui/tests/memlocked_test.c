/* SPDX-License-Identifier: GPL-3.0-or-later */
/* memlocked.h on /proc/pagetypeinfo as the Disc's kernel writes it. cc -o t memlocked_test.c && ./t */
#define PAGETYPE_PATH "/tmp/memlocked-test.txt"
#include "../memlocked.h"
static int check(const char *what, const char *counts, unsigned long long want) {
    FILE *f = fopen(PAGETYPE_PATH, "w");
    if (!f) return 1;
    fprintf(f, "Page block order: 12\nPages per block:  4096\n\n"
        "Free pages count per migrate type at order       0      1      2 \n"
        "Node    0, zone   Normal, type    Unmovable     20     50     11 \n"
        "Node    0, zone   Normal, type   HighAtomic    192    119     67 \n\n%s", counts);
    fclose(f);
    unsigned long long got = mem_locked_kb();
    remove(PAGETYPE_PATH);
    printf("%s %s (%llu kB)\n", got == want ? "ok  " : "FAIL", what, got);
    return got != want;
}
int main(void) {
    int bad = check("one block held back", "Number of blocks type     Unmovable      Movable  Reclaimable   HighAtomic \n"
                    "Node 0, zone   Normal            2            5            0            1 \n", 16384);
    bad += check("none held back", "Number of blocks type     Unmovable      Movable  Reclaimable   HighAtomic \n"
                 "Node 0, zone   Normal            2            6            0            0 \n", 0);
    bad += check("a kernel without that type", "Number of blocks type     Unmovable      Movable  Reclaimable \n"
                 "Node 0, zone   Normal            2            6            0 \n", 0);
    bad += mem_locked_kb() != 0;                           /* no such file */
    return bad != 0;
}
