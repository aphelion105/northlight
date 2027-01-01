#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig,vulkan,ray-query,world-cache-northrend timing prebuild slow
"""Hardware verification of GpuStaticWorldScene: incremental BLAS caching, TLAS reuse, eviction and Dalaran peak memory."""
import json
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp
sys.path.insert(0, str(fp.REPO / 'scripts'))
import build_vulkan_layer as layer  # noqa: E402
import vk_validation  # noqa: E402

SHADER = """#version 460
#extension GL_EXT_ray_query : require

layout(local_size_x = 64) in;

layout(set = 0, binding = 0) uniform accelerationStructureEXT topLevelAS;
layout(set = 0, binding = 1) readonly buffer Placements { uvec4 data[]; } placements;
layout(set = 0, binding = 2) readonly buffer Geometry0 { uint words[]; } geo0;
layout(set = 0, binding = 3) readonly buffer Geometry1 { uint words[]; } geo1;
layout(set = 0, binding = 4) readonly buffer Geometry2 { uint words[]; } geo2;
layout(set = 0, binding = 5) readonly buffer Geometry3 { uint words[]; } geo3;
layout(set = 0, binding = 6) readonly buffer Rays { vec4 rays[]; } rayIn;
layout(set = 0, binding = 7) writeonly buffer Hits { uvec4 hits[]; } hitOut;

layout(push_constant) uniform Push {
    uint count;
    uint commitNonOpaque;
} push;

uint readGeoWord(uint page, uint index) {
    if (page == 0u) return geo0.words[index];
    if (page == 1u) return geo1.words[index];
    if (page == 2u) return geo2.words[index];
    return geo3.words[index];
}

void main() {
    uint idx = gl_GlobalInvocationID.x;
    if (idx >= push.count) return;
    vec4 o = rayIn.rays[idx * 2u];
    vec4 d = rayIn.rays[idx * 2u + 1u];

    rayQueryEXT rq;
    rayQueryInitializeEXT(rq, topLevelAS, gl_RayFlagsNoneEXT, 0xFFu, o.xyz, o.w, d.xyz, d.w);
    while (rayQueryProceedEXT(rq)) {
        if (push.commitNonOpaque != 0u &&
            rayQueryGetIntersectionTypeEXT(rq, false) == gl_RayQueryCandidateIntersectionTriangleEXT) {
            rayQueryConfirmIntersectionEXT(rq);
        }
    }

    if (rayQueryGetIntersectionTypeEXT(rq, true) == gl_RayQueryCommittedIntersectionTriangleEXT) {
        uint custom = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(rq, true));
        uint geom = uint(rayQueryGetIntersectionGeometryIndexEXT(rq, true));
        uint prim = uint(rayQueryGetIntersectionPrimitiveIndexEXT(rq, true));
        float t = rayQueryGetIntersectionTEXT(rq, true);

        uvec4 p0 = placements.data[custom * 2u];
        uvec4 p1 = placements.data[custom * 2u + 1u];
        uint categoryMask = p0.z;
        uint page = p0.w;
        uint solidBase = p1.x;
        uint solidCount = p1.y;
        uint cutoutCount = p1.w;
        uint localTri = (geom == 0u && solidCount > 0u) ? prim : (solidCount + prim);
        uint idsWord = (solidBase + solidCount + cutoutCount) * 3u;
        uint matId = readGeoWord(page, idsWord + localTri);

        hitOut.hits[idx * 2u] = uvec4(1u, custom, geom, prim);
        hitOut.hits[idx * 2u + 1u] = uvec4(floatBitsToUint(t), categoryMask, page, matId);
    } else {
        hitOut.hits[idx * 2u] = uvec4(0u);
        hitOut.hits[idx * 2u + 1u] = uvec4(0u);
    }
}
"""


def compile_probe_shader(generated: Path) -> None:
    src = generated / 'static_scene_probe.comp'
    spv = generated / 'static_scene_probe.spv'
    hdr = generated / 'static_scene_probe_comp.h'
    src.write_text(SHADER, encoding='utf-8')
    subprocess.run([str(layer.glslang(None)), '-V', '--target-env', 'vulkan1.2', '-o', str(spv), str(src)], check=True)
    words = [int.from_bytes(spv.read_bytes()[i:i + 4], 'little') for i in range(0, spv.stat().st_size, 4)]
    body = ',\n'.join('  ' + ', '.join(f'0x{w:08x}u' for w in words[i:i + 8]) for i in range(0, len(words), 8))
    hdr.write_text(f'#pragma once\n#include <cstdint>\nstatic const uint32_t static_scene_probe_comp_spv[] = {{\n{body}\n}};\n',
                   encoding='utf-8')


out = fp.output_dir() / 'static-scene-gpu'
generated = out / 'generated'
generated.mkdir(parents=True, exist_ok=True)
compile_probe_shader(generated)
exe = out / 'static-scene-gpu.exe'
command = [str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu', '-std=c++20', '-O2', *fp.test_include_flags(),
           '-I', str(fp.SRC / 'vklayer'), '-I', str(generated), '-I', str(layer.headers(None)),
           str(Path(__file__).with_suffix('.cpp')), str(fp.src('world_gi.cpp')), '-o', str(exe)]
fp.build_fixture(command, env=fp.zig_env(), log=out / 'compile.log')
fp.build_only_done()

env = {k: v for k, v in os.environ.items() if k not in ('VK_INSTANCE_LAYERS', 'VK_LOADER_LAYERS_ENABLE')}
env['VK_LOADER_LAYERS_DISABLE'] = '~implicit~'   # overlays and ReShade stay out
if not os.environ.get(vk_validation.KNOB):
    os.environ[vk_validation.KNOB] = str((out / 'validation').resolve())
logs = []


def run(*arguments):
    result = subprocess.run([str(exe), *map(str, arguments)], env=vk_validation.from_knob(dict(env), logs=logs),
                            capture_output=True, text=True, timeout=600)
    print(result.stdout + result.stderr, end='', flush=True)
    return result


report = []
scratch = out / 'synthetic-tiles'
result = run('synthetic', scratch)
assert result.returncode == 0 and 'STATIC_SCENE_GPU_DONE' in result.stdout, f'synthetic static scene failed ({result.returncode})'
report.append(result.stdout)

cache = fp.world_cache(required=False, map_name='Northrend')
if cache:
    result = run('dalaran', cache)
    assert result.returncode == 0 and 'STATIC_SCENE_GPU_DONE' in result.stdout, f'dalaran peak check failed ({result.returncode})'
    report.append(result.stdout)
else:
    print('SKIP sub-case: Dalaran peak memory (need the client world cache)')

vk_validation.check_logs(logs)
(out / 'report.txt').write_text(''.join(report), encoding='utf-8')
validated = len(logs) == len(report)
evidence = dict(pass_=validated and bool(cache), synchronization_validation=validated, dalaran=bool(cache))
(out / 'validation.json').write_text(json.dumps(evidence, indent=2) + '\n', encoding='utf-8')
if not evidence['pass_']:
    raise SystemExit('Incomplete Group 1 evidence: full acceptance requires synchronization validation and Dalaran peak memory.')
print('STATIC_SCENE_GPU_PASS: incremental BLAS caching, eviction and TLAS ray-query checks passed')
