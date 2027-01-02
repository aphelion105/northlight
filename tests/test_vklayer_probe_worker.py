#!/usr/bin/env python3
# northlight-test: requires=zig,vulkan-headers
"""Exercise the Vulkan GI solver and request submission on two tiny maps, with and without a mock ray query device."""
from pathlib import Path
import platform
from struct import pack
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer

out = fp.output_dir()
vk = fp.SRC / 'vklayer'
source = (vk / 'probe_gi.inl').read_text(encoding='utf-8')
worker = source[:source.index('void run(Device*')]
worker = worker.replace('#include "gpu_probe_solve_comp.h"\n', '')
if platform.machine().lower() in ('amd64', 'x86_64'):
    logic = (fp.TESTS / 'vklayer_logic.cpp').read_text(encoding='utf-8')
    mocks = [logic[logic.index(f'struct {name}'):] for name in ('IndexDevice {', 'StaticDevice:', 'ProbeQueueDevice:')]
    (out / 'probe_worker_mock.inc').write_text('\n'.join(mock[:mock.index('\n};') + 3] for mock in mocks) + '\n', encoding='utf-8')
else:
    # The GPU scene is x64 only.
    start = worker.index('template<class Superseded,class Publish>\nvoid dispatchGpuBatch(')
    worker = worker[:start] + 'template<class... Args> void dispatchGpuBatch(Args&&...){}' + worker[worker.index('\n}\n', start) + 2:]
worker = worker.replace('    Lighting light;', '    failLightAllocation();\n    Lighting light;')
worker = worker.replace('    nlvk::ProbeGi::Atlas fallback;', '    CheckedFallback fallback;')
worker = worker.replace('std::make_shared<BVH>()', 'actorAllocation()')
worker = worker.replace('next->buildActor(', 'buildActor(*next,')
(out / 'probe_worker_solve.inc').write_text(worker + '}\n', encoding='utf-8')
loop = source[source.index('void run(Device*'):source.index('}   // namespace probegi')]
loop = loop.replace('std::make_unique<NorthlightLocalLights::Cache>(', 'newLights(')
loop = loop.replace('if(ok)continue;', 'if(ok)return;')
loop = loop.replace('std::chrono::milliseconds(3000)', 'std::chrono::milliseconds(1)')
(out / 'probe_worker_loop.inc').write_text(loop, encoding='utf-8')
start = source.index('    std::lock_guard<std::mutex> lock(gi.mutex);', source.index('void probeGiRequest('))
submit = source[start:source.index('\n}', start)].replace('std::thread(probegi::run,', 'launch(probegi::run,')
(out / 'probe_worker_submit.inc').write_text(submit, encoding='utf-8')

# The two maps use the same model translated to different heights below the camera.
cache = out / 'world-cache'
(cache / 'models').mkdir(exist_ok=True, parents=True)
key = bytes([1]) * 32
model = pack('<4s4I', b'FGS2', 2, 3, 1, 1)
for x, y in ((-100, -100), (100, -100), (0, 100)):
    model += pack('<8f', x, y, 0, 0, 0, 1, 0, 0)
model += pack('<4I3f2IfI', 0, 1, 2, 0, .5, .5, .5, 0, 0, 0, 0)
(cache / 'models' / (key.hex() + '.fgs')).write_bytes(model)
for name, z in (('A', -64), ('B', -2)):
    (cache / name).mkdir(exist_ok=True)
    instance = pack('<32sQI18f', key, 1, 1, -100, -100, z, 100, 100, z,
                    1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, z)
    (cache / name / '32_32.fg3').write_bytes(pack('<4sII', b'FGS3', 3, 1) + instance)

exe = out / ('probe-worker' + ('.exe' if sys.platform == 'win32' else ''))
fp.build_fixture([str(fp.zig()), 'c++', '-std=c++20', '-O0', '-Wall', '-Werror', '-UNDEBUG',
                  '-DNORTHLIGHT_WINDOWS_GI_WORKERS=1', '-I', out, '-I', vk, '-I', layer.headers(None),
                  *fp.test_include_flags(), fp.TESTS / 'vklayer_probe_worker.cpp', fp.src('world_gi.cpp'), '-o', exe])
subprocess.run([str(exe)], cwd=out, check=True, timeout=30)
