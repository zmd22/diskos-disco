#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""What discfw.c makes of discsys's lines: a restart and a power-off come as the same line with another number, the screen can be
dark although Disco didn't ask for it, the USB DAC's rate comes in two spellings. And after a lost connection the brightness is sent again."""
import os, pathlib, socket, subprocess, tempfile
UI = pathlib.Path(__file__).resolve().parent.parent
MAIN = r'''
#include <stdio.h>
#include <unistd.h>
#include "discfw.h"
static discfw_state_t d;
void ui_loop_wake(void) { discfw_get_state(&d); printf("%d %d %d %d\n", d.shutting_down, d.screen_off, d.screen_offs, d.uac_rate); fflush(stdout); }
int main(void) {
    discfw_brightness(23);
    discfw_start();
    for (;;) pause();
}
'''
# line from discsys -> shutting_down, screen_off, screen_offs, uac_rate
STEPS = [("!state mode=usbdac screen=on uacrate=48000", "0 0 0 48000"), ("!uac rate=96000", "0 0 0 96000"), ("!uac rate=0", "0 0 0 0"),
         ("!screen state=off by=key", "0 1 1 0"), ("!state mode=player screen=off uacrate=0", "0 1 1 0"), ("!screen state=on by=key", "0 0 1 0"),
         ("!screen state=off by=key", "0 1 2 0"), ("!shutdown reboot=0", "1 1 2 0"), ("!shutdown reboot=1", "2 1 2 0")]
with tempfile.TemporaryDirectory(prefix="discfw-state-") as tmp:
    pathlib.Path(tmp, "m.c").write_text(MAIN)
    system = os.path.exists("/usr/include/sqlite3.h")
    subprocess.run(["gcc", "-g", "-w", f'-DDISCFW_DATA="{tmp}"', f"-I{UI}", f"{tmp}/m.c", str(UI / "discfw.c"), str(UI / "sysconfig.c"),
                    *(["-lsqlite3"] if system else [str(UI / "sqlite3.c"), "-lm", "-ldl"]), "-lpthread", "-o", f"{tmp}/run"], check=True)
    s = socket.socket(socket.AF_UNIX); s.bind(f"{tmp}/discsys.sock"); s.listen(4); s.settimeout(10)
    p = subprocess.Popen([f"{tmp}/run"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env={**os.environ, "DISC_RUN_DIR": tmp})
    try:
        for again in range(2):                             # the second time after a lost connection
            c = s.accept()[0]; c.settimeout(10); f = c.makefile()
            for l in f:
                if l == "set ui.brightness 23\n": break
                assert l != "bt list\n", "the brightness wasn't sent"
            if again: break
            for line, want in STEPS:
                c.sendall(line.encode() + b"\n")
                got = p.stdout.readline().strip()
                assert got == want, (line, got, want)
            f.close(); c.shutdown(socket.SHUT_RDWR); c.close()
    finally: p.kill()
print("PASS: power-off, darkness, brightness and the USB DAC's rate are taken from and given to discsys")
