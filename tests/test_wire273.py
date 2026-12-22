# SPDX-License-Identifier: MIT
# Copyright (c) 2026 diskOS contributors
"""FiiO V2.73 in the installer: the base entry, the pins, which boot hook a script gets and the output check.

Synthetic stand-ins only. DISKOS_FW273_INIT / DISKOS_FW257_INIT point the last tests at FiiO's real scripts."""
import hashlib
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from diskos_installer import basegate, boothook273, imagebuild as ib
from test_boothook273 import STAND_IN, STAND_IN_SHA

RAW257 = ib._LAUNCH.encode()
# The V2.57 hook's output for RAW257 and for FiiO's real script, taken from 4.0.0 before V2.73 was added.
OUT257_SHA = 'ec0df6c5fe79f73e21985ad0438402948a0cacd9e1e093a211384f36fe34d807'
REAL257_SHA = 'e9066a70ce6d3d1dd2aab6f2e8dcb925c2a67f7f7bcf7b64b215492e26e5d47c'


def pin273():
    return mock.patch.object(boothook273, 'KNOWN_FIIO_INIT_273_SHA256', STAND_IN_SHA)


def pin257():
    return mock.patch.object(ib, 'KNOWN_FIIO_INIT_SHA256', {hashlib.sha256(RAW257).hexdigest()})


def patched(raw, base=None):
    with tempfile.TemporaryDirectory() as d:
        p = Path(d) / 'fiio_init.sh'
        p.write_bytes(raw)
        try:
            ib._patch_fiio_init(str(p), None, base)
        except ib.BuildError:
            assert p.read_bytes() == raw, 'a refused script was changed'
            raise
        return p.read_bytes()


class Base(unittest.TestCase):
    def test_entry(self):
        e = basegate.CATALOGUE['273']
        self.assertEqual(e['id'], 'v273-r18')
        self.assertNotEqual(e['main_kernel'], basegate.CATALOGUE['257']['main_kernel'])
        for part in ('recovery_kernel', 'recovery_rootfs'):
            self.assertEqual(e[part], basegate.CATALOGUE['257'][part])

    def test_every_installable_firmware_has_a_pin_and_a_base(self):
        for v in ib.INSTALL_FW:
            self.assertIn(v, ib.PINNED_ROOTFS)
            self.assertIn(v, basegate.CATALOGUE)
            self.assertIn(v, ib.TESTED_FW)
            self.assertLessEqual(ib.PINNED_ROOTFS[v][1], ib.IMG_SIZE)
        ib.require_installable('273')


class Dispatch(unittest.TestCase):
    def refuse(self, code, fn):
        with self.assertRaises(ib.BuildError) as c:
            fn()
        self.assertEqual(c.exception.code, code)

    def test_273_script_gets_the_273_hook(self):
        with pin273():
            out = patched(STAND_IN, '273')
            self.assertEqual(out, boothook273.patch(STAND_IN))
            ib._check_boot_script_output(out, out)

    def test_257_output_is_unchanged(self):
        with pin257():
            for base in (None, '257', '240'):
                out = patched(RAW257, base)
                self.assertEqual(hashlib.sha256(out).hexdigest(), OUT257_SHA)
                ib._check_boot_script_output(out, out)

    def test_base_and_script_must_agree(self):
        with pin273(), pin257():
            for raw, base in ((RAW257, '273'), (STAND_IN, '257'), (STAND_IN, '240')):
                self.refuse('E270', lambda: patched(raw, base))

    def test_unknown_script_is_refused(self):
        for base in (None, '257', '273'):
            self.refuse('E223', lambda: patched(b'#!/bin/sh\n', base))

    def test_output_check_rejects_tampering(self):
        with pin273():
            out = patched(STAND_IN, '273')
            for bad in (out.replace(b'stop_fiio() {', b'stop_fiio() { :'), out + b'# x\n'):
                self.refuse('E232', lambda: ib._check_boot_script_output(bad, bad))
            self.refuse('E232', lambda: ib._check_boot_script_output(out, out + b'\n'))


class RealScripts(unittest.TestCase):
    @unittest.skipUnless(os.environ.get('DISKOS_FW273_INIT'), 'set DISKOS_FW273_INIT to the V2.73 fiio_init.sh')
    def test_273(self):
        raw = Path(os.environ['DISKOS_FW273_INIT']).read_bytes()
        out = patched(raw, '273')
        ib._check_boot_script_output(out, out)

    @unittest.skipUnless(os.environ.get('DISKOS_FW257_INIT'), 'set DISKOS_FW257_INIT to the V2.57 fiio_init.sh')
    def test_257(self):
        out = patched(Path(os.environ['DISKOS_FW257_INIT']).read_bytes(), '257')
        self.assertEqual(hashlib.sha256(out).hexdigest(), REAL257_SHA)


if __name__ == '__main__':
    unittest.main()
