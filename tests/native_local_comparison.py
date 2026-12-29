"""Build the native-light comparison fixtures and render one control set per suite run."""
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


def check_game(allow):
    if not allow:
        assert b'wow.exe' not in subprocess.check_output(['tasklist', '/FO', 'CSV']).lower()


def executables(receipt):
    hashes = json.loads(receipt.read_text())['executables_sha256']
    result = {}
    for kind in KINDS:
        paths = [Path(p) for p in hashes if Path(p).name == f'{kind}-candidate.exe']
        assert len(paths) == 1
        exe = result[kind] = paths[0]
        assert sha(exe) == hashes[str(exe)], f'Executable changed: {exe}'
    return result


def backends():
    return {'native': fp.system_d3d9(), **{
        name: fp.client_root() / f'renderer-backends/{name}/{name}_d3d9.dll' for name in ('dxvk', 'dxvk2')}}


def cases(devices):
    for backend in devices:
        for kind in KINDS:
            if kind == 'displacement':
                for mode in ('gpu', 'cpu'):
                    yield Path(backend, kind, 'opaque-m2', mode)
            else:
                for family in ('m2', 'wmo'):
                    yield Path(backend, kind, family, 'default')


def render(root, case, variant, exes, devices, programs, sampler_mode=None):
    backend, kind, family, mode = case.parts
    run = root / case / variant
    run.mkdir(parents=True, exist_ok=True)
    digest = run / 'readbacks.txt'
    digest.write_bytes(b'')
    fixture = programs / ('opaque' if kind == 'displacement' else family)
    alternate = programs / ('m2' if kind == 'displacement' else 'opaque') / 'native-ps.bin'
    env = dict(fp.zig_env(), DXVK_LOG_PATH=str(run), DISABLE_VULKAN_OBS_CAPTURE='1',
               NORTHLIGHT_TEST_CORRECTNESS_ONLY='1', NORTHLIGHT_TEST_SHARING_FAULTS='1',
               NORTHLIGHT_TEST_PIXEL_REUSE='1', NORTHLIGHT_TEST_VERTEX_REUSE='1',
               NORTHLIGHT_TEST_VERTEX_ALTERNATE_PS=str(alternate), NORTHLIGHT_NATIVE_IMAGE_DIGEST=str(digest))
    env.pop('NORTHLIGHT_TEST_SAMPLER_BULK_MODE', None)
    if sampler_mode is not None:
        env['NORTHLIGHT_TEST_SAMPLER_BULK_MODE'] = str(sampler_mode)
    if mode == 'cpu':
        env['NORTHLIGHT_TEST_DISPLACEMENT_CPU'] = '1'
    cmd = [exes[kind], devices[backend], fixture / 'native-vs.bin', fixture / 'native-ps.bin', run, family, fp.COMPILED]
    result = subprocess.run(list(map(str, cmd)), cwd=run, env=env, capture_output=True, text=True, timeout=180)
    log = run / 'gpu.log'
    log.write_text(result.stdout + result.stderr)
    print(backend, kind, family, mode, variant, result.returncode, flush=True)
    result.check_returncode()
    if variant == 'candidate' and family != 'wmo':
        assert 'NATIVE_VERTEX_REUSE_PASS' in result.stdout
    if sampler_mode is not None:
        assert 'NATIVE_SAMPLER_READ_PASS' in result.stdout
    data = digest.read_bytes()
    assert data.strip(), f'No image readbacks in {run}'
    return dict(backend=backend, kind=kind, family=family, mode=mode, variant=variant,
                readbacks=len(data.splitlines()), digest_sha256=sha(digest),
                reuse_controls=result.stdout.count('NATIVE_VERTEX_REUSE_PASS'),
                pixel_reuse_controls=result.stdout.count('NATIVE_PIXEL_REUSE_PASS'), log=str(log))


def prepare_controls(root, receipt):
    """The runner waits for this producer. Consumers never write to its output."""
    from fixture_inputs import native_programs

    check_game(os.environ.get('NORTHLIGHT_TEST_ALLOW_RUNNING_GAME') == '1')
    exes = executables(receipt)
    devices = backends()
    programs = native_programs(root / 'programs')
    inputs = {str(p): sha(p) for p in [receipt, *devices.values(), *programs.glob('*/*.bin')]}
    rows = {}
    for case in cases(devices):
        rows[str(case)] = render(root, case, 'baseline', exes, devices, programs)
    assert executables(receipt) == exes
    assert all(sha(p) == digest for p, digest in inputs.items()), 'Control inputs changed during GPU verification'
    (root / 'controls.json').write_text(json.dumps(dict(inputs=inputs, results=rows), indent=2) + '\n')


if __name__ == '__main__':
    directory = fp.output_dir()
    build_receipt(directory / 'current')
    control = build_receipt(directory / 'control', control=True)
    # Direct use of this build helper must remain compile-only.
    if os.environ.get('NORTHLIGHT_TEST_INVENTORY'):
        prepare_controls(directory, control)
