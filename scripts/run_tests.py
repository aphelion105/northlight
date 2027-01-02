#!/usr/bin/env python3
"""Run the renderer test suite in parallel at low CPU priority.

    python3 scripts/run_tests.py                     # default regressions
    python3 scripts/run_tests.py --include-experiments  # also run unshipped experiments
    python3 scripts/run_tests.py test_replay_*       # by name pattern (validate_*/verify_* only when named)
    python3 scripts/run_tests.py --require client    # a missing client FAILs instead of SKIPping
    python3 scripts/run_tests.py --record 0.3.158    # reports go to renderer/records/validation-0.3.158
    python3 scripts/run_tests.py --agent             # compact output for AI agents (non-passing tests and summary)
    python3 scripts/run_tests.py --cleanup           # delete transient test artifacts, keeping results, logs, and reusable caches

Each test declares what it needs on one line near the top:
    # northlight-test: requires=client,cxx timing slow
A test whose requirement is not available is reported SKIP with the reason; see tests/README.md.
`known-fail=<reason>` (last on the line) marks a test that fails at HEAD for a known reason, listed
in tests/KNOWN_FAILURES.md: it still runs, a failure is reported XFAIL and does not fail the run,
a pass is reported XPASS (remove the tag).
Named suites live in tests/suites.json. --strict requires PASS for every selection;
--list never probes tools. Every run records input hashes and rejects source drift.
Tests run under `nice -n 15`, max(4, cpus/2) at a time (-j to change), longest first (durations from
the last run in out/test-durations.json, else `slow` tests first); `timing` tests run alone at the end
(an explicit -j N > 1 lets GPU tests overlap; `timing` tests still run alone). A `timing prebuild` test
builds its fixtures earlier, in the pool (see tests/README.md, "Fixture build cache"). A timeout kills the test's whole process tree. Reports go to out/test-output/<unique-run>/<test>/ unless --record is given.
"""
import argparse
import concurrent.futures as cf
import contextlib
import fnmatch
import hashlib
import heapq
import itertools
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import threading
import tempfile
import time
import uuid
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp  # noqa: E402
import runner_result_cache as result_cache  # noqa: E402
import check_layout  # noqa: E402  (scripts/ is this script's directory)

TAG_LINE = re.compile(r'^#\s*northlight-test:(.*)$', re.M)
known_fail = {}   # test name -> reason, from 'known-fail=<reason>'
DISCOVERY = fp.TESTS / 'discovery.txt'
SUITES = fp.TESTS / 'suites.json'
KEEP_RUNS = 8
RUN_ID_RE = re.compile(r'[0-9]{8}-[0-9]{6}-[0-9a-f]{8}')
RUN_OUTCOME_NAMES = frozenset({'results.json', 'results.tsv', 'logs'})
DIRECT_TEST_ARTIFACT_DIRS = (
    'fog-optimization-proofs',
    'frame-logging-batch',
    'shared-scene-chunks',
    'shared-scene-memory',
    'shared-scene-tests',
    'terrain-indices',
    'terrain-retention-budget',
    'terrain-rotation-cache',
    'terrain-source-indices',
    'tmp',
)
DIRECT_TEST_TEMP_PREFIXES = (
    'atmospheric-fog-',
    'forever-atmosphere-',
)


def suites():
    data = json.loads(SUITES.read_text(encoding='utf-8'))
    for name, suite in data.items():
        tests = suite['tests']
        if not tests or len(tests) != len(set(tests)) or any(
                Path(t).name != t or not t.startswith('test_') or not t.endswith('.py') for t in tests):
            raise ValueError(f'{SUITES.name}: invalid or repeated test in {name}')
    return data


def hash_input(name):
    try:
        return hashlib.sha256((fp.REPO / name).read_bytes()).hexdigest()
    except FileNotFoundError:
        return None  # A tracked deletion is part of the working tree too.


def input_snapshot(files=None):
    """Versioned and new non-ignored inputs, including the test/harness itself.

    Pass `files` only to reuse a listing taken moments ago; the default lists the checkout now.
    """
    names = sorted(set(check_layout.git_files() if files is None else files))
    with cf.ThreadPoolExecutor(max_workers=min(32, (os.cpu_count() or 4) + 4)) as ex:
        return dict(zip(names, ex.map(hash_input, names)))


def input_identity(inputs):
    return hashlib.sha256(json.dumps(inputs, sort_keys=True, separators=(',', ':')).encode()).hexdigest()


def git_read(*args):
    return subprocess.check_output(['git', *args], cwd=fp.REPO).decode('utf-8', 'replace').strip()


def git_head():
    return git_read('rev-parse', 'HEAD')


def git_state():
    return dict(commit=git_head(), branch=git_read('branch', '--show-current'),
                status=git_read('status', '--porcelain=v1').splitlines())


def verify_report(path):
    report = json.loads(path.read_text(encoding='utf-8'))
    current = input_identity(input_snapshot())
    valid = (report['status'] == 'PASS' and report['all_passed'] and report['tests']
             and all(test['status'] == 'PASS' for test in report['tests'].values())
             and report['input_identity'] == report['input_identity_after'] == current
             and report['git']['commit'] == git_head())
    print(f'{"PASS" if valid else "REJECTED"}: {path}')
    return 0 if valid else 1


live = set()   # test processes currently running, so an interrupt can stop their trees
live_lock = threading.Lock()


def kill_tree(process):
    if os.name == 'nt':
        try:
            subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True, timeout=15)
        except (OSError, subprocess.TimeoutExpired):
            pass
    else:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    try:
        process.kill()
    except ProcessLookupError:
        pass


def execute(command, *, timeout, **kwargs):
    """Run one test in its own process group; on timeout kill the test and everything it started.

    Stubbed by tests/test_project_harness.py.
    """
    group = {'creationflags': subprocess.CREATE_NEW_PROCESS_GROUP} if os.name == 'nt' else {'start_new_session': True}
    with subprocess.Popen(command, **group, **kwargs) as process:
        with live_lock:
            live.add(process)
        try:
            returncode = process.wait(timeout=timeout)
        except BaseException:
            kill_tree(process)
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                pass
            raise
        finally:
            with live_lock:
                live.discard(process)
    return subprocess.CompletedProcess(command, returncode)


def default_jobs(suite):
    return max(4, (os.cpu_count() or 4) // 2)


HEARTBEAT_SECONDS = 60   # while tests run, list the ones still running this often


def clock(seconds):
    minutes, rest = divmod(round(seconds), 60)
    return f'{minutes}m {rest:02d}s'


def load_durations():
    """Seconds each test took last time, used to start the longest first; {} if unreadable."""
    try:
        data = json.loads((fp.out() / 'test-durations.json').read_text(encoding='utf-8'))
        return {name: float(seconds) for name, seconds in data.items()}
    except (OSError, ValueError, AttributeError, TypeError):
        return {}


def save_durations(history):
    try:
        path = fp.out() / 'test-durations.json'
        path.parent.mkdir(parents=True, exist_ok=True)
        scratch = path.with_name(f'{path.name}.{uuid.uuid4().hex}.tmp')
        scratch.write_text(json.dumps(history, indent=1, sort_keys=True), encoding='utf-8')
        os.replace(scratch, path)
    except OSError:
        pass   # a timing hint is never worth failing a run


def probe(name):
    """None if the requirement is available, else the reason it is not."""
    def found(fn):
        try:
            fn()
            return None
        except fp.Missing as e:
            return str(e)
    if name == 'cxx':
        if os.name == 'nt':
            return 'Host C++ tests require a POSIX toolchain; run them under WSL or on macOS/Linux'
        missing = [c for c in ('clang++', 'c++') if not shutil.which(c)]
        return f'host C++ compiler not on PATH: {", ".join(missing)}' if missing else None
    if name == 'libcxx':
        if sys.platform == 'darwin':
            return None
        if not shutil.which('clang++'):
            return 'clang++ with LLVM libc++ is not on PATH'
        output = fp.out() / 'requirements'
        output.mkdir(parents=True, exist_ok=True)
        result = subprocess.run(['clang++', '-stdlib=libc++', '-x', 'c++', '-', '-o', str(output / 'libcxx-probe')],
                                input='#include <vector>\n#ifndef _LIBCPP_VERSION\n#error LLVM libc++ required\n#endif\nint main(){std::vector<int> v;return v.size();}\n',
                                capture_output=True, text=True)
        return None if result.returncode == 0 else 'LLVM libc++ headers/runtime missing (install libc++-dev and libc++abi-dev)'
    if name == 'lua51':
        env = os.environ.copy()
        if env.get('NORTHLIGHT_LUA_PYTHONPATH'):
            env['PYTHONPATH'] = env['NORTHLIGHT_LUA_PYTHONPATH'] + os.pathsep + env.get('PYTHONPATH', '')
        r = subprocess.run([sys.executable, '-c', 'from lupa.lua51 import LuaRuntime; assert LuaRuntime().eval("_VERSION") == "Lua 5.1"'], env=env, capture_output=True)
        return None if r.returncode == 0 else 'Lua 5.1 test runtime missing (lupa.lua51)'
    if name == 'windows-exe':
        return None if os.name == 'nt' else 'The host cannot execute Windows test programs'
    if name == '32bit':
        return None if os.name == 'nt' else '32-bit Windows tests require Windows'
    if name == 'd3d9':
        if os.name != 'nt':
            return 'D3D9 tests require Windows'
        dll = fp.system_d3d9()
        return None if dll.is_file() else f'System D3D9 DLL not found: {dll}'
    if name == 'duskwood':
        from duskwood_capture import resolve
        return found(resolve)
    if name == 'release-inputs':
        if os.name != 'nt':
            return 'The package live gate needs Windows'
        package = os.environ.get('NORTHLIGHT_RELEASE_PACKAGE')
        stage = os.environ.get('NORTHLIGHT_LIVE_STAGE')
        if not package or not Path(package).is_file() or not stage or not (Path(stage) / 'baseline.json').is_file():
            return 'Set NORTHLIGHT_RELEASE_PACKAGE and NORTHLIGHT_LIVE_STAGE to the ZIP and private stage'
        return None
    if name in ('lldb', 'objdump'):
        return None if shutil.which(name) else f'{name} is not on PATH'
    if name == 'd3dcompiler':
        from scripts.shaders.shader_compiler import DLL
        return None if DLL.is_file() else f'Microsoft d3dcompiler_47.dll is missing: expected {DLL}'
    if name == 'windows-gpu':
        if os.name != 'nt':
            return 'The offscreen D3D9 oracle requires Windows'
        try:
            zig = fp.zig()
        except fp.Missing as e:
            return str(e)
        source = fp.TESTS / 'windows_gpu_probe.cpp'
        output = fp.out() / 'requirements'
        output.mkdir(parents=True, exist_ok=True)
        digest = hashlib.sha256(source.read_bytes() + str(zig).encode()).hexdigest()[:16]
        executable = output / f'windows-gpu-{digest}.exe'
        if not executable.is_file():
            subprocess.run([str(zig), 'c++', '-target', 'x86-windows-gnu', '-O2', '-std=c++17',
                            str(source), '-luser32', '-o', str(executable)], env=fp.zig_env(), check=True)
        result = subprocess.run([str(executable)], capture_output=True, text=True, timeout=30)
        return None if result.returncode == 0 else result.stdout.strip() or 'System D3D9 hidden device unavailable'
    if name == 'vulkan':
        if os.name != 'nt':
            return 'The Vulkan layer tests need Windows'
        import ctypes
        try:
            ctypes.WinDLL('vulkan-1.dll')
        except OSError:
            return 'The Vulkan loader (vulkan-1.dll) is not installed'
    if name in ('vulkan', 'vulkan-headers', 'glslang'):
        import build_vulkan_layer
        try:
            if name in ('vulkan', 'vulkan-headers'):
                build_vulkan_layer.headers(None)
            if name in ('vulkan', 'glslang'):
                build_vulkan_layer.glslang(None)
        except SystemExit as e:
            return str(e)
        return None
    if name == 'ray-query':
        return vulkan_ray_query()
    if name == 'reshade-sdk':
        sdk = Path(os.environ.get('RESHADE_INCLUDE', fp.REPO / '.local/reshade-sdk-6.8.0/include'))
        return None if (sdk / 'reshade.hpp').is_file() else 'ReShade SDK headers not found: set RESHADE_INCLUDE or populate .local/reshade-sdk-6.8.0/include'
    if name in ('world-cache-northrend', 'world-cache-kalimdor'):
        return found(lambda: fp.world_cache(map_name=name.rsplit('-', 1)[1].title()))
    if name == 'patch-d-lamps':
        return patch_d_lamps(fp.client_root())
    if name == 'base':
        base = os.environ.get('BASE')
        return None if base and (Path(base) / 'renderer.cpp').is_file() else \
            'BASE is not set to a pristine older renderer tree (the release gate compares against it)'
    probes = {'client': fp.client_root, 'zig': fp.zig, 'wine': fp.wine_root, 'stormlib': fp.stormlib,
              'archive': fp.archive, 'backups': fp.backups, 'dll': fp.dll,
              'stormlib-src': fp.stormlib_source, 'world-cache': fp.world_cache}
    if name not in probes:
        return f'unknown requirement {name!r}'
    return found(probes[name])


def vulkan_ray_query():
    """None when some Vulkan device offers VK_KHR_ray_query."""
    import ctypes
    from ctypes import byref, c_char, c_char_p, c_uint32, c_void_p
    missing = 'No Vulkan device here supports hardware ray queries (VK_KHR_ray_query)'
    try:
        vk = ctypes.WinDLL('vulkan-1.dll')
    except (AttributeError, OSError):
        return missing

    class InstanceInfo(ctypes.Structure):
        _fields_ = [('type', c_uint32), ('next', c_void_p), ('flags', c_uint32), ('app', c_void_p),
                    ('layers', c_uint32), ('layer_names', c_void_p), ('extensions', c_uint32), ('extension_names', c_void_p)]

    class Extension(ctypes.Structure):
        _fields_ = [('name', c_char * 256), ('version', c_uint32)]

    vk.vkEnumeratePhysicalDevices.argtypes = [c_void_p, c_void_p, c_void_p]
    vk.vkEnumerateDeviceExtensionProperties.argtypes = [c_void_p, c_char_p, c_void_p, c_void_p]
    vk.vkDestroyInstance.argtypes = [c_void_p, c_void_p]
    instance = c_void_p()
    if vk.vkCreateInstance(byref(InstanceInfo(type=1)), None, byref(instance)):
        return missing
    try:
        count = c_uint32()
        vk.vkEnumeratePhysicalDevices(instance, byref(count), None)
        devices = (c_void_p * count.value)()
        vk.vkEnumeratePhysicalDevices(instance, byref(count), devices)
        for device in devices:
            vk.vkEnumerateDeviceExtensionProperties(device, None, byref(count), None)
            extensions = (Extension * count.value)()
            vk.vkEnumerateDeviceExtensionProperties(device, None, byref(count), extensions)
            if any(e.name == b'VK_KHR_ray_query' for e in extensions):
                return None
    finally:
        vk.vkDestroyInstance(instance, None)
    return missing


def patch_d_lamps(client):
    """None when the client's lamp models carry native M2 lights (patch-D.mpq has them, stock does not)."""
    sys.path[:0] = [str(fp.REPO / 'renderer')]
    import struct
    from world_scene_builder import Assets
    models = (r'world\generic\human\passive doodads\lamps\stormwindstreetlamp01.m2',
              r'world\generic\dwarf\passive doodads\lanterns\dwarvenhanginglanternsmall01.m2')
    assets = Assets(client)
    try:
        bare = [m.rsplit(chr(92), 1)[-1] for m in models if struct.unpack_from('<I', assets.read(m), 264)[0] < 1]
    finally:
        assets.close()
    return f'client {client} lacks the patch-D M2 lamp lights ({", ".join(bare)} have none): point NORTHLIGHT_CLIENT at a client with patch-D.mpq' if bare else None


def tags(path):
    """(requires, flags) from the '# northlight-test:' line in the first 30 lines."""
    with path.open(encoding='utf-8', errors='replace') as f:
        head = ''.join(itertools.islice(f, 30))
    m = TAG_LINE.search(head)
    requires, flags = [], set()
    line = m.group(1) if m else ''
    if 'known-fail=' in line:   # the reason runs to the end of the line
        line, reason = line.split('known-fail=', 1)
        flags.add('known-fail')
        known_fail[path.name] = reason.strip()
    for word in line.split('(')[0].split():   # '(...)' is a comment
        if word.startswith('requires='):
            requires += [r for r in word[len('requires='):].split(',') if r]
        else:
            flags.add(word)
    return requires, flags


def all_tests():
    return sorted((p for g in ('test_*.py', 'validate_*.py', 'verify_*.py') for p in fp.test_scripts(g)), key=lambda p: p.name)


def discover(patterns, everything=None):
    everything = all_tests() if everything is None else everything
    if not patterns:
        return [p for p in everything if p.name.startswith('test_')]
    names = [n if n.endswith('.py') or '*' in n else n + '.py' for n in patterns]
    return [p for p in everything if any(fnmatch.fnmatch(p.name, n) or fnmatch.fnmatch(p.stem, n) for n in names)]


def prune_test_runs(current):
    """Keep the newest completed automatic runs for this checkout, even with a shared output root."""
    completed = []
    for folder in current.parent.iterdir():
        if not RUN_ID_RE.fullmatch(folder.name):
            continue
        report = folder / 'results.json'
        try:
            if report.resolve(strict=True) != report or not report.is_file():
                continue
            data = json.loads(report.read_text(encoding='utf-8'))
            if isinstance(data, dict) and data.get('automatic_run') == dict(checkout=str(fp.REPO), id=folder.name):
                completed.append((report.stat().st_mtime_ns, folder))
        except (OSError, ValueError, RuntimeError):
            continue  # In progress, unreadable or concurrently retired.
    for _, folder in sorted(completed, reverse=True)[KEEP_RUNS:]:
        if folder != current:
            shutil.rmtree(folder, ignore_errors=True)


def _path_size(path):
    try:
        if path.is_symlink():
            return 0
        if path.is_file():
            return path.stat().st_size
        if path.is_dir():
            return sum(f.stat().st_size for f in path.rglob('*') if f.is_file() and not f.is_symlink())
    except OSError:
        return 0
    return 0


def _remove_path(path):
    if path.is_symlink() or not path.exists():
        return 0, False
    size = _path_size(path)
    if path.is_dir():
        shutil.rmtree(path, ignore_errors=True)
    else:
        with contextlib.suppress(OSError):
            path.unlink(missing_ok=True)
    return (size, True) if not path.exists() else (0, False)


def cleanup_test_artifacts():
    """Remove transient test artifacts and incomplete runs without deleting results, logs, or reusable caches."""
    removed = 0
    freed = 0

    def drop(path):
        nonlocal removed, freed
        size, ok = _remove_path(path)
        if ok:
            removed += 1
            freed += size

    out_dir = fp.out()
    test_output = out_dir / 'test-output'
    if test_output.is_dir() and not test_output.is_symlink():
        for folder in list(test_output.iterdir()):
            if folder.is_symlink() or not folder.is_dir():
                continue
            has_outcome = (folder / 'results.json').exists() or (folder / 'results.tsv').exists()
            if has_outcome:
                for child in list(folder.iterdir()):
                    if child.name not in RUN_OUTCOME_NAMES:
                        drop(child)
            elif RUN_ID_RE.fullmatch(folder.name):
                drop(folder)

    fixture_cache = fp.fixture_cache_dir()
    if fixture_cache is not None and fixture_cache.is_dir() and not fixture_cache.is_symlink():
        for entry in list(fixture_cache.iterdir()):
            if entry.is_dir() and not entry.is_symlink() and entry.name.startswith(('.tmp-', '.link-')):
                drop(entry)

    if out_dir.is_dir() and not out_dir.is_symlink():
        for name in DIRECT_TEST_ARTIFACT_DIRS:
            candidate = out_dir / name
            if candidate.is_dir() and not candidate.is_symlink():
                drop(candidate)
        for entry in list(out_dir.iterdir()):
            if entry.is_dir() and not entry.is_symlink() and entry.name.startswith(DIRECT_TEST_TEMP_PREFIXES):
                drop(entry)

    return removed, freed


def main(argv=None):
    with contextlib.ExitStack() as cleanup:
        return run_tests(argv, cleanup)


def run_tests(argv, cleanup):
    started = time.perf_counter()
    known_fail.clear()
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('patterns', nargs='*', help='test names or fnmatch patterns (default: regression tests)')
    ap.add_argument('-j', '--jobs', type=int, help='parallel tests (default max(4, cpus/2)); -j 1 runs everything serially; timing tests always run alone')
    ap.add_argument('--suite', help='named test suite from tests/suites.json')
    ap.add_argument('--include-experiments', action='store_true',
                    help='include experimental tests in the default selection (named tests and suites are always explicit)')
    ap.add_argument('--list', action='store_true', help='list the selection without probing tools or running tests')
    ap.add_argument('--strict', action='store_true', help='require PASS for every selected test; no skips or known failures')
    ap.add_argument('--output', type=Path, help='new run directory (must not already exist)')
    ap.add_argument('--discard-passed', action='store_true', help='remove passing test fixtures after the run, keeping logs and reports')
    ap.add_argument('--no-result-cache', action='store_true', help='run even unchanged tests with --discard-passed')
    ap.add_argument('--verify-report', type=Path, help='accept an existing PASS report only if it still matches this tree')
    ap.add_argument('--require', default=os.environ.get('NORTHLIGHT_REQUIRE', ''),
                    help='comma-separated requirements that must be available (FAIL instead of SKIP)')
    ap.add_argument('--record', metavar='VERSION', help='write reports to renderer/records/validation-VERSION')
    ap.add_argument('--timeout', type=int, default=1800, help='per-test timeout in seconds')
    ap.add_argument('--no-nice', action='store_true', help='do not lower the CPU priority')
    ap.add_argument('--agent', action='store_true', help='compact output for AI agents: suppress progress noise, print only non-passing tests and summary')
    ap.add_argument('--heartbeat', action='store_true', help='show progress once a minute even in --agent mode')
    ap.add_argument('--update-discovery', action='store_true', help=f'rewrite {DISCOVERY.relative_to(fp.REPO)}')
    ap.add_argument('--cleanup', action='store_true',
                    help='delete transient test artifacts and incomplete runs, keeping results, logs, and reusable caches')
    args = ap.parse_args(argv)
    if args.cleanup and (args.patterns or args.suite or args.include_experiments or args.list or args.strict
                         or args.output or args.record or args.discard_passed or args.no_result_cache
                         or args.verify_report or args.update_discovery):
        ap.error('--cleanup is a separate maintenance operation.')
    if args.suite and args.patterns:
        ap.error('Choose a suite or test patterns, not both.')
    if args.verify_report and (args.include_experiments or args.suite or args.patterns or args.list or args.update_discovery or args.output or args.record or args.discard_passed):
        ap.error('--verify-report is a separate read-only operation.')
    if args.record and args.output:
        ap.error('Choose --record or --output, not both.')
    if args.record and args.discard_passed:
        ap.error('--record keeps all test artifacts. Omit --discard-passed.')
    if args.update_discovery and (args.patterns or args.suite):
        ap.error('--update-discovery inventories the whole suite; do not combine it with a selection.')
    if args.jobs is not None and args.jobs < 1 or args.timeout < 1:
        ap.error('--jobs and --timeout must be positive.')
    if args.record and not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9_.-]*', args.record):
        ap.error('--record must be a version name, not a path.')
    if args.cleanup:
        removed, freed = cleanup_test_artifacts()
        if removed:
            noun = 'item' if removed == 1 else 'items'
            print(f'Cleaned up {removed} {noun} ({freed / (1024 * 1024):.1f} MiB); kept test results, logs, and reusable caches.')
        else:
            print('Nothing to clean up; kept test results, logs, and reusable caches.')
        return 0

    quiet = bool(args.list or args.verify_report or args.update_discovery or args.agent)   # suppress setup step chatter

    def step(label):
        """Announce a setup step on one line; the returned function ends the line with its duration."""
        if quiet:
            return lambda note='': None
        print(f'{label}...', end='', flush=True)
        begun = time.perf_counter()
        return lambda note='': print(f' {note + " " if note else ""}({time.perf_counter() - begun:.1f}s)', flush=True)

    done = step('Checking repository layout')
    files = check_layout.git_files()
    problems = check_layout.check(files)
    done('failed' if problems else '')
    if problems:
        print('\n'.join(['check_layout failed:', *problems]), file=sys.stderr)
        return 2
    if args.verify_report:
        try:
            return verify_report(args.verify_report)
        except (OSError, ValueError, KeyError, TypeError) as e:
            ap.error(f'Invalid report: {e}')
    everything = all_tests()
    paths_by_name = {p.name: p for p in everything}
    names = [t.name for t in discover([], everything)]
    if args.update_discovery:
        DISCOVERY.write_bytes(''.join(n + '\n' for n in names).encode('utf-8'))
        print(f'Updated {DISCOVERY.name}: {len(names)} tests; nothing executed.')
        return 0
    listed = DISCOVERY.read_text().split() if DISCOVERY.is_file() else []
    if names != listed:
        print(f'Discovered tests differ from {DISCOVERY.name}: '
              f'new {sorted(set(names) - set(listed))}, missing {sorted(set(listed) - set(names))}. '
              'Run --update-discovery if intended.', file=sys.stderr)
        return 2
    try:
        definitions = suites()
        for name, suite in definitions.items():
            missing = set(suite['tests']) - set(names)
            if missing:
                raise ValueError(f'Suite {name}: missing tests {sorted(missing)}')
        if args.suite and args.suite not in definitions:
            raise ValueError(f'Unknown suite {args.suite!r}; choose {", ".join(definitions)}')
    except (OSError, ValueError, KeyError, TypeError) as e:
        ap.error(str(e))
    patterns = definitions[args.suite]['tests'] if args.suite else args.patterns
    for pattern in patterns:
        if not discover([pattern], everything):
            ap.error(f'No tests match {pattern!r}.')
    tests = discover(patterns, everything)
    info = {t: tags(t) for t in tests}
    excluded_experiments = []
    if not patterns and not args.include_experiments:
        excluded_experiments = [t.name for t in tests if 'experiment' in info[t][1]]
        tests = [t for t in tests if 'experiment' not in info[t][1]]
    if not tests:
        print('No tests match.', file=sys.stderr)
        return 2
    if args.list:
        for t in tests:
            requires, flags = info[t]
            print(f'{t.name}\trequires={",".join(requires) or "none"}\t{" ".join(sorted(flags))}')
        return 0

    required = {r for r in args.require.split(',') if r}
    if 'world-cache' in required:
        required.update(('world-cache-northrend', 'world-cache-kalimdor'))
    run_id = time.strftime('%Y%m%d-%H%M%S') + '-' + uuid.uuid4().hex[:8]
    out_root = (fp.RECORDS / f'validation-{args.record}' / run_id if args.record else
                fp.protect_output(args.output.resolve()) if args.output else fp.out() / 'test-output' / run_id)
    out_root = out_root.resolve()
    if not args.record and fp.REPO in out_root.parents and not any(
            allowed == out_root or allowed in out_root.parents for allowed in
            (fp.out().resolve(), fp.REPO / 'out', fp.REPO / '.local')):
        ap.error('Run output belongs under the configured output root, out/, .local/, or outside the checkout.')
    try:
        out_root.mkdir(parents=True, exist_ok=False)
    except FileExistsError:
        ap.error(f'Run directory already exists: {out_root}; choose a new path.')
    fixture_cache = fp.fixture_cache_dir()
    if fixture_cache is not None and args.strict:
        fixture_cache = out_root / 'fixture-cache'   # a gate is a cold build
        cleanup.callback(shutil.rmtree, fixture_cache, ignore_errors=True)
    elif fixture_cache is not None and any(r in ('zig', 'cxx') for t in tests for r in info[t][0]):
        done = step('Pruning the fixture cache')
        with contextlib.suppress(OSError):
            fp.prune_fixture_cache()
        done()
    prefix = [] if args.no_nice or not shutil.which('nice') else ['nice', '-n', '15']
    done = step(f'Hashing {len(set(files))} input files')
    before = input_snapshot(files)
    # Share names only. The final snapshot and report verification must still
    # list and hash the checkout afresh, including new files and deletions.
    inventory = out_root / '.input-files.json'
    present = [name for name, digest in before.items() if digest is not None]
    inventory.write_text(json.dumps(dict(root=str(fp.REPO), files=present)), encoding='utf-8')
    cleanup.callback(inventory.unlink, missing_ok=True)
    # A CMake fixture can retain its build tree only across identical developer runs.
    cache_inputs = input_identity(before) if not args.strict and fixture_cache is not None else None
    git_before = git_state()
    done()

    def safe_probe(requirement):
        begun = time.perf_counter()
        try:
            why = probe(requirement)
        except (fp.Missing, OSError, subprocess.SubprocessError) as e:
            why = f'prerequisite probe failed: {e}'
        if not args.agent:
            print(f'  {requirement}: {"unavailable: " + why if why else "available"} ({time.perf_counter() - begun:.1f}s)', flush=True)
        return why
    wanted = list(dict.fromkeys(r for t in tests for r in info[t][0]))
    if wanted and not args.agent:
        print(f'Checking requirements: {", ".join(wanted)}', flush=True)
    with cf.ThreadPoolExecutor(max_workers=max(1, len(wanted))) as ex:
        probes = dict(zip(wanted, ex.map(safe_probe, wanted)))
    verified_zig = str(fp.zig(required=False)) if ('zig' in probes and not probes['zig'] and fp.zig(required=False)) else None
    plan, results = [], {}
    for t in tests:
        requires, flags = info[t]
        missing = [(r, probes[r]) for r in requires]
        missing = [(r, why) for r, why in missing if why]
        if 'manual' in flags and not patterns:
            results[t.name] = ('SKIP', 0.0, 'manual: run it by name')
        elif missing:
            status = 'FAIL' if any(r in required for r, _ in missing) else 'SKIP'
            results[t.name] = (status, 0.0, '; '.join(f'requires {r}: {why}' for r, why in missing))
        else:
            plan.append((t, flags))

    builds = {}   # test name -> compile seconds and fixture cache hits/misses, from fixture-builds.jsonl
    builds_lock = threading.Lock()
    reuse = args.discard_passed and not (args.output or args.record or args.strict or args.no_result_cache)
    cache = result_cache.Inputs(before) if reuse else None
    pending = {}  # Publish successful results only after the final checkout check.

    def note_builds(name, folder):
        try:
            records = [json.loads(line) for line in (folder / 'fixture-builds.jsonl').read_text(encoding='utf-8').splitlines()]
        except (OSError, ValueError):
            return
        with builds_lock:
            total = builds.setdefault(name, dict(build_seconds=0.0, fixture_cache_hits=0, fixture_cache_misses=0))
            total['build_seconds'] = round(total['build_seconds'] + sum(r['seconds'] for r in records), 2)
            total['fixture_cache_hits'] += sum(r['hits'] for r in records)
            total['fixture_cache_misses'] += sum(r['misses'] for r in records)

    running = {}   # test (or '<test> (build)') -> start time; guarded by builds_lock
    stop_heartbeat = threading.Event()

    def heartbeat():
        """Until the last result, every HEARTBEAT_SECONDS name the tests still running, longest first."""
        while not stop_heartbeat.wait(HEARTBEAT_SECONDS):
            now = time.perf_counter()
            with builds_lock:
                busy = sorted(running.items(), key=lambda item: item[1])
            if busy and args.agent:
                name, since = busy[0]
                print(f'{len(results) - not_run}/{len(plan)} finished, {len(busy)} running, '
                      f'oldest {name} ({clock(now - since)})', file=sys.stderr, flush=True)
            elif busy:
                print(f'... still running after {clock(now - started)}: '
                      + ', '.join(f'{name} ({clock(now - since)})' for name, since in busy), flush=True)

    # Shared builds run once in the same pool, before their consumers. Each
    # invocation has a fresh output root, so no build survives into the next.
    shared_builds = {}

    def shared_builder(flags):
        return next((fp.TESTS / f.split('=', 1)[1] for f in flags if f.startswith('shared-build=')), None)

    def run(item, build_only=False):
        """One test; with build_only just its fixture builds (NORTHLIGHT_TEST_BUILD_ONLY), in a folder of their own."""
        t, flags = item
        folder = out_root / '.build' / t.stem if build_only else out_root / t.stem
        env = dict(os.environ, NORTHLIGHT_TEST_OUTPUT_DIR=str(folder), PYTHONIOENCODING='utf-8',
                   NORTHLIGHT_TEST_INVENTORY=str(inventory))
        if verified_zig:
            env['NORTHLIGHT_ZIG'] = verified_zig
            env['NORTHLIGHT_ZIG_VERIFIED'] = fp.ZIG_VERSION
        # Pin the cache for children even when a test changes NORTHLIGHT_OUT.
        env['NORTHLIGHT_FIXTURE_CACHE'] = str(fixture_cache) if fixture_cache is not None else '0'
        env.pop('NORTHLIGHT_TEST_CACHE_INPUTS', None)
        if cache_inputs:
            env['NORTHLIGHT_TEST_CACHE_INPUTS'] = cache_inputs
        env.pop('NORTHLIGHT_TEST_SHARED_BUILD', None)
        if builder := shared_builder(flags):
            _, (status, seconds, note) = shared_builds[builder].result()
            if status != 'PASS':
                return t.name, (status, seconds, f'Shared build failed ({out_root / "logs" / (builder.stem + ".log")}): {note}')
            env['NORTHLIGHT_TEST_SHARED_BUILD'] = str(out_root / builder.stem)
        env.pop('NORTHLIGHT_TEST_COMPILE_JOBS', None)
        if build_only or 'timing' not in flags:
            env['NORTHLIGHT_TEST_COMPILE_JOBS'] = str(compile_jobs)
        env.pop('NORTHLIGHT_TEST_BUILD_ONLY', None)
        if build_only:
            env['NORTHLIGHT_TEST_BUILD_ONLY'] = '1'
        start = time.perf_counter()
        label = t.name + (' (build)' if build_only else '')
        with builds_lock:
            running[label] = start
        log = out_root / 'logs' / (t.stem + ('.build' if build_only else '') + '.log')
        digest = None
        if cache and not build_only and t in info and flags <= {'slow'}:
            digest = cache.key(t, info[t][0])
            if digest and result_cache.hit(t.name, digest):
                with builds_lock:
                    running.pop(label, None)
                return t.name, ('CACHED', time.perf_counter() - start, digest)
        log.parent.mkdir(parents=True, exist_ok=True)
        with log.open('xb') as output:
            try:
                with tempfile.TemporaryDirectory(dir=out_root, prefix='.work-') as scratch:
                    env.update(TEMP=scratch, TMP=scratch, TMPDIR=scratch)
                    r = execute(prefix + [sys.executable, '-u', str(t)], cwd=fp.TESTS, env=env,
                                       stdout=output, stderr=subprocess.STDOUT, timeout=args.timeout)
                status = 'PASS' if r.returncode == 0 else 'FAIL'
                if digest and status == 'PASS' and not result_cache.skipped_cases(log) and result_cache.complete(t, folder):
                    with builds_lock:
                        pending[t.name] = digest
            except subprocess.TimeoutExpired:
                status = 'TIMEOUT'
                output.write(b'\nTest timed out.\n')
            except Exception as e:   # one broken test must not cancel the rest of the run
                status = 'FAIL'
                output.write((f'{type(e).__name__}: {e}\n').encode('utf-8', errors='replace'))
            finally:
                with builds_lock:
                    running.pop(label, None)
        note_builds(t.name, folder)
        if build_only and status == 'PASS':
            shutil.rmtree(folder, ignore_errors=True)   # the objects are cached; the exe is relinked by the real run
        elif 'known-fail' in flags and status != 'TIMEOUT':
            status = {'FAIL': 'XFAIL', 'PASS': 'XPASS'}[status]   # XPASS: remove the tag
        last = ''
        if status not in ('PASS', 'XPASS'):
            with log.open('rb') as output:
                output.seek(max(0, log.stat().st_size - 4096))
                tail = output.read().decode('utf-8', errors='replace').strip().splitlines()
            if tail:
                last = tail[-1]
        if status in ('XFAIL', 'XPASS'):
            last = f'known-fail: {known_fail.get(t.name, "")} | {last}' if status == 'XFAIL' else 'passes now: remove known-fail'
        return t.name, (status, time.perf_counter() - start, last[:300])

    # Only the measurement of a timing test runs alone; device tests share the pool (-j 1 makes everything
    # serial). Its compiles do not need the machine to themselves: a `timing prebuild` test is run first in
    # the pool with NORTHLIGHT_TEST_BUILD_ONLY=1 (it builds its fixtures through fp.build_fixture and stops
    # at fp.build_only_done()), and the serial run then finds every object cached. Needs the fixture cache.
    def exclusive(item):
        return 'timing' in item[1]
    history = load_durations()
    serial = [i for i in plan if exclusive(i)]
    prebuild = [i for i in serial if 'prebuild' in i[1]] if fixture_cache is not None else []
    # A newly split build has a whole-test duration until its first build sample.
    def priority(entry):
        (script, flags), build_only = entry
        cost = history.get(script.name, 1e9 if 'slow' in flags else 0.0)
        if build_only:
            cost = history.get(script.name + '#build', cost)
        return -cost, script.name

    pool = [(i, False) for i in plan if not exclusive(i)] + [(i, True) for i in prebuild]
    pool.sort(key=priority)
    not_run = len(results)

    def completed_jobs(executor):
        # Keep the duration order among ready jobs. A consumer waiting for a
        # shared build must not occupy a worker that could run another test.
        waiting = {future: [] for future in shared_builds.values()}
        ready = []
        for index, ((_, flags), _) in enumerate(pool):
            if builder := shared_builder(flags):
                waiting[shared_builds[builder]].append(index)
            else:
                ready.append(index)  # already in priority order
        active = dict.fromkeys(waiting)  # shared builders have no test result
        owners = {}
        while active or ready:
            while ready and len(active) < jobs:
                index = heapq.heappop(ready)
                item, build_only = pool[index]
                # Some GPU tests take the same nonblocking OS mutex. Queue
                # competitors behind its owner without occupying a worker.
                mutexes = [flag for flag in item[1] if flag.startswith('mutex=')]
                owner = next((owners[m] for m in mutexes if m in owners), None)
                if owner is not None:
                    waiting.setdefault(owner, []).append(index)
                    continue
                future = executor.submit(run, item, build_only)
                active[future] = (build_only, mutexes)
                for mutex in mutexes:
                    owners[mutex] = future
            done, _ = cf.wait(active, return_when=cf.FIRST_COMPLETED)
            for future in done:
                for index in waiting.pop(future, ()):
                    heapq.heappush(ready, index)
                job = active.pop(future)
                if job is not None:
                    build_only, mutexes = job
                    for mutex in mutexes:
                        del owners[mutex]
                    yield future.result(), build_only

    def record_result(name, res):
        results[name] = res
        if not args.agent:
            print(f'{res[0]:7} {name} ({len(results) - not_run}/{len(plan)})', flush=True)

    if not args.agent:
        print(f'{len(plan)} to run ({len(serial)} timing tests serially at the end), '
              f'{len(results)} not run; logs in {out_root.relative_to(fp.REPO) if fp.REPO in out_root.parents else out_root}', flush=True)
    jobs = args.jobs or default_jobs(args.suite)
    # A fixture can start a compiler per source. Split capacity among
    # concurrent scripts, keeping small builds parallel on busy hosts.
    concurrent = max(1, min(jobs, len(pool)))
    compile_jobs = max(2, (os.cpu_count() or 2) // concurrent)
    build_seconds = {}
    if not args.agent or args.heartbeat:
        threading.Thread(target=heartbeat, daemon=True).start()
    pool_started = time.perf_counter()
    with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
        try:
            # Submit builders first so a single worker can also run the suite.
            for _, flags in plan:
                builder = shared_builder(flags)
                if builder and builder not in shared_builds:
                    shared_builds[builder] = ex.submit(run, (builder, set()))
            for (name, res), build_only in completed_jobs(ex):
                if build_only:
                    build_seconds[name + '#build'] = round(res[1], 2)
                    if res[0] == 'PASS':
                        if not args.agent:
                            print(f'BUILT   {name}', flush=True)
                        continue
                record_result(name, res)   # a failed build ends that test: no serial run
        except KeyboardInterrupt:
            ex.shutdown(wait=False, cancel_futures=True)
            with live_lock:
                processes = list(live)
            for process in processes:
                kill_tree(process)
            raise
    serial_started = time.perf_counter()
    for item in serial:
        if item[0].name in results:
            continue
        name, res = run(item)
        record_result(name, res)
    serial_finished = time.perf_counter()
    stop_heartbeat.set()

    samples = {t.name: round(results[t.name][1], 2) for t, _ in plan if results[t.name][0] != 'CACHED'}
    save_durations({**history, **build_seconds, **samples})
    out_root.mkdir(parents=True, exist_ok=True)
    with open(out_root / 'results.tsv', 'w', encoding='utf-8') as f:
        for name in sorted(results):
            status, seconds, note = results[name]
            f.write(f'{name}\t{status}\t{seconds:.0f}\t{note}\n')
    counts = {s: sum(1 for v in results.values() if v[0] == s) for s in ('PASS', 'FAIL', 'TIMEOUT', 'SKIP', 'XFAIL', 'XPASS')}
    cached = sum(v[0] == 'CACHED' for v in results.values())
    if cached:
        counts['CACHED'] = cached
    if pending:
        # Re-read external dependencies once, before the final source and Git checks.
        final = result_cache.Inputs(before)
        for name in list(pending):
            script = paths_by_name[name]
            if final.key(script, info[script][0]) != pending[name]:
                del pending[name]
    after = input_snapshot()
    git_after = git_state()
    # A missing tracked file hashes to None. Removing it from the index
    # altogether must also invalidate the run.
    changed = sorted(name for name in before.keys() | after.keys()
                     if name not in before or name not in after or before[name] != after[name])
    stale = bool(changed or git_before['commit'] != git_after['commit'])
    for name, (status, _, _) in results.items():
        if status in ('FAIL', 'TIMEOUT'):
            result_cache.invalidate(name)  # A fresh failure supersedes any previous success.
    if not stale:
        for name, digest in pending.items():
            result_cache.remember(name, digest)
    incomplete = any(v[0] not in ('PASS', 'CACHED') for v in results.values())
    failed = bool(counts['FAIL'] or counts['TIMEOUT'])
    overall = 'CACHED' if cached else 'PASS'
    if stale or failed or incomplete:
        overall = 'STALE' if stale else 'FAIL' if failed else 'INCOMPLETE'
    exit_code = int(stale or failed or (args.strict and incomplete))
    seconds = round(time.perf_counter() - started, 2)   # wall time of the whole run
    report = dict(schema_version=1, suite=args.suite, patterns=patterns, strict=args.strict, seconds=seconds,
                  excluded_experiments=excluded_experiments,
                  scope=definitions[args.suite]['description'] if args.suite else 'Selected repository tests; not a live-game performance measurement.',
                  phase_seconds=dict(parallel=round(serial_started - pool_started, 2),
                                     serial=round(serial_finished - serial_started, 2)),
                  status=overall, all_passed=overall == 'PASS', exit_code=exit_code,
                  environment=dict(python=sys.version, executable=sys.executable, platform=sys.platform),
                  git=git_before, git_after=git_after, input_identity=input_identity(before),
                  input_identity_after=input_identity(after), inputs=before, changed_inputs=changed,
                  requirements=probes, counts=counts, tests={
                      name: dict(status=result[0], seconds=result[1], note=result[2],
                                 **builds.get(name, dict(build_seconds=0.0, fixture_cache_hits=0, fixture_cache_misses=0)),
                                 command=prefix + [sys.executable, '-u', str(paths_by_name[name])] if (out_root / 'logs' / (Path(name).stem + '.log')).is_file() else None)
                      for name, result in sorted(results.items())})
    if args.discard_passed:
        disposable = set(shared_builds)
        for test, flags in plan:
            if results[test.name][0] == 'PASS':
                disposable.add(test)
            else:
                disposable.discard(shared_builder(flags))
        for script in disposable:
            folder = out_root / script.stem
            if folder.parent == out_root and folder.name not in ('.', '..'):
                shutil.rmtree(folder, ignore_errors=True)
    if not args.output and not args.record:
        report['automatic_run'] = dict(checkout=str(fp.REPO), id=run_id)
    (out_root / 'results.json').write_text(json.dumps(report, indent=2) + '\n', encoding='utf-8')
    if 'automatic_run' in report:
        with contextlib.suppress(OSError):
            prune_test_runs(out_root)
    def display_path(path):
        return path.relative_to(fp.REPO) if fp.REPO in path.parents else path

    def test_log(name):
        stem = Path(name).stem
        for suffix in ('.log', '.build.log'):
            candidate = out_root / 'logs' / (stem + suffix)
            if candidate.is_file():
                return display_path(candidate)
        return None

    for name in sorted(results):
        status, _, note = results[name]
        if status not in ('PASS', 'CACHED'):
            log_suffix = ''
            if args.agent and status in ('FAIL', 'TIMEOUT'):
                log_path = test_log(name)
                if log_path is not None:
                    log_suffix = f' (log: {log_path})'
            print(f'{status:7} {name}: {note}{log_suffix}')
    if args.agent:
        summary = ' '.join(f'{k}={v}' for k, v in counts.items() if v)
        print(f'{overall}: {summary} in {clock(seconds)} ({display_path(out_root / "results.json")})'
              + (f'; inputs changed: {changed}' if stale else ''))
    else:
        print(' '.join(f'{k}={v}' for k, v in counts.items()) + f' in {clock(seconds)}  ({out_root / "results.tsv"})')
        print(f'{overall}: {out_root / "results.json"}' + (f'; inputs changed: {changed}' if stale else ''))
    return exit_code


if __name__ == '__main__':
    sys.exit(main())
