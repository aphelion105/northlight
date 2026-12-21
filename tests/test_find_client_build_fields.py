#!/usr/bin/env python3
"""Exercise both frame serial getter encodings with synthetic x64 code."""

from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from find_client_build_fields import Image, derive_frame, fnv1a


class FrameGetterTest(unittest.TestCase):
    def check_getter(self, encoding, open_disp, open_end, serial_disp, serial_end):
        image = Image.__new__(Image)
        image.text_rva = 0x1000
        open_rva, serial_rva = 0x3540, 0x3588
        text = bytearray(b'\xcc' * 0x160)

        def place(offset, code, *references):
            text[offset:offset + len(code)] = code
            for displacement, end, rva in references:
                struct.pack_into('<i', text, offset + displacement,
                                 rva - (image.text_rva + offset + end))
            return offset, len(code)

        getter = place(0x20, bytes.fromhex(encoding),
                       (open_disp, open_end, open_rva), (serial_disp, serial_end, serial_rva))
        used = place(0x60, bytes.fromhex('80 3d 00000000 00 74 0c 48 3b 0d 00000000 75 03 b0 01 c3 32 c0 c3'),
                     (2, 7, open_rva), (12, 16, serial_rva))
        increment = place(0xa0, bytes.fromhex('48 ff 05 00000000 48 8b cb 48 83 c4 20 5b e9 00000000'),
                          (3, 7, serial_rva))
        begin = place(0xe0, bytes.fromhex('ff 57 78 85 c0 0f 85 00000000 48 8b 0b 48 8d 54 24 20 '
                                         'ff 57 78 85 c0 0f 85 00000000'))
        publish = place(0x120, bytes.fromhex('66 c7 05 00000000 0100'), (3, 9, open_rva))
        image.text = bytes(text)
        warnings = []
        frame = derive_frame(image, warnings)
        self.assertEqual(warnings, [])
        self.assertEqual(frame, {
            'open': '0x3540',
            'serial': '0x3588',
            'proofs': [
                {'rva': hex(image.text_rva + offset), 'size': size,
                 'hash': f'{fnv1a(text[offset:offset + size]):#018x}'}
                for offset, size in (getter, used, increment, begin, publish)
            ],
        })

    def test_branch_getter(self):
        self.check_getter('80 3d 00000000 00 48 8b 05 00000000 75 03 48 ff c0 c3',
                          open_disp=2, open_end=7, serial_disp=10, serial_end=14)

    def test_conditional_move_getter(self):
        self.check_getter('48 8b 05 00000000 80 3d 00000000 00 48 8d 48 01 48 0f 44 c1 c3',
                          open_disp=9, open_end=14, serial_disp=3, serial_end=7)


if __name__ == '__main__':
    unittest.main()
