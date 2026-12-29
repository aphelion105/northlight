"""Build the current Device once and validate both cold and warmed draw profiles."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
from d3d9_gpu_common_build import COMMON_SOURCES


def build_device(exe, env, log, *, root=fp.REPO, source=None, flags=None):
    if source is None and (shared := os.environ.get('NORTHLIGHT_TEST_SHARED_BUILD')):
        directory = Path(shared)
        receipt = json.loads((directory / 'device.json').read_text())
        shutil.copy2(directory / 'current.exe', exe)
        assert receipt == identity(exe), 'Shared Device build mismatch'
        return
    fp.build_fixture([
        fp.zig(), 'c++', '-target', fp.zig_target(), '-O2', '-UNDEBUG', '-std=c++17',
        '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
        *(flags if flags is not None else fp.test_include_flags()),
        source or fp.TESTS / 'pipeline_all_off_gpu.cpp',
        *(root / fp.src(s).relative_to(fp.REPO) for s in COMMON_SOURCES),
        '-luser32', '-luuid', '-o', exe,
    ], env=env, log=log, timeout=600)


def identity(exe):
    return {'target': fp.zig_target(), 'sha256': hashlib.sha256(exe.read_bytes()).hexdigest()}


def device_rows(output, *, warmed=False, legacy=False):
    for marker in ('ALL_OFF_PIPELINE_PASS', 'ALL_OFF_IMAGE_PASS'):
        assert marker in output, marker
    if not legacy:
        for marker in ('ALL_OFF_WORKER_PASS', 'ACTIVE_ROUTE_DEVICE_PASS'):
            assert marker in output, marker
    rows = []
    for line in output.splitlines():
        if line.startswith(('ALL_OFF_CPU ', 'ALL_OFF_FRAME_CPU ', 'ACTIVE_ROUTE_CPU ', 'ACTIVE_ROUTE_SETUP ')):
            rows.append(dict(re.findall(r'(\w+)=([^\s]+)', line), kind=line.split()[0]))
    for kind in ('ALL_OFF_CPU', 'ALL_OFF_FRAME_CPU'):
        group = [r for r in rows if r['kind'] == kind]
        assert sorted((int(r['mode']), int(r['round'])) for r in group) == [
            (m, n) for m in range(3) for n in range(3)
        ], (kind, group)
        if kind == 'ALL_OFF_FRAME_CPU':
            assert all(r['frames'] == '200' for r in group)
    setups = [r for r in rows if r['kind'] == 'ACTIVE_ROUTE_SETUP']
    assert len(setups) == (30 if warmed else 0), 'Unexpected draw warmup profile'
    return [r for r in rows if r['kind'] != 'ACTIVE_ROUTE_SETUP']


if __name__ == '__main__':
    out = fp.output_dir()
    out.mkdir(parents=True, exist_ok=True)
    exe = out / 'current.exe'
    build_device(exe, fp.zig_env(), out / 'compile.log')
    (out / 'device.json').write_text(json.dumps(identity(exe)))
