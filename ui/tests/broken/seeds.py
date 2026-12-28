#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The good files broken_files_test.py damages: seeds(folder) writes READER/NAME.EXT for each reader in this folder.
All of them are made here, byte by byte, so nothing has to be installed and none is anybody's song."""
import base64, json, struct, zlib
from pathlib import Path
be, le = (lambda n: struct.pack(">I", n)), (lambda n: struct.pack("<I", n))
safe = lambda n: bytes([n >> 21 & 127, n >> 14 & 127, n >> 7 & 127, n & 127])
u16 = lambda s: b"\1" + s.encode("utf-16")
LRC = "[ti:Song]\n[offset:+250]\n[00:01.00]one\n[00:02.50][00:04.00]<00:02.50>two <00:03.00>words\n[00:05]zwölf 十二\n"

# ---- pictures: 16 x 16, a baseline and a progressive JPEG as Pillow writes them
JPG = base64.b64decode("/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVkVGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wAARCAAQABADASIAAhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAABQT/xAAZEAACAwEAAAAAAAAAAAAAAAAABAMhMWH/xAAVAQEBAAAAAAAAAAAAAAAAAAACBP/EABgRAAMBAQAAAAAAAAAAAAAAAAACBBES/9oADAMBAAIRAxEAPwACBPgjAlwvXTyhNdLKI1bsUdmH/9k=")
PJPG = base64.b64decode("/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDABQODxIPDRQSEBIXFRQYHjIhHhwcHj0sLiQySUBMS0dARkVQWnNiUFVtVkVGZIhlbXd7gYKBTmCNl4x9lnN+gXz/2wBDARUXFx4aHjshITt8U0ZTfHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHx8fHz/wgARCAAQABADASIAAhEBAxEB/8QAFgABAQEAAAAAAAAAAAAAAAAABAMF/8QAFQEBAQAAAAAAAAAAAAAAAAAAAQP/2gAMAwEAAhADEAAAAc9N1Rf/xAAWEAEBAQAAAAAAAAAAAAAAAAACAAH/2gAIAQEAAQUCwWCIiL//xAAVEQEBAAAAAAAAAAAAAAAAAAADAP/aAAgBAwEBPwEWv//EABYRAQEBAAAAAAAAAAAAAAAAAAEAEf/aAAgBAgEBPwEdv//EABQQAQAAAAAAAAAAAAAAAAAAACD/2gAIAQEABj8CH//EABQQAQAAAAAAAAAAAAAAAAAAACD/2gAIAQEAAT8hFB//2gAMAwEAAgADAAAAEKP/xAAVEQEBAAAAAAAAAAAAAAAAAAAAEf/aAAgBAwEBPxCD/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAgBAgEBPxAf/8QAFxABAAMAAAAAAAAAAAAAAAAAACExYf/aAAgBAQABPxDJmohTD//Z")
GIF = base64.b64decode("R0lGODlhGAAUAIEAAAAlSitQdQAAAAAAACH/C05FVFNDQVBFMi4wAwEAAAAh+QQABAAAACwAAAAAGAAUAAAIMgADABhIsKDBgwQFIly4UCHDhwkhSgTgcGJDiw8rYjSocaPHjyBDihxJsqTJkyhTTgwIACH5BAkEAAIALAAAAAAYABQAgW+UuStQdQAAAAAAAAgyAAEIHEiwoEGDAQ4qXJhwoUOCDR8+jCiRYcWJFx1SzFhwI8ePIEOKHEmypMmTKFNeDAgAIfkEDQQAAAAsAAAAABgAFACB3gMoK1B1AAAAAAAACDMAAQgcSLCgwYMIEyYMoLDhQIYOG0KMuJCiwokWDWLMSHAjR4EeP4ocSbKkyZMoU6oUGRAAIfkEBQQAAgAsAAAAABgAFACBTXKXK1B1AAAAAAAACDMAAQgcSLCgwYMIEypcyHBggIYLH0JMKHHiwYoWC2LM6JCjwY0eQXocSbKkyZMoU6pUGBAAOw==")
def png(w=8, h=8, kind=2, depth=8, interlace=0):
    chunk = lambda k, d: be(len(d)) + k + d + be(zlib.crc32(k + d))
    row = {2: 3 * w, 3: (w * depth + 7) // 8, 6: 4 * w}[kind]
    rows = [row] * h if not interlace else [4 * n for n, k in ((1, 1), (1, 1), (2, 1), (2, 2), (4, 2), (4, 4), (8, 4)) for _ in range(k)]      # Adam7, 8 x 8
    data = zlib.compress(b"".join(bytes([y % 5]) + bytes(range(n)) for y, n in enumerate(rows)))
    pal = chunk(b"PLTE", bytes(range(48))) + chunk(b"tRNS", b"\0\x80") if kind == 3 else b""
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, kind, 0, 0, interlace)) + pal + chunk(b"IDAT", data) + chunk(b"IEND", b"")
def bmp(w, h, bpp=24, rle=b""):
    stride = (w * bpp // 8 + 3) & ~3
    pal = bytes(range(256)) * 4 if bpp == 8 else b""
    data = rle or bytes(i & 255 for i in range(stride * h))
    return b"BM" + le(54 + len(pal) + len(data)) + le(0) + le(54 + len(pal)) + struct.pack("<IiiHHIIiiII", 40, w, h, 1, bpp, 1 if rle else 0, len(data), 0, 0, 0, 0) + pal + data

# ---- tags
def frame(v, name, body, flags=0): return name.encode() + (safe(len(body)) if v == 4 else be(len(body))) + bytes([0, flags]) + body
def unsync(b): return b.replace(b"\xff\0", b"\xff\0\0").replace(b"\xff\xe0", b"\xff\0\xe0").replace(b"\xff\xfe", b"\xff\0\xfe").replace(b"\xff\xfb", b"\xff\0\xfb")
def id3(v, frames, flags=0): return b"ID3" + bytes([v, 0, flags]) + safe(len(frames)) + frames
def frames(v, pic=b""):
    f = frame(v, "TIT2", u16("Sông Ж")) + frame(v, "TPE1", b"\3Artist") + frame(v, "TALB", b"\0Album") + frame(v, "TPE2", b"\0Band") + frame(v, "TRCK", b"\0" + b"3/12")
    f += frame(v, "TPOS", b"\0001/2") + frame(v, "TCON", b"\0(17)Rock") + frame(v, "TDRC" if v == 4 else "TYER", b"\0002001") + frame(v, "TLEN", b"\0" + b"4000")
    f += frame(v, "USLT", b"\1eng\xff\xfe\0\0" + LRC.encode("utf-16"))
    f += frame(v, "SYLT", b"\0eng\2\1\0" + b"".join(w + b"\0" + be(t) for w, t in ((b"one", 1000), (b"two", 2500))))
    return f + (frame(v, "APIC", b"\0image/jpeg\0\3\0" + pic) if pic else b"")
MP3 = (b"\xff\xfb\x90\0" + bytes(32) + b"Xing" + be(15) + be(200) + be(83400) + bytes(range(100)) + be(50) + bytes(261)) + b"\xff\xfb\x90\0" + bytes(413)
def v22():
    f = b"".join(n + be(len(b))[1:] + b for n, b in ((b"TT2", b"\0Old"), (b"TP1", b"\0One"), (b"TAL", b"\0Album"), (b"PIC", b"\0JPG\3\0" + JPG), (b"ULT", b"\0eng\0" + LRC.encode("latin-1", "replace"))))
    return b"ID3\2\0\0" + safe(len(f)) + f
ID3V1 = b"TAG" + b"Title".ljust(30, b"\0") + b"Artist".ljust(30, b" ") + b"Album".ljust(30, b"\0") + b"1999" + bytes(28) + b"\0\7\x11"
def comments(pic=b""):
    c = ["TITLE=Söng", "ARTIST=Artist", "ALBUM=Album", "GENRE=Jazz", "ALBUMARTIST=Band", "TRACKNUMBER=3/9", "DISCNUMBER=1", "DATE=2001-02-03", "LYRICS=" + LRC]
    if pic: c.append("METADATA_BLOCK_PICTURE=" + base64.b64encode(picture(pic)).decode())
    return le(4) + b"make" + le(len(c)) + b"".join(le(len(x.encode())) + x.encode() for x in c)
def picture(p): return be(3) + be(10) + b"image/jpeg" + be(3) + b"abc" + be(16) + be(16) + be(24) + be(0) + be(len(p)) + p
SINFO = struct.pack(">HH", 4096, 4096) + bytes(6) + (44100 << 44 | 1 << 41 | 15 << 36 | 176400).to_bytes(8, "big") + bytes(16)
def flac(pic=JPG, sound=None):
    b = [(0, SINFO), (3, bytes(18)), (4, comments()), (6, picture(pic)), (1, bytes(20))]
    return b"fLaC" + b"".join(bytes([k | (0x80 if i == len(b) - 1 else 0)]) + be(len(d))[1:] + d for i, (k, d) in enumerate(b)) + (sound or b"\xff\xf8\xc9\x18\0\xc2" + bytes(60))
def page(packets, serial, seq, flags=0, gran=0):
    lace = b"".join(b"\xff" * (len(p) // 255) + bytes([len(p) % 255]) for p in packets)
    b = bytearray(b"OggS\0" + bytes([flags]) + struct.pack("<QIII", gran, serial, seq, 0) + bytes([len(lace)]) + lace + b"".join(packets))
    crc = 0
    for x in b:
        crc ^= x << 24
        for _ in range(8): crc = (crc << 1 ^ 0x04C11DB7) & 0xFFFFFFFF if crc >> 31 else crc << 1
    b[22:26] = le(crc)
    return bytes(b)
def ogg(opus, pic=JPG):
    if opus: head, tags = b"OpusHead\1\2" + struct.pack("<HIH", 312, 48000, 0) + b"\0", b"OpusTags" + comments(pic)
    else: head, tags = b"\1vorbis" + le(0) + b"\2" + le(44100) + bytes(12) + b"\xb8\1", b"\3vorbis" + comments(pic) + b"\1"
    return page([head], 7, 0, 2) + page([tags, b"\5vorbis" + bytes(20)], 7, 1) + page([bytes(50), bytes(300)], 7, 2, 4, 176400)
def atom(k, *b): d = b"".join(b); return be(len(d) + 8) + (k if isinstance(k, bytes) else k.encode()) + d
def m4a(pic=JPG):
    data = lambda t, d: atom("data", be(t), be(0), d)
    text = lambda k, s: atom(b"\xa9" + k, data(1, s))
    ilst = atom("ilst", text(b"nam", "Bücher".encode()), text(b"ART", b"Artist"), text(b"alb", b"Album"), text(b"gen", b"Books"), text(b"wrt", b"Reader"), text(b"day", b"2004"),
                text(b"lyr", LRC.encode()), atom("aART", data(1, b"Band")), atom("trkn", data(0, struct.pack(">HHHH", 0, 3, 9, 0))), atom("disk", data(0, struct.pack(">HHH", 0, 1, 2))), atom("covr", data(13, pic)))
    chpl = atom("chpl", b"\1\0\0\0" + be(0) + b"\2" + struct.pack(">Q", 0) + b"\3One" + struct.pack(">Q", 20000000) + b"\0")
    hdlr = lambda k: atom("hdlr", be(0), be(0), k, bytes(13))
    trak = atom("trak", atom("tkhd", bytes(84)), atom("mdia", atom("mdhd", be(0), be(0), be(0), be(44100), be(176400), be(0)), hdlr(b"soun"),
                atom("minf", atom("stbl", atom("stsd", be(0), be(1), atom("mp4a", bytes(28))), atom("stts", be(0), be(1), be(172), be(1024)), atom("stsz", be(0), be(0), be(0)))))) 
    moov = atom("moov", atom("mvhd", be(0), be(0), be(0), be(1000), be(4000), bytes(80)), trak, atom("udta", atom("meta", be(0), hdlr(b"mdir"), ilst), chpl))
    return atom("ftyp", b"M4A ", be(0), b"M4A mp42") + moov + atom("mdat", bytes(40))
def wav():
    ck = lambda k, d: k + le(len(d)) + d + b"\0" * (len(d) & 1)
    body = ck(b"fmt ", struct.pack("<HHIIHH", 1, 2, 44100, 176400, 4, 16)) + ck(b"LIST", b"INFO" + ck(b"INAM", b"Song") + ck(b"IART", b"Me")) + ck(b"id3 ", id3(3, frames(3, JPG))) + ck(b"data", bytes(64))
    return b"RIFF" + le(len(body) + 4) + b"WAVE" + body
def aiff():
    ck = lambda k, d: k + be(len(d)) + d + b"\0" * (len(d) & 1)
    body = ck(b"COMM", struct.pack(">hIh", 2, 1000, 16) + b"\x40\x0e\xac\x44" + bytes(6)) + ck(b"NAME", b"Song") + ck(b"AUTH", b"Me") + ck(b"ID3 ", id3(3, frames(3))) + ck(b"SSND", bytes(72))
    return b"FORM" + be(len(body) + 4) + b"AIFF" + body
def dsf():
    t = id3(3, frames(3))
    b = b"fmt " + struct.pack("<QIIIIIIQII", 52, 1, 0, 2, 2, 2822400, 1, 8192, 4096, 0) + b"data" + struct.pack("<Q", 12 + 64) + bytes(64)
    return b"DSD " + struct.pack("<QQQ", 28, 28 + len(b) + len(t), 28 + len(b)) + b + t
def ape():
    item = lambda k, v, f=0: le(len(v)) + le(f) + k + b"\0" + v
    items = item(b"Title", b"Song") + item(b"Artist", b"Me") + item(b"Album", b"Album") + item(b"Track", b"3/9") + item(b"Year", b"2001") + item(b"Cover Art (Front)", b"c.jpg\0" + JPG, 2)
    foot = lambda f: b"APETAGEX" + le(2000) + le(len(items) + 32) + le(6) + le(f) + bytes(8)
    return b"MAC " + struct.pack("<HHIIIIIIII", 3990, 0, 52, 24, 0, 0, 100, 0, 0, 0) + struct.pack("<HHIIIHHI", 2000, 0, 73728, 100, 3, 16, 2, 44100) + bytes(60) + foot(0xA0000000) + items + foot(0x80000000) + ID3V1
def wma():
    G = lambda s: bytes.fromhex(s)
    obj = lambda g, d: G(g) + struct.pack("<Q", 24 + len(d)) + d
    w = lambda s: s.encode("utf-16le") + b"\0\0"
    five = [w("Song"), w("Me"), w(""), w("x"), w("")]
    ext = [(w("WM/AlbumTitle"), 0, w("Album")), (w("WM/Genre"), 0, w("Rock")), (w("WM/TrackNumber"), 3, le(3)), (w("WM/Year"), 0, w("2001")), (w("WM/AlbumArtist"), 0, w("Band"))]
    o = [obj("a1dcab8c47a9cf118ee400c00c205365", bytes(40) + struct.pack("<QQQ", 40000000, 40000000, 0) + bytes(16)),
         obj("3326b2758e66cf11a6d900aa0062ce6c", struct.pack("<5H", *map(len, five)) + b"".join(five)),
         obj("40a4d0d207e3d21197f000a0c95ea850", struct.pack("<H", len(ext)) + b"".join(struct.pack("<H", len(k)) + k + struct.pack("<HH", t, len(v)) + v for k, t, v in ext))]
    b = b"".join(o)
    return G("3026b2758e66cf11a6d900aa0062ce6c") + struct.pack("<QI", 30 + len(b), len(o)) + b"\1\2" + b + bytes(60)
def iso():
    s = lambda b: bytes(b).ljust(2048, b"\0")
    m = bytearray(s(b"SACDMTOC\1\x14")); m[64:68] = be(512); m[138] = 2
    t = bytearray(s(b"TWOCHTOC\1\x14\0\5")); t[32] = 2; t[69] = 2; t[90] = 3
    text = s(b"SACDTTxt" + struct.pack(">HH", 100, 140) + bytes(88) + b"\2\0\0\0" + b"\1\0One\0\0" + b"\2\0Me\0\0\0").ljust(2048, b"\0")
    text = bytearray(text); text[140:155] = b"\1\0\0\0\1\0\x83\x65\x83X\x83g\0\0\0"
    trl1 = s(b"SACDTRL1" + (be(515) + be(516)).ljust(1020, b"\0") + be(1) + be(1))
    trl2 = s(b"SACDTRL2" + bytes(1020) + b"\3\x04\x05\0" + b"\4\5\6\0")
    text1 = bytearray(s(b"SACDText")); text1[16:20] = struct.pack(">HH", 64, 80); text1[64:69] = b"Album"; text1[80:82] = b"Me"
    return bytes(510 * 2048) + bytes(m) + bytes(text1) + bytes(t) + trl1 + trl2 + bytes(text) + bytes(2048)
CUE = ('REM GENRE Rock\nREM DATE 2001\nPERFORMER "Band"\nTITLE "Album"\nFILE "live.wav" WAVE\n  TRACK 01 AUDIO\n    TITLE "One"\n    PERFORMER "Me"\n    INDEX 01 00:00:00\n'
       '  TRACK 02 AUDIO\n    TITLE "Zwölf"\n    INDEX 00 03:58:10\n    INDEX 01 04:00:00\nFILE "b.flac" WAVE\n  TRACK 03 AUDIO\n    INDEX 01 00:00:00\n')

# ---- answers
dense = lambda o: json.dumps(o, separators=(",", ":"))
LRCLIB = dense([{"id": 1, "trackName": "A \"b\" }", "plainLyrics": "one\ntwo", "syncedLyrics": LRC}, {"syncedLyrics": None}])
ITUNES = dense({"resultCount": 2, "results": [{"wrapperType": "track", "artistName": "Artist", "collectionName": "Album", "trackName": "Söng", "artworkUrl100": f"https://is{i}-ssl.mzstatic.com/image/thumb/a/100x100bb.jpg"} for i in (1, 2)]})
FM = ['{"token":"abcdef0123456789"}', '{"session":{"subscriber":0,"name":"m\\u00fcller","key":"0123456789abcdef0123456789abcdef"}}', '{"message":"Unauthorized \\"x\\"","error":14}',
      '{"scrobbles":{"scrobble":{"artist":{"corrected":"0","#text":"A"},"ignoredMessage":{"code":"0","#text":""},"timestamp":"1"},"@attr":{"ignored":0,"accepted":1}}}']
WX = json.dumps({"current_condition": [{"temp_C": "7", "temp_F": "45", "weatherCode": "116"}], "nearest_area": [{"areaName": [{"value": "Bucure\u0219ti"}]}],
     "weather": [{"maxtempC": "9", "maxtempF": "48", "mintempC": "-1", "mintempF": "30", "hourly": [{"time": str(h * 100), "tempC": "4", "tempF": "39", "weatherCode": "113"} for h in (0, 12, 21)]} for _ in range(3)]})
SHELF = json.dumps({"subsonic-response": {"status": "ok", "version": "1.16.1", "albumList2": {"album": [{"id": "a1", "name": "Álbum \U0001f3b5", "artist": "Me", "songCount": 3, "year": 2001, "coverArt": "al-1"}]},
     "album": {"id": "a1", "name": "x", "song": [{"id": "s1", "title": "One", "album": "x", "artist": "Me", "track": 1, "discNumber": 1, "size": 123456, "suffix": "flac"}]},
     "artists": {"index": [{"name": "M", "artist": [{"id": "r1", "name": "Me", "albumCount": 2}]}]}}})
SPIN = "".join(dense({"type": t, "payload": p}) + "\n" for t, p in (
    ("server/activate", {"activities": ["playback"], "active_roles": ["player@v1", "metadata@v1", "artwork@v1", "controller@v1"]}),
    ("server/time", {"client_transmitted": 1000, "server_received": 5000, "server_transmitted": 5001}),
    ("stream/start", {"player": {"codec": "flac", "sample_rate": 44100, "channels": 2, "bit_depth": 16, "codec_header": base64.b64encode(b"fLaC\x80\0\0\x22" + SINFO).decode()}, "artwork": {"channels": []}}),
    ("server/state", {"metadata": {"timestamp": 1, "title": "S\u00f6ng \U0001f3b5", "artist": "Me", "album": "Album", "progress": {"track_progress": 1000, "track_duration": 200000, "playback_speed": 1000}},
                      "controller": {"supported_commands": ["play", "pause", "next"], "volume": 40}}),
    ("server/command", {"player": {"command": "volume", "volume": 30}}), ("server/command", {"player": {"command": "mute", "mute": True}}),
    ("group/update", {"playback_state": "playing"}), ("stream/clear", {"from_timestamp": 5000, "roles": ["player"]}), ("stream/end", {"roles": ["player", "artwork"]})))
def ws(op, d, mask=False, fin=True):
    n = len(d)
    ln = bytes([n]) if n < 126 else b"\x7e" + struct.pack(">H", n) if n < 65536 else b"\x7f" + struct.pack(">Q", n)
    ln = bytes([ln[0] | 0x80 * mask]) + ln[1:]
    return bytes([op | 0x80 * fin]) + ln + (b"\1\2\3\4" + bytes(c ^ (1 + i % 4) for i, c in enumerate(d)) if mask else d)
FRAMES = ws(1, b"hello") + ws(1, b"a" * 200, True) + ws(9, b"ping") + ws(2, b"part", False, False) + ws(0, b"ial" * 100) + ws(10, b"") + ws(2, bytes(3000)) + ws(8, b"\3\xe8")
ART = bytes([8, 2]) + bytes(8) + be(4)
SOUND = b"\xff\xf8\xc9\x18\0\xc2" + bytes(4) + b"\0\0"        # a frame of silence: two constant subframes
def flac_frame():
    def crc(b, bits, poly):
        c, top = 0, 1 << bits - 1
        for x in b:
            c ^= x << bits - 8
            for _ in range(8): c = (c << 1 ^ poly if c & top else c << 1) & (1 << bits) - 1
        return c
    out = b""
    # constant, verbatim, fixed (order 1) and a predictor (order 2), each with 192 samples, 16 bit, two channels
    bits = lambda *f: "".join(format(v & (1 << w) - 1, f"0{w}b") for v, w in f)
    rice = lambda n: bits((0, 2), (0, 4), (2, 4)) + "1" + "01" + "101" * (n - 1) if n else ""
    subs = [bits((0, 8), (1000, 16)), bits((2, 8)) + "".join(bits((i * 37, 16)) for i in range(192)), bits((9 << 1, 8), (5, 16)) + rice(191),
            bits((33 << 1, 8), (5, 16), (6, 16), (11, 4), (10, 5), (1500, 12), (-500, 12)) + rice(190)]
    for n, pair in enumerate(((0, 1), (2, 3))):
        h = b"\xff\xf8\x19\x18" + bytes([n])
        h += bytes([crc(h, 8, 7)])
        b = subs[pair[0]] + subs[pair[1]]
        b += "0" * (-len(b) % 8)
        f = h + int(b, 2).to_bytes(len(b) // 8, "big")
        out += f + struct.pack(">H", crc(f, 16, 0x8005))
    return out

def seeds(to, palettes=None):
    M3U = "\ufeff#EXTM3U\r\n#PLAYLIST:Mix\r\n#EXTINF:1,x\r\nA/one.mp3\r\n/tmp/sdcard/Music/B/zwölf.flac\r\n#DISKOS-TRACK:2\r\nlive.wav\r\nC:\\Music\\A\\one.mp3\r\nnowhere/none.mp3\r\n"
    mp3 = id3(3, frames(3, JPG)) + MP3 + ID3V1
    songs = {"v3.mp3": mp3, "v4.mp3": id3(4, frames(4, png())) + MP3, "unsync.mp3": id3(3, unsync(frames(3)), 0x80) + MP3, "v22.mp3": v22() + MP3, "bare.mp3": MP3,
             "a.flac": flac(), "a.ogg": ogg(0), "a.opus": ogg(1), "a.m4a": m4a(), "a.m4b": m4a(png()), "a.wav": wav(), "a.aiff": aiff(), "a.dsf": dsf(), "a.ape": ape(), "a.wma": wma(),
             "a.aac": id3(4, frames(4)) + b"\xff\xf1\x50\x80\x02\x1f\xfc" + bytes(9)}
    said = b"\6\0\0\0diskOS" + le(2) + le(10) + b"TITLE=Song" + le(11) + b"ARTIST=Some"        # without lyrics and cover: tagfix adds them
    title = b"fLaC\0\0\0\x22" + SINFO + b"\4" + be(len(said))[1:] + said + b"\x81\0\0\x10" + bytes(16) + bytes(60)
    all_ = {
        "songs": {**songs, "a.cue": CUE, "latin.cue": CUE.encode("latin-1"), "a.iso": iso()},
        "covers": {**{k: v for k, v in songs.items() if k.split(".")[1] in ("mp3", "flac", "ogg", "opus", "m4a", "wav")}, "a.jpg": JPG, "p.jpg": PJPG, "a.gif": GIF, "a.bmp": bmp(9, 7),
                   "rgb.png": png(), "pal.png": png(9, 9, 3, 4), "lace.png": png(8, 8, 6, 8, 1), "pal.bmp": bmp(9, 7, 8), "cover.flac": flac(png(9, 9, 3, 4))},
        "lyrics": {"a.lrc": LRC, "a.json": LRCLIB, **{k: songs[k] for k in ("v3.mp3", "v4.mp3", "unsync.mp3", "v22.mp3", "a.flac", "a.ogg", "a.opus", "a.m4a")}},
        "tagfix": {"plain.mp3": id3(3, frame(3, "TIT2", b"\0Song") + bytes(20)) + MP3, "v4.mp3": id3(4, frame(4, "TIT2", b"\3Song")) + MP3 + ID3V1, "bare.mp3": MP3, "a.flac": flac(),
                   "title.flac": title, "bare.flac": b"fLaC\0\0\0\x22" + SINFO + b"\x81\0\0\x10" + bytes(16) + bytes(60), "a.json": LRCLIB + ITUNES, "a.jpg": JPG},
        "gif": {"a.gif": GIF}, "theme": palettes or {},
        "songinfo": {k: songs[k] for k in ("v3.mp3", "bare.mp3", "a.flac", "a.wav", "a.dsf")},
        "icons": {"a.bmp": bmp(32, 32), "top.bmp": bmp(5, 7, 32)[:22] + struct.pack("<i", -7) + bmp(5, 7, 32)[26:]},
        "netart": {"a.json": ITUNES}, "lastfm": {f"{i}.json": x for i, x in enumerate(FM)}, "weather": {"now.txt": "+7°C~Light rain, mist~Bucharest, Romania\n", "a.json": WX},
        "shelf": {"a.json": SHELF}, "playlists": {"Mix.m3u": M3U},
        "sendspin": {"a.jsonl": SPIN, "a.ws": FRAMES, "art.bin": ART, "sound.bin": b"\4" + bytes(12) + bytes(range(200)), "part.bin": b"\1\3\0" + SPIN.split("\n")[3].encode(), "msg.bin": b"\0" + SPIN.split("\n")[3].encode(),
                     "a.flacs": b"fLaC\x80\0\0\x22" + SINFO + flac_frame()},
    }
    for reader, files in all_.items():
        (Path(to) / reader).mkdir(parents=True, exist_ok=True)
        for name, d in files.items(): (Path(to) / reader / name).write_bytes(d if isinstance(d, bytes) else d.encode())
