"""Local PASS reuse for audited tests. Missing inputs or cache errors mean a real run."""
import hashlib
import importlib.util
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import threading
import uuid
from fnmatch import fnmatchcase
from pathlib import Path

import client_archives
import northlight_paths as fp


MANIFEST = 'tests/result-cache.json'
COMMON = ('northlight_paths.py', 'scripts/run_tests.py', 'scripts/runner_result_cache.py')


def file_digest(path):
    digest = hashlib.sha256()
    with path.open('rb') as stream:
        before = os.fstat(stream.fileno())
        for block in iter(lambda: stream.read(4 * 1024 * 1024), b''):
            digest.update(block)
    after = path.stat()
    if (before.st_ino, before.st_size, before.st_mtime_ns) != (after.st_ino, after.st_size, after.st_mtime_ns):
        raise OSError(f'Input changed while hashing {path}')
    return digest.hexdigest()


def archive_inputs(content, *, art=False):
    """Fingerprint lookup order and bytes. Only the art builder omits patch-Z."""
    client = fp.client_root()
    if not client.is_absolute():
        raise ValueError('Relative client directory')
    locale = client_archives.detect_locale(client)
    views = {view: client_archives.chain(client, view, locale, without='z' if art else '')
             for view in ('stock', 'all')}
    if not all(views.values()):
        raise ValueError('Missing client archives')
    paths = dict.fromkeys(path for chain in views.values() for path in chain)
    if art:
        cache = client / 'world-cache'
        for area in ('Azeroth', 'Kalimdor'):
            paths.update(dict.fromkeys((cache / 'fog' / area).glob('*.frf')))
        optional = [cache / 'lights/world-emitters-v1.json', client / 'Cache/WDB' / locale / 'creaturecache.wdb']
        paths.update(dict.fromkeys(p for p in optional if p.exists()))
    else:
        # The archive order regression also enumerates legacy and inactive files.
        from mpq import Archive
        data = client_archives.data_dir(client)
        for folder in (data, *(p for p in data.iterdir() if p.is_dir())):
            paths.update(dict.fromkeys(p for p in folder.iterdir() if p.suffix.lower() == '.mpq' and p.is_file()))
        for path in paths:
            # Assets can silently omit an unreadable custom archive.
            with Archive(path):
                pass
    return dict(client=str(client), locale=locale,
                views={view: client_archives.fingerprint(chain, client) for view, chain in views.items()},
                contents={str(path): content(path) for path in paths})


def selected(pattern, name):
    if pattern == '**':
        return True
    if pattern.endswith('/'):
        return name.startswith(pattern)
    return name.count('/') == pattern.count('/') and fnmatchcase(name, pattern)


def rules(inputs):
    manifest = (fp.REPO / MANIFEST).read_bytes()
    if hashlib.sha256(manifest).hexdigest() != inputs.get(MANIFEST):
        return {}
    result = {}
    for group in json.loads(manifest):
        if (set(group) - {'inputs', 'requires', 'external', 'tests'}
                or not all(isinstance(v, list) and all(isinstance(i, str) for i in v) for v in group.values())):
            raise ValueError('Invalid cache group')
        for name in group['tests']:
            if name in result:
                raise ValueError(f'Duplicate result cache rule for {name}')
            result[name] = (set(group.get('requires', [])), tuple(group['inputs']), tuple(group.get('external', [])))
    return result


def digest_json(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


class Inputs:
    """Share fingerprints across workers for one snapshot only."""

    def __init__(self, inputs):
        self.inputs = inputs
        self.lock = threading.Lock()
        self.locks = {}
        self.values = {}
        try:
            self.rules = rules(inputs)
        except (OSError, ValueError, TypeError, KeyError, AttributeError):
            self.rules = {}  # Missing or malformed manifest forces execution.

    def once(self, token, compute):
        # Slow client I/O must not block workers fingerprinting unrelated inputs.
        with self.lock:
            lock = self.locks.setdefault(token, threading.Lock())
        with lock:
            if token not in self.values:
                self.values[token] = None  # Do not keep retrying a broken input.
                self.values[token] = compute()
            if self.values[token] is None:
                raise ValueError('Unavailable cache input')
            return self.values[token]

    def group_digest(self, patterns):
        names = set(COMMON)
        for pattern in patterns:
            matches = {name for name in self.inputs if selected(pattern, name)}
            if not matches:
                raise ValueError(f'No inputs match {pattern}')
            names.update(matches)
        sources = {name: self.inputs[name] for name in names}
        if not all(sources.values()):
            raise ValueError('Missing source input')
        return digest_json(sources)

    def content(self, path):
        if not path.is_absolute():
            raise ValueError('Test working directories may resolve relative paths differently')
        return self.once(path, lambda: file_digest(path))

    def tree(self, root, *, allow_empty=False):
        if not root.is_dir():
            raise ValueError('Missing input directory')
        files = {str(p): self.content(p) for p in root.rglob('*') if p.is_file() and '__pycache__' not in p.parts}
        if not files and not allow_empty:
            raise ValueError('Empty input directory')
        return digest_json(files)

    def host_compiler(self):
        """Hash the Linux host toolchain, including its actual include search paths."""
        if sys.platform != 'linux' or os.environ.get('CXX'):
            raise ValueError('Untracked host toolchain')
        paths = {Path(shutil.which(name) or '') for name in ('clang++', 'c++', 'as', 'ld')}
        roots = set()
        for name in ('clang++', 'c++'):
            def query(*args):
                return subprocess.check_output([name, *args], input=b'', stderr=subprocess.STDOUT,
                                               env=dict(os.environ, LC_ALL='C'), timeout=15).decode().strip()
            listing = query('-x', 'c++', '-E', '-v', '-')
            start = '#include <...> search starts here:'
            if start not in listing or 'End of search list.' not in listing:
                raise ValueError('Unknown include search paths')
            includes = listing.split(start, 1)[1].split('End of search list.', 1)[0].splitlines()
            roots.update(Path(p.strip()).resolve() for p in includes if p.strip())
            for lib in ('libstdc++.so', 'libgcc_s.so.1', 'libc.so.6', 'libasan.so', 'libubsan.so'):
                path = Path(query('-print-file-name=' + lib))
                if path.is_absolute():
                    paths.add(path)
        clang = Path(subprocess.check_output(['clang++', '-print-resource-dir'], timeout=10).decode().strip())
        roots.add(clang)
        frontend = Path(subprocess.check_output(['c++', '-print-prog-name=cc1plus'], timeout=10).decode().strip())
        if frontend.is_absolute():
            paths.add(frontend)
        return ({str(p): self.content(p) for p in paths},
                {str(p): self.tree(p, allow_empty=True) for p in roots if not roots.intersection(p.parents)})

    def external(self, name):
        if name == 'cxx':
            return self.host_compiler()
        if name == 'include-paths':
            # Bare-name includes also search ignored files in production directories.
            roots = [*fp.SRC_DIRS, fp.TESTS]
            extra = {str(p): self.content(p) for root in roots for p in root.iterdir()
                     if p.relative_to(fp.REPO).as_posix() not in self.inputs and p.is_file()}
            return [str(p) for p in roots], extra
        if name in ('zig', 'stormlib', 'dll'):
            path = getattr(fp, name)()
            return str(path), self.content(path)
        if name.startswith('disk:'):
            # These source scanners can see ignored files as well as tracked ones.
            root = fp.REPO / name.split(':', 1)[1]
            contents = {}
            for path in root.rglob('*'):
                if not path.is_file() or (path.parent.name == '__pycache__' and path.suffix == '.pyc'):
                    continue
                relative = path.relative_to(fp.REPO).as_posix()
                contents[relative] = self.inputs.get(relative) or self.content(path)
            return digest_json(contents)
        if name == 'capture':
            path = fp.setting('r1_capture')
            if not path:
                return 'no optional capture'
            root = Path(path).expanduser()
            names = ['constants.f32', 'light.fgr', 'baseline.fgr', 'distance.fgr', 'scene.fgr', 'normals.fgr']
            return {str(root / n): self.content(root / ('capture-1-' + n)) for n in names}
        if name == 'missing-atmosphere':
            if (fp.TESTS / 'missing-forever-atmosphere.bin').exists():
                raise ValueError('Negative fixture exists')
            return 'absent'
        if name.startswith('client:'):
            path = fp.client_root() / name.split(':', 1)[1]
            return str(path), self.tree(path) if path.is_dir() else self.content(path)
        if name.startswith('unless:'):
            if os.environ.get(name.split(':', 1)[1]):
                raise ValueError('Non-default test inputs')
            return 'default'
        if name == 'migration':
            client = Path(os.environ.get('NORTHLIGHT_LIVE_CLIENT') or fp.client_root())
            files = ['wow.exe', 'd3d9.dll', 'dlls.txt', 'libDllLdr.dll', 'DivxDecoder.dll', 'DivxDecoder.dll.bak']
            return {str(client / f): self.content(client / f) for f in files if (client / f).is_file()}
        if name == 'shader-corpus':
            path = fp.shader_corpus()
            return (str(path), self.content(path)) if path is not None else 'absent'
        if name == 'zig-headers':
            return self.tree(fp.windows_headers())
        if name == 'windows-headers':
            return self.content(fp.windows_headers() / 'd3d9.h')
        if name.startswith('package:'):
            module = name.split(':', 1)[1]
            spec = importlib.util.find_spec(module)
            if not spec or not spec.origin:
                raise ValueError(f'Missing Python module {module}')
            package = Path(spec.origin).parent
            native = package.with_suffix('.libs')
            return self.tree(package), self.tree(native) if native.is_dir() else None
        if name.startswith('git:'):
            revision = name.split(':', 1)[1]
            if not re.fullmatch(r'(?:HEAD|[0-9a-f]{7,40})(?::[a-zA-Z0-9_./-]+)?', revision):
                raise ValueError('Expected a revision identifier')
            if ':' not in revision:
                revision += '^{commit}'
            return subprocess.check_output(['git', 'rev-parse', '--verify', revision],
                                           cwd=fp.REPO, stderr=subprocess.DEVNULL, timeout=10).decode().strip()
        if name in ('archives', 'art'):
            return digest_json(archive_inputs(self.content, art=name == 'art'))
        if name == 'vulkan-headers':
            import build_vulkan_layer
            return self.tree(build_vulkan_layer.headers(None))
        if name == 'glslang':
            import build_vulkan_layer
            compiler = build_vulkan_layer.glslang(None)
            return str(compiler), self.content(compiler)
        raise ValueError(f'Unknown external input: {name}')

    def key(self, script, requires):
        if sys.flags.optimize or script.name not in self.rules:
            return None
        try:
            expected, patterns, extra = self.rules[script.name]
            driver = script.relative_to(fp.REPO).as_posix()
            if not self.inputs.get(driver) or set(requires) != expected:
                return None
            overrides = ('CPATH', 'CPLUS_INCLUDE_PATH', 'C_INCLUDE_PATH', 'ZIG_LIB_DIR', 'GCC_EXEC_PREFIX',
                         'COMPILER_PATH', 'LIBRARY_PATH', 'LD_PRELOAD')
            if expected.intersection({'zig', 'cxx'}) and any(os.environ.get(k) for k in overrides):
                return None
            if 'zig' in expected and 'cxx' not in expected and sys.platform != 'win32':
                return None  # Several drivers switch to host C++ compilers on POSIX.
            if 'windows-gpu' in expected and script.name != 'test_dxvk_engine_name.py':
                return None  # The ABI fixture uses fake Vulkan calls.
            if expected.intersection({'client', 'world-cache'}) and not extra:
                return None
            resources = (expected - {'windows-exe', 'windows-gpu', 'client', 'world-cache'}) | set(extra)
            if expected.intersection({'zig', 'cxx'}):
                resources.add('include-paths')
            if 'archives' in resources:
                resources.add('stormlib')
            external = {name: self.once(name, lambda: self.external(name)) for name in sorted(resources)}
            group = self.once(patterns, lambda: self.group_digest(patterns))
            env = {k: v for k, v in os.environ.items() if k.startswith(('PYTHON', 'ZIG_', 'NORTHLIGHT_', 'VULKAN_', 'ASAN_', 'UBSAN_', 'LSAN_'))
                   or k in ('PATH', 'CPATH', 'CPLUS_INCLUDE_PATH', 'LANG', 'LC_ALL', 'LD_LIBRARY_PATH')}
            arch = self.once('test_arch', fp.test_arch) if 'zig' in expected else None
            config = self.content(fp.LOCAL_INI) if fp.LOCAL_INI.is_file() else None
            return digest_json([driver, self.inputs[driver], group, external, arch, config, str(fp.REPO),
                                sys.version, sys.executable, platform.platform(), platform.machine(), env])
        except (OSError, ValueError, TypeError, KeyError, AttributeError, RuntimeError,
                subprocess.SubprocessError, ImportError, SystemExit):
            return None


def skipped_cases(log):
    # unittest returns zero even if a conditional case did not run.
    try:
        with log.open('rb') as stream:
            stream.seek(max(0, log.stat().st_size - 4096))
            return b'OK (skipped=' in stream.read()
    except OSError:
        return True


def complete(script, folder):
    """StormLib can skip an unreadable custom archive without failing the build."""
    if script.name != 'test_art_layer.py':
        return True
    try:
        client = fp.client_root()
        locale = client_archives.detect_locale(client)
        for directory, view in (('stock', 'stock'), ('own', 'all'), ('own-again', 'all')):
            manifest = folder / directory / 'art-layer-manifest.json'
            recorded = json.loads(manifest.read_bytes())['client_archives']
            chain = client_archives.chain(client, view, locale, without='z')
            if recorded['unreadable'] != [] or recorded['archives'] != client_archives.fingerprint(chain, client)['archives']:
                return False
        return True
    except (OSError, ValueError, TypeError, KeyError, fp.Missing):
        return False


def marker(name):
    return (fp.out() / 'test-result-cache' / name).with_suffix('.sha256')


def invalidate(name):
    try:
        marker(name).unlink(missing_ok=True)
    except OSError:
        pass


def hit(name, digest):
    try:
        return marker(name).read_bytes() == digest.encode()
    except OSError:
        return False


def remember(name, digest):
    path = marker(name)
    temp = path.with_suffix('.' + uuid.uuid4().hex)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        temp.write_bytes(digest.encode())
        temp.replace(path)
    except OSError:
        try:
            temp.unlink(missing_ok=True)
        except OSError:
            pass  # An unwritable cache must never change a result.
