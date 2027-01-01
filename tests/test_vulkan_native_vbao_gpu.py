#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan
"""Compare all three linked Vulkan VBAO kernels with their SM3 mask on a depth groove."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import struct
import subprocess
import sys

from vklayer_fixture_files import scene_command

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.SCRIPTS))
import build_vulkan_layer as layer
import vk_validation
from integrations.wowdecomp.build_vulkan_effects import vbao_sources


out = fp.output_dir()
exe = out / 'native-vbao-gpu.exe'
compiler = [str(layer.glslang(None)), '-V', '-Os', '--target-env', 'vulkan1.0', '--spirv-val']
subprocess.run([*compiler, fp.SRC / 'vklayer/effect.vert', '-o', out / 'hdr_fullscreen.vert.spv'], check=True)
fp.build_fixture(scene_command(fp, layer.headers(None), exe))
env = {k: v for k, v in os.environ.items()
       if not k.startswith(('NORTHLIGHT_VKLAYER_', 'NORTHLIGHT_TEST_')) and k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'
logs = []
def run_variant(spec):
    entry, source, expanded = spec
    name = entry + ('_lanes' if expanded else '')
    fragment = out / (name + '.frag')
    fragment.write_text(('#define NORTHLIGHT_VBAO_SM3 1\n' if expanded else '') + source, encoding='utf-8')
    binary = name + '.spv'
    subprocess.run([*compiler, '-D', '--hlsl-dx9-compatible', '-e', 'main', '-I' + str(fp.SHADERS),
                    fragment, '-o', out / binary], check=True)
    run_env = dict(env, NORTHLIGHT_TEST_NATIVE_VBAO=binary)
    local_logs = []
    vk_validation.from_knob(run_env, logs=local_logs)
    subprocess.run([exe, out / name, out], env=run_env, check=True, timeout=60)
    data = (out / (name + '.fp16')).read_bytes()
    assert len(data) == 320 * 180 * 8
    pixels = list(struct.iter_unpack('<4e', data))
    assert all(rgb == [0.25, 0.5, 0.75] and 0 <= a <= 1 for *rgb, a in pixels), name
    alpha = [p[3] for p in pixels]
    assert all(v == 1 for i, v in enumerate(alpha) if i % 320 < 64), name
    assert sum(v < 0.99 for v in alpha) > 100, name
    return entry, expanded, alpha, local_logs
specs = [(entry, source, expanded) for entry, source in vbao_sources(fp.SHADERS).items() for expanded in (False, True)]
with ThreadPoolExecutor(max_workers=len(specs)) as pool:
    variant_results = list(pool.map(run_variant, specs))
images = {}
for entry, expanded, alpha, local_logs in variant_results:
    logs.extend(local_logs)
    if expanded:
        assert images[entry] == alpha, f'{entry} packed and expanded masks disagree'
    else:
        for other in images.values():
            assert sum(abs(a - b) > .001 for a, b in zip(alpha, other)) > 100, entry
        images[entry] = alpha
        print(f'{entry} minimum groove visibility {min(alpha):.4f}')
vk_validation.check_logs(logs)
assert len(images) == 3
print('Native Vulkan VBAO passed all tiers, RGB preservation and per-pixel mask equivalence')
