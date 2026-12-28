#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The cover cache on the card (artcache.c) keeps a picture once, however many songs carry it; entries of older versions (a
folder per song) are taken over, and damage only ever means decoding again."""
from pathlib import Path
import os, shutil, struct, subprocess, tempfile
app = Path(__file__).resolve().parents[1]
fails = 0
def check(what, ok):
    global fails
    fails += not ok
    print(("ok   " if ok else "FAIL ") + what)
def bmp(size, tone):
    pixels = (bytes((tone, 71, 209)) * size + bytes(-size * 3 % 4)) * size
    return b'BM' + struct.pack('<IHHI', 54 + len(pixels), 0, 0, 54) + struct.pack('<IiiHHIIiiII', 40, size, size, 1, 24, 0, len(pixels), 0, 0, 0, 0) + pixels
with tempfile.TemporaryDirectory(prefix='disco-artcache-') as td:
    root = Path(td)
    sd = root / 'sd'
    cache = sd / '.diskos/artcache'
    sd.mkdir()
    (root / 'm.c').write_text(r'''
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "artcache.h"
int sd_io_begin(void){return 1;} void sd_io_end(void){}
int sd_write_begin(void){return 1;} void sd_write_end(void){}
/* put SONG c t b sharp | get SONG c t b sharp | has SONG | key SONG */
int main(int n, char **v) {
    char fp[24];
    if (!strcmp(v[1], "albums")) {                          /* albums FROM TO FLUSH COUNT: how many were done before; then they are */
        int had = 0;
        for (int i = atoi(v[2]); i < atoi(v[3]); i++) had += artcache_album_done(artcache_album_key("Album", i), atoi(v[5]));
        for (int i = atoi(v[2]); i < atoi(v[3]); i++) artcache_album_add(artcache_album_key("Album", i));
        if (atoi(v[4])) artcache_album_flush();
        for (int i = atoi(v[2]); i < atoi(v[3]); i++) if (!artcache_album_done(artcache_album_key("Album", i), atoi(v[5]))) return 8;
        printf("%d", had);
        return 0;
    }
    if (artcache_key(v[2], fp, sizeof fp)) return 9;
    if (!strcmp(v[1], "key")) { puts(fp); return 0; }
    if (!strcmp(v[1], "has")) return !artcache_has(v[2]);
    if (!strcmp(v[1], "put")) { artcache_put_if(v[2], fp, v[3], v[4], v[5]); if (n > 6) artcache_put_sharp_if(v[2], fp, v[6]); return 0; }
    if (artcache_get(v[2], v[3], v[4], v[5])) return 1;
    return n > 6 && artcache_get_sharp(v[2], v[6]) ? 2 : 0;
}''')
    exe = root / 'm'
    subprocess.run(['cc', '-O1', '-g', '-w', '-fsanitize=address,undefined', '-D_GNU_SOURCE', '-DLV_CONF_INCLUDE_SIMPLE', '-ffunction-sections', '-I' + str(app),
                    f'-DART_SD_ROOT="{sd}"', str(root / 'm.c'), str(app / 'artcache.c'), str(app / 'art.c'), '-Wl,--gc-sections', '-pthread', '-lm', '-o', str(exe)], check=True)
    def run(*a): return subprocess.run([str(exe), *map(str, a)], capture_output=True, text=True, timeout=20)
    def pics(tone):                                        # what a decode of the picture `tone` gives
        out = []
        for name, data in (('c', bmp(148, tone)), ('t', bmp(42, tone)), ('b', bmp(360, tone)), ('s', bytes((tone, 1, 2, 255)) * 364 * 364)):
            p = root / f'{name}{tone}'
            p.write_bytes(data)
            out.append(p)
        return out
    def song(name):
        p = sd / name
        p.write_bytes(name.encode())
        return p
    def got(s, tone, sharp=True):                          # the song's cover comes back as exactly that picture
        out = [root / ('out' + x) for x in 'ctbs'][:4 if sharp else 3]
        r = run('get', s, *out)
        return r.returncode == 0 and all(o.read_bytes() == p.read_bytes() for o, p in zip(out, pics(tone)))
    folders = lambda: sorted(p.parent.name for p in cache.glob('*/*/c.bmp'))
    lines = lambda: sum(p.stat().st_size for p in cache.glob('*/songs')) / 24
    album = [song(f'{i}.flac') for i in range(12)]
    other = song('other.flac')
    for s in album: run('put', s, *pics(10))
    run('put', other, *pics(20))
    check('12 songs with one picture and 1 with another: 2 pictures on the card', len(folders()) == 2 and lines() == 13)
    check('every song gets its own cover', all(got(s, 10) for s in album) and got(other, 20))
    before = lines()
    for s in album: run('put', s, *pics(10))
    check('storing again adds nothing', len(folders()) == 2 and lines() == before)
    album[0].write_bytes(b'a new cover in it')
    check('an edited song has no cover until it is decoded again', run('has', album[0]).returncode == 1)
    run('put', album[0], *pics(30))
    check('its new picture is its own', got(album[0], 30) and got(album[1], 10) and len(folders()) == 3)

    # entries of up to 5.3.0: a folder per song, named after the song
    old = [song(f'old{i}.mp3') for i in range(5)]
    def old_entry(s, tone, sharp):
        fp = run('key', s).stdout.strip()
        d = cache / fp[:2] / fp
        d.mkdir(parents=True)
        for name, p in zip(('c.bmp', 't.bmp', 'b.bmp', 'p7.bgra')[:4 if sharp else 3], pics(tone)): shutil.copy(p, d / name)
        return d
    was = [old_entry(s, 40, i == 3) for i, s in enumerate(old)]
    check('entries of an older version are found', all(run('has', s).returncode == 0 for s in old))
    check('and end up as one picture, sharp version included', all(got(s, 40) for s in old) and not any(d.exists() for d in was) and len(folders()) == 4)

    # damage
    f = next(cache.glob('*/songs'))
    with open(f, 'ab') as x: x.write(b'torn line')
    fp = lambda s: run('key', s).stdout.strip()
    n = 0
    while True:                                            # a new song whose line goes into that very file
        n += 1
        s = song(f'n{n}.flac')
        if fp(s)[:2] == f.parent.name: break
        s.unlink()
    run('put', s, *pics(20))
    check('a line cut off by a power cut does no harm', got(s, 20) and f.stat().st_size % 24 == 0)
    d = [p for p in cache.glob('*/*/c.bmp') if p.read_bytes() == pics(20)[0].read_bytes()][0].parent
    (d / 'b.bmp').write_bytes(b'short')
    check('a damaged picture counts as missing', run('has', other).returncode == 1)
    run('put', other, *pics(20))
    check('and is mended for all its songs', got(other, 20) and got(s, 20))
    shutil.rmtree(d)
    check('a deleted picture too', run('has', other).returncode == 1 and got(album[2], 10))
    # the list of albums the background job is done with
    done = cache / 'albums'
    had = lambda *a: int(run('albums', *a).stdout or -1)
    check('no album is done at first', had(0, 1000, 1, 1000) == 0 and done.stat().st_size == 8000)
    check('after a restart all are, and only a new one is left', had(0, 1001, 1, 1000) == 1000 and done.stat().st_size == 8008)
    check('switched off in the middle, few are looked at again', had(2000, 2100, 0, 1000) == 0 and had(2000, 2100, 1, 1000) == 96)
    with open(done, 'ab') as x: x.write(b'torn')
    check('a torn end does no harm', had(3000, 3001, 1, 1000) == 0 and had(3000, 3001, 1, 1000) == 1 and done.stat().st_size % 8 == 0)
    check('a list full of albums that are gone starts anew', had(0, 10, 1, 10) == 0 and done.stat().st_size == 80)
print('artcache_share: ' + (f'{fails} failed' if fails else 'all passed'))
raise SystemExit(bool(fails))
