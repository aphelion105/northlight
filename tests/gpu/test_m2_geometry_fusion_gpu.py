# northlight-test: requires=windows-gpu,zig,client,stormlib,d3d9,32bit
"""Exercise M2 geometry-mode capture and its opaque MRT route on Win32 D3D9."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys

import numpy as np

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
fp.use_source_modules()
from build_packages import dxvk_files
from extract_signatures import variants
from world_scene_builder import Assets, decode_blp
from windows_gpu_guard import processes
sys.path.insert(0, str(fp.SCRIPTS / 'shaders'))
from shader_compiler import Compiler


def read_image(path):
    data = path.read_bytes()
    magic, w, h, _, stride = struct.unpack_from('<5I', data)
    assert magic == 0x31524746 and stride == 16
    image = np.frombuffer(data, dtype='<f4', offset=20).reshape(h, w, 4)
    assert np.isfinite(image).all() and np.ptp(image[:, :, :3]) > .001
    return image


def prepare(folder):
    assets = Assets()
    try:
        tile = min(n for n in assets.providers if 'dalaran' in n and 'floor' in n and
                   n.endswith('.blp') and not n.endswith('_s.blp'))
        data = assets.read(tile)
        vertex = dict((i, c) for i, _, c in variants(assets.read(r'shaders\vertex\vs_3_0\diffuse_t1.bls')))
        for family in ('combiners_opaque', 'combiners_mod'):
            pixel = next(variants(assets.read(fr'shaders\pixel\ps_3_0\{family}.bls')))[2]
            (folder / (family + '.bin')).write_bytes(pixel)
    finally:
        assets.close()
    for level in range(10):
        w, h, pixels = decode_blp(data, max(1, 256 >> level))
        bgra = bytearray(pixels)
        bgra[0::4], bgra[2::4] = pixels[2::4], pixels[0::4]
        content = struct.pack('<5I', 0x31524746, w, h, 21, 4) + bgra
        (folder / f'source.fgr.{level}').write_bytes(content)
        if level == 0:
            (folder / 'source.fgr').write_bytes(content)
        if w == h == 1:
            break
    Compiler(allow_compatible_binary=True).compile(
        fp.SHADERS / 'auto_normal_preview.hlsl', 'PreviewBase', 'ps_3_0', folder / 'PreviewBase.bin')
    return vertex


def compare(out, exe, vertex, backend, scratch):
    cases = []
    for index in (1, 11, 21, 51):
        (out / 'terrain-vs.bin').write_bytes(vertex[index])
        for alpha in (False, True):
            pixel = 'combiners_mod' if alpha else 'combiners_opaque'
            (out / 'terrain-ps.bin').write_bytes((out / (pixel + '.bin')).read_bytes())
            images = []
            materials = []
            for fuse in (0, 1):
                env = fp.zig_env()
                env.update(NORTHLIGHT_TEST_M2_GEOMETRY_FUSION=str(fuse),
                           NORTHLIGHT_TEST_M2_SCRATCH=str(int(scratch)), DXVK_LOG_PATH=str(out))
                if alpha:
                    env['NORTHLIGHT_TEST_MATERIAL_ALPHA_TEST'] = '1'
                processes()
                run = subprocess.run([str(exe), str(backend), str(out) + '/', '12', '.7',
                                      'model4' if index == 51 else 'model'], cwd=out, env=env,
                                     text=True, capture_output=True, timeout=90)
                log = out / f'{backend.stem}-{index}-{pixel}-{fuse}.log'
                log.write_text(run.stdout + run.stderr)
                assert run.returncode == 0, log
                assert 'M2_GEOMETRY_FUSION mode=6 fused=0' in run.stdout
                assert f'M2_GEOMETRY_FUSION mode=8 fused={int(fuse and not alpha)}' in run.stdout
                images.append([read_image(out / (n + '.fgr')) for n in (
                    'm2-native-6', 'displacement-indexed', 'm2-native-8', 'displacement-zero')])
                capture = np.frombuffer((out / 'm2-capture.fgr').read_bytes(), '<f2', offset=20).reshape(-1, 4)
                occ = np.frombuffer((out / 'm2-occlusion.fgr').read_bytes(), 'u1', offset=20).reshape(-1, 4)
                packed = capture[:, 3] > 1
                assert packed.any() == bool(fuse and not alpha)
                cavity = np.where(packed, capture[:, 3].astype('f4') * 256 - 257, occ[:, 0])
                materials.append(np.column_stack([capture[:, :3], np.minimum(capture[:, 3], 1), cavity]))
            material_delta = np.abs(materials[0] - materials[1])
            # Same encoded FP16 normal, depth and coverage. The independent
            # R8 target and the packed value can differ by one rounding step.
            assert not material_delta[:, :4].any()
            assert material_delta[:, 4].max() <= (0 if alpha else 1)
            deltas = [float(np.max(np.abs(a - b))) for a, b in zip(*images)]
            error = np.abs(images[0][-1] - images[1][-1])
            cases.append(dict(index=index, alpha=alpha, max_abs=deltas,
                              material_max=material_delta.max(axis=0).tolist(),
                              max_rgba=error.max(axis=(0, 1)).tolist(),
                              rms=float(np.sqrt(np.mean(error**2))),
                              changed=int(np.any(error != 0, axis=-1).sum())))
            print(cases[-1], flush=True)
            assert max(deltas[:-1]) == 0 and not error[:, :, 3].any()
            # BumpFusedNative carries cavity as an 8-bit value in normal.a.
            # Only the lit RGB result for opaque, unchanged geometry may vary.
            assert deltas[-1] <= (0 if alpha else 1 / 4096)
    return cases


def x86_dxvk(folder):
    # Fusing an unchanged mesh is x86 only, so an x64 client's DXVK cannot stand in here.
    installed = fp.client_root() / 'renderer-backends/dxvk/dxvk_d3d9.dll'
    if fp.pe_arch(installed) == 'x86':
        return installed
    pinned = folder / installed.name
    pinned.write_bytes(dxvk_files()[0])
    return pinned


def main():
    processes()
    out = fp.output_dir() / 'm2-geometry-fusion'
    out.mkdir(parents=True, exist_ok=True)
    vertex = prepare(out)
    exe = out / 'model-fusion.exe'
    fp.build_fixture([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', '-O0', '-UNDEBUG',
                      '-DNORTHLIGHT_MATERIAL_MIRROR', '-DNORTHLIGHT_M2_GEOMETRY_TEST', '-Wno-microsoft-exception-spec',
                      '-DNORTHLIGHT_OBLIQUE_WIDTH=320', '-DNORTHLIGHT_OBLIQUE_HEIGHT=200',
                      *fp.test_include_flags(), str(fp.TESTS / 'auto_normal_oblique_gpu.cpp'),
                      '-luser32', '-luuid', '-o', str(exe)])
    backends = {
        'dxvk': x86_dxvk(out),
        'native': Path(os.environ['SystemRoot']) / 'SysWOW64/d3d9.dll',
    }
    results = {}
    for name, backend in backends.items():
        results[name] = dict(sha256=hashlib.sha256(backend.read_bytes()).hexdigest(),
                             cases=compare(out, exe, vertex, backend, name == 'dxvk'))
    (out / 'validation.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    main()
