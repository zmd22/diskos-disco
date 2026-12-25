#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""discfw/fix-dac-filter.py: runs the patched function of a real discd 1.0.2 and looks at the bytes it sends to the DAC.

    dac_filter_test.py DISCD        (usr/sbin/discd out of the discfw 1.0.2 image; needs pip install unicorn)
"""
import os
import struct
import sys

try:
    from unicorn import Uc, UC_ARCH_MIPS, UC_HOOK_CODE, UC_MODE_LITTLE_ENDIAN, UC_MODE_MIPS32
    from unicorn.mips_const import (UC_MIPS_REG_29, UC_MIPS_REG_2, UC_MIPS_REG_25, UC_MIPS_REG_31, UC_MIPS_REG_4,
                                    UC_MIPS_REG_6)
except ImportError:
    sys.exit("needs: pip install unicorn")
if len(sys.argv) != 2:
    sys.exit(__doc__)
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../discfw"))
fix = __import__("fix-dac-filter")

BASE, STUB, END = 0x400000, 0x700000, 0x700100
old = open(sys.argv[1], "rb").read()
new = fix.patched(old)


def run(image, option):
    """the bytes given to ioctl() by ops.filter(option)"""
    entry = struct.unpack_from("<I", image, fix.OPS_FILTER)[0]
    code = struct.unpack_from("<I", image, fix.LOAD_SIZES)[0]
    uc = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_LITTLE_ENDIAN)
    uc.mem_map(BASE, 0x50000)
    uc.mem_map(STUB, 0x1000)
    uc.mem_map(0x7F0000, 0x10000)
    uc.mem_write(BASE, image[:code])                            # only what the program header loads
    uc.mem_write(BASE + fix.DATA_START, image[fix.DATA_START:])
    gp = BASE + 0x20000 - 3192 + fix.IOCTL_FILTER
    uc.mem_write(gp - 32052, struct.pack("<I", STUB))           # ioctl()
    uc.mem_write(gp - 32728, struct.pack("<I", BASE + 0x40000)) # the file handles
    sent = []

    def step(uc, at, size, _):
        if at == STUB:
            sent.append(uc.mem_read(uc.reg_read(UC_MIPS_REG_6), 1)[0])
            uc.reg_write(UC_MIPS_REG_2, 0)
    uc.mem_write(STUB, struct.pack("<2I", 0x03E00008, 0))       # jr ra
    uc.hook_add(UC_HOOK_CODE, step)
    uc.reg_write(UC_MIPS_REG_4, option)
    uc.reg_write(UC_MIPS_REG_25, BASE + entry)
    uc.reg_write(UC_MIPS_REG_29, 0x7FF000)
    uc.reg_write(UC_MIPS_REG_31, END)
    uc.emu_start(BASE + entry, END, count=1000)
    return sent


want = [0x00, 0x80, 0xC0, 0x40, 0x20, 0x02]
got_old = [run(old, k) for k in range(6)]
got = [run(new, k) for k in range(6)]
assert got_old == [[k, k] for k in range(6)], got_old          # the bug, so the test does see the register
assert got == [[v, v] for v in want], got
assert struct.unpack_from("<I", new, fix.INIT_FILTER)[0] == 5
print("dac_filter_test: ok (%s)" % " ".join("%d=0x%02x" % (k, v[0]) for k, v in enumerate(got)))
