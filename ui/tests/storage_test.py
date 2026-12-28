#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Who may use the card, and when (production code from main.c and sdio.c; only the mount is a stand-in)."""
from pathlib import Path
import os,subprocess,tempfile
app=Path(__file__).resolve().parents[1]
s=(app/"main.c").read_text()
def cut(a,b):
    i=s.index(a);return s[i:s.index(b,i)]
MEDIA="static int storage_media_local(void) {\n    return atomic_load(&g_sd_started) && sd_mounted();\n}\n"
source=(cut("static int sd_mounted(void);","/* Main loop rest.")+cut("static void storage_tick(lv_timer_t *t);","/* A working mode is a boot mode")
        +cut("/* Every 100 ms until the card is open","static int book_session_active(void);")+MEDIA)
assert MEDIA in s
head=r"""
#include <assert.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include "sdio.h"
typedef int lv_timer_t;
static int mounted=1,empty,failed,scans,period;
static void lv_timer_set_period(lv_timer_t *t,uint32_t ms){(void)t;period=(int)ms;}
static int mdb_library_empty(void){return empty;}
static int mdb_load_failed(void){return failed;}
static int scanner_start(void){scans++;return 0;}
static void discshelf_stop(void){}
"""
tests=r"""
static int sd_mounted(void){return mounted;}
int main(void){
    lv_timer_t t=0;
    storage_init();storage_tick(&t);
    assert(!sd_io_allowed() && !sd_io_begin() && !ui_local_playback_allowed() && period==100);
    puts("PASS nothing reads the card before the first screen is up");
    empty=1;atomic_store(&g_sd_started,1);storage_tick(&t);
    assert(sd_io_allowed() && ui_local_playback_allowed() && scans==1);
    storage_tick(&t);assert(period==1000 && scans==1);
    puts("PASS the card opens once, an empty library starts one scan, then the timer rests");
    assert(sd_io_begin() && sd_write_begin());
    ui_sd_quiesce_begin();
    assert(!sd_io_begin() && !sd_write_begin() && !ui_sd_quiesce_drained());
    storage_tick(&t);assert(!sd_io_allowed());
    sd_io_end();sd_write_end();assert(ui_sd_quiesce_drained());
    ui_sd_quiesce_end();assert(sd_io_begin() && sd_write_begin());sd_io_end();sd_write_end();
    puts("PASS a Restart waits for readers and writers, keeps new ones out, and a refused one opens the card again");
    sd_io_hold();mounted=0;storage_tick(&t);assert(!sd_io_allowed());
    empty=0;mounted=1;storage_tick(&t);assert(sd_io_allowed() && scans==1);
    puts("PASS a missing card stays closed until it is mounted");
    puts("HARNESS COMPLETE");
}
"""
with tempfile.TemporaryDirectory(prefix="disco-storage-") as tmp:
    c=Path(tmp)/"test.c";c.write_text(head+source+tests)
    subprocess.run([os.environ.get("CC","cc"),"-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-g","-pthread",
                    "-I",str(app),str(c),str(app/"sdio.c"),"-o",tmp+"/test"],check=True)
    out=subprocess.run([tmp+"/test"],check=True,capture_output=True,text=True,timeout=10).stdout
    print(out,end="");assert out.endswith("HARNESS COMPLETE\n")
