"""Local PASS reuse for audited tests. Missing inputs or cache errors mean a real run."""
import hashlib
import json
import os
import platform
import subprocess
import sys
import uuid
from fnmatch import fnmatchcase

import client_archives
import northlight_paths as fp


MANIFEST = 'tests/result-cache.json'
COMMON = (MANIFEST, 'northlight_paths.py', 'scripts/run_tests.py', 'scripts/runner_result_cache.py')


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


def art_inputs():
    client = fp.client_root()
    storm = fp.stormlib()
    if not client.is_absolute() or not storm.is_absolute():
        raise ValueError('Tests can resolve relative paths from a different working directory')
    locale = client_archives.detect_locale(client)
    views = {view: client_archives.chain(client, view, locale, without='z') for view in ('stock', 'all')}
    if not all(views.values()):
        raise ValueError('Missing client archives')
    # Preserve lookup order in each view, but read each shared MPQ only once.
    paths = dict.fromkeys(path for chain in views.values() for path in chain)
    cache = client / 'world-cache'
    for area in ('Azeroth', 'Kalimdor'):
        paths.update(dict.fromkeys((cache / 'fog' / area).glob('*.frf')))
    for optional in (cache / 'lights/world-emitters-v1.json', client / 'Cache/WDB' / locale / 'creaturecache.wdb'):
        if optional.exists():
            paths[optional] = None
    return dict(client=str(client), locale=locale, storm=[str(storm), file_digest(storm)],
                views={view: client_archives.fingerprint(chain, client) for view, chain in views.items()},
                contents={str(path): file_digest(path) for path in paths})


def selected(pattern, name):
    if pattern.endswith('/'):
        return name.startswith(pattern)
    return name.count('/') == pattern.count('/') and fnmatchcase(name, pattern)


def key(script, inputs, requires):
    """Combine the runner's source snapshot with the test's non-repository inputs."""
    if sys.flags.optimize:
        return None  # Many test scripts use Python asserts.
    try:
        manifest = (fp.REPO / MANIFEST).read_bytes()
        if hashlib.sha256(manifest).hexdigest() != inputs.get(MANIFEST):
            return None
        rule = json.loads(manifest)[script.name]
        names = {*COMMON, script.relative_to(fp.REPO).as_posix()}
        if set(rule) - {'inputs', 'external'} or not isinstance(rule['inputs'], list):
            return None
        for pattern in rule['inputs']:
            matches = {name for name in inputs if selected(pattern, name)}
            if not matches:
                return None
            names.update(matches)
        sources = {name: inputs[name] for name in names}
        if not all(sources.values()):
            return None
        external = rule.get('external')
        requirements = {None: set(), 'art': {'client', 'stormlib'}, 'zig': {'zig', 'windows-exe'}}
        if set(requires) != requirements[external]:
            return None
        if external == 'art':
            external = art_inputs()
        elif external == 'zig':
            zig = fp.zig()
            if not zig.is_absolute():
                return None
            external = [str(zig), fp.ZIG_VERSION, file_digest(zig)]
        env = {k: v for k, v in os.environ.items() if k.startswith(('PYTHON', 'ZIG_', 'NORTHLIGHT_'))
               or k in ('PATH', 'CPATH', 'CPLUS_INCLUDE_PATH', 'LANG', 'LC_ALL')}
        data = [sources, external, str(fp.REPO), sys.version, sys.executable,
                platform.platform(), platform.machine(), env]
        return hashlib.sha256(json.dumps(data, sort_keys=True).encode()).hexdigest()
    except (OSError, ValueError, TypeError, KeyError, AttributeError, RuntimeError, subprocess.SubprocessError):
        return None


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
