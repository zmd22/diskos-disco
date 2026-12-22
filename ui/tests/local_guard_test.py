#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""V2.73: a play (0100) must never reach a player that may be in DLNA mode; every other firmware sends as before."""
import subprocess, tempfile
from pathlib import Path
ui = Path(__file__).resolve().parents[1]; src = (ui / "ipc.c").read_text()
start = src.index("static int tx_raw("); end = src.index("\n}\n", src.index("static int tx_try(")) + 3
C = r"""
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
typedef int mqd_t;
struct mq_attr { long mq_maxmsg, mq_curmsgs; };
static mqd_t g_tx = 3; static dev_t g_tx_dev = 1; static ino_t g_tx_ino = 10; static unsigned g_nonlocal_seq;
static int player = 1; static long held; static char out[256];
static int tx_open(void){ return player; }
static int mq_getattr(mqd_t q, struct mq_attr *a){ (void)q; a->mq_maxmsg = 20; a->mq_curmsgs = held; return 0; }
static int mq_close(mqd_t q){ (void)q; return 0; }
static int mq_send(mqd_t q, const char *f, size_t n, unsigned p){ (void)q; (void)p;
    if(held >= 20){ errno = EAGAIN; return -1; }
    held++; strncat(out, f, n < 12 ? n : 12); strcat(out, " "); return 0; }
""" + src[start:end] + r"""
#define PLAY "010000180000000100000000"
static void expect(const char *f, int rc, const char *want){ int e = 0; out[0] = 0; int r = tx_try(f, &e);
    if(r != rc || strcmp(out, want)){ printf("FAIL %s: rc %d sent '%s', want %d '%s'\n", f, r, out, rc, want); _Exit(1); } }
int main(void){
    expect(PLAY, 0, "010000180000 ");
    puts("PASS other firmware: a play is sent alone");
    held = 0; ipc_set_local_guard(1);
    expect(PLAY, 0, "0657000C0008 010000180000 "); expect(PLAY, 0, "010000180000 ");
    puts("PASS local mode goes first, once");
    g_nonlocal_seq++; expect(PLAY, 0, "0657000C0008 010000180000 ");
    puts("PASS asserted again after the player announced another mode");
    g_tx_ino++; expect(PLAY, 0, "0657000C0008 010000180000 ");
    puts("PASS asserted again after a player restart");
    expect("0657000C000A", 0, "0657000C000A "); expect(PLAY, 0, "0657000C0008 010000180000 ");
    g_tx_ino++; expect("06d5000C0006", 0, "06d5000C0006 "); expect(PLAY, 0, "010000180000 ");
    puts("PASS the Bluetooth route counts as local, another mode doesn't");
    g_tx_ino++; held = 19; expect(PLAY, 1, ""); held = 0; expect(PLAY, 0, "0657000C0008 010000180000 ");
    puts("PASS no room for both: nothing is sent, the play waits");
    player = 0; expect(PLAY, -1, "");
    puts("PASS no player: nothing is sent");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as d:
    p = Path(d) / "t.c"; p.write_text(C.replace("#include <sys/types.h>", "#include <sys/types.h>\n#include <stdlib.h>"))
    subprocess.run(["cc", "-std=gnu11", "-Wall", "-o", str(Path(d) / "t"), str(p)], check=True)
    r = subprocess.run([str(Path(d) / "t")], capture_output=True, text=True); print(r.stdout.strip()); r.check_returncode()
print("COMPLETE local_guard_test.py")
