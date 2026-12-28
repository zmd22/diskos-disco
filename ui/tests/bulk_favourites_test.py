#!/usr/bin/env python3
"""Bulk "Add to Favourites" with the real SQLite functions; the screen and the card are stand-ins."""
from pathlib import Path
import subprocess
import tempfile
ui = Path(__file__).resolve().parents[1]

def fn(src, signature):
    start = src.index(signature)
    opening = src.index('{', start)
    depth, end = 1, opening + 1
    while depth:
        depth += (src[end] == '{') - (src[end] == '}')
        end += 1
    return src[start:end]

db = (ui/'musicdb.c').read_text()
f = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sqlite3.h"
static sqlite3 *handle;static int admitted=1,leases,exits;static char toast[100];
static sqlite3 *db(void){return handle;}
static sqlite3 *db_read(void){return handle;}
static int sd_io_begin(void){if(!admitted)return 0;leases++;return 1;}
static void sd_io_end(void){assert(leases>0);leases--;}
static const char *colt(sqlite3_stmt *s,int n){const char *p=(const char*)sqlite3_column_text(s,n);return p?p:"";}
static void ui_toast(const char *s){snprintf(toast,sizeof toast,"%s",s);}
typedef struct mp_host {uint8_t *sel;int cap;int (*collect)(const uint8_t*,int,int**);} mp_host_t;
static void mp_exit(mp_host_t *h){(void)h;exits++;}
static int chosen=1;
static int collect(const uint8_t *s,int cap,int **out){(void)s;(void)cap;*out=malloc(chosen*sizeof **out);for(int i=0;i<chosen;i++)(*out)[i]=i+1;return chosen;}
'''
for sig in ('int mdb_song_path(', 'static int mdb_is_favorite_path_leased(', 'int mdb_is_favorite_path(', 'static int mdb_set_favorite_path_leased(', 'int mdb_set_favorite_path('):
    f += '\n'+fn(db, sig)
mp = (ui/'multipick.c').read_text()
f += '\n'+fn(mp,'static int songs_of(')+'\n'+fn(mp,'static void act_favourite(')
f += r'''
static void sql(const char *s){assert(sqlite3_exec(handle,s,0,0,0)==SQLITE_OK);}
static int rows(void){sqlite3_stmt *s;assert(sqlite3_prepare_v2(handle,"SELECT COUNT(*) FROM MY_LOVE",-1,&s,0)==SQLITE_OK);assert(sqlite3_step(s)==SQLITE_ROW);int n=sqlite3_column_int(s,0);sqlite3_finalize(s);return n;}
int main(void){
 assert(sqlite3_open(":memory:",&handle)==SQLITE_OK);
 sql("CREATE TABLE SONG(ID INTEGER PRIMARY KEY,PATH TEXT,TITLE TEXT);CREATE TABLE MY_LOVE(ID INTEGER PRIMARY KEY,PATH TEXT,TITLE TEXT);INSERT INTO SONG VALUES(1,'/a.flac','A'),(2,'/b.flac','B');");
 mp_host_t h={.collect=collect};
 sql("PRAGMA query_only=ON;");assert(mdb_set_favorite_path("/a.flac",1)==0);act_favourite(&h);assert(rows()==0);
 assert(!exits && !strcmp(toast,"Couldn't add favourites"));
 sql("PRAGMA query_only=OFF;");act_favourite(&h);assert(exits==1 && rows()==1);
 act_favourite(&h);assert(exits==2 && rows()==1); /* retry is idempotent */
 sql("CREATE TRIGGER fail_b BEFORE INSERT ON MY_LOVE WHEN NEW.PATH='/b.flac' BEGIN SELECT RAISE(FAIL,'test denied'); END;");
 chosen=2;act_favourite(&h);assert(exits==2 && rows()==1 && !strcmp(toast,"1 saved, 1 failed"));
 admitted=0;act_favourite(&h);assert(exits==2 && !strcmp(toast,"Couldn't add favourites"));assert(!leases);
 sqlite3_close(handle);puts("PASS favourites: real SQLite success, read-only denial, partial trigger failure, retry and storage refusal");
}
'''
with tempfile.TemporaryDirectory(prefix='disco-fav-') as tmp:
    root=Path(tmp)
    path=root/'favourites.c';path.write_text(f)
    subprocess.run(['cc','-O0','-std=gnu11','-Wall','-Wextra','-Wno-unused-function','-I'+str(ui),str(path),str(ui/'sqlite3.c'),
                    '-pthread','-ldl','-lm','-o',str(root/'favourites')],check=True)
    subprocess.run([str(root/'favourites')],check=True,timeout=10)
