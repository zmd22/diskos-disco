#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""discsys announces a restart and a power-off with the same line, "!shutdown reboot=0|1": discfw.c has to tell them apart."""
import os, pathlib, socket, subprocess, tempfile
UI = pathlib.Path(__file__).resolve().parent.parent
MAIN = r'''
#include <stdio.h>
#include <unistd.h>
#include "discfw.h"
void ui_loop_wake(void) { }
int main(void) {
    discfw_state_t d = { 0 };
    discfw_start();
    for (int i = 0; i < 500 && !d.shutting_down; i++) usleep(10000), discfw_get_state(&d);
    printf("%d", d.shutting_down);
}
'''
with tempfile.TemporaryDirectory(prefix="discfw-down-") as tmp:
    pathlib.Path(tmp, "m.c").write_text(MAIN)
    system = os.path.exists("/usr/include/sqlite3.h")
    subprocess.run(["gcc", "-g", "-w", f'-DDISCFW_DATA="{tmp}"', f"-I{UI}", f"{tmp}/m.c", str(UI / "discfw.c"), str(UI / "sysconfig.c"),
                    *(["-lsqlite3"] if system else [str(UI / "sqlite3.c"), "-lm", "-ldl"]), "-lpthread", "-o", f"{tmp}/run"], check=True)
    for line, want in ((b"!shutdown reboot=0\n", "1"), (b"!shutdown reboot=1\n", "2")):
        path = f"{tmp}/discsys.sock"
        s = socket.socket(socket.AF_UNIX); s.bind(path); s.listen(4); s.settimeout(10)
        p = subprocess.Popen([f"{tmp}/run"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env={**os.environ, "DISC_RUN_DIR": tmp})
        c = s.accept()[0]
        c.sendall(line)
        got = p.communicate(timeout=15)[0]
        c.close(); s.close(); os.unlink(path)
        assert got == want, (line, got)
print("PASS: a restart and a power-off are told apart")
