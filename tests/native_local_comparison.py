"""Compile and fingerprint independent native-light controls for the offscreen tests."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

KINDS = ('light', 'pom', 'displacement')


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def control_header(directory, *, duplicate_material=False):
    """Use production's uncached or duplicate calculation paths in a private copy."""
    directory.mkdir(parents=True, exist_ok=True)
    name = 'native_local_light_renderer.h'
    text = fp.src(name).read_text(encoding='utf-8')
    if duplicate_material:
        # Force the independent material patch path even on the first attempt.
        assert text.count('buildPixel(true)') == 2
        text = text.replace('buildPixel(true)', 'buildPixel(false)')
    else:
        # Refuse both cache donors. All cold creation and binding work remains real.
        for donor in ('donor', 'pixelDonor'):
            match = f'{donor}=candidate;break;'
            assert text.count(match) == 1
            text = text.replace(match, 'continue;')
    path = directory / name
    path.write_text(text, encoding='utf-8')
    return path


def dependencies(dep):
    for line in dep.read_text().splitlines()[1:]:
        path = Path(line.strip().removesuffix('\\').strip().replace('\\ ', ' '))
        if path.is_file():
            yield path.resolve()


def build_receipt(out, *, control=False):
    out.mkdir(parents=True, exist_ok=True)
    sources = {Path(__file__).resolve(), fp.TESTS / 'fixture_inputs.py', fp.TESTS / 'test_native_local_joint_gpu.py',
               fp.TESTS / 'test_native_local_vertex_reuse_gpu.py'}
    flags = [fp.zig(), 'c++', '-target', fp.zig_target(), '-std=c++17', '-O2', '-UNDEBUG']
    if control:
        header = control_header(out / 'uncached')
        flags += ['-I', header.parent, '-DNORTHLIGHT_NATIVE_DUPLICATE_BASELINE']
    flags += fp.test_include_flags()
    commands, executables, depfiles = [], {}, []
    for kind in KINDS:
        source = fp.TESTS / f'native_local_{kind}_gpu.cpp'
        dep = out / f'{kind}-before.d'
        command = list(map(str, [*flags, '-MM', '-MF', dep, source]))
        subprocess.run(command, env=fp.zig_env(), check=True, timeout=180)
        sources.add(source)
        sources.update(dependencies(dep))
    expected = header if control else fp.src('native_local_light_renderer.h')
    assert expected.resolve() in sources, f'Compiler did not select {expected}'
    guard = {str(path): sha(path) for path in sorted(sources)}
    for kind in KINDS:
        exe = out / f'{kind}-candidate.exe'
        dep = out / f'{kind}-compiled.d'
        source = fp.TESTS / f'native_local_{kind}_gpu.cpp'
        command = list(map(str, [*flags, '-MMD', '-MF', dep, source, '-luser32', '-o', exe]))
        commands.append(command)
        with (out / f'{kind}-compile.log').open('w') as log:
            subprocess.run(command, env=fp.zig_env(), stdout=log, stderr=subprocess.STDOUT, check=True, timeout=180)
        compiled = set(dependencies(dep))
        assert expected.resolve() in compiled and compiled <= sources, f'Unexpected dependencies in {dep}'
        depfiles.append(str(dep))
        executables[str(exe)] = sha(exe)
    assert all(sha(p) == digest for p, digest in guard.items()), 'Source changed during compile'
    receipt = out / 'candidate-build.json'
    receipt.write_text(json.dumps({'source_sha256': guard, 'executables_sha256': executables, 'commands': commands,
                                   'dependency_files': depfiles, 'uncached_control': control}, indent=2) + '\n')
    return receipt


def comparison_receipt(out, *, control=False):
    """Reuse the runner's pair of immutable builds, or build locally for a direct invocation."""
    shared = os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD')
    if not shared:
        return build_receipt(out, control=control)
    path = Path(shared) / ('control' if control else 'current') / 'candidate-build.json'
    receipt = json.loads(path.read_text())
    for name, digest in receipt['source_sha256'].items():
        assert sha(name) == digest, f'Shared input changed after compilation: {name}'
    return path


if __name__ == '__main__':
    directory = fp.output_dir()
    build_receipt(directory / 'current')
    build_receipt(directory / 'control', control=True)
