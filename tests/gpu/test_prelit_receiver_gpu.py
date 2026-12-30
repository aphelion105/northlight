# northlight-test: requires=windows-gpu,zig,client,stormlib,d3d9 shared-build=d3d9_gpu_common_build.py
"""Edited interior shaders retain their mask and colour under directional removal."""
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from d3d9_gpu_common_build import common_inputs
import windows_gpu_guard
import asset_hashes

fp.use_source_modules()
from world_scene_builder import Assets
from extract_signatures import variants
from extract_m2_shader_families import collect

windows_gpu_guard.processes(allow_game=not bool(os.environ.get('NORTHLIGHT_LIGHTING_BENCH')))
out = fp.output_dir()
assets = Assets(archives='stock')
try:
    programs = {i: code for i, _, code in variants(assets.read('shaders/vertex/vs_3_0/MapObjDiffuse_T1.bls'))}
    (_, _, grass), *_ = variants(assets.read('shaders/vertex/vs_3_0/DetailDoodad.bls'))
    hashes = asset_hashes.resolve(fp.TESTS / Path(__file__).name, assets)
finally:
    assets.close()
(out/'grass.bin').write_bytes(grass)
for name, index in [('prelit', 0), ('lit', 1)]:
    (out/(name+'.bin')).write_bytes(programs[index])
models = collect(fp.client_root())[0]
(out/'model.bin').write_bytes(models[hashes['model']][1])
(out/'tower-player.bin').write_bytes(models[hashes['tower_player']][1])
# vs_3_0 Diffuse_T1 #1: lit rigid doodad (no bone palette).
(out/'rigid-model.bin').write_bytes(models[hashes['rigid_model']][1])
if os.environ.get('NORTHLIGHT_CAPTURE_MODEL_VERTEX'):
    (out/'captured-model.bin').write_bytes(Path(os.environ['NORTHLIGHT_CAPTURE_MODEL_VERTEX']).read_bytes())
else:
    (out/'captured-model.bin').unlink(missing_ok=True)
if os.environ.get('NORTHLIGHT_CAPTURE_VERTEX'):
    (out/'foreign.bin').write_bytes(Path(os.environ['NORTHLIGHT_CAPTURE_VERTEX']).read_bytes())
else:
    (out/'foreign.bin').unlink(missing_ok=True)
exe = out/'prelit-receiver.exe'
fp.build_fixture([str(fp.zig()), 'c++', '-target', fp.zig_target(), '-O0', '-UNDEBUG',
                '-std=c++17', '-Wno-microsoft-exception-spec', '-DIMGUI_USER_CONFIG="northlight_imconfig.h"',
                *fp.test_include_flags(), '-I'+str(fp.TESTS), str(fp.TESTS/'prelit_receiver_gpu.cpp'),
                *(str(p) for p in common_inputs()), '-luser32', '-luuid', '-o', str(exe)])
backends = [fp.system_d3d9(),
            fp.client_root()/'renderer-backends/dxvk2/dxvk2_d3d9.dll',
            fp.client_root()/'renderer-backends/dxvk/dxvk_d3d9.dll']
def run_backend(item):
    index, backend = item
    folder = out/str(index); folder.mkdir(exist_ok=True)
    (folder/'northlight-renderer.ini').write_text('[Renderer]\nSettingsOverlay=0\nExperimentalHDR=0\n')
    run = subprocess.run([str(exe), str(backend), str(folder), str(out)], cwd=folder,
                         env={**fp.zig_env(), 'DISABLE_VULKAN_OBS_CAPTURE': '1', 'DXVK_LOG_PATH': str(folder)},
                         capture_output=True, text=True, timeout=180)
    (folder/'gpu.log').write_text(run.stdout+run.stderr)
    print(run.stdout+run.stderr, flush=True); run.check_returncode()
    assert 'PRELIT_RECEIVER_GPU_PASS' in run.stdout
    assert 'GRASS_RECEIVER_PASS' in run.stdout
    if not os.environ.get('NORTHLIGHT_LIGHTING_BENCH'):
        assert 'UNMARK_RUN_GPU_PASS' in run.stdout
    return dict(backend=str(backend), output=run.stdout)
with ThreadPoolExecutor(max_workers=len(backends)) as pool:
    runs = list(pool.map(run_backend, enumerate(backends)))
(out/'validation.json').write_text(json.dumps(dict(pass_=True, runs=runs,
    scope='Real shader registration and authored colour/shadow endpoints through WorldRenderer; not a replay of the supplied screenshots.'), indent=2)+'\n')
