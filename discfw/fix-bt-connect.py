#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Lets headphones that connect by themselves finish it, with the BlueZ of discfw 1.0.2.

    fix-bt-connect.py ROOT/usr/libexec/bluetooth/bluetoothd

Headphones that connect by themselves choose a codec, then open the sound channel. discfw's patch 0002 for BlueZ (discover remote
endpoints on every connection) makes BlueZ ask for their codecs right between the two, each time and not only the first time. A
MOMENTUM TW 4 then never opens the channel: Play fails until it is reconnected from the Disc. Recorded on a Disc, 1 of 1; with this
change it opened the channel both times and played.
bluetoothd needs discfw's own toolchain, so the released program is changed in place. In endpoint_setconf_ind(), a2dp.c:

    -	if (queue_isempty(setup->chan->seps))
    -		a2dp_discover(session, reverse_discover, NULL);

What it costs: the codec stays the one these headphones chose. Connected from the Disc, they still get the one set in Disco.

Drop this once discfw asks later or not at all: it stops at any other bluetoothd.
"""
import hashlib
import struct
import sys

BEFORE = "ff25d7ffccdcf9fd6ba09f8025c84141cac5dcc4e2106b43187e7b7ed8c7132e"
AFTER = "5af846b33e9f1a87de871f278536e9394ccb3d02f654847e452e98f89203368c"    # the one that was tried on a Disc
AT = 0x288DC
ASK, SKIP = 0x1040FFA9, 0x1000FFA9      # beqz v0, return (endpoints known already) -> b return


def patched(old):
    if hashlib.sha256(old).hexdigest() != BEFORE:
        sys.exit("fix-bt-connect: this is not the bluetoothd of discfw 1.0.2")
    d = bytearray(old)
    assert struct.unpack_from("<I", d, AT)[0] == ASK
    struct.pack_into("<I", d, AT, SKIP)
    assert hashlib.sha256(d).hexdigest() == AFTER
    return bytes(d)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: fix-bt-connect.py BLUETOOTHD")
    with open(sys.argv[1], "r+b") as f:
        new = patched(f.read())
        f.seek(0)
        f.write(new)
