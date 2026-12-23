#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Sendspin's own sound output on discfw (ss_alsa.h): the discfw build of the player against aiosendspin's server, a
small stand-in for MPD, and a stand-in for aplay that keeps time like a sound card. Checks that MPD is paused, that the
sound is heard when the server wants it, that output and volume changes are followed, and that the DAC is given back.

Needs aiosendspin 10 or newer (pip install "aiosendspin[server]"). Usage:
  python3 ui/tests/sendspin_output_test.py path/to/sendspin_host_binary [ppm the sound card is off]
(the binary: make -C ui CROSS= DISCFW=1 sendspin-host)"""
import array, asyncio, os, subprocess, sys, tempfile, time

CARD_BUFFER, PERIOD = 8820, 882                            # 200 ms and 20 ms, as ss_alsa.h asks for
if len(sys.argv) > 1 and sys.argv[1] == "-q":              # we are aplay: write "<play time us> <frame> <value>" for each click
    out = open(os.environ["FAKE_LOG"], "a", buffering=1)
    out.write(f"open {sys.argv[sys.argv.index('-D') + 1]}\n")
    fed, start, was = 0, None, 0
    ppm = 1 + float(os.environ.get("FAKE_PPM", "0")) / 1e6
    while True:
        data = b""                                         # like aplay: one period, and nothing read ahead
        while len(data) < PERIOD * 4 and (more := os.read(0, PERIOD * 4 - len(data))):
            data += more
        if len(data) < PERIOD * 4:
            break
        if start is not None:                              # wait until the card has room for a period
            wait = start + (fed + PERIOD - CARD_BUFFER) / 44100 / ppm - time.monotonic()
            if wait > 0:
                time.sleep(wait)
        a = array.array("h", data)
        fed += PERIOD
        if start is None and fed >= CARD_BUFFER:
            start = time.monotonic()
        if max(a) > 1000:
            for i in range(0, len(a), 2):
                if a[i] > 1000 and was <= 1000 and start is not None:
                    out.write(f"click {int((start + (fed - PERIOD + i / 2) / 44100 / ppm) * 1e6)} {a[i]}\n")
                was = a[i]
        else:
            was = 0
    out.write("close\n")
    sys.exit(0)

try:
    from aiosendspin.noise.keys import Identity
    from aiosendspin.noise.trust_store import InMemoryServerPairingStore
    from aiosendspin.server import SendspinServer
    from aiosendspin.server.audio import AudioFormat
except ImportError as e:  # pragma: no cover
    print(f"SKIP: aiosendspin not installed ({e})"); sys.exit(0)

PORT = 18931 + (int(sys.argv[2]) if len(sys.argv) > 2 else 0)
FMT = AudioFormat(sample_rate=44100, bit_depth=16, channels=2)
fails = 0


def check(what, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + (f"  ({detail})" if detail and not ok else ""))
    fails += not ok


async def wait_for(pred, timeout=15.0):
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        v = pred()
        if v:
            return v
        await asyncio.sleep(0.05)
    return None


class Mpd:
    """as much of MPD as the player uses"""
    def __init__(self):
        self.on, self.vol, self.said, self.idle, self.deaf = "DAC", 40, [], [], False

    async def client(self, r, w):
        if self.deaf:                                      # too busy to answer: the player gives up after a second
            await asyncio.sleep(3)
            w.close()
            return
        w.write(b"OK MPD 0.24.0\n")
        while line := (await r.readline()).decode().strip():
            self.said.append(line)
            if line == "outputs":
                for i, n in enumerate(("DAC", "BT", "USB")):
                    w.write(f"outputid: {i}\noutputname: {n}\nplugin: alsa\noutputenabled: {int(n == self.on)}\n".encode())
            elif line == "status":
                w.write(f"volume: {self.vol}\nstate: pause\n".encode())
            elif line.startswith("idle"):
                self.idle.append(w)
                continue
            w.write(b"OK\n")
        w.close()

    def change(self, what):
        for w in self.idle:
            w.write(f"changed: {what}\nOK\n".encode())
        self.idle = []


class Player:
    """streams a click about every half second and remembers when each should be heard"""
    def __init__(self, stream):
        self.stream, self.due, self.stop = stream, [], False

    async def run(self):
        block = array.array("h", [0] * 46080)              # 5 FLAC frames, 0.52 s, with a 2 ms click at the start
        for i in range(176):
            block[i] = 20000
        while not self.stop:
            self.stream.prepare_audio(block.tobytes(), FMT)
            at = await self.stream.commit_audio()
            self.due.append(at - self.stream.now_us() + time.monotonic_ns() // 1000)   # the server has a clock of its own
            await self.stream.sleep_to_limit_buffer(3_000_000)


def clicks(log, after=0):
    return [(int(t), int(v)) for k, t, v in (l.split() for l in open(log).read().splitlines() if l.startswith("click")) if int(t) > after]


def off_ms(log, due, after):
    """distance of each click from the nearest wanted time"""
    return [min((t - d for d in due), key=abs) / 1000 for t, _ in clicks(log, after)]


async def run(ppm):
    print(f"-- a sound card {ppm:+d} ppm off")
    d = tempfile.mkdtemp(prefix="ss-output-")
    alog, sock = os.path.join(d, "aplay.log"), os.path.join(d, "mpd.sock")
    open(alog, "w").close()
    mpd = Mpd()
    ms = await asyncio.start_unix_server(mpd.client, sock)
    server = SendspinServer(loop=asyncio.get_running_loop(), identity=Identity.generate(), server_name="MA",
                            pairing_store=InMemoryServerPairingStore(), allow_unencrypted=False, allow_noncompliant_clients=False)
    await server.start_server(port=PORT, host="127.0.0.1", advertise_addresses=[], discover_clients=False)
    log = open(os.path.join(d, "log"), "w")
    env = dict(os.environ, SS_DIR=d, SS_KEYS=os.path.join(d, "keys"), SS_DEBUG="1", DISCO_MPD_SOCK=sock,
               SS_APLAY=os.path.abspath(__file__), FAKE_LOG=alog, FAKE_PPM=str(ppm))
    p = subprocess.Popen([os.path.abspath(sys.argv[1]), f"127.0.0.1:{PORT}", "Disc", "x", "0", "500", "0", "1"], env=env, stderr=log)
    text = lambda: open(os.path.join(d, "log")).read()
    dac = os.path.join(d, "dac")
    try:
        cl = await wait_for(lambda: server.connected_clients[0] if server.connected_clients else None)
        await (getattr(server, 'trust_unpaired', None) or server.approve_unpaired)(cl.client_id)   # its name until / since aiosendspin 11
        await wait_for(lambda: "clock synced" in text())
        check("nothing touched while nothing plays", not mpd.said and not os.path.exists(dac))
        pl = Player(cl.group.start_stream())
        task = asyncio.create_task(pl.run())
        check("MPD is paused, then the DAC opened", await wait_for(lambda: "open default" in open(alog).read()) and mpd.said[0] == "pause 1", str(mpd.said))
        check("the output is marked as taken", os.path.exists(dac))
        first = await wait_for(lambda: clicks(alog))
        check("sound arrives", first is not None, text()[-600:])
        await asyncio.sleep(6)
        off = off_ms(alog, pl.due, 0)
        print("   off by, ms:", " ".join(f"{o:.0f}" for o in off))
        check("every click within 15 ms of its time", len(off) >= 8 and max(map(abs, off[1:])) < 15)
        check("a DAC has its own volume: untouched", all(19990 <= v <= 20010 for _, v in clicks(alog)))

        mpd.on, mpd.vol = "BT", 50
        mpd.change("output")
        check("follows the sound to Bluetooth", await wait_for(lambda: "open plug:disc_bt" in open(alog).read()) is not None)
        t = time.monotonic_ns() // 1000
        await asyncio.sleep(4)
        off = off_ms(alog, pl.due, t)
        check("in time there too", len(off) >= 4 and max(map(abs, off[1:])) < 15, str(off))
        want = 20000 * (2.718281828 ** 2 - 1) / (2.718281828 ** 4 - 1)
        check("Bluetooth volume like MPD's", clicks(alog, t) and abs(clicks(alog, t)[-1][1] - want) < 20, str(clicks(alog, t)[-1:]))
        mpd.vol = 100
        mpd.change("mixer")
        await asyncio.sleep(1.5)
        check("volume change is followed", clicks(alog)[-1][1] > 19990)

        fd = os.open(os.path.join(d, "cmd"), os.O_WRONLY | os.O_NONBLOCK)
        os.write(fd, b"release\n")
        t0 = time.monotonic()
        gone = await wait_for(lambda: not os.path.exists(dac), 2)
        check("released for a local song at once", gone and time.monotonic() - t0 < 0.4, f"{time.monotonic() - t0:.2f} s")
        check("and shown as not playing", "state=ready" in open(os.path.join(d, "status")).read())
        pl.stop = True
        await task
        cl.group.stop_stream()
        await asyncio.sleep(0.5)
        check("stays released", not os.path.exists(dac))
        pl = Player(cl.group.start_stream())
        task = asyncio.create_task(pl.run())
        t = time.monotonic_ns() // 1000
        check("the next stream takes it again", await wait_for(lambda: clicks(alog, t)) is not None and os.path.exists(dac))
        pl.stop = True
        await task
        cl.group.stop_stream()
        check("the end of a stream gives it back", await wait_for(lambda: not os.path.exists(dac), 3) is not None)

        mpd.deaf = True
        pl = Player(cl.group.start_stream())
        task = asyncio.create_task(pl.run())
        check("MPD too busy when a stream starts", await wait_for(lambda: "could not open a session" in text()) is not None)
        mpd.deaf = False
        t = time.monotonic_ns() // 1000
        check("the sound comes once MPD answers", await wait_for(lambda: clicks(alog, t), 10) is not None, text()[-400:])
        await asyncio.sleep(3)
        off = off_ms(alog, pl.due, t)
        check("and is in time", len(off) >= 3 and max(map(abs, off[1:])) < 15, str(off))
        pl.stop = True
        await task
        cl.group.stop_stream()
        check("given back at the end", await wait_for(lambda: not os.path.exists(dac), 3) is not None)
    finally:
        p.terminate()
        p.wait(5)
        await server.close()
        ms.close()
        print("   logs in", d)


async def main():
    if len(sys.argv) < 2 or not os.path.exists(sys.argv[1]):
        print(__doc__); return 2
    await run(int(sys.argv[2]) if len(sys.argv) > 2 else 0)
    print(f"\n{fails} FAILED" if fails else "\nall passed")
    return 1 if fails else 0

sys.exit(asyncio.run(main()))
