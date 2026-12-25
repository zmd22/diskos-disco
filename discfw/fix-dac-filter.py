#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes every DAC filter of discfw 1.0.2 the one it says it is.

    fix-dac-filter.py ROOT/usr/sbin/discd

discd 1.0.2 writes the number of the chosen option (0 to 5) into the CS43131's PCM_FILT_OPT register, which takes bits:
only Fast LL comes out right. discfw has fixed that in its source (commit 1efa0e9), but no release has it yet, and discd
needs discfw's own toolchain. So the released program is changed in place: a few instructions behind its code turn the
number into the register's value before the function that writes it. It also believed that the DAC starts with option 2;
the kernel driver leaves the register at 0x02, which is Wideband, option 5.

Drop this once the base image has the fix: it stops at any other discd.
"""
import hashlib
import struct
import sys

BEFORE = "15d939665b22e7dc3834fc0e9accaec4d9dfa0edd30f0e6fa4b321490cac3cb9"
IOCTL_FILTER = 0x8DB8           # static int ioctl_filter(uint8_t)
INIT_FILTER = 0x1E5F0           # dac_ioctl_ops.init_filter
OPS_FILTER = 0x1E608            # dac_ioctl_ops.filter
LOAD_SIZES = 52 + 4 * 32 + 16   # p_filesz and p_memsz of the code segment
CODE_END, DATA_START = 0xF844, 0x1E580
NEW = 0xF850                    # in the unused gap between the two

T0, T1, T2, T3, A0, ZERO, T9 = 8, 9, 10, 11, 4, 0, 25


def r(rs, rt, rd, sa, fn):
    return rs << 21 | rt << 16 | rd << 11 | sa << 6 | fn


def i(op, rs, rt, imm):
    return op << 26 | rs << 21 | rt << 16 | imm & 0xFFFF


# option 0..5 -> 00 80 c0 40 20 02 (fast_ll, slow_ll, slow_pc, fast_pc, nos, wideband): two words of bytes, shifted by
# option * 8 (srlv takes the low five bits); the function keeps the lowest byte
CODE = [
    r(0, A0, T0, 3, 0x00),                      # sll   t0, a0, 3
    i(0x0F, 0, T1, 0x40C0),                     # lui   t1, 0x40c0
    i(0x0D, T1, T1, 0x8000),                    # ori   t1, t1, 0x8000
    i(0x0B, A0, T2, 4),                         # sltiu t2, a0, 4
    i(0x09, ZERO, T3, 0x0220),                  # addiu t3, zero, 0x0220
    r(T3, T2, T1, 0, 0x0A),                     # movz  t1, t3, t2
    r(T0, T1, A0, 0, 0x06),                     # srlv  a0, t1, t0
    i(0x09, T9, T9, IOCTL_FILTER - NEW),        # addiu t9, t9, ioctl_filter - here
    r(T9, 0, 0, 0, 0x08),                       # jr    t9
    0,                                          # nop
]


def patched(old):
    if hashlib.sha256(old).hexdigest() != BEFORE:
        sys.exit("fix-dac-filter: this is not the discd of discfw 1.0.2")
    d = bytearray(old)
    code = struct.pack("<%dI" % len(CODE), *CODE)
    end = NEW + len(code)
    assert not any(d[CODE_END:DATA_START]) and end <= DATA_START
    for at, was, now in ((LOAD_SIZES, CODE_END, end), (LOAD_SIZES + 4, CODE_END, end),
                         (INIT_FILTER, 2, 5), (OPS_FILTER, IOCTL_FILTER, NEW)):
        assert struct.unpack_from("<I", d, at)[0] == was
        struct.pack_into("<I", d, at, now)
    d[NEW:end] = code
    return bytes(d)


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: fix-dac-filter.py DISCD")
    with open(sys.argv[1], "r+b") as f:
        new = patched(f.read())
        f.seek(0)
        f.write(new)
