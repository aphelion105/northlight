#!/usr/bin/env python3
# northlight-test: requires=zig
"""Light emitter metadata (.fgm / FGM1) and JSON override persistence tests."""
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parents[1]))
import northlight_paths as fp
fp.use_source_modules()
import world_lights_builder as b
import wmo_lamp_emission
import wmo_window_emission

ROOT = pathlib.Path(__file__).resolve().parent


class EmitterMetadataTests(unittest.TestCase):
    def test_emitter_identity(self):
        tid, name, cat = b.emitter_identity(
            'World/Generic/Human/Passive Doodads/Lamps/StormwindStreetLamp01.m2', 3, 2
        )
        self.assertEqual(tid, 'world\\generic\\human\\passive doodads\\lamps\\stormwindstreetlamp01.m2')
        self.assertEqual(name, 'stormwindstreetlamp01')
        self.assertEqual(cat, 5)

        tid, name, cat = b.emitter_identity(
            'world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo', 3, 2 | wmo_window_emission.NIGHT_ONLY
        )
        self.assertEqual(tid, 'world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo#window')
        self.assertEqual(name, 'stormwind (window)')
        self.assertEqual(cat, 3)

        tid, name, cat = b.emitter_identity(
            'world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo', 3, 2 | wmo_lamp_emission.GLASS_EMITTER
        )
        self.assertEqual(tid, 'world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo#lamp')
        self.assertEqual(name, 'stormwind (lamp)')
        self.assertEqual(cat, 2)

        tid, name, cat = b.emitter_identity(
            'world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo', 1, 3
        )
        self.assertEqual(tid, 'world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo#molt')
        self.assertEqual(name, 'stormwind (WMO light)')
        self.assertEqual(cat, 1)

    def test_native_roundtrip(self):
        with tempfile.TemporaryDirectory(prefix='northlight-light-overrides-') as tmp:
            p = pathlib.Path(tmp)
            rows = [
                (0x1001, *b.emitter_identity('world\\generic\\human\\passive doodads\\lamps\\stormwindstreetlamp01.m2', 3, 2), (123 << 32) | 42),
                (0x2002, *b.emitter_identity('world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo', 3, 2 | wmo_window_emission.NIGHT_ONLY), 77),
                (0x3003, *b.emitter_identity('world\\wmo\\azeroth\\buildings\\stormwind\\stormwind.wmo', 3, 2 | wmo_lamp_emission.GLASS_EMITTER), 99),
            ]
            b.write_metadata(p / 'TestMap.fgm', rows)
            exe = p / ('test_light_emitter_overrides.exe' if sys.platform == 'win32' else 'test_light_emitter_overrides')
            cmd = [
                str(fp.zig()), 'c++', '-target', fp.zig_target(), '-std=c++20', '-O1', '-UNDEBUG',
                *fp.test_include_flags(),
                str(ROOT / 'test_light_emitter_overrides.cpp'),
                '-o', str(exe),
            ]
            subprocess.run(cmd, check=True, env=fp.zig_env())
            out = json.loads(subprocess.check_output([str(exe), str(p)], text=True))
            self.assertTrue(out['fgm_roundtrip'])
            self.assertTrue(out['overrides_precedence'])
            self.assertTrue(out['json_roundtrip'])
            self.assertTrue(out['carried_types'])


if __name__ == '__main__':
    unittest.main()
