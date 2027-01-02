"""Repository layout and machine configuration for the Northlight renderer (stdlib only, Python >= 3.9).

Scripts find repository files, the game client and the toolchain here, so no code names a
machine path. A machine path comes from, in order: the environment variable, then
northlight.local.ini [paths] at the repository root (ignored by git; see
northlight.local.ini.example), then a repository-relative default. A missing optional path
raises Missing with the variable to set; scripts/run_tests.py turns that into a SKIP via the
test's `requires=` tag.

Sources, shaders, scripts and tests share one flat namespace of unique basenames, as the C++
includes do: src('world_renderer.h') finds a source in whichever src/<group>/ holds it, and a
test's own files are its siblings in tests/.
"""
import configparser
import contextlib
import hashlib
import json
import os
import shutil
import subprocess
import sys
import threading
import time
from concurrent.futures import ThreadPoolExecutor
from functools import lru_cache
from tempfile import TemporaryDirectory
import uuid
from pathlib import Path, PureWindowsPath

REPO = Path(__file__).resolve().parent
RENDERER = REPO / 'renderer'       # windows-package/, mac-package/, pipeline and packaging tools, the built DLL
SRC = REPO / 'src'
SRC_DIRS = sorted(d for d in SRC.iterdir() if d.is_dir()) if SRC.is_dir() else []   # DLL sources by group; one -I each
GENERATED = SRC / 'generated'      # headers written by scripts/generate_*.py and scripts/shaders/compile_*.py
GAMEDATA = SRC / 'gamedata'        # tables derived from the game's MPQs (renderer/extract_*.py)
SHADERS = REPO / 'shaders'         # *.hlsl and their *-shader-build.json manifests
COMPILED = SHADERS / 'compiled'    # compiled bytecode (<Entry>.bin) and its disassembly (.bin.asm)
SHADER_DIRS = [SHADERS, COMPILED]
SCRIPTS = REPO / 'scripts'
SCRIPT_DIRS = [SCRIPTS, SCRIPTS / 'shaders']
# Pipeline and packaging tools that have not moved yet (world_*_builder.py, extract_*.py,
# migrate_mac_proxy.py, windows-package/, their JSON). Never sources: check_layout rejects a
# source, shader or build script in renderer/.
LEGACY_DIRS = [RENDERER]
_SOURCE_SUFFIXES = {'.h', '.inl', '.inc', '.def', '.cpp', '.hlsl', '.bin', '.asm'}
TESTS = REPO / 'tests'
SUPPORT = TESTS / 'support'        # d3d9.h / windows.h shims for native test builds
FIXTURES = TESTS / 'fixtures'
RECORDS = RENDERER / 'records'     # release evidence, ignored by git; tests write here only with --record
ZIG_VERSION = '0.15.2'
LOCAL_INI = REPO / 'northlight.local.ini'


class Missing(RuntimeError):
    """An optional machine resource (client, toolchain, archive, ...) is not configured."""


_ini_cache = None


def setting(name):
    """NORTHLIGHT_<NAME> from the environment, else northlight.local.ini [paths] <name>, else None."""
    global _ini_cache
    value = os.environ.get('NORTHLIGHT_' + name.upper())
    if value:
        return value
    if _ini_cache is None:
        settings = {}
        if LOCAL_INI.is_file():
            # A broken optional file must never stop a tool (renderer_status on/off reads it too).
            parser = configparser.ConfigParser(interpolation=None, strict=False)
            try:
                parser.read(LOCAL_INI, encoding='utf-8')
                settings = dict(parser['paths']) if parser.has_section('paths') else {}
            except (configparser.Error, UnicodeDecodeError, OSError) as e:
                print(f'northlight_paths: ignoring unreadable {LOCAL_INI.name}: {str(e).splitlines()[0]}', file=sys.stderr)
        _ini_cache = settings
    value = _ini_cache.get(name)
    # WSL can share a checkout with Windows. A drive path would create a
    # literal directory named after the Windows path under the current cwd.
    if value and os.name != 'nt' and PureWindowsPath(value).drive and not value.startswith('/'):
        return None
    return value or None


def _path(name):
    value = setting(name)
    return Path(value).expanduser() if value else None


def _missing(what, name, hint=''):
    raise Missing(f'{what} not found: set NORTHLIGHT_{name.upper()} or [paths] {name} in northlight.local.ini{hint}.')


def is_client(p):
    """A WoW client folder: Wow.exe and Data/."""
    has = lambda *names: any((p / n).exists() for n in names)
    return has('Wow.exe', 'wow.exe', 'WoW.exe') and has('Data', 'data')


def client_root(required=True):
    """The WoW 3.3.5a client folder. Default: the repository's parent, if it is a client."""
    p = _path('client')
    if p is None and is_client(REPO.parent):
        p = REPO.parent
    if p is None or not is_client(p):
        if required:
            _missing('WoW client (folder with Wow.exe and Data/)', 'client')
        return None
    return p


def world_cache(required=True, *, map_name='Azeroth'):
    """The client's world cache (<client>/world-cache, built by scripts/install_world_cache.py)."""
    client = client_root(required)
    p = client / 'world-cache' if client else None
    if p is None or not (p / map_name).is_dir():
        if required:
            _missing(f'world cache (<client>/world-cache/{map_name}; build it with scripts/install_world_cache.py)', 'client')
        return None
    return p


def tools():
    """Third-party tool downloads (zig, StormLib build, DXVK, ...). Default: tools/ in the repo."""
    return _path('tools') or REPO / 'tools'


def backups(required=True):
    """Old renderer tarballs (backups/renderer-<v>-before-*/...tar.gz) that differential tests read."""
    p = _path('backups') or REPO / 'backups'
    if not p.is_dir():
        if required:
            _missing('renderer backups directory', 'backups')
        return None
    return p


def archive(required=True):
    """The renderer part of the external archive (rollback-*/, runtime-diagnostics-*/, ...)."""
    p = _path('archive')
    if p is None or not (p / 'renderer').is_dir():
        if required:
            _missing('external archive (the folder that holds renderer/rollback-*)', 'archive')
        return None
    return p / 'renderer'


def dll(required=True):
    """The built renderer DLL: renderer/frd9.dll unless NORTHLIGHT_DLL names another."""
    p = _path('dll') or RENDERER / 'frd9.dll'
    if not p.is_file():
        if required:
            _missing('built renderer DLL (run scripts/build_renderer.py)', 'dll')
        return None
    return p


def shader_corpus():
    """Optional captured world-shader sample corpus; tests run extra sub-cases when it is set."""
    p = _path('shader_corpus')
    return p if p is not None and p.is_file() else None


_zig = None


def zig(required=True):
    """zig 0.15.2: NORTHLIGHT_ZIG, northlight.local.ini, tools/zig-*/zig, then PATH."""
    global _zig
    if _zig is None:
        verified = os.environ.get('NORTHLIGHT_ZIG_VERIFIED')
        preset = os.environ.get('NORTHLIGHT_ZIG')
        if verified == ZIG_VERSION and preset and Path(preset).is_file():
            _zig = Path(preset)
            return _zig
        candidates = [_path('zig')] if setting('zig') else [
            *sorted(tools().glob('zig-*/zig*')), *([Path(shutil.which('zig'))] if shutil.which('zig') else [])]
        found = []
        for c in candidates:
            if c is None or not c.is_file() or c.suffix not in ('', '.exe'):
                continue
            try:
                version = subprocess.run([str(c), 'version'], capture_output=True, text=True, timeout=60).stdout.strip()
            except OSError:
                continue
            if version == ZIG_VERSION:
                _zig = c
                break
            found.append(f'{c} ({version or "not runnable"})')
        if _zig is None:
            if required:
                _missing(f'zig {ZIG_VERSION}', 'zig', '; found: ' + ', '.join(found) if found else '')
            return None
    return _zig


def windows_headers(required=True):
    """The MinGW-w64 Windows SDK headers shipped with zig (d3d9.h, ...)."""
    z = zig(required)
    return z.parent / 'lib/libc/include/any-windows-any' if z else None


def zig_env():
    """Environment for zig: the global cache defaults to tools/zig-cache (ignored by git)."""
    return dict(os.environ, ZIG_GLOBAL_CACHE_DIR=os.environ.get('ZIG_GLOBAL_CACHE_DIR') or str(tools() / 'zig-cache'))


def pe_arch(path):
    """'x86' or 'x64' from a PE file's machine type; None if it is neither or not a PE."""
    try:
        with open(path, 'rb') as f:
            head = f.read(0x40)
            if head[:2] != b'MZ' or len(head) < 0x40:
                return None
            f.seek(int.from_bytes(head[0x3c:0x40], 'little'))
            pe = f.read(6)
    except OSError:
        return None
    if pe[:4] != b'PE\0\0' or len(pe) < 6:
        return None
    return {0x14c: 'x86', 0x8664: 'x64'}.get(int.from_bytes(pe[4:6], 'little'))


def test_arch():
    """Architecture of GPU test executables: they load the client's DXVK backends, so they must match.

    NORTHLIGHT_TEST_X64=1 or 0 forces it. Otherwise it is the machine type of the client's
    renderer-backends DLLs, and x86 when there are none."""
    forced = os.environ.get('NORTHLIGHT_TEST_X64')
    if forced in ('0', '1'):
        return 'x64' if forced == '1' else 'x86'
    client = client_root(required=False)
    for name in ('dxvk2/dxvk2_d3d9.dll', 'dxvk/dxvk_d3d9.dll'):
        arch = client and pe_arch(client / 'renderer-backends' / name)
        if arch:
            return arch
    return 'x86'


def zig_target():
    """The zig -target for a GPU test executable (see test_arch)."""
    return 'x86_64-windows-gnu' if test_arch() == 'x64' else 'x86-windows-gnu'


def system_d3d9():
    """The Windows d3d9.dll that matches the test executables: System32 for x64, SysWOW64 for x86."""
    root = Path(os.environ.get('WINDIR') or os.environ.get('SystemRoot') or 'C:/Windows')
    return root / ('System32' if test_arch() == 'x64' else 'SysWOW64') / 'd3d9.dll'


def wine_root(required=True):
    """Folder with bin/wine (and lib/external). NORTHLIGHT_WINE, northlight.local.ini, WoWSilicon's bundle, PATH."""
    p = _path('wine')
    if p is None:
        bundled = Path('/Applications/WoWSilicon.app/Contents/Resources/Wine')  # layout: allow-machine-path
        on_path = shutil.which('wine')
        p = bundled if (bundled / 'bin/wine').is_file() else Path(on_path).resolve().parents[1] if on_path else None
    if p is None or not (p / 'bin/wine').is_file():
        if required:
            _missing('Wine (folder containing bin/wine)', 'wine')
        return None
    return p


def stormlib(required=True):
    """The StormLib shared library used by mpq.py."""
    p = _path('stormlib') or tools() / 'storm-build/storm.framework/storm'
    if not p.is_file():
        if required:
            _missing('StormLib library', 'stormlib')
        return None
    return p


def stormlib_source(required=True):
    """The pinned StormLib source tree that scripts/build_stormlib.py compiles: tools/StormLib-master."""
    p = tools() / 'StormLib-master'
    if not (p / 'CMakeLists.txt').is_file():
        if required:
            _missing('StormLib source tree (StormLib-master, see renderer/package-pins.json)', 'tools')
        return None
    return p


def protect_output(path):
    """Keep generated fixtures out of the client's recursive loose-file scan.

    WoW skips .svn directories. Test installations can contain fake caches and
    long paths which must never be mounted as game content on the next launch.
    """
    path = Path(path)
    client = client_root(False)
    if client:
        try:
            relative = path.resolve().relative_to(client.resolve())
        except ValueError:
            pass
        else:
            if '.svn' not in (part.lower() for part in relative.parts):
                return path / '.svn'
    return path


def out():
    """Build and test output root (ignored by git)."""
    return protect_output(_path('out') or REPO / 'out')


def output_dir():
    """Where a test writes its report files: NORTHLIGHT_TEST_OUTPUT_DIR, else out/test-output/<script>.

    scripts/run_tests.py sets NORTHLIGHT_TEST_OUTPUT_DIR per test; with --record <version> it
    points every test at renderer/records/validation-<version> (release evidence)."""
    p = os.environ.get('NORTHLIGHT_TEST_OUTPUT_DIR')
    if p:
        p = protect_output(p)
    else:
        main = getattr(sys.modules.get('__main__'), '__file__', None) or 'adhoc'
        p = out() / 'test-output' / Path(main).stem
    p.mkdir(parents=True, exist_ok=True)
    return p


@contextlib.contextmanager
def short_path(path, limit=80):
    """Yield path, or on Windows a short directory junction to it when path is long.

    Test executables are not long-path aware (MAX_PATH 260), and a diagnostic capture adds
    about 170 characters below its root (session folder, .capture-blobs, SHA-256 names), so
    a worktree or a deep NORTHLIGHT_TEST_OUTPUT_DIR fails the write. Files still land in path;
    only the names handed to the executable are short."""
    path = Path(path).resolve()
    if os.name != 'nt' or len(str(path)) <= limit:
        yield path
        return
    import _winapi
    import tempfile
    import uuid
    link = Path(tempfile.gettempdir()) / f'nl-{uuid.uuid4().hex[:8]}'
    _winapi.CreateJunction(str(path), str(link))
    try:
        yield link
    finally:
        os.rmdir(link)   # removes the junction only, never its target


# ---- flat source/test namespace ----

_index = None
_IGNORED_SUFFIXES = {'.dll', '.pdb', '.exe', '.o', '.obj', '.lib', '.exp', '.pyc'}


def _listing(d):
    """Files under d that git tracks or would track (untracked, not ignored); a plain walk without git.

    git runs only in a repository checkout: in a package (no .git) a macOS without the command line
    tools has only the /usr/bin/git stub, which would pop up the tools installer dialog."""
    if not (REPO / '.git').exists():
        return _walk(d)
    try:
        r = subprocess.run(['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard', '--', '.'],
                           cwd=d, capture_output=True, timeout=60)
        if r.returncode == 0:
            return sorted({Path(n) for n in r.stdout.decode('utf-8', 'surrogateescape').split('\0') if n and (d / n).is_file()})
    except OSError:
        pass
    return _walk(d)


def _walk(d):
    return sorted(p.relative_to(d) for p in d.rglob('*') if p.is_file() and p.suffix not in _IGNORED_SUFFIXES
                  and '__pycache__' not in p.parts and '.zig-cache' not in p.parts)


def test_scripts(pattern='test_*.py'):
    # Suite manifests and reports identify scripts by unique basename.
    for directory in (TESTS, TESTS / 'gpu'):
        yield from directory.glob(pattern)


def _checkout_files(roots):
    # The runner has already read these inputs. Never share a listing with a
    # different checkout, such as a historical tree opened by a comparison.
    inventory = os.environ.get('NORTHLIGHT_TEST_INVENTORY')
    if inventory:
        try:
            snapshot = json.loads(Path(inventory).read_text(encoding='utf-8'))
            if snapshot['root'] == str(REPO):
                return snapshot['files']
        except (OSError, ValueError, KeyError, TypeError):
            pass
    r = subprocess.run(['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard', '--', *roots],
                       cwd=REPO, capture_output=True, timeout=60)
    if r.returncode == 0:
        names = set(r.stdout.decode('utf-8', 'surrogateescape').split('\0'))
        return [n for n in names if n and (REPO / n).is_file()]
    return None


def _list_dirs(dirs):
    """List each directory from the current run's inventory or one Git query."""
    if (REPO / '.git').exists():
        roots = sorted({d.relative_to(REPO).parts[0] for d in dirs})
        try:
            names = _checkout_files(roots)
        except OSError:
            names = None
        if names is not None:
            by_dir = {d.relative_to(REPO).as_posix(): [] for d in dirs}
            for n in names:
                idx = n.find('/')
                while idx != -1:
                    bucket = by_dir.get(n[:idx])
                    if bucket is not None:
                        bucket.append(Path(n[idx + 1:]))
                    idx = n.find('/', idx + 1)
            return {d: sorted(by_dir[d.relative_to(REPO).as_posix()]) for d in dirs}
    return {d: _walk(d) for d in dirs}


def _build_index():
    global _index
    index, owners = {}, {}
    dirs = [d for d in [*SRC_DIRS, *SHADER_DIRS, *SCRIPT_DIRS, *LEGACY_DIRS, TESTS, TESTS / 'gpu'] if d.is_dir()]
    listings = _list_dirs(dirs)
    for d in dirs:
        for rel in listings[d]:
            key = rel.as_posix()
            if len(rel.parts) == 1 and key in owners and key != 'README.md':
                raise RuntimeError(f'Duplicate basename {key} in {owners[key]} and {d}; basenames must be unique.')
            owners.setdefault(key, d)
            index.setdefault(key, d / rel)
    _index = index
    return index


def _lookup(name, dirs):
    index = _index if _index is not None else _build_index()
    p = index.get(Path(name).as_posix())
    if p is not None and p.suffix in _SOURCE_SUFFIXES and any(d in p.parents for d in LEGACY_DIRS):
        p = None   # renderer/ serves only the not-yet-moved pipeline and packaging files, never a source
    if p is None or not any(p.parent == d or d in p.parents for d in dirs):
        close = [k for k in index if '/' not in k and k.lower() == Path(name).name.lower()]
        raise FileNotFoundError(f'{name}: not a file in {", ".join(str(d.relative_to(REPO)) for d in dirs)}'
                                + (f' (did you mean {close[0]}?)' if close else ''))
    return p


def src(name):
    """A source or shader file by exact name (a basename, or a path relative to its dir). Also finds
    the pipeline and packaging files still in renderer/ (LEGACY_DIRS), e.g. 'windows-package/install.py'."""
    return _lookup(name, [*SRC_DIRS, *SHADER_DIRS, *LEGACY_DIRS])


def tracked(name):
    """A source, shader, script or test file by exact name; for hash lists that mix them."""
    return _lookup(name, [*SRC_DIRS, *SHADER_DIRS, *SCRIPT_DIRS, *LEGACY_DIRS, TESTS, TESTS / 'gpu'])


def sources(suffixes):
    """All production source files (top level of each source dir) with one of the suffixes."""
    index = _index if _index is not None else _build_index()
    return sorted(p for k, p in index.items() if '/' not in k and p.suffix in suffixes and any(p.parent == d for d in SRC_DIRS))


def include_flags():
    """-I flags for the production headers (bare-name includes)."""
    return [f for d in SRC_DIRS for f in ('-I', str(d))]


def test_include_flags():
    """-I flags for native test builds: production headers plus the test headers."""
    return [*include_flags(), '-I', str(TESTS)]


def use_source_modules():
    """Make the repository's Python modules importable (build_environment, compile_*_shaders,
    generate_*, world_scene_builder, ...)."""
    for d in reversed([*SCRIPT_DIRS, *LEGACY_DIRS]):
        if str(d) not in sys.path:
            sys.path.insert(1, str(d))


# ---- fixture build cache ----
#
# GPU test fixtures are `zig c++ ... -o exe` commands. build_fixture() splits one into a compile per
# source plus a link and keeps each object under a key made of its inputs, so a source that did not
# change (a fixture of an earlier run, or one of the sources every fixture lists) is not compiled again.

FIXTURE_CACHE_LIMIT = 5 << 30   # bytes kept by prune_fixture_cache
_TWO_TOKEN_FLAGS = {'-I', '-D', '-U', '-L', '-include', '-isystem', '-target', '-x'}
_COMPILED_SUFFIXES = {'.cpp', '.cc', '.cxx', '.c'}


def fixture_cache_dir():
    """Where compiled fixture objects are kept, or None when NORTHLIGHT_FIXTURE_CACHE=0.

    NORTHLIGHT_FIXTURE_CACHE=<folder> picks another folder (`run_tests.py --strict` gives each run a
    fresh one, so the gate stays a cold build). The default is out/fixture-cache."""
    value = os.environ.get('NORTHLIGHT_FIXTURE_CACHE')
    if value == '0':
        return None
    return Path(value) if value else out() / 'fixture-cache'


def build_only():
    return os.environ.get('NORTHLIGHT_TEST_BUILD_ONLY') == '1'


def build_only_done():
    """End a script that has built its fixtures when run_tests.py only wants the build.

    The runner's build phase sets NORTHLIGHT_TEST_BUILD_ONLY=1 for `timing` tests, so their compiles run
    in the parallel pool; the measurement then runs alone and finds every object cached. Call it after
    the last build and before anything that touches a device, the client or a timer."""
    if build_only():
        raise SystemExit(0)


@lru_cache(maxsize=32)
def _output_folder_spellings(folder):
    if not folder:
        return []
    resolved = Path(folder).resolve()
    return sorted({str(resolved), resolved.as_posix(), str(folder), Path(folder).as_posix()}, key=len, reverse=True)


def _normalize(text):
    """The test's output folder as '<out>', so a key does not depend on the run that built it."""
    for spelling in _output_folder_spellings(os.environ.get('NORTHLIGHT_TEST_OUTPUT_DIR')):
        text = text.replace(spelling, '<out>')
    return text


def _expand(text):
    if '<out>' not in text:
        return text
    folder = os.environ.get('NORTHLIGHT_TEST_OUTPUT_DIR')
    return text.replace('<out>', str(Path(folder).resolve())) if folder else text


def _parse_depfile(text):
    """The paths a Makefile-style dependency file lists after its target."""
    text = text.replace('\\\r\n', ' ').replace('\\\n', ' ')
    rest = text.partition(': ')[2]
    paths, current, i = [], [], 0
    while i < len(rest):
        c = rest[i]
        if c == '\\' and rest[i + 1:i + 2] == ' ':
            current.append(' ')
            i += 1
        elif c.isspace():
            if current:
                paths.append(''.join(current))
                current = []
        else:
            current.append(c)
        i += 1
    return paths + (([''.join(current)]) if current else [])


def _split_command(args):
    """(flags, sources, link_inputs, exe) of `zig c++` arguments; a flag's separate value stays with it."""
    flags, sources, link_inputs, exe, i = [], [], [], None, 0
    while i < len(args):
        a = args[i]
        if a == '-o':
            exe, i = args[i + 1], i + 2
        elif a in _TWO_TOKEN_FLAGS:
            flags, i = flags + [a, args[i + 1]], i + 2
        elif a.startswith('-'):
            flags, i = flags + [a], i + 1
        else:
            (sources if Path(a).suffix.lower() in _COMPILED_SUFFIXES else link_inputs).append(a)
            i += 1
    if exe is None:
        raise ValueError('build_fixture needs -o <exe>')
    return flags, sources, link_inputs, exe


def _compile_flags(flags):
    """The flags that matter to a compile: everything except libraries, library folders and linker options."""
    kept, i = [], 0
    while i < len(flags):
        if flags[i] in _TWO_TOKEN_FLAGS:
            kept += flags[i:i + 2]
            i += 2
        else:
            if not flags[i].startswith(('-l', '-L', '-Wl,')):
                kept.append(flags[i])
            i += 1
    return kept


def _key_flags(flags):
    """Compile flags as the cache key sees them: order of unrelated flags and repeated -I folders do not matter.

    The order of the distinct include folders does (it is the search order)."""
    includes, others, i = [], [], 0
    while i < len(flags):
        f = flags[i]
        if f in ('-I', '-isystem'):
            includes.append((f, _normalize(flags[i + 1])))
            i += 2
        elif f.startswith('-I') and len(f) > 2:
            includes.append(('-I', _normalize(f[2:])))
            i += 1
        elif f in _TWO_TOKEN_FLAGS:
            others.append(f'{f} {_normalize(flags[i + 1])}')
            i += 2
        else:
            others.append(_normalize(f))
            i += 1
    return [sorted(others), list(dict.fromkeys(includes))]


class _Build:
    """One build_fixture call: runs its commands, collects their output, counts cache hits and misses.

    Compiles run on several threads at once; list appends are atomic, the counters take the lock."""

    def __init__(self, env, timeout):
        self.env, self.timeout, self.output, self.commands = env, timeout, [], []
        self.hits = self.misses = 0
        self._lock = threading.Lock()
        self._hashes = {}

    def file_sha(self, path):
        # Share header digests only within this compile/link invocation.
        # Generated inputs can be rewritten between builds with identical
        # size and timestamps, including on coarse-grained filesystems.
        path = Path(path)
        stat = path.stat()
        stamp = (os.path.normcase(str(path)), stat.st_mtime_ns, stat.st_size)
        with self._lock:
            cached = self._hashes.get(stamp)
        if cached is None:
            cached = hashlib.sha256(path.read_bytes()).hexdigest()
            with self._lock:
                self._hashes[stamp] = cached
        return cached

    def count(self, hit):
        with self._lock:
            if hit:
                self.hits += 1
            else:
                self.misses += 1

    def run(self, command):
        command = [str(c) for c in command]
        self.commands.append(command)
        result = subprocess.run(command, env=self.env, capture_output=True, timeout=self.timeout)
        self.output.append((result.stdout + result.stderr).decode('utf-8', 'replace'))
        if result.returncode:
            raise subprocess.CalledProcessError(result.returncode, command, output=''.join(self.output))


def prune_fixture_cache(limit=FIXTURE_CACHE_LIMIT):
    """Delete the least recently used cache entries until the cache fits in `limit` bytes."""
    cache = fixture_cache_dir()
    if not cache or not cache.is_dir():
        return
    entries = []
    for d in cache.iterdir():
        if d.is_dir() and not d.name.startswith('.'):
            try:
                entries.append((d.stat().st_mtime, sum(f.stat().st_size for f in d.rglob('*') if f.is_file()), d))
            except OSError:
                pass
    total = sum(size for _, size, _ in entries)
    for _, size, d in sorted(entries):
        if total <= limit:
            break
        with _fixture_lock(cache, d.name, wait=False) as acquired:
            if acquired:
                shutil.rmtree(d, ignore_errors=True)
                total -= size


def _publish_entry(scratch, entry, patience=10):
    """Move the finished folder `scratch` to `entry`, replacing a stale one.

    File watchers can briefly block a rename on Windows volumes, including
    when Python runs under WSL. Limit retries to `patience` seconds."""
    deadline = time.monotonic() + patience
    while True:
        if entry.exists():
            shutil.rmtree(entry, ignore_errors=True)
        try:
            os.replace(scratch, entry)
            return
        except PermissionError:
            if time.monotonic() >= deadline:
                raise
        time.sleep(0.01)


def _cache_key(build, source, flags):
    name = os.path.normcase(_normalize(str(source)))
    # Many fixtures generate unrelated "oracle.cpp" files. Keep each variant
    # available to its serial measurement even if another prebuild ran later.
    identity = [ZIG_VERSION, flags, name]
    if '<out>' in name:
        identity.append(build.file_sha(source))
    return hashlib.sha256(json.dumps(identity).encode()).hexdigest()[:32]


def _pin_object(source, target):
    # The linker can run long after validation, while a different fixture
    # replaces this entry (e.g. the same generated header with new contents).
    try:
        os.link(source, target)
    except OSError:
        shutil.copyfile(source, target)
    return target


@contextlib.contextmanager
def _fixture_lock(cache, key, *, wait=True):
    """Serialize publishers with users taking a snapshot of the same cache entry."""
    lock = cache / (key + '.lock')
    cache.mkdir(parents=True, exist_ok=True)
    while True:
        try:
            os.close(os.open(lock, os.O_CREAT | os.O_EXCL | os.O_WRONLY))
            break
        except FileExistsError:
            if not wait:
                yield False
                return
            try:
                if time.time() - lock.stat().st_mtime > 300:    # left by a builder that died
                    lock.unlink()
            except OSError:
                pass
            time.sleep(0.05)
    try:
        yield True
    finally:
        try:
            lock.unlink()
        except OSError:
            pass


@contextlib.contextmanager
def fixture_workspace(configuration):
    """A locked, incremental build tree only when the runner allows cross-run reuse."""
    cache = fixture_cache_dir()
    identity = os.environ.get('NORTHLIGHT_TEST_CACHE_INPUTS')
    if cache is None or not identity:
        yield output_dir()
        return
    key = hashlib.sha256(json.dumps([str(REPO), identity, configuration]).encode()).hexdigest()[:32]
    with _fixture_lock(cache, key):
        folder = cache / key
        folder.mkdir(exist_ok=True)
        os.utime(folder)
        yield folder


def _cached_object(build, cache, key, compile_command, system_root, target):
    """The object for `key`, compiled unless an entry exists whose every input file still matches.

    An entry holds the object and deps.json (the files the compiler read, with their hashes; paths under
    the test output folder are stored as '<out>'). One builder per key at a time: the others wait for it."""
    entry = cache / key

    def valid():
        try:
            deps = json.loads((entry / 'deps.json').read_text(encoding='utf-8'))
            if (entry / 'o.obj').is_file() and all(build.file_sha(_expand(p)) == h for p, h in deps.items()):
                os.utime(entry)
                return _pin_object(entry / 'o.obj', target)
        except (OSError, ValueError):
            pass
        return None

    with _fixture_lock(cache, key):
        found = valid()
        if found:
            build.count(True)
            return found
        build.count(False)
        scratch = cache / f'.tmp-{uuid.uuid4().hex}'
        scratch.mkdir()
        try:
            build.run(compile_command(scratch / 'o.obj', scratch / 'o.d'))
            deps = {_normalize(p): build.file_sha(p)
                    for p in _parse_depfile((scratch / 'o.d').read_text(encoding='utf-8', errors='replace'))
                    if not (system_root and os.path.normcase(p).startswith(system_root)) and Path(p).is_file()}
            (scratch / 'o.d').unlink()
            (scratch / 'deps.json').write_text(json.dumps(deps), encoding='utf-8')
            _publish_entry(scratch, entry)
        finally:
            shutil.rmtree(scratch, ignore_errors=True)
        return _pin_object(entry / 'o.obj', target)


_fixture_log_lock = threading.Lock()


def build_fixture(command, *, env=None, log=None, timeout=None):
    """Build the test executable of `zig c++ <flags> <sources> <libraries> -o <exe>`; returns the exe path.

    A single-source -c command writes a standalone object for a fixture with its own link step.
    Each source is compiled to an object kept in fixture_cache_dir(), keyed by the zig version, the compile
    flags and the content of every file the compiler read (-MD), so an unchanged source is not compiled
    again, in this run or the next. The objects are linked with the original flags. With
    NORTHLIGHT_FIXTURE_CACHE=0 the command runs exactly as given. Compiler output goes to `log` (a path)
    or, without one, to stdout; a failure raises subprocess.CalledProcessError."""
    command = [str(c) for c in command]
    started = time.perf_counter()
    cache = fixture_cache_dir()
    env = dict(env if env is not None else zig_env())
    if cache is not None:
        # zig builds libc++, libunwind and the MinGW CRT into its global cache on the first link; a per-test
        # folder rebuilds them (~30 s) in every test, so every fixture build shares the one in zig_env().
        env['ZIG_GLOBAL_CACHE_DIR'] = zig_env()['ZIG_GLOBAL_CACHE_DIR']
    build = _Build(env, timeout)
    flags, sources, link_inputs, exe = _split_command(command[2:])
    is_archive = Path(exe).suffix.lower() == '.a'
    compile_only = '-c' in flags
    if compile_only and (len(sources) != 1 or link_inputs or is_archive):
        raise ValueError('A -c fixture command needs one source and an object output')
    failure = None
    try:
        if cache is None and not is_archive:
            build.run(command)
        else:
            compile_flags = _compile_flags(flags)
            if compile_only:
                compile_flags.remove('-c')
            if not any(f.startswith('-g') for f in compile_flags):
                compile_flags = [*compile_flags, '-g0']
            compiler = Path(command[0])
            system_root = os.path.normcase(str(compiler.parent / 'lib') + os.sep) if compiler.is_absolute() else None
            key_flags = _key_flags(compile_flags)
            quiet = '-Wno-unused-command-line-argument'

            def compile_source(source):
                if cache is None:
                    obj = Path(link_dir) / (uuid.uuid4().hex + '.obj')
                    build.run([command[0], 'c++', *compile_flags, quiet, '-c', '-o', obj, source])
                    return obj
                key = _cache_key(build, source, key_flags)
                return _cached_object(
                    build, cache, key,
                    lambda obj, dep: [command[0], 'c++', *compile_flags, quiet, '-c', '-MD', '-MF', dep, '-o', obj, source],
                    system_root, Path(link_dir) / (uuid.uuid4().hex + '.obj'))
            if cache is not None:
                cache.mkdir(parents=True, exist_ok=True)
            with TemporaryDirectory(dir=cache, prefix='.link-') as link_dir:
                # Sources are independent; compile them at once. The executor waits for every compile before
                # the first failure is raised, so no compiler is left running.
                if len(sources) == 1:
                    objects = [compile_source(sources[0])]
                else:
                    limit = int(os.environ.get('NORTHLIGHT_TEST_COMPILE_JOBS', os.cpu_count() or 1))
                    with ThreadPoolExecutor(max_workers=max(1, min(len(sources), limit))) as pool:
                        objects = list(pool.map(compile_source, sources))
                if compile_only:
                    shutil.copyfile(objects[0], exe)
                elif is_archive:
                    Path(exe).unlink(missing_ok=True)
                    build.run([command[0], 'ar', 'rcs', exe, *objects])
                else:
                    build.run([command[0], 'c++', *flags, quiet, *objects, *link_inputs, '-o', exe])
    except subprocess.CalledProcessError as e:
        failure = e
    text = ''.join(build.output) if failure is None else failure.output
    if log:
        Path(log).write_text(text, encoding='utf-8')
    elif text:
        print(text, end='', flush=True)
    folder = os.environ.get('NORTHLIGHT_TEST_OUTPUT_DIR')
    if folder:
        Path(folder).mkdir(parents=True, exist_ok=True)
        with _fixture_log_lock, open(Path(folder) / 'fixture-builds.jsonl', 'a', encoding='utf-8') as f:
            f.write(json.dumps(dict(exe=exe, seconds=round(time.perf_counter() - started, 2), hits=build.hits,
                                    misses=build.misses, ok=failure is None, commands=build.commands)) + '\n')
    if failure:
        raise failure
    return Path(exe)


if __name__ == '__main__':
    # Print the resolved configuration: `python3 northlight_paths.py`
    rows = [('repo', REPO), ('out', out()), ('tools', tools())]
    for name, fn in [('client', client_root), ('zig', zig), ('wine', wine_root), ('stormlib', stormlib),
                     ('archive', archive), ('backups', backups), ('dll', dll)]:
        try:
            rows.append((name, fn()))
        except Missing as e:
            rows.append((name, f'-- {e}'))
    rows.append(('shader_corpus', shader_corpus() or '-- not set (optional)'))
    for k, v in rows:
        print(f'{k:14} {v}')
