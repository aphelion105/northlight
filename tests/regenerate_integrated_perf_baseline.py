#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compile the integrated fog/composite reference in out. Keep the archived binaries intact."""
from pathlib import Path
import argparse
import hashlib
import json
import re
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / 'scripts/shaders')]
import northlight_paths as fp
from scripts.shaders.shader_sources import copy_sources, source_hashes, world_source_bytes, world_source_text
from shader_compiler import Compiler, validate_assembly

ENTRIES = ('WorldFog', 'FogClouds', 'WorldComposite')
FIXTURES = fp.TESTS / 'fixtures/performance-before'
REFERENCE = FIXTURES / 'integrated-current.json'


def sha(data):
    return hashlib.sha256(data).hexdigest()


def replace_once(source, old, new):
    assert source.count(old) == 1, old
    return source.replace(old, new)


def before_optimizations(source):
    # The lunar entry has its own interval clipping and scalar accumulator.
    # Restrict the reversions to the exact functions exercised by this fixture.
    support = (r'    // Skip whole world-grid intervals beyond the regional field support\.\n.*?\n'
               r'    \[loop\]for\(int i=first;i<(\d+)&&max\(0,\(i-offset\)\*stepLength\)<marchEnd;\+\+i\)\{')
    for name in ('worldFog', 'fogClouds'):
        start = source.index('float4 ' + name + '(')
        end = source.index('\n}', start)
        body, count = re.subn(support, r'    [loop]for(int i=0;i<\1&&max(0,(i-offset)*stepLength)<surface;++i){',
                              source[start:end], flags=re.S)
        assert count == 1, name
        if name == 'worldFog':
            for old, new in (
                ('float transmittance=1,directWeight=0;', 'float transmittance=1;float3 directScatter=0;'),
                ('directWeight+=transmittance*absorb*(', 'directScatter+=transmittance*absorb*sunSource*('),
                ('    float3 directScatter=sunSource*directWeight;\n', ''),
            ):
                body = replace_once(body, old, new)
        source = source[:start] + body + source[end:]

    # Restore paired taps, including the two extra rings on sky holes. Stop
    # after either tap if a ring sample raised the accumulated fog weight.
    source = replace_once(source, '[loop]for(int tap=0;tap<(searchSky&&fogTotal<=.00001?12:4);++tap){',
                          '''[loop]for(int pair=0;pair<(searchSky&&fogTotal<=.00001?6:2);++pair){
        [loop]for(int sub=0;sub<(pair<2||fogTotal<=.00001?2:0);++sub){
            int tap=pair*2+sub;''')
    source = replace_once(source,
                          'float row=floor(tap*.5),ring=(!prelit&&!baseLighting)?floor(tap*.25):0;\n'
                          '            float2 bit=float2(tap-row*2,row-ring*2);',
                          'float ring=(!prelit&&!baseLighting)?floor(pair*.5):0;\n'
                          '            float2 bit=float2(sub,pair-ring*2);')
    # Close the extra pair loop inside the original tent branch.
    end = '#endif\n    // The sky fallback fetches fog only when the inner tent has no match.'
    source = replace_once(source, end, '        }\n' + end)

    # The test binds zero to both registers in every scenario. Specialize only
    # the reference to those exact values so nested loops fit the 512-slot limit.
    for register, name in ((79, 'EffectCoverageInfo'), (80, 'CompositeWork')):
        source = replace_once(source, f'float4 {name} : register(c{register});', f'static const float4 {name}=0;')
    return source


def compile_reference(out, compatible=False):
    entry = fp.SHADERS / 'world_effects.hlsl'
    manifest = json.loads((fp.SHADERS / 'world-shader-build.json').read_text())
    inputs = source_hashes(entry)
    assert inputs == manifest['sources']
    assert sha(world_source_bytes(entry)) == manifest['source_sha256']
    assert inputs['auto_bump_normal.hlsl'] == manifest['bump_include_sha256']
    copy_sources(entry, out)
    path = out / 'IntegratedBefore.hlsl'
    path.write_bytes(before_optimizations(world_source_text(entry)).encode())
    compiler = Compiler(allow_compatible_binary=compatible)
    hashes = {}
    for name in ENTRIES:
        production = sha((fp.COMPILED / (name + '.bin')).read_bytes())
        assert production == manifest['shaders'][name]['sha256'], name
        binary = out / (name + '.bin')
        data, _ = compiler.compile(path, name, 'ps_3_0', binary)
        validate_assembly(binary.with_suffix('.bin.asm'), 'ps_3_0')
        assert sha(data) != production, name
        hashes[name] = dict(reference=sha(data), production=production)
    assert source_hashes(entry) == inputs
    return dict(optimized_source_sha256=manifest['source_sha256'], baseline_source_sha256=sha(path.read_bytes()),
                bump_include_sha256=manifest['bump_include_sha256'], shaders=hashes, **compiler.provenance)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument('--compatible-compiler', action='store_true')
    args = parser.parse_args()
    metadata = compile_reference(fp.out() / 'integrated-perf-baseline', args.compatible_compiler)
    REFERENCE.write_bytes((json.dumps(metadata, indent=2) + '\n').encode())
