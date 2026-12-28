#!/usr/bin/env python3
"""Stopped SMB downloads: what stays on the card, what the screen says, and going on where it stopped."""
from pathlib import Path
import os
import socket
import subprocess
import tempfile
import time

ui = Path(__file__).resolve().parents[2]
here = Path(__file__).resolve().parent
subprocess.run(['python3', str(ui/'tools/build_smb.py'), '--cc', 'cc', '--out', str(ui/'vendor/smb-build')], check=True)
lib = str(ui/'vendor/smb-build/libsmb2.a')
MB = 1 << 20

with tempfile.TemporaryDirectory(prefix='shelf-resume-') as temporary:
    root = Path(temporary)
    share, card, conf = root/'share', root/'card', root/'conf'
    subprocess.run(['cc', '-g', '-pthread', '-D_GNU_SOURCE', '-fsanitize=address,undefined', f'-I{ui}', f'-I{ui}/vendor/libsmb2/include',
                    str(here/'smb_resume_driver.c'),
                    *[f'{ui}/discshelf/{x}.c' for x in ('engine', 'net', 'json', 'connection', 'smb', 'smb_publish', 'lifecycle')],
                    f'{ui}/md5.c', f'{ui}/sqlite3.o', lib, '-lm', '-ldl',
                    '-Wl,--wrap=linkat,--wrap=syscall,--wrap=write', '-o', str(root/'client')], check=True)
    subprocess.run(['cc', f'-I{ui}/vendor/libsmb2/include', str(here/'smb_fixture_server.c'), lib, '-o', str(root/'server')], check=True)
    (share/'Album').mkdir(parents=True)
    card.mkdir()
    for name in ('Album/01.flac', 'Album/02.flac', 'Album/03.flac', 'Album/04.flac', 'single.flac', 'saving.flac', 'full.flac'):
        (share/name).write_bytes(b'fLaC' + os.urandom(6*MB))
    with socket.socket() as s:                                # one port throughout: it is part of the source's name
        s.bind(('127.0.0.1', 0))
        port = s.getsockname()[1]
    conf.write_text(f'source=smb\nsmb_server=127.0.0.1:{port}\nsmb_share=Music\nsmb_username=root\nsmb_password=DiscShelfTest42!\nsmb_download_dir={card}\n')
    conf.chmod(0o600)

    def download(name, stop_in='none', phase='Downloading', *more):
        server = subprocess.Popen([str(root/'server'), str(share), str(port), '0x300'], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            time.sleep(.2)
            r = subprocess.run([str(root/'client'), str(conf), name, stop_in, phase, *more], text=True, capture_output=True, timeout=60,
                               env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})
            assert r.returncode == 0, r.stdout + r.stderr
            return r.stdout.strip().split('\n')
        finally:
            server.kill()
            server.wait()

    def parts():
        return list(card.rglob('.shelf-*.part'))

    def same(name):
        return (card/name).read_bytes() == (share/name).read_bytes()

    said = download('single.flac', 'single.flac')
    assert said == ['Stopped', '1 unfinished', 'saved=0'], said
    part, = parts()
    kept = part.read_bytes()
    assert MB < len(kept) < 6*MB and (share/'single.flac').read_bytes().startswith(kept)
    marked = bytes([kept[100] ^ 255])                         # a changed byte shows that the kept part is really used
    with part.open('r+b') as f:
        f.seek(100)
        f.write(marked)
    said = download('single.flac')
    assert said == ['Finished', '1 saved', 'saved=1'] and not parts(), said
    got = bytearray((card/'single.flac').read_bytes())
    assert got[100:101] == marked
    got[100] ^= 255
    assert got == (share/'single.flac').read_bytes()
    print('PASS a stopped file stays, only the rest is fetched the next time')

    os.environ['CARD_SPACE'] = str(2*MB)
    said = download('full.flac')
    del os.environ['CARD_SPACE']
    assert said[0] == "Didn't finish" and said[1].startswith('Write to SD failed: No space left') and not parts(), said
    said = download('full.flac')
    assert said == ['Finished', '1 saved', 'saved=1'] and same('full.flac') and not parts(), said
    print('PASS a full card is named and nothing stays behind')

    said = download('saving.flac', 'saving.flac', 'Saving')
    assert said[0] in ('Finished', 'Stopped') and said[-1] == 'saved=1' and same('saving.flac') and not parts(), said
    print('PASS a stop after the last byte still saves the file')

    said = download('Album', '03.flac')
    assert said == ['Stopped', '2 saved, 1 unfinished', 'saved=2'] and len(parts()) == 1, said
    (share/'Album/03.flac').write_bytes(b'fLaC' + os.urandom(5*MB))
    said = download('Album')
    assert said == ['Finished', '2 saved, 2 already there', 'saved=2'] and not parts(), said
    assert all(same(f'Album/0{i}.flac') for i in range(1, 5))
    said = download('Album')
    assert said == ['Finished', '4 already there', 'saved=0'], said
    print('PASS an album goes on after a stop; a file changed on the share starts over')

    for f in (card/'Album').iterdir():
        f.unlink()
    said = download('Album', '03.flac', 'Downloading', 'continue')
    assert said == ['Stopped', '2 saved, 1 unfinished', 'saved=2', 'Finished', '2 saved', 'saved=2'] and not parts(), said
    assert all(same(f'Album/0{i}.flac') for i in range(1, 5))
    print('PASS Continue does only what was left')
