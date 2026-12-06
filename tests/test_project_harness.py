#!/usr/bin/env python3
# northlight-test:
"""Real runner planning/reports reject missing coverage, skips, stale inputs and reused evidence."""
import contextlib
import io
import json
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
import run_tests as runner
REAL_GIT_FILES=check_layout.git_files
REAL_PROBE=runner.probe
REAL_EXECUTE=runner.execute
REAL_CHECK=check_layout.check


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
        with contextlib.redirect_stdout(self.stdout),contextlib.redirect_stderr(io.StringIO()):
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
            if str(message).split() == ['PASS', 'test_other.py']:
                reported.set()
        self.run.side_effect = run
        with mock.patch.object(runner, 'print', report, create=True):
            self.assertEqual(self.invoke('--suite', 'source', '-j', '2'), 0)
        order=[l.split()[1] for l in self.stdout.getvalue().splitlines() if l.startswith('PASS ')]
        self.assertEqual(order,['test_other.py','test_sample.py'])

    def test_missing_nested_prerequisite_is_reported(self):
        self.test.write_text('# northlight-test: requires=patch-d-lamps\n')
        with mock.patch.object(runner, 'probe', side_effect=fp.Missing('WoW client not found')):
            self.assertEqual(self.invoke('--suite', 'source', '--strict'), 1)
        result = self.report()['tests'][self.test.name]
        self.assertEqual(result['status'], 'SKIP')
        self.assertIn('WoW client not found', (self.output / 'results.tsv').read_text())

    def test_longest_previous_tests_start_first_and_durations_are_recorded(self):
        self.add_test('test_other.py');started=[]
        (self.root/'out').mkdir();(self.root/'out/test-durations.json').write_text(json.dumps({'test_sample.py':50,'test_other.py':1}))
        self.run.side_effect=lambda command,**kwargs:(started.append(Path(command[-1]).name),subprocess.CompletedProcess([],0))[1]
        self.assertEqual(self.invoke('--suite','source','-j','1'),0)
        self.assertEqual(started,['test_sample.py','test_other.py'])
        self.assertEqual(set(json.loads((self.root/'out/test-durations.json').read_text())),{'test_sample.py','test_other.py'})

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

    def test_device_tests_overlap_by_default(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu\n'),2)

    def test_jobs_one_runs_device_tests_serially(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu\n','-j','1'),1)

    def test_explicit_jobs_let_device_tests_overlap(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu\n','-j','2'),2)

    def test_timing_tests_stay_alone_whatever_the_job_count(self):
        self.assertEqual(self.concurrency('# northlight-test: requires=windows-gpu timing\n','-j','2'),1)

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


class TestClientInputs(unittest.TestCase):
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


if __name__=='__main__':unittest.main()
