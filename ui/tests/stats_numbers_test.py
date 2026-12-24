#!/usr/bin/env python3
"""Listening Stats' numbers from a known listening log (needs host-render; writes /usr/data/fiio/db/song.db)."""
import os, subprocess, tempfile
from pathlib import Path

ui = Path(__file__).resolve().parents[1]
NOW = 1791022170                                             # host_render.c's clock: Saturday 3 October 2026, 10:09 UTC
DAY = 86400

def run(rows, tz='UTC', type_=1, back=0):
    q = lambda s: 'NULL' if s is None else "'" + s.replace("'", "''") + "'"
    sql = ''.join('INSERT INTO PLAY_LOG(AT,MS,PATH,TITLE,ARTIST,ALBUM,AARTIST) VALUES(%d,%d,%s);' % (at, ms, ','.join(map(q, r)))
                  for at, ms, *r in rows)
    f = tempfile.NamedTemporaryFile('w', suffix='.sql')
    f.write(sql)
    f.flush()
    env = dict(os.environ, STATS_SQL=f.name, TZ=tz, STATS_TYPE=str(type_), STATS_BACK=str(back))
    out = subprocess.run([ui / 'tests/host_build/host-render', '16', '0', 'statsapp-numbers', '0', 'x'], env=env, check=True,
                         capture_output=True, text=True).stdout.splitlines()
    first = next(i for i, l in enumerate(out) if l.startswith('plays='))
    head = {k: int(v) for k, v in (p.split('=') for p in out[first].split())}
    return head, [l.split('|') for l in out[first + 1:]]

M = 60000
# copies of a song in other folders, and a file that moved, are one song; another album's version is not
rows = [(NOW - 3000, 3*M, '/A/1.flac', 'Song', 'Band', 'Album', None), (NOW - 2000, 3*M, '/Playlist/1.flac', 'song', 'Band', 'Album', None),
        (NOW - 1000, 3*M, '/Live/1.flac', 'Song', 'Band', 'Live', None), (NOW - 900, 4*M, '/x/01.mp3', None, None, None, None),
        (NOW - 800, 4*M, '/y/01.mp3', '01.mp3', '', '', None)]
h, l = run(rows)
assert (h['plays'], h['songs'], h['albums'], h['artists'], h['min']) == (5, 4, 2, 1, 17), h
assert ['s1 song', 'Band', '2', '/Playlist/1.flac'] in l, l      # the copy played last: that one is played on a tap
assert any(r[0].endswith('01.mp3') for r in l), l                # no tags: the file's name
# artists: a shared credit counts for both, in any case; every one of many is counted
rows = [(NOW - i, M, f'/{i}', f't{i}', f'Artist {i}', 'X', None) for i in range(1, 1500)]
rows += [(NOW - i, M, f'/duo{i}', f'd{i}', 'Anna, BERT', 'Y', None) for i in range(1600, 1603)] + [(NOW - 1700, M, '/b', 'b', 'Bert', 'Z', None)]
h, l = run(rows)
assert h['artists'] == 1501 and l[0][0].lower() == 'a1 bert' and l[0][2] == '4' and l[1][0] == 'a2 Anna' and l[1][2] == '3', (h, l[:3])
# a period is only compared with one that was recorded from its start
sep1 = 1788220800
now_row = (NOW - 60, 5*M, '/a', 'a', 'a', 'a', None)
assert run([now_row, (sep1 + 2*DAY - 7200, 5*M, '/a', 'a', 'a', 'a', None)])[0]['prev'] == 0
assert run([now_row, (sep1 + 7200, 5*M, '/a', 'a', 'a', 'a', None)])[0]['prev'] == 1
# days in a row, counted in local time, on either side of Greenwich
for tz in ('UTC', 'EET-2', 'PST8'):
    h, _ = run([(NOW - d*DAY, 5*M, '/a', 'a', 'a', 'a', None) for d in (0, 1, 2)], tz)
    assert h['days'] == h['streak'] == 3, (tz, h)
assert run([])[0]['plays'] == 0
print('PASS: Listening Stats numbers: copies, untagged files, shared credits, many artists, comparison, days in a row')
