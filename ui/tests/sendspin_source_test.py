#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sendspin as the output on discfw (ss_source.h): the discfw build of the helper against aiosendspin's server, with a
stand-in for MPD that also writes the shared copy of the sound (soundtap.h), at the pace of a sound card. Checks when the
Disc reports a signal, that every sample arrives unchanged and in time, and what happens when nobody listens, on a pause, a
skip, another sample rate, a move to another speaker, a lost connection and at the end. Then the volume: which group the
Disc joins, and that it takes over the speakers' level before it changes it.

Needs aiosendspin 14 or newer (pip install "aiosendspin[server]"). Usage:
  python3 ui/tests/sendspin_source_test.py path/to/sendspin_host_binary
(the binary: make -C ui CROSS= sendspin-host)"""
import array, asyncio, mmap, os, struct, subprocess, sys, tempfile, time

try:
    from aiosendspin.noise.keys import Identity
    from aiosendspin.noise.trust_store import InMemoryServerPairingStore
    from aiosendspin.audio import AudioFormat
    from aiosendspin.server.roles.metadata.state import Metadata
    from aiosendspin.server import SendspinServer, SourceSignalChangedEvent, SourceStreamEndedEvent, SourceStreamStartedEvent
except ImportError as e:  # pragma: no cover
    print(f"SKIP: aiosendspin 14 not installed ({e})"); sys.exit(0)

PORT, MAXN = 18961, 262144
fails = 0


def check(what, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + (f"  ({detail})" if detail and not ok else ""), flush=True)
    fails += not ok


async def wait_for(pred, timeout=15.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        v = pred()
        if v:
            return v
        await asyncio.sleep(0.01)
    return None


class Disc:
    """MPD and the library in it. Sample n of a song is n on the left and the song's number on the right, in 24 bits"""
    PERIOD, BUFFER = .04, .5

    def __init__(self, path):
        with open(path, "wb") as f:
            f.truncate(64 + MAXN * 8)
        with open(path, "r+b") as f:
            self.m = mmap.mmap(f.fileno(), 0)
        self.head = self.gen = 0
        self.put(0, 0x444e4553); self.put(1, 2)
        self.rates, self.song, self.state, self.at, self.vol = [44100], 0, "stop", 0, 100
        self.idle, self.said, self.start, self.fed, self.clients, self.missed = [], [], 0, 0, [], {}

    def put(self, i, v):
        struct.pack_into("<I", self.m, 4 * i, v & 0xffffffff)

    rate = property(lambda s: s.rates[s.song])

    def fresh(self):                                       # the output was emptied and starts again
        r = self.rate
        self.mask = (65536 if r <= 48000 else 131072 if r <= 96000 else MAXN) - 1
        self.start, self.fed, self.base = time.monotonic(), 0, self.at
        self.gen += 1
        for i, v in ((3, r), (7, self.mask), (6, int(r * self.BUFFER)), (5, self.head)):
            self.put(i, v)
        self.put(4, self.gen)

    def heard(self):                                       # frames of the song that came out so far
        return self.base + min(self.fed, int((time.monotonic() - self.start) * self.rate)) if self.state == "play" else self.at

    async def run(self):
        while True:
            n = int(self.rate * self.PERIOD)
            while self.state == "play" and self.fed + n <= (time.monotonic() - self.start + self.BUFFER) * self.rate:
                p = self.base + self.fed
                a = array.array("i", (x for k in range(p, p + n) for x in (k << 8, (self.song + 1) << 8))).tobytes()
                i = self.head & self.mask
                k = min(n, self.mask + 1 - i)
                self.m[64 + i * 8:64 + (i + k) * 8] = a[:k * 8]
                self.m[64:64 + (n - k) * 8] = a[k * 8:]
                self.head += n
                self.fed += n
                self.put(2, self.head)
            await asyncio.sleep(.005)

    def do(self, what, song=None, at=None):
        self.at = self.heard()
        if song is not None:
            self.song, self.at = song, 0
        if at is not None:
            self.at = int(at * self.rate)
        self.state = what
        if what == "play":
            self.fresh()
        self.change("player")

    def change(self, what):
        for w in self.clients:
            if w in self.idle:
                w.write(f"changed: {what}\nOK\n".encode())
            else:
                self.missed[w] = what                      # told at the next "idle", like the real one
        self.idle = []

    async def client(self, r, w):
        w.write(b"OK MPD 0.24.0\n")
        self.clients.append(w)
        while line := (await r.readline()).decode().strip():
            if w.is_closing():
                break
            if line == "outputs":
                w.write(b"outputid: 0\noutputname: DAC\nplugin: alsa\noutputenabled: 1\n")
            elif line == "status":
                w.write(f"volume: {self.vol}\nstate: {self.state}\nsong: {self.song}\nsongid: {self.song + 1}\nelapsed: {self.heard() / self.rate:.3f}\n".encode())
            elif line.startswith("idle"):
                if w in self.missed:
                    w.write(f"changed: {self.missed.pop(w)}\n".encode())
                else:
                    self.idle.append(w)
                    continue
            elif line == "noidle":
                if w not in self.idle:
                    continue                               # the idle was answered meanwhile: MPD says nothing more
                self.idle.remove(w)
            else:
                self.said.append(line)
                if line == "pause 1" and self.state == "play": self.do("pause")
                elif line == "pause 0" and self.state == "pause": self.do("play")
                elif line.startswith("seekcur "): self.do(self.state, at=float(line[8:]))
            w.write(b"OK\n")
        self.clients.remove(w)
        w.close()


class Ear:
    """what a server gets"""
    def __init__(self, cl):
        self.cl, self.signals, self.got, self.formats, self.ended, self.tasks = cl, [], [], [], 0, []
        cl.add_event_listener(self.event)
        self.role = cl.roles_by_family("source")[0]

    def event(self, _, e):
        if isinstance(e, SourceSignalChangedEvent):
            self.signals.append(e.signal.value)
        elif isinstance(e, SourceStreamEndedEvent):
            self.ended += 1
        elif isinstance(e, SourceStreamStartedEvent):
            self.formats.append(e.audio_format)
            self.tasks.append(asyncio.create_task(self.take(e.handle)))

    async def take(self, h):
        async for pcm, ts in h:
            n = len(pcm) // 6
            first, last = (int.from_bytes(pcm[i * 6:i * 6 + 3], "little") for i in (0, n - 1))
            self.got.append((time.monotonic(), ts, h.audio_format.sample_rate, n, int.from_bytes(pcm[3:6], "little"), first, last, pcm))

    def music(self, after=0.0):
        return [g for g in self.got if g[4] and g[0] > after]


def unbroken(chunks):
    """how many samples were changed, or don't follow the ones before"""
    bad, want = 0, None
    for _, _, _, n, song, first, _, pcm in chunks:
        want = first if want is None else want
        good = b"".join((want + i).to_bytes(3, "little") + song.to_bytes(3, "little") for i in range(n))
        bad += pcm != good
        want += n
    return bad


async def run():
    d = tempfile.mkdtemp(prefix="ss-source-")
    sock, tap = os.path.join(d, "mpd.sock"), os.path.join(d, "tap")
    disc = Disc(tap)
    disc.rates = [44100, 44100, 96000, 48000]
    ms = await asyncio.start_unix_server(disc.client, sock)
    feeder = asyncio.create_task(disc.run())
    store, me = InMemoryServerPairingStore(), Identity.generate()

    async def serve():
        s = SendspinServer(loop=asyncio.get_running_loop(), identity=me, server_name="MA", pairing_store=store,
                           allow_unencrypted=False, allow_noncompliant_clients=False)
        await s.start_server(port=PORT, host="127.0.0.1", advertise_addresses=[], discover_clients=False)
        return s
    server = await serve()
    log = open(os.path.join(d, "log"), "w")
    env = dict(os.environ, SS_DIR=d, SS_KEYS=os.path.join(d, "keys"), SS_DEBUG="1", DISCO_MPD_SOCK=sock, SS_SEND_TAP=tap)
    p = subprocess.Popen([os.path.abspath(sys.argv[1]), f"127.0.0.1:{PORT}", "Disc", "0", "500", "1", "send"], env=env, stderr=log)
    status = lambda: open(os.path.join(d, "status")).read()
    text = lambda: open(os.path.join(d, "log")).read()

    async def ear():
        cl = await wait_for(lambda: next((c for c in server.connected_clients if c.roles_by_family("source")), None))
        await wait_for(lambda: cl.roles_by_family("source")[0].can_start)
        return Ear(cl)
    try:
        cl = await wait_for(lambda: server.clients and server.clients[0])
        check("sends only, never both", "source@v1" in text() and "player@v1" not in text())
        check("waits for permission", await wait_for(lambda: "state=waiting" in status()) is not None, status())
        await server.approve_unpaired(cl.client_id, approved_roles={"source"})
        e = await ear()
        check("ready", await wait_for(lambda: "state=ready" in status()) is not None, status())
        await asyncio.sleep(.5)
        check("quiet while nothing plays", "present" not in e.signals and "absent" in text())

        disc.do("play", song=0)
        check("a signal when a song starts", await wait_for(lambda: "present" in e.signals, 2) is not None, str(e.signals))
        await asyncio.sleep(2)
        t0 = time.monotonic()
        e.role.request_start()
        first = await wait_for(lambda: e.music(), 3)
        check("sound soon after the server listens", first and first[0][0] - t0 < .6, first and f"{first[0][0] - t0:.2f} s")
        check("from the song's beginning", first and first[0][5] < 4410, first and str(first[0][5]))
        check("shown as sending", await wait_for(lambda: "state=playing" in status(), 1) is not None)
        await asyncio.sleep(8)
        m = e.music()
        check("44.1 kHz, 24 bit", (e.formats[0].sample_rate, e.formats[0].bit_depth, e.formats[0].channels) == (44100, 24, 2))
        check("every sample as it is on the card", len(m) > 60 and unbroken(m) == 0, f"{unbroken(m)} of {len(m)}")
        off = [(b[1] - a[1]) - a[3] * 1e6 / a[2] for a, b in zip(m, m[1:])]
        check("even time stamps", max(map(abs, off)) < 1000, f"{max(map(abs, off)):.0f} us")
        late = [server.clock.now_us() - (time.monotonic() - g[0]) * 1e6 - g[1] - g[3] * 1e6 / g[2] for g in m]
        check("sent when it was played", -5e3 < min(late) and sorted(late)[len(late) // 2] < 25e3 and max(late) < 1e5, f"{min(late):.0f}..{max(late):.0f} us")

        t = time.monotonic()
        disc.do("pause")
        await asyncio.sleep(1)
        check("a pause is quiet at once", not e.music(t + .06), f"{len(e.music(t + .06))}")
        check("and keeps the stream", e.role.stream_active and e.signals[-1] == "present")
        t = time.monotonic()
        disc.do("play")
        g = await wait_for(lambda: e.music(t), 2)
        check("play is heard at once", g and g[0][0] - t < .25, g and f"{g[0][0] - t:.2f} s")
        await asyncio.sleep(1)
        t = time.monotonic()
        disc.do("play", song=1)
        g = await wait_for(lambda: [x for x in e.music(t) if x[4] == 2], 2)
        check("a skip is heard at once", g and g[0][0] - t < .25 and g[0][5] == 0, g and f"{g[0][0] - t:.2f} s, {g[0][5]}")
        check("nothing of the old song after it", not [x for x in e.music(t + .06) if x[4] == 1])

        for song, rate in ((2, 48000), (3, 48000), (0, 44100)):
            t = time.monotonic()
            disc.do("play", song=song)
            g = await wait_for(lambda: len(x := [x for x in e.music(t) if x[2] == rate and x[4] == song + 1]) > 12 and x, 5)
            check(f"{disc.rate} Hz arrives at {rate}", g is not None, str(e.formats[-1]))
            if g and disc.rate != rate:                    # the ramp goes up by `ratio` a sample
                k = disc.rate / rate
                v = [int.from_bytes(g[3][7][i * 6:i * 6 + 3], "little") for i in range(g[3][3])]
                check("  resampled cleanly", max(abs(b - a - k) for a, b in zip(v, v[1:])) <= 1 and abs(g[4][5] - v[-1] - k) <= 1)
            elif g:
                check("  unchanged", unbroken(g) == 0)

        disc.vol = 50
        disc.change("mixer")
        t = time.monotonic()
        await asyncio.sleep(.8)
        g = [x for x in e.got if x[0] > t + .3]            # (the song's number is too quiet now)
        check("the Disc's volume is the volume there", g and abs((g[1][5] - g[0][5]) / 5292 - .3536) < .001, g and str([x[5] for x in g[:3]]))
        disc.vol = 100
        disc.change("mixer")

        e.role.request_stop()
        check("stops when told to", await wait_for(lambda: e.ended, 1) is not None)
        await asyncio.sleep(1)
        n = len(disc.said)
        e.role.request_start()
        t = time.monotonic()
        check("a move to another speaker goes on", await wait_for(lambda: e.music(t), 1.5) is not None and "pause 1" not in disc.said)
        e.role.request_stop()
        check("the server stops listening: paused", await wait_for(lambda: disc.state == "pause", 5) is not None)
        check("and no signal", await wait_for(lambda: e.signals[-1] == "absent", 1) is not None, str(e.signals))
        at = disc.at
        t = time.monotonic()
        e.role.request_start()
        g = await wait_for(lambda: e.music(t), 2)
        check("picked again: the music goes on there", g and disc.state == "play" and abs(g[0][5] - at) < 4410, str(g and (g[0][5], at)))

        e.role.request_stop()
        await wait_for(lambda: disc.state == "pause", 5)
        await asyncio.sleep(.3)
        disc.do("play", song=1)
        check("Play: a signal again", await wait_for(lambda: e.signals[-1] == "present", 1) is not None)
        t = time.monotonic()
        check("nobody listens: paused, and says so", await wait_for(lambda: disc.state == "pause", 13) is not None and time.monotonic() - t > 8
              and await wait_for(lambda: "Pick a speaker" in status(), 1), status())
        check("back where it started", disc.at < 22050, str(disc.at))

        t = time.monotonic()
        e.role.request_start()
        await wait_for(lambda: e.music(t), 2)
        await asyncio.sleep(1)
        await server.close()
        check("connection lost: still sending is not shown", await wait_for(lambda: "state=playing" not in status(), 3) is not None)
        await asyncio.sleep(2)
        server = await serve()
        e = await ear()
        check("back: a signal, though it is the first", await wait_for(lambda: e.signals and e.signals[-1] == "present", 5) is not None, str(e.signals))
        e.role.request_start()
        g = await wait_for(lambda: e.music(), 3)
        check("goes on where it was cut", g and .3 < g[0][5] / 44100 < 4, g and f"{g[0][5] / 44100:.1f} s")
        await asyncio.sleep(1)
        p.terminate()
        check("switched off at once", await wait_for(lambda: p.poll() is not None, 1) is not None)
        await asyncio.sleep(.2)
        check("switched off: the stream ends, the music doesn't", e.ended and disc.state == "play")
        check("the server never complained", "protocol" not in text(), text()[-300:])
    finally:
        if p.poll() is None:
            p.terminate()
            p.wait(5)
        feeder.cancel()
        await server.close()
        ms.close()
        print("   logs in", d)


async def volume():
    d = tempfile.mkdtemp(prefix="ss-volume-")
    tap, sock = os.path.join(d, "tap"), os.path.join(d, "mpd")
    disc = Disc(tap)
    ms = await asyncio.start_unix_server(disc.client, sock)
    feeder = asyncio.create_task(disc.run())
    server = SendspinServer(loop=asyncio.get_running_loop(), identity=Identity.generate(), server_name="MA",
                            pairing_store=InMemoryServerPairingStore(), allow_unencrypted=False, allow_noncompliant_clients=False)
    await server.start_server(port=PORT + 1, host="127.0.0.1", advertise_addresses=[], discover_clients=False)
    ps, tasks = [], []
    shows = lambda: struct.unpack_from("<I", disc.m, 36)[0]                 # (times asked, level + 1)

    def start(name, *more):
        os.makedirs(os.path.join(d, name))
        env = dict(os.environ, SS_DIR=os.path.join(d, name), SS_KEYS=os.path.join(d, name, "keys"), SS_DEBUG="1", SS_SEND_TAP=tap,
                   DISCO_MPD_SOCK=sock if more else os.path.join(d, "none"))
        ps.append(subprocess.Popen([os.path.abspath(sys.argv[1]), f"127.0.0.1:{PORT + 1}", name, "0", "500", "1", *more], env=env,
                                   stderr=open(os.path.join(d, name, "log"), "w")))
        return wait_for(lambda: next((c for c in server.connected_clients if c.name == name), None))

    async def play(cl, meta):                              # silence with a title
        stream, f = cl.group.start_stream(), AudioFormat(sample_rate=44100, bit_depth=16, channels=2)
        cl.group.group_role("metadata").set_metadata(meta)
        while True:
            stream.prepare_audio(bytes(17640), f)
            await stream.commit_audio()
            await stream.sleep_to_limit_buffer(500000)
    try:
        speakers = [await start(n) for n in ("Bath", "Kitchen")]
        cl = await start("Disc", "send")
        for c in (*speakers, cl):
            await server.approve_unpaired(c.client_id, approved_roles={"source"} if c is cl else {"player"})
        await wait_for(lambda: cl.roles_by_family("source") and cl.roles_by_family("source")[0].can_start)
        for c in speakers:
            await wait_for(lambda: c.roles_by_family("player"))
        tasks += [asyncio.create_task(play(speakers[0], Metadata(title="Song", artist="Singer", album="Album"))),
                  asyncio.create_task(play(speakers[1], Metadata(title="Disc", artist="Disc")))]
        room = speakers[1].group.group_role("controller")
        room.set_volume(30)
        disc.put(8, 101)
        disc.do("play", song=0)
        e = Ear(cl)
        await asyncio.sleep(1)
        e.role.request_start()
        check("joins the speaker that plays it, not the other", await wait_for(lambda: shows() & 255, 8) is not None and cl.group is speakers[1].group)
        check("asks to show that speaker's volume", shows() & 255 == 31, str(shows()))
        disc.put(8, 100)
        await asyncio.sleep(.5)
        check("a key pressed before that changes nothing", room.volume == 30, str(room.volume))
        disc.put(8, 31)
        await asyncio.sleep(.4)
        disc.put(8, 43)
        check("the volume keys set the speaker", await wait_for(lambda: room.volume == 42, 1) is not None, str(room.volume))
        t = time.monotonic()
        await asyncio.sleep(.6)
        g = e.music(t + .2)
        check("and leave the sound as it is", len(g) > 1 and unbroken(g) == 0)
        await asyncio.sleep(1)
        n = shows()
        room.set_volume(30)
        check("set there: shown here, also when it is the level from before", await wait_for(lambda: shows() != n, 3) is not None and shows() & 255 == 31)
        disc.put(8, 31)
        e.role.request_stop()
        check("leaves the speaker when it ends", await wait_for(lambda: cl.group is not speakers[1].group, 2) is not None)
        check("and shows no volume for it", await wait_for(lambda: shows() == 0, 2) is not None, str(shows()))
        check("the others play on", speakers[1].group.playback_state.value == "playing")
    finally:
        for t in (feeder, *tasks):
            t.cancel()
        for p in ps:
            p.terminate()
            p.wait(5)
        await server.close()
        ms.close()
        print("   logs in", d)


async def main():
    if len(sys.argv) < 2 or not os.path.exists(sys.argv[1]):
        print(__doc__); return 2
    await run()
    await volume()
    print(f"\n{fails} FAILED" if fails else "\nall passed")
    return 1 if fails else 0

sys.exit(asyncio.run(main()))
