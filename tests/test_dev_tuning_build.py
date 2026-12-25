#!/usr/bin/env python3
# northlight-test:
"""The developer tuning build never reaches a player package: scripts/build_renderer.py adds -DNORTHLIGHT_DEV_TUNING=1
only with --dev-tuning (the default zig command is unchanged), and renderer/build_packages.py check_dll refuses a DLL
carrying the NORTHLIGHT DEV TUNING BUILD marker (src/sky/zone_tuning.h Marker, logged at startup by the dev DLL).
Nothing is compiled or run here: the zig call is replaced by a recorder."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
fp.use_source_modules()
import re
import struct
import subprocess
import tempfile
import unittest
from unittest import mock

import build_packages as bp  # noqa: E402
import build_renderer as br  # noqa: E402
import build_renderer_assets as bra  # noqa: E402


def fake_dll(extra=b''):
    pe = 0x80
    data = bytearray(0x200)
    data[0:2] = b'MZ'
    struct.pack_into('<I', data, 0x3c, pe)
    data[pe:pe + 4] = b'PE\0\0'
    struct.pack_into('<H', data, pe + 4, 0x14c)
    return bytes(data) + b'Northlight renderer 0.3.215;\0PROXY module=%ls root=%ls\0' + extra


class DevTuningBuild(unittest.TestCase):
    def zig_command(self, argv):
        fp.src('renderer.cpp')  # build the source index before subprocess.run is replaced
        calls = []
        def fake_prepare(output, generated=fp.GENERATED):
            Path(output).mkdir(parents=True, exist_ok=True)
            return {'raw_bytes': 0, 'bytes': 0}
        with mock.patch.object(br.subprocess, 'run', side_effect=lambda cmd, **kw: calls.append(cmd)), \
                mock.patch.object(br, 'link_renderer', side_effect=lambda cmd, env, dll: calls.append(cmd)), \
                mock.patch.object(bra, 'prepare', side_effect=fake_prepare), \
                mock.patch.object(br, 'source_identity', return_value='0' * 64), \
                mock.patch.object(br.shutil, 'copyfile'), \
                mock.patch.object(br, 'check_compiler'), \
                mock.patch.object(br.check_layout, 'layout_problems', return_value=[]), \
                mock.patch.object(br.northlight_paths, 'zig', return_value=Path('zig')), \
                mock.patch.object(br.northlight_paths, 'zig_env', return_value={}), \
                mock.patch.object(br, 'datetime') as build_clock, \
                mock.patch('builtins.print'):
            build_clock.now.return_value.strftime.return_value = '2026-01-01 00:00:00 UTC'
            br.main(argv)
        zig = [c for c in calls if c and c[0] == 'zig']
        if '--x64' not in argv and '--stand-replay' not in argv:
            self.assertEqual(len(zig), 2)
            copy, link = zig
            self.assertIn('x86-windows-msvc', copy)
            self.assertIn('-fexceptions', copy)
            self.assertIn(str(fp.src('client_snapshot_copy.cpp')), copy)
            self.assertFalse(any('DEV_TUNING' in arg for arg in copy))
            output = copy[copy.index('-o') + 1]
            self.assertEqual(Path(output).name, 'client_snapshot_copy.obj')
            self.assertIn('-DNORTHLIGHT_X86_SNAPSHOT_COPY=1', link)
            self.assertIn(output, link)
            self.assertEqual(Path(output).parent, Path(link[link.index('-I') + 1]))
            link[link.index(output)] = Path(output).name
            return link
        self.assertEqual(len(zig), 1)
        self.assertNotIn('-DNORTHLIGHT_X86_SNAPSHOT_COPY=1', zig[0])
        return zig[0]

    def test_define_only_with_the_flag(self):
        default = self.zig_command([])
        dev = self.zig_command(['--dev-tuning'])
        self.assertFalse([a for a in default if 'DEV_TUNING' in a], 'the default build gets no tuning define')
        self.assertIn('-DNORTHLIGHT_DEV_TUNING=1', dev)
        dev.remove('-DNORTHLIGHT_DEV_TUNING=1')
        for command in (default, dev):
            assets = Path(command[command.index('-I')+1])
            self.assertIn(str(assets/'build_info.cpp'), command)
            command[command.index(str(assets/'build_info.cpp'))] = 'build_info.cpp'
        dev[dev.index('-I')+1] = default[default.index('-I')+1]
        dev = [next(d for d in default if d.endswith('build_info.cpp')) if a.endswith('build_info.cpp') else a for a in dev]
        self.assertEqual(dev[:-1], default[:-1], 'the flag changes nothing else but the output')
        self.assertEqual(Path(default[-1]).name, 'frd9.dll')
        self.assertEqual(Path(dev[-1]).name, 'frd9-dev-tuning.dll', 'the dev build never overwrites frd9.dll')

    def test_marker_matches_the_source_constant(self):
        header = fp.src('zone_tuning.h').read_text()
        self.assertEqual(re.search(r'Marker\[\]="([^"]+)"', header).group(1).encode(), bp.DEV_MARKER)

    def test_profile_symbols_keep_optimization_and_release_dll(self):
        command = self.zig_command(['--profile-symbols'])
        self.assertIn('-O2', command)
        self.assertIn('-g', command)
        self.assertIn('-DNORTHLIGHT_PROFILE_BUILD=1', command)
        self.assertEqual(Path(command[-1]).name, 'frd9-profile.dll')
        with self.assertRaisesRegex(SystemExit, 'profiling build'):
            bp.check_dll(fake_dll(b'NORTHLIGHT PROFILING BUILD'))

    def test_offscreen_build_is_isolated_from_probes_and_packages(self):
        command = self.zig_command(['--offscreen'])
        self.assertIn('-O2', command)
        self.assertIn('-DNORTHLIGHT_OFFSCREEN_HOST=1', command)
        self.assertNotIn('-DNORTHLIGHT_PROFILE_BUILD=1', command)
        self.assertNotIn('-g', command)
        self.assertEqual(Path(command[-1]).name, 'frd9-offscreen.dll')
        self.assertNotIn('-DNORTHLIGHT_OFFSCREEN_HOST=1', self.zig_command([]))
        x64 = self.zig_command(['--x64', '--offscreen'])
        self.assertIn('-DNORTHLIGHT_OFFSCREEN_HOST=1', x64)
        self.assertNotIn('-DNORTHLIGHT_PROFILE_BUILD=1', x64)
        self.assertIn('x86_64-windows-gnu', x64)
        self.assertEqual(Path(x64[-1]).parts[-2:], ('x64-offscreen-proxy', 'd3d9.dll'))
        self.assertNotIn('-DNORTHLIGHT_OFFSCREEN_HOST=1', self.zig_command(['--x64']))
        for option in ('--native-static', '--profile-symbols', '--x86-on12', '--stand-replay', '--dev-tuning'):
            with self.assertRaisesRegex(SystemExit, '--offscreen'):
                self.zig_command(['--offscreen', option])
        header = fp.src('renderer_backend_windows.h').read_text()
        marker = re.search(r'logf\("(NORTHLIGHT PROFILING BUILD [^"]*privateHost=1[^"]*)"', header)
        with self.assertRaisesRegex(SystemExit, 'profiling build'):
            bp.check_dll(fake_dll(marker.group(1).encode()))

    def test_x64_proxy_keeps_export_ordinals_and_has_separate_outputs(self):
        with tempfile.TemporaryDirectory(dir=fp.output_dir()) as folder, \
                mock.patch.object(br.northlight_paths, 'out', return_value=Path(folder)):
            command = self.zig_command(['--x64'])
            self.assertEqual(command[command.index('-target')+1], 'x86_64-windows-gnu')
            self.assertEqual(Path(command[-1]), Path(folder)/'x64-proxy'/'d3d9.dll')
            self.assertIn('-DNORTHLIGHT_WATER=1', command)
            self.assertIn(str(fp.REPO / 'tideglass/src/surface_depth.cpp'), command)
            exports, = (Path(arg).read_text() for arg in command if arg.endswith('.def'))
            self.assertNotIn('=', exports)
            self.assertIn('Direct3DCreate9 @37', exports)
            self.assertIn('Direct3DCreate9Ex @38', exports)

    def test_windows_preflight_reports_sandbox_failure_before_build(self):
        with tempfile.TemporaryDirectory() as folder, \
                mock.patch.object(br.check_layout, 'layout_problems', return_value=[]), \
                mock.patch.object(br.northlight_paths, 'out', return_value=Path(folder)), \
                mock.patch.object(br.northlight_paths, 'zig', return_value=Path('zig')), \
                mock.patch.object(br.northlight_paths, 'zig_env', return_value={}), \
                mock.patch.object(br.sys, 'platform', 'win32'), \
                mock.patch.object(br.subprocess, 'run', return_value=subprocess.CompletedProcess(
                    [], 1, '', 'probe.cpp:1:1: error: Unexpected\n')) as run:
            with self.assertRaisesRegex(SystemExit, 'normal approval mechanism'):
                br.main([])
            run.assert_called_once()
            self.assertIn('error: Unexpected', (Path(folder) / 'build-preflight.log').read_text())
            self.assertIn('-c', run.call_args.args[0])
            run.return_value = subprocess.CompletedProcess([], 0, '', '')
            br.check_compiler(Path('zig'), {'TEST': 'value'})
            self.assertEqual(run.call_args.kwargs['env'], {'TEST': 'value'})

    def test_package_builder_refuses_the_dev_dll(self):
        self.assertEqual(bp.check_dll(fake_dll()), '0.3.215')
        with self.assertRaises(SystemExit) as refused:
            bp.check_dll(fake_dll(b'TUNING ' + bp.DEV_MARKER + b': x\0'))
        self.assertIn('DEV TUNING BUILD', str(refused.exception))


if __name__ == '__main__':
    unittest.main()
