#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""MA Sendspin: do the Disc and Music Assistant find each other? A small virtual network (network namespaces, so root)
with aiosendspin's server, the library Music Assistant uses, at 10.9.0.155 and the Disc's helper at 10.9.0.50:

  query     the server answers the Disc's mDNS question
  announce  the server is silent, but looks for players: it connects to the Disc; pairs there with a code after the tap;
            a server restart, and the Disc's own restart
  search    no mDNS in either direction: the Disc finds the port
  manual    an address with Music Assistant's web port, a pasted web address, a .local name
  wifi      started before the Wi-Fi has an address
  gone      the network dies without a word: the Disc notices and comes back

Usage (needs "aiosendspin[server]" 14 or newer, iproute2): sudo python3 ui/tests/sendspin_connect_test.py HELPER [case ...]
HELPER: make -C ui sendspin-host DISCFW=1; may be a command line, such as "qemu-mipsel-static mq_ui --sendspin"."""
import asyncio, logging, os, shlex, signal, subprocess, sys, tempfile, time

HELPER = shlex.split(sys.argv[1]) if len(sys.argv) > 1 else None
CASES = sys.argv[2:] or ["query", "announce", "search", "manual", "wifi", "gone"]
fails = 0


def sh(c, ok=False):
    subprocess.run(c, shell=True, check=not ok, stderr=subprocess.DEVNULL if ok else None)


def check(what, ok, detail=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + (f"\n     {detail}" if detail and not ok else ""), flush=True)
    fails += not ok


class Net:
    """Two namespaces joined by a cable, one pair per process, so cases can run side by side."""
    def __init__(self):
        self.ma, self.disc = f"ma{os.getpid()}", f"disc{os.getpid()}"
        for n in (self.ma, self.disc):
            sh(f"ip netns add {n} && ip -n {n} link set lo up")
        sh(f"ip link add eth0 netns {self.ma} type veth peer name wlan0 netns {self.disc}")
        for n, dev, a in ((self.ma, "eth0", "10.9.0.155"), (self.disc, "wlan0", "10.9.0.50")):
            sh(f"ip -n {n} addr add {a}/24 dev {dev} && ip -n {n} link set {dev} up && ip -n {n} route add default via 10.9.0.1")

    def close(self):
        for n in (self.ma, self.disc):
            sh(f"ip netns del {n}", ok=True)


class Disc:
    def __init__(self, net, server="auto"):
        self.net, self.server, self.d = net, server, tempfile.mkdtemp(prefix="ss-connect-")
        self.start()

    def start(self):
        self.log = open(self.d + "/log", "a")
        self.p = subprocess.Popen(["ip", "netns", "exec", self.net.disc, *HELPER, self.server, "Test Disc", "x", "0", "500", "5999", "1"],
                                  env=dict(os.environ, SS_DIR=self.d, SS_KEYS=self.d + "/keys"), stderr=self.log, stdout=subprocess.DEVNULL)

    def stop(self):
        self.p.terminate()
        try:
            self.p.wait(8)
        except subprocess.TimeoutExpired:
            self.p.kill()

    def text(self):
        return open(self.d + "/log").read()

    def status(self):
        try:
            return dict(l.rstrip("\n").split("=", 1) for l in open(self.d + "/status") if "=" in l)
        except OSError:
            return {}

    def cmd(self, c):
        with open(self.d + "/cmd", "w") as f:
            f.write(c + "\n")


async def until(pred, t):
    end = time.monotonic() + t
    while time.monotonic() < end:
        if pred():
            return True
        await asyncio.sleep(0.1)
    return False


class Server:
    """As Music Assistant sets it up: its own identity and pairings survive a restart."""
    def __init__(self, advertise=True, discover=True):
        self.advertise, self.discover = advertise, discover
        self.identity, self.store = Identity.generate(), InMemoryServerPairingStore()

    async def start(self):
        self.s = SendspinServer(asyncio.get_running_loop(), identity=self.identity, server_name="Test MA", pairing_store=self.store)
        if not self.advertise:
            async def quiet(*_a, **_k):
                return None
            self.s._start_mdns_advertising = quiet
        await self.s.start_server(port=8927, host="0.0.0.0", advertise_addresses=["10.9.0.155"], discover_clients=self.discover)
        return self

    async def approve(self):
        await until(lambda: self.s.connected_clients, 5)
        await self.s.approve_unpaired(self.s.connected_clients[0].client_id)

    async def close(self):
        await self.s.close()


READY = lambda d: d.status().get("state") == "ready"


async def connects(name, disc, srv, t, approve=True):
    t0 = time.monotonic()
    ok = await until(lambda: srv.s.connected_clients and "activate:" in disc.text(), t)
    check(f"{name}: connected ({time.monotonic() - t0:.1f} s)", ok, disc.text()[-1500:])
    if ok and approve:
        await srv.approve()
        check(f"{name}: approved and ready to play", await until(lambda: READY(disc), 8), str(disc.status()))
    return ok


async def case_query(net):
    srv, d = await Server(discover=False).start(), Disc(net)
    await connects("query", d, srv, 8)
    await srv.close()
    await until(lambda: "connection closed" in d.text(), 5)
    await asyncio.sleep(1)
    n = d.text().count("activate:")
    await srv.start()
    check("query: comes back after a server restart", await until(lambda: d.text().count("activate:") > n and READY(d), 40), d.text()[-1200:])
    d.stop(); await srv.close()


async def case_announce(net):
    srv, d = await Server(advertise=False).start(), Disc(net)
    if await connects("announce", d, srv, 15):
        check("announce: Music Assistant connected to the Disc", "connected to the Disc" in d.text(), d.text()[-800:])
        cid = srv.s.connected_clients[0].client_id
        seen, tapped = [], []

        async def code():
            await until(lambda: d.status().get("pair", "").startswith("digits:"), 20)
            return d.status()["pair"][7:]

        task = asyncio.create_task(srv.s.initiate_pairing(cid, PairingAttempt(method=PairMethod.DYNAMIC_PAIRING_CODE,
                                   pairing_code_provider=code, pairing_format=PairingCodeFormat.DIGITS, on_pair_pending=seen.append)))
        check("announce: pairing waits for the tap on the Disc", await until(lambda: d.status().get("pair") == "ask", 6) and
              await until(lambda: seen, 3) and not task.done(), str(d.status()))
        print("     Music Assistant is told:", seen)
        d.cmd("pair-open")
        try:
            await asyncio.wait_for(task, 20)
            ok = True
        except Exception as e:  # noqa: BLE001
            ok = False; print("    ", repr(e))
        check("announce: paired with the code", ok and await until(lambda: d.status().get("paired") == "1", 5), d.text()[-900:])
        # cancelled on the Disc
        await srv.s.unpair(cid)
        await until(lambda: d.status().get("paired") != "1", 5)   # it doesn't reconnect by itself now, but does to pair again
        task = asyncio.create_task(srv.s.initiate_pairing(cid, PairingAttempt(method=PairMethod.DYNAMIC_PAIRING_CODE,
                                   pairing_code_provider=code, pairing_format=PairingCodeFormat.DIGITS, on_pair_pending=tapped.append)))
        check("announce: unpaired there, and pairing again", await until(lambda: d.status().get("pair") == "ask", 10), d.text()[-600:])
        d.cmd("pair-cancel")
        try:
            await asyncio.wait_for(task, 10); why = "paired"
        except Exception as e:  # noqa: BLE001
            why = repr(e)
        check("announce: Cancel on the Disc ends it", "cancel" in why.lower(), why)
        d.stop(); await asyncio.sleep(1)
        n = d.text().count("activate:"); d.start()
        check("announce: the Disc's restart", await until(lambda: d.text().count("activate:") > n, 20), d.text()[-1200:])
        await srv.close(); await asyncio.sleep(2)
        n = d.text().count("activate:"); await srv.start()
        check("announce: the server's restart", await until(lambda: d.text().count("activate:") > n, 60), d.text()[-1500:])
    d.stop(); await srv.close()


async def case_search(net):
    srv, d = await Server(advertise=False, discover=False).start(), Disc(net)
    await connects("search", d, srv, 30)
    check("search: found by its port", "searched the network: 1" in d.text(), d.text()[-600:])
    d.stop(); await srv.close()


async def case_manual(net):
    srv = await Server(discover=False).start()
    for a in ("10.9.0.155", "10.9.0.155:8095", "http://10.9.0.155:8123/lovelace", srv.s._mdns_service.server.rstrip(".")):
        d = Disc(net, a)
        await connects(f"manual {a[:24]}", d, srv, 12, approve=False)
        d.stop()
        await until(lambda: not srv.s.connected_clients, 5)
    await srv.close()


async def case_wifi(net):
    sh(f"ip -n {net.disc} addr flush dev wlan0")
    srv, d = await Server(discover=False).start(), Disc(net)
    check("wifi: says it waits for Wi-Fi", await until(lambda: d.status().get("msg") == "Waiting for Wi-Fi", 4), str(d.status()))
    sh(f"ip -n {net.disc} addr add 10.9.0.50/24 dev wlan0; ip -n {net.disc} route add default via 10.9.0.1")
    await connects("wifi", d, srv, 10)
    d.stop(); await srv.close()


async def case_gone(net):
    srv, d = await Server(discover=False).start(), Disc(net)
    if await connects("gone", d, srv, 8):
        sh(f"ip -n {net.disc} link set wlan0 down")
        check("gone: noticed", await until(lambda: "the connection is gone" in d.text(), 45), d.text()[-600:])
        n = d.text().count("activate:")
        sh(f"ip -n {net.disc} link set wlan0 up; ip -n {net.disc} route add default via 10.9.0.1", ok=True)
        check("gone: back again", await until(lambda: d.text().count("activate:") > n, 45), d.text()[-900:])
    d.stop(); await srv.close()


def main():
    if not HELPER:
        print(__doc__); return 2
    if os.geteuid() or subprocess.run("ip netns list", shell=True, capture_output=True).returncode:
        print("SKIP: needs root and iproute2"); return 0
    if len(CASES) > 1:                                     # side by side, each on a network of its own
        ps = [subprocess.Popen([sys.executable, __file__, sys.argv[1], c], stdout=subprocess.PIPE, text=True) for c in CASES]
        rc = 0
        for p in ps:
            print(p.communicate()[0], end=""); rc |= p.returncode
        print("\nFAILED" if rc else "\nall passed")
        return rc
    net = Net()
    try:
        fd = os.open(f"/run/netns/{net.ma}", os.O_RDONLY)
        os.setns(fd, os.CLONE_NEWNET)
        asyncio.run(asyncio.wait_for(globals()["case_" + CASES[0]](net), 200))
    finally:
        net.close()
    return 1 if fails else 0


try:
    from aiosendspin.models.types import PairingCodeFormat, PairMethod
    from aiosendspin.noise.keys import Identity
    from aiosendspin.noise.pairing import PairingAttempt
    from aiosendspin.noise.trust_store import InMemoryServerPairingStore
    from aiosendspin.server import SendspinServer
except ImportError as e:  # pragma: no cover
    print(f"SKIP: aiosendspin not installed ({e})"); sys.exit(0)
logging.disable(logging.CRITICAL)
sys.exit(main())
