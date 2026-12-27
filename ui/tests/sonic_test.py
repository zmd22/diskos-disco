#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Smart Playlists (sonic.c): the scan stops and goes on without losing or repeating songs, waits when it must, survives a damaged file,
songs that crash the helper and a pulled card, and the picks are the closest songs. Small library, stand-in for diskos-sonic."""
import os, random, sqlite3, subprocess, tempfile, time
from pathlib import Path
UI = Path(__file__).resolve().parents[1]
W = [.25] + [1] * 9 + [3 / 13] * 13
OFF, RUNNING, PAUSED, CHARGER, LIBRARY, CARD, MODE, MEMORY, DONE, BROKEN = range(10)
random.seed(4)
def dist(a, b): return sum(w * (x - y) ** 2 for w, x, y in zip(W, a, b))
with tempfile.TemporaryDirectory(prefix='sonic-') as tmp:
    t = Path(tmp); card = t / 'card'; card.mkdir(); log = t / 'log'; store = t / 'sound.db'
    def cc(out, *flags):
        subprocess.run(['gcc', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', f'-I{UI}', *flags, '-o', str(t / out), '-lpthread', '-lm'], check=True)
    cc('helper', '-DFAKE_HELPER', f'-DLOG="{log}"', str(UI / 'tests/sonic_test.c'))
    subprocess.run(['gcc', '-O1', '-w', '-DSQLITE_THREADSAFE=1', '-DSQLITE_OMIT_LOAD_EXTENSION', '-c', str(UI / 'sqlite3.c'), '-o', str(t / 'sqlite3.o')], check=True)
    mem, pages = t / 'meminfo', t / 'pagetypeinfo'
    mem.write_text('MemAvailable:   40000 kB\n'); pages.write_text('')
    for out, vary in (('run', 0), ('vary', 1)): cc(out, f'-DSONIC_VARY={vary}', f'-DSONIC_MEMINFO="{mem}"', f'-DPAGETYPE_PATH="{pages}"', f'-DSONIC_HELPER="{t}/helper"', f'-DSONIC_FILE="{store}"', f'-DSONIC_DB="{t}/song.db"', str(UI / 'tests/sonic_test.c'), str(UI / 'sonic.c'), str(t / 'sqlite3.o'))
    db = sqlite3.connect(t / 'song.db')
    db.execute('CREATE TABLE SONG(ID INTEGER PRIMARY KEY,PATH TEXT,OFFSET INTEGER,DURATION INTEGER,IS_ISO INTEGER,IS_DSD INTEGER,TITLE TEXT,ARTIST TEXT,ALBUM TEXT,ALBUM_ARTIST TEXT)')
    db.execute('CREATE TABLE PLAY_LOG(ID INTEGER PRIMARY KEY,AT INTEGER,MS INTEGER,PATH TEXT,TITLE TEXT)')
    F, N = {}, 300
    def song(i, f, title=None, artist=None, album=None, dur=200000, dsd=0):
        p = card / f'{i}.flac'; p.write_text(f if isinstance(f, str) else ' '.join('%.6f' % x for x in f)); F[i] = f
        db.execute('INSERT OR REPLACE INTO SONG VALUES(?,?,0,?,0,?,?,?,?,NULL)', (i, str(p), dur, dsd, title or f'T{i}', artist or f'A{i % 40}', album or f'B{i // 10}'))
    for i in range(1, N + 1):
        g = (i // 10) % 6                                     # albums of ten; six kinds of sound
        song(i, [random.gauss([-.6, -.3, 0, .3, .6, .8][g] if k % 3 else 0, .15) for k in range(23)])
    song(41, F[40], title='T40', artist='A0')                 # the same song on another album
    song(50, 'bad'); song(51, 'crash'); song(52, [0] * 23, dsd=1); song(53, F[40], dur=5000)
    db.commit()
    def run(*cmds, exe='run'):
        p = subprocess.Popen([str(t / exe)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        out, err = p.communicate('\n'.join(cmds) + '\n', timeout=120)
        assert p.returncode == 0 and 'ERROR' not in err, err[-3000:]
        return [l.split('|') for l in out.splitlines()]
    heard = lambda: [int(l.split()[1]) for l in log.read_text().splitlines() if l.startswith('song')]
    recs = lambda: (store.stat().st_size - 24) / 108

    pages.write_text('Pages per block:  4096\n\nNumber of blocks type     Unmovable      Movable  Reclaimable   HighAtomic\n'
                     'Node 0, zone   Normal            2            4            1            1\n')
    r = run('tick 1 1 0', 'until 7 3000')
    assert int(r[0][1]) == MEMORY and not log.exists(), r     # 40 MB "available", but the kernel holds 16 of them back
    pages.write_text('')
    print('PASS memory the kernel holds back does not count as free')

    r = run('tick 1 1 0', 'atleast 60 9000', 'stop', 'until 5 3000')
    assert int(r[1][1]) == CARD and 60 <= int(r[1][2]) < N, r
    n1 = recs(); assert n1 >= 59, n1
    assert abs(len(heard()) - n1) <= 2                        # at most the one it was at is heard again
    print('PASS stops at once, everything heard so far is kept')

    r = run('tick 1 1 0', 'until 8 20000')
    assert r[0][1:5] == [str(DONE), str(N), str(N), '3'], r      # bad, crash, DSD
    assert r[0][6] == '300 songs, 3 can\'t be read', r
    assert len(heard()) <= N + 1 and recs() == N - 1, (len(heard()), recs())      # all but the DSD one
    print('PASS goes on where it was; a crash and an unreadable file cost one song each')
    args = [l for l in log.read_text().splitlines() if l.startswith('start')]
    assert all('--share 25 --cores 1' in a and '--piece 30' in a for a in args), args

    n = len(heard()); run('tick 1 1 0', 'until 8 9000'); assert len(heard()) == n
    song(7, F[7], dur=260000); song(N + 1, F[8]); db.commit()
    r = run('tick 1 1 0', 'until 8 9000')
    assert sorted(heard()[n:]) == [7, N + 1] and recs() == N, (heard()[n:], recs())
    print('PASS only new and changed songs are heard again, in the changed one\'s old place')

    with open(store, 'ab') as f: f.write(b'half a record')
    with open(store, 'r+b') as f: f.seek(24 + 108 * 20 + 30); f.write(b'\xff\xff\xff\xff')
    n = len(heard()); r = run('tick 1 1 0', 'until 8 9000')
    assert len(heard()) - n == 1 and int(r[0][2]) == N + 1, (heard()[n:], r)
    n = len(heard()); run('tick 1 1 0', 'until 8 9000'); assert len(heard()) == n, heard()[n:]
    print('PASS a torn end and a damaged record are repaired')

    keep = store.read_bytes(); store.unlink()
    for cmds, state in ((['cfg 2 1', 'tick 1 0 0'], CHARGER), (['cfg 1 1', 'tick 1 1 0'], PAUSED), (['scan 1', 'tick 1 1 0'], LIBRARY),
                        (['tick 0 1 0'], CARD), (['tick 1 1 1'], MODE), (['cfg 0 0', 'tick 1 1 0'], OFF)):
        n = len(heard()); r = run(*cmds, 'sleep 60', 'show'); assert int(r[0][1]) == state and len(heard()) == n, (cmds, r)
    r = run('cfg 2 1', 'tick 1 1 0', 'atleast 30 9000', 'tick 1 0 0', 'until 3 3000', 'sleep 100', 'show', 'tick 1 1 0', 'until 8 20000')
    assert int(r[1][1]) == CHARGER and r[1][2] == r[2][2] and int(r[3][1]) == DONE, r
    print('PASS waits for charger, card, library and mode; unplugging stops it, plugging in goes on')
    r = run('cfg 3 1', 'cfg 4 1', 'tick 1 1 0', 'until 8 9000')                    # another length: nothing is heard again
    n = len(heard()); run('cfg 4 2', 'tick 1 1 0', 'until 8 9000'); assert len(heard()) == n
    store.unlink(); run('cfg 3 1', 'cfg 4 1', 'tick 1 1 0', 'until 8 20000')
    assert any('--share 0 --cores 0' in l and '--piece 60' in l for l in log.read_text().splitlines())
    print('PASS full speed and another length reach the helper; what was heard stays valid')

    # the picks
    db.execute('UPDATE SONG SET TITLE="T12",ARTIST="A12" WHERE ID=13'); db.commit(); rows = {i: (a, b, c, d) for i, a, b, c, d in db.execute('SELECT ID,TITLE,ARTIST,ALBUM,DURATION FROM SONG')}
    ok = [i for i in F if not isinstance(F[i], str) and i != 52 and rows[i][3] >= 20000]
    def choose(order, seed, want):
        out = [seed]
        for i in order:
            if len(out) == want: break
            if any(rows[j][:2] == rows[i][:2] for j in out) or sum(rows[j][1] == rows[i][1] for j in out) >= 3: continue
            out.append(i)
        return out
    for seed in (40, 12, 133):
        r = run(f'pick 0 {seed} 30'); got = [int(x) for x in r[0][3].split()]
        want = choose(sorted((i for i in ok if i != seed), key=lambda i: dist(F[seed], F[i])), seed, 30)
        assert r[0][2] == '2' and got == want, (got, want)
        assert not (40 in got and 41 in got)
        r = run(f'pick 1 {seed} 20'); got = [int(x) for x in r[0][3].split()]
        left, cur, want = set(ok) - {seed}, seed, [seed]
        while len(want) < 20:
            i = min(left, key=lambda i: dist(F[cur], F[i])); left.remove(i)
            if not (any(rows[j][:2] == rows[i][:2] for j in want) or sum(rows[j][1] == rows[i][1] for j in want) >= 3): want.append(i); cur = i
        assert got == want, (got, want)
        r = run(f'pick 2 {seed} 8'); got = [rows[int(x)][2] for x in r[0][3].split()]
        al = {}
        for i in ok + [53]: al.setdefault(rows[i][2], []).append(F[i])
        mean = {a: [sum(c) / len(v) for c in zip(*v)] for a, v in al.items() if len(v) >= 3}
        own = rows[seed][2]; assert own not in got
        want = sorted((a for a in mean if a != own), key=lambda a: dist(mean[own], mean[a]))[:8]
        assert got == want, (got, want)
    print('PASS closest songs, journey and albums match a second calculation; no song twice, three per artist')
    ids = lambda r: [int(x) for x in r[3].split()]
    near = sorted((i for i in ok if i != 133), key=lambda i: dist(F[133], F[i]))
    for kind in (0, 1):
        r = [ids(x) for x in run(*[f'pick {kind} 133 20'] * 2 + ['sleep 5'] + [f'pick {kind} 133 20'] * 6, exe='vary')]
        assert len({tuple(x) for x in r}) > 4 and all(x[0] == 133 and len(set(x)) == 20 for x in r), r
        if not kind: assert all(near.index(i) < 80 for x in r for i in x[1:]), r         # (doubles and the three per artist use places too)
        songs = [(rows[i][0], rows[i][1]) for i in r[0]]; assert len(set(songs)) == 20 and max(sum(a == b for _, b in songs) for _, a in songs) <= 3
    first = ids(run('pick 0 133 20')[0])[1:11]
    db.executemany('INSERT INTO PLAY_LOG(AT,MS,PATH,TITLE) SELECT 0,1000,PATH,TITLE FROM SONG WHERE ID=?', [(i,) for i in first]); db.commit()
    for exe in ('run', 'vary'):
        for kind in (0, 1): assert not set(first) & set(ids(run(f'pick {kind} 133 20', exe=exe)[0])), (exe, kind)
    db.execute('INSERT INTO PLAY_LOG(AT,MS,PATH,TITLE) SELECT 0,1000,PATH,TITLE FROM SONG'); db.commit()
    assert len(ids(run('pick 0 133 20', exe='vary')[0])) == 20
    db.execute('DELETE FROM PLAY_LOG'); db.commit()
    print('PASS another list each time, from the closest songs; songs heard lately stay out while there are others')

    # Mix with "Follow Recent Songs"
    usual = sum(W)
    libvar = lambda: [sum((F[i][k] - sum(F[j][k] for j in others) / len(others)) ** 2 for i in others) / len(others) for k in range(23)]
    def follow(seed, rec):                                    # the same sum, written again
        far = sorted(dist(F[seed], F[i]) for i in others)
        rec = [i for i in rec if sum(x < dist(F[seed], F[i]) for x in far) * 2 <= len(far)]
        if len(rec) < 3: return W
        S = [F[seed]] + [F[i] for i in rec]; lib = libvar(); v = []
        for k in range(23):
            m = sum(x[k] for x in S) / len(S); v.append(sum((x[k] - m) ** 2 for x in S) / (len(S) - 1) / lib[k])
        v[10:] = [sum(v[10:]) / 13] * 13
        w = [W[k] * min(5, max(.2, (len(S) + 1) / (len(S) * v[k] + 1))) for k in range(23)]
        w = [x * usual / sum(w) for x in w]
        return [min(w[0], .25)] + w[1:]
    def played(songs, ago=60, ms=150000):
        db.execute('DELETE FROM PLAY_LOG')
        for n, i in enumerate(songs): db.execute('INSERT INTO PLAY_LOG(AT,MS,PATH,TITLE) SELECT ?,?,PATH,TITLE FROM SONG WHERE ID=?', (int(time.time()) - ago - 200 * (len(songs) - n), ms, i))
        db.commit()
    moved = 0
    for seed in (133, 12, 77):
        others = [i for i in ok if i != seed]; close = sorted(others, key=lambda i: dist(F[seed], F[i]))
        def want(rec, heard, seed=seed):
            w = follow(seed, rec); d2 = lambda i: sum(x * (a - b) ** 2 for x, a, b in zip(w, F[seed], F[i]))
            return choose([i for i in sorted(others, key=d2) if i not in heard], seed, 10)
        few, rec, far = close[30:32], close[20:90:14][:5], close[-5:]
        for songs, use, kw in ((rec, rec, {}), (rec + few, (rec + few)[-5:], {}), (few, [], {}), (far, [], {}), (rec, [], dict(ms=40000)), (rec, [], dict(ago=20000)), (rec, [], dict(ago=-9000)), ([], [], {})):
            played(songs, **kw)
            on, off, like = [ids(x) for x in run('cfg 5 1', f'pick 3 {seed} 10', 'cfg 5 0', f'pick 3 {seed} 10', f'pick 0 {seed} 10')]
            assert off == like == want([], songs), (seed, songs, off, like)
            assert on == want(use, songs), (seed, songs, kw, on, want(use, songs))
            assert use or on == off
            moved += on != off
        assert follow(seed, rec)[0] <= .25
    assert moved >= 3, moved
    played([])
    print('PASS Mix follows what the last songs have in common; off, skipped, few, old and far-off songs change nothing')

    # two albums with one name; a compilation without an album artist; one album in two folders
    old = db.execute('SELECT ID,PATH,ALBUM,ARTIST FROM SONG').fetchall()
    db.execute('UPDATE SONG SET ALBUM="Hits",ALBUM_ARTIST="X",PATH=replace(PATH,"/card/","/card/../card/") WHERE ID BETWEEN 100 AND 109')
    db.execute('UPDATE SONG SET ALBUM="Hits",ALBUM_ARTIST="Y" WHERE ID BETWEEN 110 AND 119')
    for i in range(110, 115): (card / 'two').mkdir(exist_ok=True); (card / 'two' / f'{i}.flac').write_text(' '.join('%.6f' % x for x in F[i])); db.execute('UPDATE SONG SET PATH=? WHERE ID=?', (str(card / 'two' / f'{i}.flac'), i))
    db.commit(); r = run('tick 1 1 0', 'until 8 9000', 'pick 2 133 40')[1]
    got = [{int(x) for x in a.split(',')} for a in r[4].split()]
    assert len(got) == len(ids(r)) and all(i in a for i, a in zip(ids(r), got)), r
    assert set(range(100, 110)) in got and set(range(110, 120)) in got and set(range(120, 130)) in got, got
    got = [{int(x) for x in a.split(',')} for a in run('pick 2 101 40')[0][4].split()]
    assert set(range(110, 120)) in got and not any(101 in a for a in got), got
    for i, p, a, b in old: db.execute('UPDATE SONG SET PATH=?,ALBUM=?,ARTIST=?,ALBUM_ARTIST=NULL WHERE ID=?', (p, a, b, i))
    db.commit(); run('tick 1 1 0', 'until 8 9000')
    print('PASS albums that share a name stay apart; compilations and albums in two folders stay whole')
    n = len(heard()); r = run('tick 1 1 0', 'until 8 9000', 'pick 0 40 10', 'stop')      # a restart with every song scanned already
    assert int(r[0][1]) == DONE and r[1][2] == '2' and len(heard()) == n, r
    print('PASS picks after a restart with nothing left to scan')
    store.unlink(); n = len(heard())
    r = run('pick 0 40 10'); assert r[0][2] == '3' and heard()[n:] == [40], r      # nothing scanned yet: too few
    r = run('pick 0 50 10', 'pick 0 9999 10'); assert [x[2] for x in r] == ['5', '4'], r
    r = run('tick 1 1 0', 'atleast 50 9000', 'pick 0 40 10', 'until 8 20000')
    assert r[1][2] == '2' and int(r[2][1]) == DONE, r
    print('PASS an unscanned song is heard on the spot; picking during the scan')
    (card / '200.flac').write_text('slow'); store.unlink()
    a = time.time(); r = run('tick 1 1 0', 'sleep 2500', 'stop', 'until 5 3000', 'tick 1 1 0', 'sleep 300', 'cfg 0 0', 'tick 1 1 0', 'until 0 2000', 'sleep 200')
    a = time.time() - a; left = subprocess.run(['pgrep', '-af', str(t / 'helper')], capture_output=True, text=True).stdout
    assert a < 6 and not left, (a, left, r)
    print('PASS a song in progress never holds up stopping or switching off')
