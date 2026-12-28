#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""The sound settings (main.c): the exact lines discfw gets for each choice in the menus. A wrong word is only heard, never seen."""
from pathlib import Path
import subprocess, tempfile

app = Path(__file__).resolve().parents[1]
main = (app / 'main.c').read_text()
code = main[main.index('int ui_eq_apply('):main.index('/* Central EQ selection')] + main[main.index('int ui_set_dre('):main.index('/* Artist / Album Artist grouping')]
harness = r'''
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
static char got[4000];
static int link_down, store_bad;
static int discfw_send(const char *f, ...) {
    char l[2100];
    va_list a;
    va_start(a, f);
    vsnprintf(l, sizeof l, f, a);
    va_end(a);
    if (link_down) return -1;
    snprintf(got + strlen(got), sizeof got - strlen(got), "%s;", l);
    return 0;
}
static int discfw_set(const char *k, int v) { return discfw_send("set %s %d", k, v); }
static int eqstore_load(void) { return store_bad ? -1 : 0; }
static int eqstore_text(int p, char *o, size_t n) { snprintf(o, n, "curve%d", p); return 0; }
''' + code + r'''
static void want(const char *call, int rc, int rc_want, const char *lines) {
    if (rc != rc_want || strcmp(got, lines)) {
        printf("FAIL %s: %d \"%s\", expected %d \"%s\"\n", call, rc, got, rc_want, lines);
        assert(0);
    }
    got[0] = 0;
}
#define W(call, lines) want(#call, call, 0, lines)
#define OUTS(v) "set eq.jack35 " v ";set eq.jack44 " v ";set eq.spdif " v ";set eq.bt " v ";set eq.usb " v ";"
int main(void) {
    W(ui_set_dre(1), "set audio.dre 1;"); W(ui_set_dre(0), "set audio.dre 0;"); W(ui_set_dre(-1), "");
    W(ui_set_dac_filter(0), "set audio.filter fast_ll;"); W(ui_set_dac_filter(1), "set audio.filter slow_ll;");
    W(ui_set_dac_filter(2), "set audio.filter slow_pc;"); W(ui_set_dac_filter(3), "set audio.filter fast_pc;");
    W(ui_set_dac_filter(4), "set audio.filter nos;"); W(ui_set_dac_filter(5), "set audio.filter wideband;"); W(ui_set_dac_filter(6), "");
    W(ui_set_replay_gain(0), "set play.replaygain off;"); W(ui_set_replay_gain(1), "set play.replaygain track;"); W(ui_set_replay_gain(2), "set play.replaygain album;");
    W(ui_set_memory(0), "set play.resume off;"); W(ui_set_memory(1), "set play.resume position;"); W(ui_set_memory(2), "set play.resume song;"); W(ui_set_memory(-1), "");
    W(ui_set_balance(0), "set audio.balance 0;"); W(ui_set_balance(7), "set audio.balance 7;"); W(ui_set_balance(-1), "set audio.balance -1;"); W(ui_set_balance(-100), "");
    W(ui_eq_apply(0, 0), OUTS("")); W(ui_eq_apply(3, 0), "eq put name=Disco text=curve3;" OUTS("my:Disco")); W(ui_eq_apply(12, 1), "eq put name=Disco text=curve12;");
    store_bad = 1; want("no presets", ui_eq_apply(3, 0), -1, "");                       /* discfw keeps what it had */
    link_down = 1; want("no link", ui_set_dac_filter(2), -1, "");
    puts("sound_settings_test: ok");
}
'''
with tempfile.TemporaryDirectory() as t:
    p = Path(t)
    (p / 'test.c').write_text(harness)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', str(p / 'test.c'), '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)
