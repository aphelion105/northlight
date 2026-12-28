"""Instancing isolation, without a client archive or GPU."""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
from ordered_doodads import ordered_doodads


class Assets:
    def __init__(self):
        self.name = r'world\expansion01\doodads\synthetic.m2'
        self.providers = {self.name: 0}
        self.model = bytearray(312)
        self.model[:8] = b'MD20\x08\x01\0\0'
        for at, value in ((44, 1), (60, 3), (68, 2)):
            struct.pack_into('<I', self.model, at, value)
        struct.pack_into('<II', self.model, 112, 2, 304)
        struct.pack_into('<4H', self.model, 304, 0, 0, 17, 4)
        self.skin = bytearray(156)
        self.skin[:4] = b'SKIN'
        for at, n, offset in ((4, 3, 48), (12, 3, 54), (28, 1, 60), (36, 2, 108)):
            struct.pack_into('<II', self.skin, at, n, offset)
        struct.pack_into('<6H', self.skin, 48, 0, 1, 2, 0, 1, 2)
        struct.pack_into('<HH', self.skin, 68, 0, 3)
        for i in range(2):
            struct.pack_into('<2B11H', self.skin, 108+24*i, 18, 0, 0, 0, 0, 65535, i, i, 1, i, 0, 0, 0)

    def read(self, name):
        return bytes(self.model if name == self.name else self.skin)


assets = Assets()
edits, report = ordered_doodads(assets)
assert len(edits) == 2 and report['rejected'] == 0
for data in edits.values():
    assert [i for i, (a, b) in enumerate(zip(data, assets.skin)) if a != b] == [108, 132]
    assert data[108] == data[132] == 2
assert assets.skin[108] == 18
for subject, at, value in [('model', 44, 2), ('model', 308, 0), ('model', 310, 2),
                           ('skin', 132, 0), ('skin', 136, 1), ('skin', 146, 0),
                           ('skin', 54, 4), ('skin', 36, 1), ('skin', 40, 250)]:
    sample = Assets()
    getattr(sample, subject)[at] = value
    assert not ordered_doodads(sample)[0], (subject, at)
assets.skin[:] = next(iter(edits.values()))
assert not ordered_doodads(assets)[0]
print('Ordered doodad checks passed')
