#!/usr/bin/env python3
# northlight-test:
"""Real runner planning/reports reject missing coverage, skips, stale inputs and reused evidence."""
import contextlib
import io
import json
import os
import struct
import threading
import time
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.SCRIPTS))
import check_layout
import duskwood_capture
import run_tests as runner
REAL_GIT_FILES=check_layout.git_files
REAL_PROBE=runner.probe
REAL_EXECUTE=runner.execute
REAL_CHECK=check_layout.check


class SharedRegressionFixtures(unittest.TestCase):
    def test_native_light_control_matrix(self):
        from native_local_comparison import cases
        devices = ('native', 'dxvk', 'dxvk2')
        matrix = list(cases(devices))
        self.assertEqual(len(matrix), 18)
        for backend in devices:
            self.assertEqual({p.parts[1:] for p in matrix if p.parts[0] == backend}, {
                ('light', 'm2', 'default'), ('light', 'wmo', 'default'),
                ('pom', 'm2', 'default'), ('pom', 'wmo', 'default'),
                ('displacement', 'opaque-m2', 'cpu'), ('displacement', 'opaque-m2', 'gpu'),
            })

    def test_device_profiles_keep_all_rounds_and_separate_warmup(self):
        from pipeline_device_build import device_rows
        markers = 'ALL_OFF_PIPELINE_PASS ALL_OFF_IMAGE_PASS ALL_OFF_WORKER_PASS ACTIVE_ROUTE_DEVICE_PASS\n'
        draws = ''.join(f'ALL_OFF_CPU mode={m} round={n}\n' for m in range(3) for n in range(3))
        frames = draws.replace('ALL_OFF_CPU', 'ALL_OFF_FRAME_CPU frames=200')
        cold = markers + draws + frames
        warm = cold + 'ACTIVE_ROUTE_SETUP reads=0\n' * 30
        self.assertEqual(len(device_rows(cold)), 18)
        self.assertEqual(device_rows(warm, warmed=True), device_rows(cold))
        for output, warmed in ((warm, False), (cold, True), (markers + draws, False),
                               (cold.replace('frames=200', 'frames=20'), False)):
            with self.assertRaises(AssertionError):
                device_rows(output, warmed=warmed)

    def test_height_consumers_reject_incomplete_or_changed_cpu_builds(self):
        import height_ownership_build as height
        with tempfile.TemporaryDirectory() as name, mock.patch.object(height, 'source_hashes', return_value={}), \
                mock.patch.dict(os.environ, NORTHLIGHT_TEST_SHARED_BUILD=name):
            shared = Path(name)
            out = shared / 'consumer'
            out.mkdir()
            exe = shared / 'height-O2.exe'
            exe.write_bytes(b'original')
            runs = [dict(mode=m, output='HEIGHT_OWNERSHIP_PASS') for m in ('O2', 'O0')]
            receipt = dict(inputs={}, runs=runs, target=fp.zig_target(), sha256=height.sha(exe))
            (shared / 'cpu.json').write_text(json.dumps(receipt))
            self.assertEqual(height.prepare_cpu(out)[1], runs)
            exe.write_bytes(b'changed')
            with self.assertRaises(AssertionError):
                height.prepare_cpu(out)
            exe.write_bytes(b'original')
            (shared / 'cpu.json').write_text(json.dumps(dict(receipt, runs=runs[:1])))
            with self.assertRaises(AssertionError):
                height.prepare_cpu(out)


class DuskwoodCapture(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        archive = Path(temp.name) / 'renderer'
        self.root = archive / duskwood_capture.DIRECTORY
        self.root.mkdir(parents=True)
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        stack.enter_context(mock.patch.object(fp, 'archive', return_value=archive))
        self.env = stack.enter_context(mock.patch.dict(os.environ, {duskwood_capture.OVERRIDE: ''}))

    def populate(self, path, files=duskwood_capture.FILES):
        path.mkdir(exist_ok=True)
        for name in files:
            (path / name).write_bytes(b'x')

    def test_direct_and_nested_session(self):
        self.assertIn('NORTHLIGHT_ARCHIVE', REAL_PROBE('duskwood'))
        self.populate(self.root)
        self.assertIsNone(REAL_PROBE('duskwood'))
        self.assertEqual(self.root, duskwood_capture.resolve())
        session = self.root / 'session-a'
        session.mkdir()
        for name in duskwood_capture.FILES:
            (self.root / name).rename(session / name)
        self.assertEqual(session, duskwood_capture.resolve())

    def test_camera_analysis_detects_depth_crossings(self):
        # A controlled format check for the automatic path. This unit case
        # never supplies inputs to the archived Duskwood regression.
        from test_camera_upstream_capture import compare

        def depth(size, value):
            return struct.pack('<5I', 0x31524746, size, size, 114, 4) + struct.pack('<f', value) * (size * size)

        static, live = depth(1280, 2**-12), depth(1024, 1.)
        for frame in (3, 4):
            for cascade in (0, 1):
                prefix = f'capture-{frame}-s0-c{cascade}-'
                shift = 0. if frame == 3 else -(2**-11)
                matrix = [float(i % 5 == 0) for i in range(16)]
                working = matrix.copy()
                working[14] = shift
                info = dict(cached=matrix, geometry=1, working=working, offset=[0, 0, shift])
                (self.root / (prefix + 'frame.json')).write_text(json.dumps(info))
                (self.root / (prefix + 'static.fgr')).write_bytes(static)
                (self.root / (prefix + 'live.fgr')).write_bytes(live)
        self.assertIsNone(REAL_PROBE('duskwood'))
        rows = compare(duskwood_capture.resolve())
        self.assertEqual([row['cascade'] for row in rows], [0, 1])
        for row in rows:
            self.assertEqual(row['counts']['old'], 254**2)
            self.assertEqual(row['counts']['retained_upstream'], 0)
        # Reusing the first frame erases the crossing and must fail.
        frame = self.root / 'capture-3-s0-c0-frame.json'
        (self.root / 'capture-4-s0-c0-frame.json').write_bytes(frame.read_bytes())
        with self.assertRaises(AssertionError):
            compare(duskwood_capture.resolve())

    def test_no_session_mixing_and_no_silent_fallback(self):
        first, second = self.root / 'session-a', self.root / 'session-b'
        names = duskwood_capture.FILES
        self.assertEqual(len(set(names)), 12)
        self.populate(first, names[:6])
        self.populate(second, names[6:])
        self.assertIsNotNone(REAL_PROBE('duskwood'))
        self.populate(first)
        self.populate(second)
        self.assertIn('Multiple', REAL_PROBE('duskwood'))
        self.env[duskwood_capture.OVERRIDE] = str(second)
        self.assertEqual(second.resolve(), duskwood_capture.resolve())
        (second / names[0]).write_bytes(b'')
        self.assertIn(names[0], REAL_PROBE('duskwood'))


class ResultCacheContracts(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        # Use the runner's file list even after another test has mocked the environment.
        cls.snapshot = dict.fromkeys(fp._checkout_files(()) or REAL_GIT_FILES(), 'source')
        manifest = runner.result_cache.MANIFEST
        cls.snapshot[manifest] = runner.hash_input(manifest)

    def test_registered_drivers_have_complete_rules_and_eligible_tags(self):
        cache = runner.result_cache
        snapshot = self.snapshot
        rules = cache.rules(snapshot)
        self.assertIn('test_art_layer.py', rules)
        drivers = {p.name: p for p in runner.all_tests()}
        with contextlib.ExitStack() as stack:
            # Exercise every key on all hosts without probing a compiler or client.
            stack.enter_context(mock.patch.object(sys, 'platform', 'win32'))
            stack.enter_context(mock.patch.dict(os.environ, CPATH='', CPLUS_INCLUDE_PATH='', C_INCLUDE_PATH='',
                                                ZIG_LIB_DIR='', GCC_EXEC_PREFIX='', COMPILER_PATH='',
                                                LIBRARY_PATH='', LD_PRELOAD=''))
            stack.enter_context(mock.patch.object(cache.platform, 'platform', return_value='test'))
            real_external = cache.Inputs.external

            def external(self, name):
                return real_external(self, name) if name in ('zig', 'stormlib') else name

            stack.enter_context(mock.patch.object(cache.Inputs, 'external', external))
            stack.enter_context(mock.patch.object(fp, 'test_arch', return_value='x86'))
            stack.enter_context(mock.patch.object(fp, 'LOCAL_INI', fp.REPO / 'unused-config'))
            stack.enter_context(mock.patch.object(fp, 'zig', return_value=fp.REPO / 'zig'))
            stack.enter_context(mock.patch.object(fp, 'stormlib', return_value=fp.REPO / 'stormlib'))
            files = stack.enter_context(mock.patch.object(cache, 'file_digest', return_value='binary'))
            inputs = cache.Inputs(snapshot)
            for name in rules:
                with self.subTest(script=name):
                    script = drivers[name]
                    requires, flags = runner.tags(script)
                    self.assertLessEqual(flags, {'slow'})
                    with mock.patch.object(sys, 'platform', 'linux' if 'cxx' in requires else 'win32'):
                        self.assertIsNotNone(inputs.key(script, requires))
            self.assertEqual(files.call_count, 2)  # One digest per shared binary.

    def test_disk_scan_and_git_reference_inputs_are_checked(self):
        cache = runner.result_cache
        with tempfile.TemporaryDirectory() as root, mock.patch.object(fp, 'REPO', Path(root)):
            source = Path(root) / 'src'
            source.mkdir()
            previous = cache.Inputs({}).external('disk:src')
            (source / 'ignored.h').write_bytes(b'ignored header')
            self.assertNotEqual(previous, cache.Inputs({}).external('disk:src'))
            with mock.patch.object(subprocess, 'check_output', return_value=b'abc') as command:
                self.assertEqual('abc', cache.Inputs({}).external('git:1404591:src/file.h'))
                self.assertIn('1404591:src/file.h', command.call_args.args[0])
            with self.assertRaises(ValueError):
                cache.Inputs({}).external('git:--help')

    def test_active_patch_changes_the_client_key_but_not_the_art_view(self):
        cache = runner.result_cache
        with tempfile.TemporaryDirectory() as root, mock.patch.object(fp, 'client_root', return_value=Path(root)):
            client = Path(root)
            data = client / 'Data'
            (data / 'enUS').mkdir(parents=True)
            (data / 'enUS/locale-enUS.MPQ').write_bytes(b'locale')
            (data / 'common.MPQ').write_bytes(b'common')
            with mock.patch('mpq.Archive'), mock.patch.object(cache, 'file_digest', wraps=cache.file_digest) as read:
                initial = cache.Inputs({})
                active = initial.external('archives')
                art = initial.external('art')
                self.assertEqual(read.call_count, 2)
                (data / 'patch-Z.MPQ').write_bytes(b'new')
                updated = cache.Inputs({})
                self.assertNotEqual(active, updated.external('archives'))
                self.assertEqual(art, updated.external('art'))

    def test_only_affected_groups_change_when_a_source_changes(self):
        cache = runner.result_cache
        snapshot = self.snapshot
        before = cache.Inputs(snapshot)
        after = cache.Inputs({**snapshot, 'shaders/effects.hlsl': 'edited'})
        for name in ('test_ao_rotation_stripes.py', 'test_ao_texel_snap.py'):
            script = fp.TESTS / name
            self.assertIsNotNone(before.key(script, []))
            self.assertNotEqual(before.key(script, []), after.key(script, []))
        other = fp.TESTS / 'test_client_archives.py'
        self.assertIsNotNone(before.key(other, []))
        self.assertEqual(before.key(other, []), after.key(other, []))


class ProjectHarness(unittest.TestCase):
    def setUp(self):
        self.stack=contextlib.ExitStack();self.addCleanup(self.stack.close)
        self.root=Path(self.stack.enter_context(tempfile.TemporaryDirectory(prefix='northlight-harness-')))
        self.tests=self.root/'tests';self.tests.mkdir()
        self.test=self.tests/'test_sample.py';self.test.write_text('# northlight-test:\n',encoding='utf-8')
        self.inventory=self.tests/'discovery.txt';self.inventory.write_text(self.test.name+'\n',encoding='utf-8')
        self.suites=self.tests/'suites.json'
        self.suites.write_text(json.dumps({'source':{'description':'Fixture contract','tests':[self.test.name]}}),encoding='utf-8')
        self.source=self.root/'src/core/input.h';self.source.parent.mkdir(parents=True);self.source.write_text('before\n')
        for name,value in [('REPO',self.root),('TESTS',self.tests),('RECORDS',self.root/'renderer/records')]:
            self.stack.enter_context(mock.patch.object(runner.fp,name,value))
        self.stack.enter_context(mock.patch.object(runner.fp,'out',return_value=self.root/'out'))
        self.stack.enter_context(mock.patch.object(runner.fp,'protect_output',side_effect=Path))
        self.stack.enter_context(mock.patch.object(runner,'DISCOVERY',self.inventory))
        self.stack.enter_context(mock.patch.object(runner,'SUITES',self.suites))
        self.stack.enter_context(mock.patch.object(runner.check_layout,'check',return_value=[]))
        self.stack.enter_context(mock.patch.object(runner.check_layout,'git_files',return_value=[
            'tests/test_sample.py','tests/discovery.txt','tests/suites.json','src/core/input.h']))
        self.stack.enter_context(mock.patch.object(runner,'git_state',return_value={'commit':'abc','branch':'current','status':[]}))
        self.stack.enter_context(mock.patch.object(runner,'git_head',return_value='abc'))
        self.probe=self.stack.enter_context(mock.patch.object(runner,'probe',return_value=None))
        self.run=self.stack.enter_context(mock.patch.object(runner,'execute',return_value=subprocess.CompletedProcess([],0,'passed','')))
        self.output=self.root/'out/run'

    def invoke(self,*arguments):
        self.stdout=io.StringIO()
        self.stderr=io.StringIO()
        with contextlib.redirect_stdout(self.stdout),contextlib.redirect_stderr(self.stderr):
            return runner.main(['--no-nice','--output',str(self.output),*arguments])

    def report(self):
        return json.loads((self.output/'results.json').read_text())

    def add_test(self,name,tag='# northlight-test:\n'):
        (self.tests/name).write_text(tag)
        names=sorted(p.name for p in self.tests.glob('test_*.py'))
        self.inventory.write_text(''.join(n+'\n' for n in names))
        self.suites.write_text(json.dumps({'source':{'description':'Fixture contract','tests':names}}))

    def test_unexpected_runner_error_fails_only_that_test(self):
        self.add_test('test_other.py')
        def run(command,**kwargs):
            if Path(command[-1]).name==self.test.name:raise ValueError('boom')
            return subprocess.CompletedProcess([],0)
        self.run.side_effect=run
        self.assertEqual(self.invoke('--suite','source'),1)
        tests=self.report()['tests']
        self.assertEqual(tests[self.test.name]['status'],'FAIL');self.assertEqual(tests['test_other.py']['status'],'PASS')
        self.assertIn('boom',(self.output/'logs/test_sample.log').read_text())

    def test_progress_is_reported_as_tests_finish(self):
        self.add_test('test_other.py')
        reported = threading.Event()
        def run(command, **kwargs):
            if Path(command[-1]).name == self.test.name:
                self.assertTrue(reported.wait(5), 'First result was not printed while another test was running')
            return subprocess.CompletedProcess([], 0)
        def report(message, **kwargs):
            print(message, **kwargs)
            if str(message).split() == ['PASS', 'test_other.py', '(1/2)']:
                reported.set()
        self.run.side_effect = run
        with mock.patch.object(runner, 'print', report, create=True):
            self.assertEqual(self.invoke('--suite', 'source', '-j', '2'), 0)
        progress = [line.split() for line in self.stdout.getvalue().splitlines() if line.startswith('PASS ')]
        self.assertEqual(progress, [
            ['PASS', 'test_other.py', '(1/2)'],
            ['PASS', 'test_sample.py', '(2/2)'],
        ])

    def test_run_time_is_recorded_and_printed_at_the_end(self):
        self.run.side_effect=lambda command,**kwargs:(time.sleep(0.2),subprocess.CompletedProcess([],0))[1]
        self.assertEqual(self.invoke('--suite','source'),0)
        self.assertGreaterEqual(self.report()['seconds'],0.2)
        self.assertRegex(self.stdout.getvalue().splitlines()[-2],r'^PASS=1 .* in \d+m \d\ds  \(')

    def test_missing_nested_prerequisite_is_reported(self):
        self.test.write_text('# northlight-test: requires=patch-d-lamps\n')
        with mock.patch.object(runner, 'probe', side_effect=fp.Missing('WoW client not found')):
            self.assertEqual(self.invoke('--suite', 'source', '--strict'), 1)
        result = self.report()['tests'][self.test.name]
        self.assertEqual(result['status'], 'SKIP')
        self.assertIn('WoW client not found', (self.output / 'results.tsv').read_text())

    def test_vulkan_logic_checks_headers_without_the_runtime(self):
        import build_vulkan_layer

        with mock.patch.object(build_vulkan_layer, 'headers', side_effect=SystemExit('Vulkan headers not found')), \
                mock.patch.object(build_vulkan_layer, 'glslang', side_effect=AssertionError('shader compiler probed')):
            self.assertEqual(REAL_PROBE('vulkan-headers'), 'Vulkan headers not found')
        with mock.patch.object(build_vulkan_layer, 'headers', return_value=self.root) as headers, \
                mock.patch.object(build_vulkan_layer, 'glslang', return_value=self.root / 'glslang') as compiler, \
                mock.patch('ctypes.WinDLL', create=True, side_effect=OSError('no Vulkan loader')) as loader:
            self.assertIsNone(REAL_PROBE('vulkan-headers'))
            compiler.assert_not_called()
            self.assertIsNone(REAL_PROBE('glslang'))
            loader.assert_not_called()
            headers.assert_called_once_with(None)
            compiler.assert_called_once_with(None)
            self.assertIsNotNone(REAL_PROBE('vulkan'))
        requires, _ = runner.tags(Path(__file__).with_name('test_vklayer_logic.py'))
        self.assertEqual(requires, ['zig', 'vulkan-headers', 'glslang'])
        requires, _ = runner.tags(Path(__file__).with_name('test_vklayer_manifest.py'))
        self.assertEqual(requires, ['zig', 'client', 'vulkan-headers', 'glslang'])
        requires, _ = runner.tags(Path(__file__).with_name('test_vklayer_probe_worker.py'))
        self.assertEqual(requires, ['zig', 'vulkan-headers'])

    def test_missing_glslang_skips_only_shader_fixtures(self):
        import build_vulkan_layer

        self.test.write_text('# northlight-test: requires=vulkan-headers\n')
        self.add_test('test_shader.py', '# northlight-test: requires=vulkan-headers,glslang\n')
        self.probe.side_effect = REAL_PROBE
        with mock.patch.object(build_vulkan_layer, 'headers', return_value=self.root), \
                mock.patch.object(build_vulkan_layer, 'glslang', side_effect=SystemExit('glslang not found')):
            self.assertEqual(self.invoke('--suite', 'source'), 0)
        report = self.report()
        self.assertEqual(report['requirements']['glslang'], 'glslang not found')
        self.assertEqual(report['tests'][self.test.name]['status'], 'PASS')
        self.assertEqual(report['tests']['test_shader.py']['status'], 'SKIP')
        self.run.assert_called_once()

    def test_vulkan_cache_separates_headers_from_shader_compiler(self):
        import build_vulkan_layer

        compiler = self.root / 'glslang'
        compiler.write_bytes(b'first')
        inputs = runner.result_cache.Inputs
        with mock.patch.object(build_vulkan_layer, 'headers', return_value=self.source.parent), \
                mock.patch.object(build_vulkan_layer, 'glslang', return_value=compiler):
            before = inputs({})
            headers = before.external('vulkan-headers')
            shader = before.external('glslang')
            compiler.write_bytes(b'second')
            after = inputs({})
            self.assertEqual(headers, after.external('vulkan-headers'))
            self.assertNotEqual(shader, after.external('glslang'))

    def test_vulkan_compiler_follows_the_build_host(self):
        import build_vulkan_layer as layer

        def tool(name):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
            path.chmod(0o755)
            return path

        windows = tool('sdk/Bin/glslang.exe')
        tool('tools/glslang-9/bin/glslang.exe')
        sdk = tool('sdk/bin/glslangValidator')
        local = tool('tools/glslang-2/bin/glslang')
        native = tool('system/glslang')
        header = tool('sdk/include/vulkan/vk_layer.h')
        self.stack.enter_context(mock.patch.object(fp, 'tools', return_value=self.root / 'tools'))
        self.stack.enter_context(mock.patch.dict(os.environ, VULKAN_SDK=str(self.root / 'sdk')))
        self.stack.enter_context(mock.patch.object(layer.shutil, 'which', return_value=str(native)))
        with mock.patch.object(sys, 'platform', 'win32'):
            self.assertEqual(layer.glslang(None), windows)
        with mock.patch.object(sys, 'platform', 'linux'):
            self.assertEqual(layer.glslang(None), sdk)
            self.assertEqual(layer.headers(None), header.parents[1])
            self.assertEqual(layer.glslang(local), local)
            sdk.unlink()
            self.assertEqual(layer.glslang(None), local)
            local.unlink()
            self.assertEqual(layer.glslang(None), native)
            with mock.patch.object(layer.shutil, 'which', return_value=None):
                with self.assertRaisesRegex(SystemExit, 'glslang not found'):
                    layer.glslang(None)

    def test_longest_previous_tests_start_first_and_durations_are_recorded(self):
        self.add_test('test_other.py');started=[]
        (self.root/'out').mkdir();(self.root/'out/test-durations.json').write_text(json.dumps({'test_sample.py':50,'test_other.py':1}))
        self.run.side_effect=lambda command,**kwargs:(started.append(Path(command[-1]).name),subprocess.CompletedProcess([],0))[1]
        self.assertEqual(self.invoke('--suite','source','-j','1'),0)
        self.assertEqual(started,['test_sample.py','test_other.py'])
        self.assertEqual(set(json.loads((self.root/'out/test-durations.json').read_text())),{'test_sample.py','test_other.py'})

    def test_new_prebuild_uses_the_previous_whole_test_cost_until_measured(self):
        self.add_test('test_other.py')
        calls = self.record_calls()
        history = {'test_sample.py': 175, 'test_other.py': 5}
        with mock.patch.object(runner, 'load_durations', return_value=history), \
                mock.patch.dict(os.environ, NORTHLIGHT_FIXTURE_CACHE=str(self.root/'cache')):
            self.assertEqual(self.invoke('-j', '1'), 0)
        self.assertEqual([c[:2] for c in calls], [
            ('test_sample.py', True), ('test_other.py', False), ('test_sample.py', False)])
        calls.clear()
        history['test_sample.py#build'] = 1
        self.output = self.root/'out/next'
        with mock.patch.object(runner, 'load_durations', return_value=history), \
                mock.patch.dict(os.environ, NORTHLIGHT_FIXTURE_CACHE=str(self.root/'cache')):
            self.assertEqual(self.invoke('-j', '1'), 0)
        self.assertEqual([c[:2] for c in calls], [
            ('test_other.py', False), ('test_sample.py', True), ('test_sample.py', False)])

    def test_runner_reuses_only_its_own_file_inventory(self):
        (self.root/'.git').touch()
        nested = self.tests/'gpu'
        nested.mkdir()
        (nested/'new.py').touch()
        runner.check_layout.git_files.return_value.extend(['tests/gpu/new.py', 'src/core/deleted.h'])
        folders = [self.tests, nested, self.source.parent]
        seen = []

        def inspect(command, **kwargs):
            with mock.patch.dict(os.environ, kwargs['env']), \
                    mock.patch.object(fp.subprocess, 'run', side_effect=AssertionError('listed git again')):
                seen.append(fp._list_dirs(folders))
            return subprocess.CompletedProcess(command, 0)

        self.run.side_effect = inspect
        with mock.patch.dict(os.environ, NORTHLIGHT_TEST_INVENTORY='unrelated'):
            self.assertEqual(self.invoke(), 0)
        self.assertEqual(seen[0][self.source.parent], [Path('input.h')])
        self.assertIn(Path('gpu/new.py'), seen[0][self.tests])
        self.assertEqual(seen[0][nested], [Path('new.py')])
        self.assertEqual(runner.check_layout.git_files.call_count, 2)  # independent final snapshot
        inventory = Path(self.run.call_args.kwargs['env']['NORTHLIGHT_TEST_INVENTORY'])
        self.assertFalse(inventory.exists())

    def test_standalone_or_other_checkout_uses_its_own_git_files(self):
        (self.root/'.git').touch()
        other = self.root / 'foreign.json'
        other.write_text(json.dumps({'root': str(self.root / 'elsewhere'), 'files': ['src/core/wrong.h']}))
        listing = subprocess.CompletedProcess([], 0, b'src/core/input.h\0src/core/deleted.h\0')
        for inventory in (other, self.root/'missing.json'):
            with mock.patch.dict(os.environ, NORTHLIGHT_TEST_INVENTORY=str(inventory)), \
                    mock.patch.object(fp.subprocess, 'run', return_value=listing) as git:
                self.assertEqual(fp._list_dirs([self.source.parent]), {self.source.parent: [Path('input.h')]})
                git.assert_called_once()

    def test_corrupt_duration_history_is_ignored(self):
        (self.root/'out').mkdir();(self.root/'out/test-durations.json').write_text('{broken')
        self.assertEqual(self.invoke('--strict'),0)

    def test_requirement_probes_run_concurrently(self):
        self.test.write_text('# northlight-test: requires=zig,client\n')
        gate=threading.Barrier(2,timeout=5)
        def probe(name):
            try:gate.wait()
            except threading.BrokenBarrierError:return 'probed one at a time'
        self.probe.side_effect=probe
        self.assertEqual(self.invoke('--strict'),0)
        self.assertEqual(self.report()['requirements'],{'zig':None,'client':None})

    def test_experiments_require_explicit_selection_without_losing_discovery(self):
        target = 'test_prototype.py'
        self.add_test(target, '# northlight-test: experiment timing requires=windows-gpu\n')
        self.suites.write_text(json.dumps({'prototype': {'description': 'Experimental', 'tests': [target]}}))
        default = self.invoke_automatic('--strict')
        self.assertEqual(list(default['tests']), [self.test.name])
        self.assertEqual(default['excluded_experiments'], [target])
        self.probe.assert_not_called()
        for args in [('--include-experiments',), ('--suite', 'prototype'), (target,), ('test_proto*',)]:
            with self.subTest(args=args):
                report = self.invoke_automatic(*args)
                self.assertEqual(report['tests'][target]['status'], 'PASS')
                self.assertFalse(report['excluded_experiments'])
        self.assertEqual(self.probe.call_count, 4)
        self.assertIn(target, self.inventory.read_text())

    def test_each_test_header_is_parsed_once(self):
        with mock.patch.object(runner,'tags',wraps=runner.tags) as tags:
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertEqual(tags.call_count,1)

    def test_selection_globs_the_test_directory_once(self):
        self.add_test('test_other.py')
        with mock.patch.object(runner,'all_tests',wraps=runner.all_tests) as listing:
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertEqual(listing.call_count,1)

    def test_default_jobs_scale_with_cpus_for_every_suite_including_gpu(self):
        with mock.patch.object(runner.os,'cpu_count',return_value=16):
            self.assertEqual(runner.default_jobs(None),8);self.assertEqual(runner.default_jobs('architecture'),8);self.assertEqual(runner.default_jobs('gpu'),8)
        with mock.patch.object(runner.os,'cpu_count',return_value=2):self.assertEqual(runner.default_jobs(None),4)
        with mock.patch.object(runner.os,'cpu_count',return_value=None):self.assertEqual(runner.default_jobs(None),4)

    def test_layout_check_accepts_an_inventory_instead_of_listing_git_again(self):
        with mock.patch.object(check_layout,'git_files',side_effect=AssertionError('listed again')), \
                mock.patch.object(check_layout,'layout_problems',return_value=[]):
            self.assertEqual(REAL_CHECK([]),[])

    def test_verifying_a_report_reads_only_the_commit(self):
        self.assertEqual(self.invoke('--strict'),0)
        with mock.patch.object(runner,'git_state',side_effect=AssertionError('full state')), \
                mock.patch.object(runner,'git_head',return_value='abc'), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.verify_report(self.output/'results.json'),0)

    def test_timeout_kills_grandchildren_too(self):
        beat=self.root/'beat'
        (self.root/'child.py').write_text('import sys,time\nfor _ in range(150):\n    open(sys.argv[1],"a").write("x");time.sleep(.1)\n')
        (self.root/'parent.py').write_text('import subprocess,sys,time\nsubprocess.Popen([sys.executable,sys.argv[1],sys.argv[2]]);time.sleep(60)\n')
        with self.assertRaises(subprocess.TimeoutExpired):
            REAL_EXECUTE([sys.executable,str(self.root/'parent.py'),str(self.root/'child.py'),str(beat)],timeout=3,
                         stdout=subprocess.DEVNULL,stderr=subprocess.STDOUT)
        time.sleep(.5);size=beat.stat().st_size;time.sleep(1)
        self.assertEqual(beat.stat().st_size,size,'a grandchild outlived the timeout')

    def concurrency(self,tag,*arguments):
        """Highest number of tests running at once for two tests carrying `tag`."""
        self.test.write_text(tag);self.add_test('test_other.py',tag)
        lock=threading.Lock();state={'now':0,'peak':0}
        def run(command,**kwargs):
            with lock:state['now']+=1;state['peak']=max(state['peak'],state['now'])
            time.sleep(.3)
            with lock:state['now']-=1
            return subprocess.CompletedProcess([],0)
        self.run.side_effect=run
        self.assertEqual(self.invoke('--suite','source',*arguments),0)
        return state['peak']

    def test_pool_splits_compile_capacity_and_serial_releases_it(self):
        self.add_test('test_other.py')
        self.add_test('test_third.py')
        calls = self.record_calls()
        with mock.patch.object(runner.os, 'cpu_count', return_value=8), \
                mock.patch.dict(os.environ, NORTHLIGHT_FIXTURE_CACHE=str(self.root/'cache')):
            self.assertEqual(self.invoke('-j', '2'), 0)
        self.assertEqual(len(calls), 4)
        self.assertEqual([env.get('NORTHLIGHT_TEST_COMPILE_JOBS') for _, _, env in calls],
                         ['4', '4', '4', None])

    def test_mutex_users_do_not_overlap_or_block_independent_work(self):
        tag = '# northlight-test: mutex=OfflineGPU\n'
        self.test.write_text(tag)
        self.add_test('test_second.py', tag)
        self.add_test('test_unrelated.py', '# northlight-test: mutex=Other\n')
        independent = threading.Event()
        finished = threading.Event()
        def run(command, **kwargs):
            path = Path(command[-1])
            if path == self.test:
                self.assertTrue(independent.wait(timeout=3))
                finished.set()
                return subprocess.CompletedProcess(command, 1)
            if path.name == 'test_second.py':
                self.assertTrue(finished.is_set())
            else:
                independent.set()
            return subprocess.CompletedProcess(command, 0)
        self.run.side_effect = run
        self.assertEqual(self.invoke('-j', '2'), 1)
        self.assertEqual({name: row['status'] for name, row in self.report()['tests'].items()}, {
            'test_sample.py': 'FAIL', 'test_second.py': 'PASS', 'test_unrelated.py': 'PASS'})
        self.assertEqual(self.run.call_count, 3)

    def test_blocked_consumer_does_not_hold_a_worker(self):
        builder = self.tests / 'shared.py'
        builder.write_text('')
        self.test.write_text('# northlight-test: shared-build=shared.py slow\n')
        self.add_test('test_unrelated.py')
        unrelated = threading.Event()
        built = threading.Event()

        def run(command, env, **kwargs):
            path = Path(command[-1])
            if path == builder:
                self.assertTrue(unrelated.wait(timeout=3))
                built.set()
            elif path == self.test:
                self.assertTrue(built.is_set())
                self.assertEqual(Path(env['NORTHLIGHT_TEST_SHARED_BUILD']), self.output / 'shared')
            else:
                self.assertNotIn('NORTHLIGHT_TEST_SHARED_BUILD', env)
                unrelated.set()
            return subprocess.CompletedProcess(command, 0)

        self.run.side_effect = run
        self.assertEqual(self.invoke('--suite', 'source', '-j', '2'), 0)
        self.assertEqual(self.run.call_count, 3)

    def test_shared_build_failure_reaches_all_consumers_with_one_worker(self):
        (self.tests / 'shared.py').write_text('')
        tag = '# northlight-test: shared-build=shared.py'
        self.test.write_text(tag)
        self.add_test('test_serial.py', tag + ' timing prebuild\n')
        self.add_test('test_unrelated.py')
        invoked = []

        def run(command, **kwargs):
            invoked.append(Path(command[-1]).name)
            return subprocess.CompletedProcess(command, int(invoked[-1] == 'shared.py'))

        self.run.side_effect = run
        self.assertEqual(self.invoke('--suite', 'source', '-j', '1'), 1)
        self.assertEqual(invoked, ['shared.py', 'test_unrelated.py'])
        tests = self.report()['tests']
        for name in (self.test.name, 'test_serial.py'):
            self.assertEqual(tests[name]['status'], 'FAIL')
            self.assertIn('Shared build failed', tests[name]['note'])
        self.assertEqual(tests['test_unrelated.py']['status'], 'PASS')

    def test_parallel_generator_is_optional_and_respects_existing_trees(self):
        import build_d3d11
        ninja = self.root / 'ninja.exe'
        ninja.touch()
        with mock.patch.object(build_d3d11.shutil, 'which', return_value=str(ninja)):
            flags, parallel = build_d3d11.build_generator(self.root, True, {})
            self.assertEqual(flags[:2], ['-G', 'Ninja'])
            self.assertTrue(parallel)
            self.assertEqual(build_d3d11.build_generator(self.root, False, {}), (['-G', 'NMake Makefiles'], False))
            (self.root / 'CMakeCache.txt').touch()
            self.assertEqual(build_d3d11.build_generator(self.root, True, {}), ([], False))
            (self.root / 'build.ninja').touch()
            self.assertEqual(build_d3d11.build_generator(self.root, True, {}), ([], True))
        with mock.patch.object(build_d3d11.shutil, 'which', return_value=None):
            self.assertEqual(build_d3d11.build_generator(self.tests, True, {}), (['-G', 'NMake Makefiles'], False))

    def test_device_tests_overlap_by_default(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu\n'),2)

    def test_jobs_one_runs_device_tests_serially(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu\n','-j','1'),1)

    def test_explicit_jobs_let_device_tests_overlap(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu\n','-j','2'),2)

    def test_timing_tests_stay_alone_whatever_the_job_count(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu timing\n','-j','2'),1)

    def test_gpu_script_is_shared_by_name_across_suites(self):
        gpu = self.tests / 'gpu'
        gpu.mkdir()
        script = self.test.rename(gpu / self.test.name)
        suites = json.loads(self.suites.read_text())
        suites['gpu'] = suites['source']
        self.suites.write_text(json.dumps(suites))
        for suite in ('gpu', 'source'):
            self.assertEqual(runner.discover([script.name]), [script])
            self.output = self.root / 'out' / suite
            self.assertEqual(self.invoke('--suite', suite, '--strict'), 0)
            self.assertEqual(self.run.call_args.args[0][-1], str(script))
            self.assertEqual(self.report()['tests'][script.name]['command'][-1], str(script))

    def test_pass_report_binds_selection_commands_and_inputs(self):
        self.assertEqual(self.invoke('--suite','source','--strict'),0)
        report=self.report()
        self.assertEqual(report['status'],'PASS');self.assertTrue(report['all_passed'])
        self.assertEqual(report['input_identity'],report['input_identity_after'])
        self.assertIn('src/core/input.h',report['inputs'])
        self.assertEqual(report['tests'][self.test.name]['command'],[sys.executable,'-u',str(self.test)])
        self.assertTrue((self.output/'logs/test_sample.log').is_file())

    def test_unmatched_pattern_cannot_hide_behind_a_valid_match(self):
        with self.assertRaises(SystemExit) as error:self.invoke(self.test.name,'test_typo')
        self.assertEqual(error.exception.code,2);self.run.assert_not_called()

    def test_selection_still_checks_the_complete_inventory(self):
        (self.tests/'test_unlisted.py').write_text('# northlight-test:\n')
        self.assertEqual(self.invoke(self.test.name),2);self.run.assert_not_called()

    def test_list_never_probes_or_runs_native_tools(self):
        self.test.write_text('# northlight-test: requires=windows-gpu,zig\n')
        self.assertEqual(self.invoke('--suite','source','--list'),0)
        self.probe.assert_not_called();self.run.assert_not_called();self.assertFalse(self.output.exists())
        self.assertEqual(self.stdout.getvalue().splitlines(),['test_sample.py\trequires=windows-gpu,zig\t'])   # no progress lines

    def test_setup_steps_are_reported_before_the_first_result(self):
        self.test.write_text('# northlight-test: requires=zig,client\n')
        self.probe.side_effect=lambda name:'no client configured' if name=='client' else None
        self.invoke('--suite','source')
        lines=self.stdout.getvalue().splitlines()
        setup='\n'.join(lines[:next(i for i,l in enumerate(lines) if l.startswith(('PASS ','SKIP ','FAIL ')))])
        for expected in ('Checking repository layout...','Hashing 4 input files...','zig: available','client: unavailable: no client configured','1 not run'):
            self.assertIn(expected,setup)

    def test_running_tests_are_reported_while_waiting_for_results(self):
        self.run.side_effect=lambda command,**kwargs:(time.sleep(0.3),subprocess.CompletedProcess([],0))[1]
        with mock.patch.object(runner,'HEARTBEAT_SECONDS',0.05):
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertRegex(self.stdout.getvalue(),r'still running after \d+m \d\ds: test_sample\.py \(\d+m \d\ds\)')

    def test_strict_skip_is_incomplete_not_pass(self):
        self.test.write_text('# northlight-test: requires=zig\n');self.probe.return_value='missing compiler'
        self.assertEqual(self.invoke('--strict'),1)
        self.assertEqual(self.report()['status'],'INCOMPLETE');self.assertFalse(self.report()['all_passed'])
        self.assertTrue(self.stdout.getvalue().splitlines()[-1].startswith('INCOMPLETE:'))
        self.run.assert_not_called()

    def test_host_cxx_requires_posix_even_if_windows_has_clang(self):
        with mock.patch.object(runner.os,'name','nt'), mock.patch.object(runner.shutil,'which',return_value='clang++') as which:
            self.assertIn('require a POSIX toolchain',REAL_PROBE('cxx'))
            which.assert_not_called()

    def test_failed_prerequisite_probe_is_recorded(self):
        self.test.write_text('# northlight-test: requires=zig\n')
        self.probe.side_effect=subprocess.CalledProcessError(1,['zig'])
        self.assertEqual(self.invoke('--strict'),1)
        self.assertIn('prerequisite probe failed',self.report()['requirements']['zig'])
        self.assertEqual(self.report()['status'],'INCOMPLETE')

    def test_optional_skip_is_still_reported_incomplete(self):
        self.test.write_text('# northlight-test: requires=zig\n');self.probe.return_value='missing compiler'
        self.assertEqual(self.invoke(),0);self.assertEqual(self.report()['status'],'INCOMPLETE')

    def test_known_failure_does_not_satisfy_a_strict_gate(self):
        self.test.write_text('# northlight-test: known-fail=fixture\n');self.run.return_value.returncode=1
        self.assertEqual(self.invoke('--strict'),1)
        self.assertEqual(self.report()['tests'][self.test.name]['status'],'XFAIL')

    def test_failed_test_keeps_merged_output_and_bounded_summary(self):
        def fail(*args, stdout, stderr, **kwargs):
            self.assertEqual(stderr, subprocess.STDOUT)
            stdout.write(b'partial output\n' + b'x' * 8000 + b'\nfailure details\n')
            return subprocess.CompletedProcess([], 7)
        self.run.side_effect=fail
        self.assertEqual(self.invoke(),1);self.assertEqual(self.report()['status'],'FAIL')
        self.assertIn('partial output',(self.output/'logs/test_sample.log').read_text())
        self.assertEqual(self.report()['tests'][self.test.name]['note'], 'failure details')

    def test_timeout_preserves_partial_output(self):
        def timeout(*args, stdout, env, **kwargs):
            self.assertEqual(env['TMPDIR'], env['TEMP'])
            self.assertEqual(env['TMP'], env['TEMP'])
            (Path(env['TEMP']) / 'abandoned-cache').write_text('scratch')
            stdout.write(b'partial output')
            raise subprocess.TimeoutExpired(['python'],1)
        self.run.side_effect=timeout
        self.assertEqual(self.invoke(),1)
        self.assertEqual(self.report()['counts']['TIMEOUT'],1)
        self.assertIn('partial output',(self.output/'logs/test_sample.log').read_text())
        self.assertEqual(list(self.output.glob('.work-*')), [])

    def test_source_drift_invalidates_otherwise_passing_results(self):
        def change(*args,**kwargs):
            self.source.write_text('after\n');return subprocess.CompletedProcess([],0,'passed','')
        self.run.side_effect=change
        self.assertEqual(self.invoke('--strict'),1)
        self.assertEqual(self.report()['status'],'STALE')
        self.assertEqual(self.report()['changed_inputs'],['src/core/input.h'])

    def test_inventory_drift_detects_removal_of_already_missing_tracked_file(self):
        names = runner.check_layout.git_files.return_value
        runner.check_layout.git_files.side_effect = [names + ['src/core/removed.h'], names]
        self.assertEqual(self.invoke('--strict'), 1)
        self.assertEqual(self.report()['status'], 'STALE')
        self.assertEqual(self.report()['changed_inputs'], ['src/core/removed.h'])

    def test_head_drift_invalidates_unchanged_file_hashes(self):
        with mock.patch.object(runner,'git_state',side_effect=[{'commit':'abc'},{'commit':'def'}]):
            self.assertEqual(self.invoke('--strict'),1)
        self.assertEqual(self.report()['status'],'STALE');self.assertEqual(self.report()['changed_inputs'],[])

    def test_git_failure_cannot_become_an_empty_inventory(self):
        with mock.patch.object(check_layout.subprocess,'run',return_value=subprocess.CompletedProcess([],128,b'',b'broken index')):
            with self.assertRaisesRegex(RuntimeError,'Cannot inventory the checkout'):REAL_GIT_FILES()

    def test_existing_output_is_never_overwritten(self):
        self.output.mkdir(parents=True);sentinel=self.output/'previous.json';sentinel.write_text('old evidence')
        with self.assertRaises(SystemExit) as error:self.invoke()
        self.assertEqual(error.exception.code,2);self.assertEqual(sentinel.read_text(),'old evidence')
        self.run.assert_not_called()

    def test_retention_only_retires_completed_automatic_runs_of_this_checkout(self):
        parent = self.root / 'out/test-output'
        self.output = parent / '20260101-000000-00000001'
        self.assertEqual(self.invoke(), 0)
        self.assertNotIn('automatic_run', self.report())
        pending = parent / '20260101-000000-00000002'
        pending.mkdir()
        (pending / 'results.json').write_text('{')
        other = parent / '20260101-000000-00000003'
        other.mkdir()
        (other / 'results.json').write_text(json.dumps({'automatic_run': dict(checkout='other', id=other.name)}))
        with mock.patch.object(runner, 'KEEP_RUNS', 1), contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.main(['--agent']), 0)
            saved = {self.output, pending, other}
            old, = set(parent.iterdir()) - saved
            self.assertEqual(runner.main(['--agent']), 0)
            self.assertFalse(old.exists())
            self.assertTrue(saved.issubset(parent.iterdir()))
            latest, = set(parent.iterdir()) - saved
            self.assertTrue((latest / 'results.json').is_file())
            runner.prune_test_runs(old)  # A concurrent finisher was already retired.
            self.assertTrue(latest.is_dir())
            self.assertEqual(runner.main(['--record', 'sample', '--agent']), 0)
            record, = (fp.RECORDS / 'validation-sample').iterdir()
            self.assertNotIn('automatic_run', json.loads((record / 'results.json').read_text()))
            self.assertTrue(latest.is_dir())

    def test_discard_passed_preserves_reports_logs_and_failure_artifacts(self):
        self.test.write_text('# northlight-test: shared-build=shared.py\n')
        self.add_test('test_failure.py', '# northlight-test: shared-build=failed_shared.py\n')
        def execute(command, env, **kwargs):
            folder = Path(env['NORTHLIGHT_TEST_OUTPUT_DIR'])
            folder.mkdir()
            (folder / 'fixture.bin').touch()
            return subprocess.CompletedProcess(command, int(folder.name == 'test_failure'))
        self.run.side_effect = execute
        self.assertEqual(self.invoke('--discard-passed'), 1)
        self.assertFalse((self.output / 'test_sample').exists())
        self.assertFalse((self.output / 'shared').exists())
        self.assertTrue((self.output / 'failed_shared/fixture.bin').exists())
        self.assertTrue((self.output / 'test_failure/fixture.bin').exists())
        self.assertTrue((self.output / 'logs/test_sample.log').exists())
        self.assertEqual(self.report()['counts']['PASS'], 1)

    def test_cleanup_removes_transient_artifacts_and_preserves_outcomes_and_reusable_caches(self):
        out_dir = fp.out()
        runs = out_dir / 'test-output'
        completed = runs / '20260101-000000-00000001'
        (completed / 'logs').mkdir(parents=True)
        (completed / 'logs/test_sample.log').write_text('log')
        (completed / 'results.json').write_text('{"status": "PASS"}\n')
        (completed / 'results.tsv').write_text('test_sample\tPASS\t0.1\t\n')
        (completed / 'test_sample').mkdir()
        (completed / 'test_sample/frame.png').write_bytes(b'1234')
        (completed / '.build/test_timing').mkdir(parents=True)
        (completed / '.work-abc').mkdir()
        (completed / 'fixture-cache/entry').mkdir(parents=True)
        (completed / '.input-files.json').write_text('{}')

        crashed = runs / '20260101-000000-00000002'
        (crashed / 'test_sample').mkdir(parents=True)
        (crashed / 'test_sample/partial.bin').write_bytes(b'5678')

        manual = runs / 'manual-notes'
        manual.mkdir(parents=True)
        (manual / 'note.txt').write_text('keep')

        cache = out_dir / 'fixture-cache'
        (cache / '0123456789abcdef0123456789abcdef').mkdir(parents=True)
        (cache / '0123456789abcdef0123456789abcdef/o.obj').write_bytes(b'obj')
        (cache / '.tmp-orphan').mkdir()
        (cache / '.link-orphan').mkdir()

        (out_dir / 'test-durations.json').write_text('{"test_sample.py": 1.0}\n')
        (out_dir / 'test-result-cache').mkdir(parents=True)
        (out_dir / 'test-result-cache/test_sample.py.sha256').write_text('abc\n')
        (out_dir / 'client-shaders').mkdir(parents=True)
        (out_dir / 'client-shaders/actor_four_bone_vs3.bin').write_bytes(b'vs')
        (out_dir / 'requirements').mkdir(parents=True)
        (out_dir / 'requirements/libcxx-probe').write_bytes(b'probe')
        (out_dir / 'packages').mkdir(parents=True)
        (out_dir / 'packages/packages.json').write_text('{}')
        (out_dir / 'x64-proxy').mkdir(parents=True)
        (out_dir / 'x64-proxy/d3d9.dll').write_bytes(b'dll')

        (out_dir / 'terrain-indices').mkdir(parents=True)
        (out_dir / 'terrain-indices/mesh.bin').write_bytes(b'mesh')
        (out_dir / 'tmp').mkdir(parents=True)
        (out_dir / 'tmp/scratch.tmp').write_bytes(b'tmp')
        (out_dir / 'forever-atmosphere-xyz').mkdir(parents=True)
        (out_dir / 'forever-atmosphere-xyz/scene.bin').write_bytes(b'scene')

        record = fp.RECORDS / 'validation-sample' / '20260101-000000-00000003'
        (record / 'test_sample').mkdir(parents=True)
        (record / 'results.json').write_text('{"status": "PASS"}\n')
        (record / 'test_sample/evidence.png').write_bytes(b'png')

        with mock.patch.dict(os.environ, {'NORTHLIGHT_FIXTURE_CACHE': str(cache)}):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                self.assertEqual(runner.main(['--cleanup']), 0)
            self.assertIn('Cleaned up', buf.getvalue())
            self.run.assert_not_called()

            # Kept: outcome files, logs, manual dir, records, reusable caches, build outputs.
            self.assertTrue((completed / 'results.json').is_file())
            self.assertTrue((completed / 'results.tsv').is_file())
            self.assertTrue((completed / 'logs/test_sample.log').is_file())
            self.assertTrue((manual / 'note.txt').is_file())
            self.assertTrue((record / 'results.json').is_file())
            self.assertTrue((record / 'test_sample/evidence.png').is_file())
            self.assertTrue((cache / '0123456789abcdef0123456789abcdef/o.obj').is_file())
            self.assertTrue((out_dir / 'test-durations.json').is_file())
            self.assertTrue((out_dir / 'test-result-cache/test_sample.py.sha256').is_file())
            self.assertTrue((out_dir / 'client-shaders/actor_four_bone_vs3.bin').is_file())
            self.assertTrue((out_dir / 'requirements/libcxx-probe').is_file())
            self.assertTrue((out_dir / 'packages/packages.json').is_file())
            self.assertTrue((out_dir / 'x64-proxy/d3d9.dll').is_file())

            # Removed: transient run artifacts, crashed run, orphaned cache scratch, direct out/ test dirs.
            self.assertFalse((completed / 'test_sample').exists())
            self.assertFalse((completed / '.build').exists())
            self.assertFalse((completed / '.work-abc').exists())
            self.assertFalse((completed / 'fixture-cache').exists())
            self.assertFalse((completed / '.input-files.json').exists())
            self.assertFalse(crashed.exists())
            self.assertFalse((cache / '.tmp-orphan').exists())
            self.assertFalse((cache / '.link-orphan').exists())
            self.assertFalse((out_dir / 'terrain-indices').exists())
            self.assertFalse((out_dir / 'tmp').exists())
            self.assertFalse((out_dir / 'forever-atmosphere-xyz').exists())

            # Second run is a no-op.
            buf2 = io.StringIO()
            with contextlib.redirect_stdout(buf2):
                self.assertEqual(runner.main(['--cleanup']), 0)
            self.assertIn('Nothing to clean up', buf2.getvalue())

    def test_cleanup_rejects_run_options(self):
        for argv in (['--cleanup', 'test_sample'], ['--cleanup', '--discard-passed'], ['--cleanup', '--record', 'v1']):
            with self.assertRaises(SystemExit) as error, contextlib.redirect_stderr(io.StringIO()):
                runner.main(argv)
            self.assertEqual(error.exception.code, 2)
        self.run.assert_not_called()

    def test_art_layer_result_key_tracks_archive_bytes_and_optional_inputs(self):
        repo = Path(__file__).resolve().parents[1]
        script = self.tests / 'test_art_layer.py'
        script.write_text('# northlight-test: requires=client,stormlib slow\n')
        (self.tests / 'result-cache.json').write_bytes((repo / 'tests/result-cache.json').read_bytes())
        names = ['scripts/run_tests.py', 'scripts/runner_result_cache.py', 'renderer/outdoor-light-profiles.json',
                 'docs/notes.md', 'renderer/test.py', 'scripts/shaders/test.py', *(path.name for path in repo.glob('*.py'))]
        for name in names:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text('{}')
        inputs = runner.input_snapshot([*names, 'tests/result-cache.json', 'tests/test_art_layer.py'])
        client = self.root / 'client'
        for name in ('Wow.exe', 'Data/enUS/locale-enUS.MPQ', 'world-cache/fog/Kalimdor/0_0.frf'):
            path = client / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b'fixture')
        archive = client / 'Data/common.MPQ'
        archive.write_bytes(b'abcd')
        storm = self.root / 'StormLib.dll'
        storm.write_bytes(b'fixture')
        self.stack.enter_context(mock.patch.object(fp, 'client_root', return_value=client))
        self.stack.enter_context(mock.patch.object(fp, 'stormlib', return_value=storm))

        def digest():
            key = runner.result_cache.Inputs(inputs).key(script, ['client', 'stormlib'])
            self.assertIsNotNone(key)
            return key

        original = digest()
        self.assertIsNone(runner.result_cache.Inputs(inputs).key(script, ['client', 'stormlib', 'windows-gpu']))
        (self.root / 'docs/notes.md').write_text('Unrelated change')
        inputs['docs/notes.md'] = runner.hash_input('docs/notes.md')
        self.assertEqual(digest(), original)
        stamp = archive.stat()
        archive.write_bytes(b'dcba')
        os.utime(archive, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
        changed = digest()
        self.assertNotEqual(changed, original)
        (client / 'Data/patch-x.MPQ').write_bytes(b'patch')
        patched = digest()
        self.assertNotEqual(patched, changed)
        optional = client / 'world-cache/lights/world-emitters-v1.json'
        optional.parent.mkdir(parents=True)
        optional.write_text('{"models": []}')
        self.assertNotEqual(digest(), patched)
        inputs['renderer/outdoor-light-profiles.json'] = None
        self.assertIsNone(runner.result_cache.Inputs(inputs).key(script, ['client', 'stormlib']))

        archives = runner.result_cache.client_archives
        for directory, view in (('stock', 'stock'), ('own', 'all'), ('own-again', 'all')):
            output = self.output / directory
            output.mkdir(parents=True)
            chain = archives.chain(client, view, 'enUS', without='z')
            record = dict(archives.fingerprint(chain, client), unreadable=[])
            manifest = output / 'art-layer-manifest.json'
            manifest.write_text(json.dumps({'client_archives': record}))
        self.assertTrue(runner.result_cache.complete(script, self.output))
        record['unreadable'] = ['Data/patch-x.MPQ']
        manifest.write_text(json.dumps({'client_archives': record}))
        self.assertFalse(runner.result_cache.complete(script, self.output))

    def mock_result_key(self):
        self.stack.enter_context(mock.patch.dict(os.environ, NORTHLIGHT_FIXTURE_CACHE=str(self.root / 'cache')))
        return self.stack.enter_context(mock.patch.object(runner.result_cache.Inputs, 'key', return_value='a' * 64))

    def invoke_automatic(self, *arguments, expected=0):
        with mock.patch.object(runner, 'prune_test_runs') as prune, contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.main(['--agent', '--no-nice', *arguments]), expected)
        self.output = prune.call_args.args[0]
        return self.report()

    def test_cached_result_has_no_command_and_cannot_verify_as_a_fresh_pass(self):
        key = self.mock_result_key()
        first = self.invoke_automatic('--discard-passed')
        self.assertEqual(first['tests'][self.test.name]['status'], 'PASS')
        hit = self.invoke_automatic('--discard-passed')
        self.run.assert_called_once()
        self.assertEqual(hit['counts']['CACHED'], 1)
        row = hit['tests'][self.test.name]
        self.assertEqual(row['status'], 'CACHED')
        self.assertIsNone(row['command'])
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.verify_report(self.output / 'results.json'), 1)
        key.return_value = 'b' * 64
        changed = self.invoke_automatic('--discard-passed')
        self.assertEqual(changed['tests'][self.test.name]['status'], 'PASS')
        self.assertEqual(self.run.call_count, 2)

    def test_failed_or_stale_runs_do_not_populate_result_cache(self):
        self.mock_result_key()
        self.run.return_value.returncode = 1
        self.assertEqual(self.invoke_automatic('--discard-passed', expected=1)['status'], 'FAIL')
        self.run.return_value.returncode = 0
        with mock.patch.object(runner, 'git_state', side_effect=[{'commit': 'abc'}, {'commit': 'def'}]):
            self.assertEqual(self.invoke_automatic('--discard-passed', expected=1)['status'], 'STALE')
        self.assertEqual(self.invoke_automatic('--discard-passed')['status'], 'PASS')
        self.assertEqual(self.run.call_count, 3)

    def test_skipped_cases_and_changed_external_data_never_populate_cache(self):
        key = self.mock_result_key()
        key.side_effect = ['a' * 64, 'b' * 64]
        self.invoke_automatic('--discard-passed')
        key.side_effect = None
        def skipped(*args, **kwargs):
            kwargs['stdout'].write(b'OK (skipped=1)')
            kwargs['stdout'].flush()
            return subprocess.CompletedProcess([], 0)
        self.run.side_effect = skipped
        self.invoke_automatic('--discard-passed')
        self.run.side_effect = None
        self.assertEqual(self.invoke_automatic('--discard-passed')['status'], 'PASS')
        self.assertEqual(self.run.call_count, 3)

    def test_forced_failure_invalidates_earlier_success(self):
        self.mock_result_key()
        self.invoke_automatic('--discard-passed')
        self.run.return_value.returncode = 1
        self.invoke_automatic('--discard-passed', '--no-result-cache', expected=1)
        self.run.return_value.returncode = 0
        self.assertEqual(self.invoke_automatic('--discard-passed')['status'], 'PASS')
        self.assertEqual(self.run.call_count, 3)

    def test_result_cache_needs_opt_in_and_current_prerequisites(self):
        key = self.mock_result_key()
        self.test.write_text('# northlight-test: requires=zig\n')
        self.invoke_automatic('--discard-passed')
        self.probe.reset_mock()
        self.probe.return_value = 'missing compiler'
        skipped = self.invoke_automatic('--discard-passed')
        self.probe.assert_called_once_with('zig')
        self.assertEqual(skipped['tests'][self.test.name]['status'], 'SKIP')
        self.run.assert_called_once()
        self.probe.return_value = None
        key.return_value = None
        for _ in range(2):
            self.assertEqual(self.invoke_automatic('--discard-passed')['tests'][self.test.name]['status'], 'PASS')
        self.assertEqual(self.run.call_count, 3)

    def test_result_cache_bypassed_for_fresh_runs_and_retained_evidence(self):
        self.mock_result_key()
        self.invoke_automatic('--discard-passed')
        for arguments in ((), ('--discard-passed', '--strict'), ('--discard-passed', '--no-result-cache')):
            with self.subTest(arguments=arguments):
                self.assertEqual(self.invoke_automatic(*arguments)['tests'][self.test.name]['status'], 'PASS')
        self.output = self.root / 'out/explicit'
        self.assertEqual(self.invoke('--discard-passed'), 0)
        self.assertEqual(self.report()['tests'][self.test.name]['status'], 'PASS')
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.main(['--agent', '--record', 'sample']), 0)
        self.assertEqual(self.run.call_count, 6)

    def test_saved_pass_is_rejected_after_later_source_changes(self):
        self.assertEqual(self.invoke('--strict'),0)
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.verify_report(self.output/'results.json'),0)
            self.source.write_text('changed after the run\n')
            self.assertEqual(runner.verify_report(self.output/'results.json'),1)

    def test_saved_incomplete_report_never_verifies(self):
        self.test.write_text('# northlight-test: requires=zig\n');self.probe.return_value='not installed'
        self.assertEqual(self.invoke(),0)
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.verify_report(self.output/'results.json'),1)

    def test_update_inventory_does_not_execute_the_suite(self):
        self.inventory.write_text('')
        self.assertEqual(self.invoke('--update-discovery'),0)
        self.assertEqual(self.inventory.read_text(),self.test.name+'\n');self.run.assert_not_called()
        self.assertEqual(self.inventory.read_bytes(),(self.test.name+'\n').encode('utf-8'))

    def test_root_layout_rejects_ignored_sources_and_new_root_commands(self):
        (self.root/'northlight_paths.py').write_text('')
        (self.root/'performance_monitor.h').write_text('stale copy')
        (self.root/'new_development_command.py').write_text('')
        problems=check_layout.root_problems(self.root)
        self.assertEqual(len(problems),2)
        self.assertTrue(any('including ignored copies' in p for p in problems))

    def test_broken_suite_definition_fails_before_execution(self):
        self.suites.write_text(json.dumps({'source':{'description':'bad','tests':['test_missing.py']}}))
        with self.assertRaises(SystemExit) as error:self.invoke('--suite','source')
        self.assertEqual(error.exception.code,2);self.run.assert_not_called()

    def record_calls(self,tag='# northlight-test: timing prebuild\n',build_code=0,hook=None):
        """Tag the sample test and stub execute(); returns the list of (test name, BUILD_ONLY set, env) per call."""
        self.test.write_text(tag);calls=[]
        def run(command,**kwargs):
            env=kwargs['env'];build='NORTHLIGHT_TEST_BUILD_ONLY' in env
            calls.append((Path(command[-1]).name,build,env))
            if hook:hook(Path(command[-1]).name,build,env)
            return subprocess.CompletedProcess([],build_code if build else 0)
        self.run.side_effect=run
        return calls

    def test_prebuild_test_builds_in_the_pool_then_runs_serially(self):
        calls=self.record_calls()
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None);runner.os.environ.pop('NORTHLIGHT_TEST_BUILD_ONLY',None)
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertEqual([c[1] for c in calls],[True,False])
        build,real=calls[0][2],calls[1][2]
        self.assertEqual(build['NORTHLIGHT_TEST_BUILD_ONLY'],'1')
        self.assertEqual(Path(build['NORTHLIGHT_TEST_OUTPUT_DIR']).parts[-2:],('.build','test_sample'))
        self.assertNotIn('NORTHLIGHT_TEST_BUILD_ONLY',real)
        self.assertEqual(Path(real['NORTHLIGHT_TEST_OUTPUT_DIR']),self.output/'test_sample')
        self.assertTrue((self.output/'logs/test_sample.build.log').is_file());self.assertTrue((self.output/'logs/test_sample.log').is_file())

    def test_serial_timing_run_waits_for_every_build_and_parallel_test(self):
        self.add_test('test_other.py');events=[];lock=threading.Lock()
        def hook(name,build,env):
            with lock:events.append(('start',name,build))
            time.sleep(.2)
            with lock:events.append(('end',name,build))
        self.record_calls(hook=hook)
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None)
            self.assertEqual(self.invoke('--suite','source','-j','2'),0)
        serial=events.index(('start','test_sample.py',False))
        phases = self.report()['phase_seconds']
        self.assertGreaterEqual(phases['parallel'], .19)
        self.assertGreaterEqual(phases['serial'], .19)
        self.assertEqual(events[serial+1:],[('end','test_sample.py',False)])
        self.assertEqual(sorted(e[:2]+(e[2],) for e in events[:serial]),sorted(
            [('end','test_sample.py',True),('end','test_other.py',False),('start','test_sample.py',True),('start','test_other.py',False)]))

    def test_failed_build_fails_the_test_without_a_serial_run(self):
        calls=self.record_calls(build_code=1)
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None)
            self.assertEqual(self.invoke('--suite','source'),1)
        self.assertEqual(self.report()['tests'][self.test.name]['status'],'FAIL')
        self.assertEqual([c[1] for c in calls],[True])

    def test_timing_test_without_prebuild_runs_once_without_build_only(self):
        calls=self.record_calls('# northlight-test: timing\n')
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None)
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertEqual([c[1] for c in calls],[False])

    def test_prebuild_needs_the_fixture_cache(self):
        calls=self.record_calls()
        with mock.patch.dict(runner.os.environ,{'NORTHLIGHT_FIXTURE_CACHE':'0'}):
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertEqual([c[1] for c in calls],[False])

    def test_strict_gives_the_run_a_fresh_fixture_cache_unless_disabled(self):
        def populate(name, build, env):
            if env['NORTHLIGHT_FIXTURE_CACHE'] != '0':
                Path(env['NORTHLIGHT_FIXTURE_CACHE']).mkdir(exist_ok=True)
        calls=self.record_calls('# northlight-test:\n', hook=populate)
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None)
            self.assertEqual(self.invoke('--suite','source'),0)
            self.assertEqual(Path(calls[-1][2]['NORTHLIGHT_FIXTURE_CACHE']),self.root/'out/fixture-cache')   # fixed for every script
            self.assertEqual(calls[-1][2]['NORTHLIGHT_TEST_CACHE_INPUTS'], self.report()['input_identity'])
        self.output=self.root/'out/run2'
        with mock.patch.dict(runner.os.environ):
            runner.os.environ['NORTHLIGHT_TEST_CACHE_INPUTS'] = 'inherited'
            runner.os.environ['NORTHLIGHT_FIXTURE_CACHE']=str(self.root/'elsewhere')
            self.assertEqual(self.invoke('--suite','source','--strict'),0)
            self.assertEqual(Path(calls[-1][2]['NORTHLIGHT_FIXTURE_CACHE']),self.output/'fixture-cache')
            self.assertFalse((self.output/'fixture-cache').exists())
            self.assertTrue((self.root/'out/fixture-cache').is_dir())
            self.assertEqual(os.environ['NORTHLIGHT_FIXTURE_CACHE'], str(self.root/'elsewhere'))
            self.assertNotIn('NORTHLIGHT_TEST_CACHE_INPUTS', calls[-1][2])
        self.output=self.root/'out/run3'
        with mock.patch.dict(runner.os.environ,{'NORTHLIGHT_FIXTURE_CACHE':'0'}):
            self.assertEqual(self.invoke('--suite','source','--strict'),0)
            self.assertEqual(calls[-1][2]['NORTHLIGHT_FIXTURE_CACHE'],'0')

    def test_report_carries_fixture_build_seconds_and_cache_counts(self):
        self.add_test('test_other.py')
        def hook(name,build,env):
            if name!=self.test.name:return
            folder=Path(env['NORTHLIGHT_TEST_OUTPUT_DIR']);folder.mkdir(parents=True,exist_ok=True)
            record={'seconds':2.5,'hits':1,'misses':3} if build else {'seconds':0.5,'hits':4,'misses':0}
            (folder/'fixture-builds.jsonl').write_text(json.dumps(record)+'\n')
        self.record_calls(hook=hook)
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None)
            self.assertEqual(self.invoke('--suite','source'),0)
        tests=self.report()['tests'];keys=('build_seconds','fixture_cache_hits','fixture_cache_misses')
        self.assertEqual([tests[self.test.name][k] for k in keys],[3.0,5,3])
        self.assertEqual([tests['test_other.py'][k] for k in keys],[0,0,0])

    def test_passing_build_run_leaves_no_build_folder(self):
        def hook(name,build,env):
            if build:(Path(env['NORTHLIGHT_TEST_OUTPUT_DIR'])/'objects').mkdir(parents=True)
        self.record_calls(hook=hook)
        with mock.patch.dict(runner.os.environ):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE',None)
            self.assertEqual(self.invoke('--suite','source'),0)
        self.assertFalse((self.output/'.build/test_sample').exists())

    def test_agent_mode_prints_only_summary_on_pass(self):
        self.test.write_text('# northlight-test: requires=zig timing prebuild\n')
        self.add_test('test_other.py', '# northlight-test: requires=zig\n')
        self.run.side_effect = lambda command, **kwargs: (time.sleep(0.1), subprocess.CompletedProcess([], 0))[1]
        with mock.patch.dict(runner.os.environ), mock.patch.object(runner, 'HEARTBEAT_SECONDS', 0.03):
            runner.os.environ.pop('NORTHLIGHT_FIXTURE_CACHE', None)
            self.assertEqual(self.invoke('--suite', 'source', '--agent'), 0)
        lines = self.stdout.getvalue().splitlines()
        self.assertEqual(len(lines), 1)
        self.assertRegex(lines[0], r'^PASS: PASS=2 in \d+m \d\ds \(.*results\.json\)$')

    def test_agent_heartbeat_keeps_summary_on_stdout(self):
        self.run.side_effect = lambda command, **kwargs: (time.sleep(.25), subprocess.CompletedProcess([], 0))[1]
        with mock.patch.object(runner, 'HEARTBEAT_SECONDS', .03):
            self.assertEqual(self.invoke('--agent', '--heartbeat'), 0)
        self.assertIn('0/1 finished, 1 running, oldest test_sample.py', self.stderr.getvalue())
        self.assertEqual(len(self.stdout.getvalue().splitlines()), 1)

    def test_agent_mode_reports_non_passing_tests_with_log_paths(self):
        self.add_test('test_fail.py')
        self.add_test('test_skip.py', '# northlight-test: requires=client\n')
        self.probe.side_effect = lambda name: 'no client' if name == 'client' else None
        def run(command, stdout, **kwargs):
            if Path(command[-1]).name == 'test_fail.py':
                stdout.write(b'detail line\nassertion failed\n')
                return subprocess.CompletedProcess([], 1)
            return subprocess.CompletedProcess([], 0)
        self.run.side_effect = run
        self.assertEqual(self.invoke('--suite', 'source', '--agent'), 1)
        lines = self.stdout.getvalue().splitlines()
        self.assertEqual(len(lines), 3)
        self.assertTrue(lines[0].startswith('FAIL    test_fail.py: assertion failed (log: '))
        self.assertIn('test_fail.log)', lines[0])
        self.assertEqual(lines[1], 'SKIP    test_skip.py: requires client: no client')
        self.assertRegex(lines[2], r'^FAIL: PASS=1 FAIL=1 SKIP=1 in \d+m \d\ds \(.*results\.json\)$')
        self.assertNotIn(self.test.name, self.stdout.getvalue())

    def test_agent_mode_reports_stale_inputs(self):
        def change(*args, **kwargs):
            self.source.write_text('after\n')
            return subprocess.CompletedProcess([], 0)
        self.run.side_effect = change
        self.assertEqual(self.invoke('--strict', '--agent'), 1)
        lines = self.stdout.getvalue().splitlines()
        self.assertEqual(len(lines), 1)
        self.assertTrue(lines[0].startswith('STALE: PASS=1 in '))
        self.assertIn("inputs changed: ['src/core/input.h']", lines[0])


class TestClientInputs(unittest.TestCase):
    def test_posix_ignores_drive_paths_in_shared_ini(self):
        settings = {'out': r'X:\scratch', 'tools': 'X:/tools', 'client': '/mnt/x/client'}
        with mock.patch.object(fp, '_ini_cache', settings), mock.patch.dict(os.environ, {}, clear=True):
            with mock.patch.object(os, 'name', 'posix'):
                self.assertIsNone(fp.setting('out'))
                self.assertIsNone(fp.setting('tools'))
                self.assertEqual(fp.setting('client'), '/mnt/x/client')
                os.environ['NORTHLIGHT_OUT'] = 'build'
                self.assertEqual(fp.setting('out'), 'build')
            with mock.patch.object(os, 'name', 'nt'):
                self.assertEqual(fp.setting('tools'), 'X:/tools')

    def test_config_visible_to_concurrent_probes(self):
        started, release = threading.Event(), threading.Event()
        real_read = fp.configparser.ConfigParser.read
        def read(parser, *args, **kwargs):
            if threading.current_thread() is worker:
                started.set()
                if not release.wait(5):
                    raise RuntimeError('Second probe did not finish')
            return real_read(parser, *args, **kwargs)
        with tempfile.TemporaryDirectory() as tmp:
            ini = Path(tmp) / 'paths.ini'
            ini.write_text('[paths]\nprobe_resource = fixture\n', encoding='utf-8')
            with mock.patch.object(fp, 'LOCAL_INI', ini), mock.patch.object(fp, '_ini_cache', None), \
                 mock.patch.object(fp.configparser.ConfigParser, 'read', read):
                values = []
                worker = threading.Thread(target=lambda: values.append(fp.setting('probe_resource')))
                worker.start()
                try:
                    self.assertTrue(started.wait(5))
                    self.assertEqual(fp.setting('probe_resource'), 'fixture')
                finally:
                    release.set()
                    worker.join()
                self.assertEqual(values, ['fixture'])

    def test_client_shader_identity_and_output(self):
        import asset_hashes
        import types
        shader = types.SimpleNamespace(variants=lambda data: [(3, (1, 2, 3), data)], fnv1a64=lambda data: 17)
        with tempfile.TemporaryDirectory() as tmp, mock.patch.dict(sys.modules, extract_signatures=shader):
            manifest = Path(tmp) / 'test_lights.hashes.json'
            out = Path(tmp) / 'output'
            entry = dict(asset='fixture.bls', variant_index=3, variant_flags=[1, 2, 3], hash='0x12')
            def write():
                manifest.write_text(json.dumps({'hashes': {'light': entry}}), encoding='utf-8')
                return manifest.read_bytes()
            source = write()
            with mock.patch.object(fp, 'output_dir', return_value=out):
                self.assertEqual(asset_hashes.resolve(Path(tmp) / 'test_lights.py', mock.Mock()), {'light': 17})
                self.assertEqual(manifest.read_bytes(), source)
                resolved = json.loads((out / manifest.name).read_text(encoding='utf-8'))
                self.assertEqual(int(resolved['hashes']['light']['hash'], 16), 17)
                entry.update(hash='0x11', variant_flags=[9, 2, 3])
                write()
                with self.assertRaisesRegex(SystemExit, '0 variants'):
                    asset_hashes.resolve(Path(tmp) / 'test_lights.py', mock.Mock())


import json, os, re, shutil, subprocess, tempfile, threading, time
from pathlib import Path
from unittest import mock
import northlight_paths as fp


class FixtureBuild(unittest.TestCase):
    """build_fixture: one `zig c++` command becomes cached per-source compiles plus a link."""

    def setUp(self):
        self.root = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.root, True)
        self.src = self.root / 'src'
        self.src.mkdir()
        (self.src / 'a.cpp').write_text('#include "h.h"\nA')
        (self.src / 'b.cpp').write_text('B')
        (self.src / 'h.h').write_text('H1')
        self.out = self.root / 'out'
        self.out.mkdir()
        self.calls = []
        self.compile_delay = 0
        self.lock = threading.Lock()
        patches = [mock.patch.object(fp.subprocess, 'run', self.fake_run),
                   mock.patch.dict(os.environ, {'NORTHLIGHT_FIXTURE_CACHE': str(self.root / 'cache'),
                                                'NORTHLIGHT_TEST_OUTPUT_DIR': str(self.out)})]
        for p in patches:
            p.start()
            self.addCleanup(p.stop)

    def fake_run(self, command, env=None, capture_output=None, timeout=None):
        with self.lock:
            self.calls.append(command)
        if '-c' in command:
            source = Path(command[-1])
            obj = Path(command[command.index('-o') + 1])
            dep = Path(command[command.index('-MF') + 1])
            includes = [command[i + 1] for i, c in enumerate(command) if c == '-I']
            headers = [Path(d) / n for n in re.findall(r'#include "(.*?)"', source.read_text()) for d in includes if (Path(d) / n).is_file()]
            obj.write_text(source.read_text() + ''.join(h.read_text() for h in headers))
            dep.write_text(f'{obj.as_posix()}: \\\n  ' + ' \\\n  '.join(p.as_posix() for p in [source, *headers]) + '\n')
            if self.compile_delay:
                time.sleep(self.compile_delay)
        else:
            objects = [a for a in command if a.endswith('.obj')]
            Path(command[command.index('-o') + 1]).write_text('|'.join(Path(o).read_text() for o in objects))
        return subprocess.CompletedProcess(command, 0, b'', b'')

    def build(self, flags=(), sources=('a.cpp', 'b.cpp')):
        command = ['zig', 'c++', '-target', 'x86-windows-gnu', *flags, '-I', str(self.src),
                   *(str(self.src / s) for s in sources), '-luser32', '-o', str(self.out / 'x.exe')]
        self.calls.clear()
        exe = fp.build_fixture(command, env={})
        return exe, [c for c in self.calls if '-c' in c]

    def test_unchanged_inputs_are_not_compiled_again(self):
        exe, compiles = self.build()
        self.assertEqual(len(compiles), 2)
        self.assertIn('H1', exe.read_text())
        _, compiles = self.build()
        self.assertEqual(compiles, [])
        self.assertEqual(len(self.calls), 1)   # the link only

    def test_layer_directories_share_only_the_dll_and_can_fall_back_to_copy(self):
        from vklayer_fixture_files import stage_layer
        dll = 'northlight.vulkan.dll'
        manifest = 'northlight.vulkan.manifest.json'
        old, fresh = self.root / 'old', self.root / 'fresh'
        for folder in (old, fresh):
            folder.mkdir()
            (folder / dll).write_text(folder.name)
            (folder / manifest).write_text('private')
        stage_layer(old, self.out)
        stage_layer(old, self.out)
        (self.out / manifest).write_text('modified')
        self.assertEqual((old / manifest).read_text(), 'private')
        with mock.patch('vklayer_fixture_files.os.link', side_effect=OSError('different volumes')):
            stage_layer(fresh, self.out)
        self.assertEqual((old / dll).read_text(), 'old')
        self.assertEqual((self.out / dll).read_text(), 'fresh')
        self.assertFalse((self.out / dll).samefile(fresh / dll))

    def test_standalone_object_is_cached_without_linking(self):
        obj = self.out / 'a.o'
        cmd = ['zig', 'c++', '-I', self.src, '-c', self.src / 'a.cpp', '-o', obj]
        fp.build_fixture(cmd, env={})
        self.assertIn('H1', obj.read_text())
        obj.write_text('mutated output')
        fp.build_fixture(cmd, env={})
        self.assertIn('H1', obj.read_text())
        self.assertEqual(len(self.calls), 1)
        self.assertEqual(self.calls[0].count('-c'), 1)
        (self.src / 'h.h').write_text('updated')
        fp.build_fixture(cmd, env={})
        self.assertIn('updated', obj.read_text())
        self.assertEqual(len(self.calls), 2)
        with self.assertRaises(ValueError):
            fp.build_fixture([*cmd, self.src / 'b.cpp'], env={})

    def test_link_keeps_the_flags_and_libraries(self):
        self.build(['-O2'])
        link = self.calls[-1]
        self.assertIn('-O2', link)
        self.assertIn('-luser32', link)
        self.assertNotIn('-luser32', next(c for c in self.calls if '-c' in c))

    def test_changed_header_recompiles_only_its_users(self):
        self.build()
        # A generator can preserve both the size and modification time.
        header = self.src / 'h.h'
        before = header.stat()
        header.write_text('H2')
        os.utime(header, ns=(before.st_atime_ns, before.st_mtime_ns))
        exe, compiles = self.build()
        self.assertEqual([Path(c[-1]).name for c in compiles], ['a.cpp'])
        self.assertIn('H2', exe.read_text())
        self.assertNotIn('H1', exe.read_text())

    def test_changed_flag_misses(self):
        self.build(['-O2'])
        self.assertEqual(len(self.build(['-O0'])[1]), 2)
        self.assertEqual(len(self.build(['-O2'])[1]), 0)

    def test_zig_version_is_part_of_the_key(self):
        self.build()
        with mock.patch.object(fp, 'ZIG_VERSION', '9.9.9'):
            self.assertEqual(len(self.build()[1]), 2)

    def test_flag_order_and_repeated_include_folders_do_not_split_the_cache(self):
        self.build(['-O2', '-std=c++17'])
        compiles = self.build(['-std=c++17', '-I', str(self.src), '-O2'])[1]   # -I src is already there
        self.assertEqual(compiles, [])
        other = self.root / 'other'
        other.mkdir()
        self.assertEqual(len(self.build(['-O2', '-std=c++17', '-I', str(other)])[1]), 2)   # a new folder is a new key

    def test_same_sources_are_shared_between_fixtures(self):
        self.build(sources=('a.cpp', 'b.cpp'))
        self.assertEqual(len(self.build(sources=('b.cpp',))[1]), 0)

    def test_cache_is_independent_of_the_output_folder_of_the_run(self):
        generated = self.out / 'gen'
        generated.mkdir()
        (generated / 'g.h').write_text('G')
        (self.src / 'c.cpp').write_text('#include "g.h"\nC')
        self.build_with_generated(generated)
        other = self.root / 'out2'
        (other / 'gen').mkdir(parents=True)
        (other / 'gen' / 'g.h').write_text('G')
        with mock.patch.dict(os.environ, {'NORTHLIGHT_TEST_OUTPUT_DIR': str(other)}):
            self.assertEqual(self.build_with_generated(other / 'gen'), [])
            (other / 'gen' / 'g.h').write_text('G changed')
            self.assertEqual(len(self.build_with_generated(other / 'gen')), 1)

    def build_with_generated(self, folder):
        self.calls.clear()
        fp.build_fixture(['zig', 'c++', '-I', str(folder), '-I', str(self.src), str(self.src / 'c.cpp'), '-o', str(folder / 'c.exe')], env={})
        return [c for c in self.calls if '-c' in c]

    def test_distinct_generated_sources_survive_interleaved_prebuilds(self):
        def generate(folder, text):
            folder.mkdir(exist_ok=True)
            source = folder / 'oracle.cpp'
            source.write_text(text)
            with mock.patch.dict(os.environ, {'NORTHLIGHT_TEST_OUTPUT_DIR': str(folder)}):
                exe, compiles = self.build(sources=(source,))
                self.assertEqual(exe.read_text(), text)
                return len(compiles)

        self.assertEqual(generate(self.root / 'build-gi', 'GI'), 1)
        self.assertEqual(generate(self.root / 'build-shadow', 'SHADOW'), 1)
        self.assertEqual(generate(self.root / 'run-gi', 'GI'), 0)
        self.assertEqual(generate(self.root / 'run-shadow', 'SHADOW'), 0)

    def test_replacing_entry_before_link_keeps_validated_object(self):
        real = self.fake_run
        other = self.out / 'second.exe'

        def interleaved(command, **kwargs):
            if '-c' not in command and command[-1] != str(other):
                (self.src / 'h.h').write_text('second header')
                fp.build_fixture([*original, '-o', other], env={})
            return real(command, **kwargs)

        original = ['zig', 'c++', '-I', self.src, self.src / 'a.cpp']
        with mock.patch.object(fp.subprocess, 'run', interleaved):
            first = fp.build_fixture([*original, '-o', self.out / 'first.exe'], env={})
        self.assertIn('H1', first.read_text())
        self.assertIn('second header', other.read_text())
        self.assertFalse(list((self.root / 'cache').glob('.link-*')))

    def test_cache_off_runs_the_command_unchanged(self):
        command = ['zig', 'c++', '-O2', str(self.src / 'a.cpp'), str(self.src / 'b.cpp'), '-o', str(self.out / 'x.exe')]
        with mock.patch.dict(os.environ, {'NORTHLIGHT_FIXTURE_CACHE': '0'}):
            fp.build_fixture(command, env={})
        self.assertEqual(self.calls, [command])
        self.assertFalse((self.root / 'cache').exists())

    def test_concurrent_builds_of_one_key_both_succeed_and_compile_once(self):
        self.compile_delay = 0.05
        errors = []

        def work():
            try:
                fp.build_fixture(['zig', 'c++', '-I', str(self.src), str(self.src / 'a.cpp'), '-o', str(self.out / f'{threading.get_ident()}.exe')], env={})
            except BaseException as e:
                errors.append(e)
        threads = [threading.Thread(target=work) for _ in range(4)]
        [t.start() for t in threads]
        [t.join() for t in threads]
        self.assertEqual(errors, [])
        self.assertEqual(len([c for c in self.calls if '-c' in c]), 1)

    def hold_until_a_rename_is_denied(self, path):
        """Keep `path` open, as a file watcher would, until the cache fails to rename a folder; returns the denials."""
        handle, denied, real = open(path), [], os.replace
        self.addCleanup(handle.close)

        def replace(source, target):
            try:
                real(source, target)
            except PermissionError as e:
                denied.append(e)
                handle.close()
                raise
        patch = mock.patch.object(fp.os, 'replace', replace)
        patch.start()
        self.addCleanup(patch.stop)
        return denied

    def test_cache_publication_retries_a_transient_denial_on_any_mount(self):
        scratch, entry = self.root / 'scratch', self.root / 'entry'
        scratch.mkdir()
        (scratch / 'object').write_bytes(b'complete')
        real = os.replace
        calls = []

        def busy_once(source, target):
            calls.append((source, target))
            if len(calls) == 1:
                raise PermissionError('File is still open')
            real(source, target)

        with mock.patch.object(fp.os, 'replace', busy_once):
            fp._publish_entry(scratch, entry)
        self.assertEqual(calls, [(scratch, entry)] * 2)
        self.assertEqual((entry / 'object').read_bytes(), b'complete')
        with mock.patch.object(fp.os, 'replace', side_effect=PermissionError('Read only')) as blocked:
            with self.assertRaises(PermissionError):
                fp._publish_entry(entry, scratch, patience=0)
        blocked.assert_called_once()

    def test_new_entry_held_open_by_another_program_is_still_cached(self):
        real, denied = self.fake_run, []

        def watched(command, **kwargs):
            result = real(command, **kwargs)
            if '-c' in command:
                denied.append(self.hold_until_a_rename_is_denied(command[command.index('-o') + 1]))
            return result
        with mock.patch.object(fp.subprocess, 'run', watched):
            self.build(sources=('a.cpp',))
        if os.name == 'nt':
            self.assertTrue(denied[0])  # A Windows mount can also refuse the rename under WSL.
        self.assertEqual(self.build(sources=('a.cpp',))[1], [])

    def test_stale_entry_held_open_by_another_program_is_replaced(self):
        self.build(sources=('a.cpp',))
        (self.src / 'h.h').write_text('H2')
        denied = self.hold_until_a_rename_is_denied(next((self.root / 'cache').glob('*/o.obj')))
        exe, compiles = self.build(sources=('a.cpp',))
        if os.name == 'nt':
            self.assertTrue(denied)
        self.assertEqual(len(compiles), 1)
        self.assertIn('H2', exe.read_text())
        self.assertEqual(self.build(sources=('a.cpp',))[1], [])

    def test_parallel_suite_caps_fixture_compilers_without_dropping_sources(self):
        for name in ('c.cpp', 'd.cpp'):
            (self.src / name).write_text(name)
        with mock.patch.dict(os.environ, NORTHLIGHT_TEST_COMPILE_JOBS='2'), \
                mock.patch.object(fp, 'ThreadPoolExecutor', wraps=fp.ThreadPoolExecutor) as pool:
            exe, compiles = self.build(sources=('a.cpp', 'b.cpp', 'c.cpp', 'd.cpp'))
        pool.assert_called_once_with(max_workers=2)
        self.assertEqual(len(compiles), 4)
        self.assertEqual(exe.read_text().split('|')[1:], ['B', 'c.cpp', 'd.cpp'])

    def test_sources_compile_concurrently(self):
        both_running = threading.Barrier(2, timeout=5)   # a serial build never gets two compiles here
        real = self.fake_run

        def meeting(command, **kwargs):
            if '-c' in command:
                both_running.wait()
            return real(command, **kwargs)
        with mock.patch.dict(os.environ, {'NORTHLIGHT_TEST_COMPILE_JOBS': '2'}), \
                mock.patch.object(fp.subprocess, 'run', meeting):
            exe, compiles = self.build()
        self.assertEqual(len(compiles), 2)
        self.assertEqual(exe.read_text().count('|'), 1)   # the link still gets both objects
        self.assertNotIn('error', ''.join(map(str, self.calls)))

    def test_compiles_and_link_use_the_shared_zig_global_cache(self):
        envs = []
        real = self.fake_run

        def recording(command, env=None, **kwargs):
            envs.append(env)
            return real(command, env=env, **kwargs)
        command = ['zig', 'c++', '-I', str(self.src), str(self.src / 'a.cpp'), '-o', str(self.out / 'x.exe')]
        with mock.patch.object(fp.subprocess, 'run', recording):
            fp.build_fixture(command, env={'ZIG_GLOBAL_CACHE_DIR': str(self.out / 'per-test'), 'KEEP': '1'})
        self.assertEqual(len(envs), 2)
        for env in envs:
            self.assertEqual(env['ZIG_GLOBAL_CACHE_DIR'], fp.zig_env()['ZIG_GLOBAL_CACHE_DIR'])
            self.assertEqual(env['KEEP'], '1')

    def test_compile_failure_raises_with_the_output_and_is_not_cached(self):
        real = self.fake_run

        def failing(command, **kwargs):
            if '-c' in command:
                return subprocess.CompletedProcess(command, 1, b'', b'error: nope')
            return real(command, **kwargs)
        with mock.patch.object(fp.subprocess, 'run', failing):
            with self.assertRaises(subprocess.CalledProcessError) as caught:
                self.build()
        self.assertIn('error: nope', caught.exception.output)
        self.assertEqual(len(self.build()[1]), 2)

    def test_log_and_build_record(self):
        log = self.out / 'compile.log'
        fp.build_fixture(['zig', 'c++', '-I', str(self.src), str(self.src / 'a.cpp'), '-o', str(self.out / 'x.exe')], env={}, log=log)
        self.assertTrue(log.is_file())
        record = json.loads((self.out / 'fixture-builds.jsonl').read_text().splitlines()[-1])
        self.assertEqual((record['hits'], record['misses'], record['ok']), (0, 1, True))

    def test_build_only_ends_the_script_only_when_asked(self):
        fp.build_only_done()
        with mock.patch.dict(os.environ, {'NORTHLIGHT_TEST_BUILD_ONLY': '1'}):
            with self.assertRaises(SystemExit) as stop:
                fp.build_only_done()
        self.assertEqual(stop.exception.code, 0)

    def test_build_tree_reuse_requires_the_same_configuration_and_source(self):
        with mock.patch.dict(os.environ, {'NORTHLIGHT_TEST_CACHE_INPUTS': 'first'}):
            with fp.fixture_workspace(['msvc', 'x64']) as first:
                (first / 'obj').mkdir()
                (first / 'obj/a.obj').write_bytes(b'x' * 100)
                fp.prune_fixture_cache(limit=10)
                self.assertTrue(first.is_dir())
            with fp.fixture_workspace(['msvc', 'x64']) as same:
                self.assertEqual(first, same)
            with fp.fixture_workspace(['different compiler', 'x64']) as other:
                self.assertNotEqual(first, other)
            os.environ['NORTHLIGHT_TEST_CACHE_INPUTS'] = 'second'
            with fp.fixture_workspace(['msvc', 'x64']) as other:
                self.assertNotEqual(first, other)
            fp.prune_fixture_cache(limit=10)
            self.assertFalse(first.exists())
            os.environ['NORTHLIGHT_FIXTURE_CACHE'] = '0'
            with fp.fixture_workspace(['msvc', 'x64']) as folder:
                self.assertEqual(folder, self.out)

    def test_prune_removes_the_least_recently_used_entries(self):
        cache = self.root / 'cache'
        for name, age in (('old', 100), ('new', 0)):
            (cache / name).mkdir(parents=True)
            (cache / name / 'o.obj').write_bytes(b'x' * 100)
            os.utime(cache / name, (time.time() - age, time.time() - age))
        fp.prune_fixture_cache(limit=150)
        self.assertEqual([p.name for p in cache.iterdir()], ['new'])


if __name__=='__main__':unittest.main()
