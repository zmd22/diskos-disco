#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 diskOS contributors
"""Disco's discfw player link (ui/ipc_mpd.c) against a real MPD with a silent output.
Needs mpd, a C compiler and libasan; everything lives in a temporary folder. Usage: ipc_mpd_test.py
MPD_TEST_OUTPUT replaces the lines of the output, for a sound card (or one in software) instead of the silent one.
If MPD itself hangs in seeks and skips now and then: glibc before 2.41 can lose wakeups (its bug 25847). The Disc uses uClibc."""
import os, shutil, sqlite3, struct, subprocess, sys, tempfile, time
UI = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
if not shutil.which('mpd'):
    sys.exit('mpd is not installed')

def wav(path, seconds):
    # CD format: MPD can miss a wake-up when a short song is already decoded, and then takes a command only after 64
    # chunks, which is 1.5 s here (16 s with small 8 kHz files)
    n = 44100 * 4 * seconds
    with open(path, 'wb') as f:
        f.write(b'RIFF' + struct.pack('<I', 36 + n) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, 44100, 176400, 4, 16) + b'data' + struct.pack('<I', n) + bytes(n))

with tempfile.TemporaryDirectory() as t:
    card, music = t + '/card', t + '/music'
    os.makedirs(card)
    os.symlink(card, music)                                # the two names of the card, as on the Disc
    exe = t + '/test'
    flags = ['-g', '-O1', '-std=gnu11', '-D_GNU_SOURCE', f'-DDISCFW_DATA="{t}"',
             '-I' + UI, '-I' + UI + '/lvgl', '-DLV_CONF_INCLUDE_SIMPLE', '-Wall', '-Wno-format-truncation']
    subprocess.run(['cc', '-O1', '-w', '-DSQLITE_OMIT_LOAD_EXTENSION', '-c', UI + '/sqlite3.c', '-o', t + '/sqlite3.o'], check=True)
    subprocess.run(['cc', *flags, '-fsanitize=address,undefined', UI + '/tests/ipc_mpd_test.c', UI + '/ipc_mpd.c', UI + '/discfw.c', UI + '/sysconfig.c', UI + '/eqstore.c', f'-DEQ_FILE="{t}/eq.txt"',
                    t + '/sqlite3.o', '-o', exe, '-lpthread', '-lm'], check=True)
    env = dict(os.environ, DISCO_MPD_SOCK=t + '/mpd.sock', DISC_RUN_DIR=t)
    subprocess.run([exe, 'create'], env=env, check=True)
    rows = []
    def song(name, album, artist, genre='Rock', track=0, cue=0, offset=0, ms=8000, file=None):
        path = f'{card}/{file or name + ".wav"}'
        if not os.path.exists(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            wav(path, 9 if cue else 8)
        rows.append((path, os.path.basename(path), name, album, artist, genre, track, cue, offset, ms, len(rows)))
    song('A2', 'Alpha', 'Abe', track=2)
    song('A3', 'Alpha', 'Bea', genre='Jazz', track=3)
    song('A1', 'Alpha', 'Abe', track=1)
    for i in range(3):
        song(f'C{i + 1}', 'Cue', 'Cy', track=i + 1, cue=1, offset=i * 3000, ms=3000, file='live "1".wav')
    # a folder with awkward characters: file name order ignores case and tags; the folder inside it and its neighbour stay out
    song('F3', 'Zeta', 'Abe', track=1, file="It's_1%/c.wav")
    song('F2', 'Eta', 'Bea', track=9, file="It's_1%/B.wav")
    song('F1', 'Theta', 'Cy', track=5, file="It's_1%/a.wav")
    song('In', 'Zeta', 'Abe', file="It's_1%/b/a.wav")
    song('By', 'Zeta', 'Abe', file="It's_1% b/a.wav")
    wav(card + '/many.wav', 8)
    for i in range(3000):
        p = f'{card}/m{i:04}.wav'
        os.link(card + '/many.wav', p)
        rows.append((p, os.path.basename(p), f'Many {i:04}', 'Lots', 'Many', 'Pop', 0, 0, 0, 8000, 10000 + i))
    db = sqlite3.connect(t + '/fiio/db/song.db')
    cols = 'PATH,NAME,TITLE,ALBUM,ARTIST,GENRE,TRACK,IS_CUE,OFFSET,DURATION,TITLE_CODE'
    db.executemany(f'INSERT INTO SONG ({cols},DISC,IS_ISO) VALUES ({",".join("?" * 11)},0,0)', rows)
    db.execute("INSERT INTO CUSTOM_PLAYLIST_INDEX VALUES (-1000,'',''),(2,'other','')")
    for title in ('Many 0003', 'A1', 'Many 0001'):
        db.execute(f'INSERT INTO CUSTOM_PLAYLIST (PLAYLIST_ID,{cols},IS_ISO) SELECT -1000,{cols},IS_ISO FROM SONG WHERE TITLE=?', (title,))
    db.commit()
    db.close()
    with open(t + '/mpd.conf', 'w') as f:
        f.write(f'bind_to_address "{t}/mpd.sock"\nmusic_directory "{music}"\nplaylist_directory "{t}"\nstate_file "{t}/state"\n'
                'audio_output {\n name "DAC"\n' + os.environ.get('MPD_TEST_OUTPUT', 'type "null"') + '\n}\n')
    mpd = subprocess.Popen(['mpd', '--no-daemon', t + '/mpd.conf'], stderr=open(t + '/mpd.log', 'w'))
    try:
        time.sleep(1)
        r = subprocess.run([exe], env=env, stdout=subprocess.PIPE, text=True, timeout=300)
        print(r.stdout, end='')
        bad = r.returncode
        title = r.stdout.rsplit('RESTART ', 1)[-1].strip()
        r = subprocess.run([exe, 'restarted', title], env=env, timeout=60)
        bad |= r.returncode
        for step in ('queued', 'requeued'):
            bad |= subprocess.run([exe, step, str(mpd.pid)], env=env, timeout=60).returncode
        if bad:
            print(open(t + '/mpd.log').read()[-1500:])
    finally:
        mpd.terminate()
        mpd.wait()
sys.exit('ipc_mpd: FAILED' if bad else print('ipc_mpd: all passed'))
