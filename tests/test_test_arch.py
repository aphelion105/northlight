#!/usr/bin/env python3
# northlight-test: requires=
"""GPU test executables match the architecture of the client's DXVK backend DLLs."""
import os
import struct
import sys
import tempfile
import unittest
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp


def pe(machine):
    """The smallest header that carries a PE machine type."""
    head = bytearray(0x100)
    head[:2] = b'MZ'
    struct.pack_into('<I', head, 0x3c, 0x80)
    head[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<H', head, 0x84, machine)
    return bytes(head)


class TestArch(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.client = Path(self.tmp.name) / 'client'
        (self.client / 'Data').mkdir(parents=True)
        (self.client / 'Wow.exe').write_bytes(b'')
        saved = {k: os.environ.get(k) for k in ('NORTHLIGHT_CLIENT', 'NORTHLIGHT_TEST_X64', 'WINDIR')}
        self.addCleanup(lambda: [os.environ.pop(k, None) if v is None else os.environ.__setitem__(k, v) for k, v in saved.items()])
        os.environ['NORTHLIGHT_CLIENT'] = str(self.client)
        os.environ.pop('NORTHLIGHT_TEST_X64', None)
        os.environ['WINDIR'] = 'C:/Windows'

    def backend(self, machine, name='dxvk2/dxvk2_d3d9.dll'):
        p = self.client / 'renderer-backends' / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(pe(machine))

    def test_pe_arch_reads_the_machine_type(self):
        for machine, arch in ((0x14c, 'x86'), (0x8664, 'x64')):
            p = Path(self.tmp.name) / f'{arch}.dll'
            p.write_bytes(pe(machine))
            self.assertEqual(fp.pe_arch(p), arch)
        (Path(self.tmp.name) / 'junk.dll').write_bytes(b'not a pe')
        self.assertIsNone(fp.pe_arch(Path(self.tmp.name) / 'junk.dll'))

    def test_x64_client_builds_x64_tests(self):
        self.backend(0x8664)
        self.assertEqual(fp.test_arch(), 'x64')
        self.assertEqual(fp.zig_target(), 'x86_64-windows-gnu')
        self.assertEqual(fp.system_d3d9(), Path('C:/Windows/System32/d3d9.dll'))

    def test_x86_client_builds_x86_tests(self):
        self.backend(0x14c)
        self.assertEqual(fp.test_arch(), 'x86')
        self.assertEqual(fp.zig_target(), 'x86-windows-gnu')
        self.assertEqual(fp.system_d3d9(), Path('C:/Windows/SysWOW64/d3d9.dll'))

    def test_dxvk_backend_is_used_when_dxvk2_is_missing(self):
        self.backend(0x8664, 'dxvk/dxvk_d3d9.dll')
        self.assertEqual(fp.test_arch(), 'x64')

    def test_without_backends_tests_stay_x86(self):
        self.assertEqual(fp.test_arch(), 'x86')

    def test_environment_overrides_the_client(self):
        self.backend(0x8664)
        os.environ['NORTHLIGHT_TEST_X64'] = '0'
        self.assertEqual(fp.test_arch(), 'x86')
        self.backend(0x14c)
        os.environ['NORTHLIGHT_TEST_X64'] = '1'
        self.assertEqual(fp.test_arch(), 'x64')


if __name__ == '__main__':
    unittest.main()
