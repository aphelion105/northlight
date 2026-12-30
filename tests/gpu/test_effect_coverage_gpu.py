#!/usr/bin/env python3
# northlight-test: requires=windows-gpu,zig,d3dcompiler,d3d9
"""Native alpha layers retain coverage through early drains and world composition."""

import os
from pathlib import Path
import subprocess
import sys
sys.path[:0] = [str(Path(__file__).resolve().parents[2]), str(Path(__file__).resolve().parents[1])]
import northlight_paths as fp
from source_units import source_text
sys.path.insert(0, str(fp.REPO/'scripts/shaders'))
from shader_compiler import Compiler

renderer = source_text(fp.src('renderer.cpp'))
world = fp.src('world_renderer.h').read_text()
assert renderer.count('auto draw=[&]{return submitGameDraw(') == 4
submission = renderer[renderer.index('    template<class Draw> HRESULT submitGameDraw('):renderer.index('    // 0.3.187: the four draw entry points')]
direct, regular = submission.split('return hdrDraw([&]{', 1)
assert regular.index('effectCoverageDraw(') < regular.index('auroraNativeDraw(') < regular.index('nativeLocalSubmit(')
layer, opaque = direct.split('if(ordered&&hybridNormalDraw&&hybridNormalDraw->ordinary', 1)
assert layer.index('submitPlainLayer()') < layer.index('effectCoverageDraw(') < layer.index('nativeLocalSubmit(final)')
assert opaque.index('prechecked,false)||ordinaryActor()') < opaque.index('effectCoverage.endBatch()') < opaque.index('nativeLocalSubmit(')
assert opaque.count('nativeLocalSubmit(') == layer.count('nativeLocalSubmit(') == 1
coverage_args = renderer.split('autoBump->nativeDisplacement():nullptr,effectCoverage.nativePixel(),', 1)[1]
assert coverage_args.lstrip().startswith('hdrEncodedDraw()&&drawRenderState(D3DRS_ZWRITEENABLE)&&!drawRenderState(D3DRS_ALPHABLENDENABLE)&&hdrBackTarget())')
assert 'owner.effectCoverageDraw([&]{return args.submit(device);},true)' in renderer
assert 'void spellSync(){effectCoverage.endBatch();' in renderer
assert 'effectCoverage.texture(ext,saved.targets[0],&resolvedAlpha)' in renderer
assert 'world->setEffectCoverage(rain?rain:coverage,rain||effectCoverage.hasEmission());' in renderer
assert 'NorthlightEffectCoverage::Capture::bind(ext,coverage,effectCoverage.hasEmission());' in renderer
assert 'effectCoverage.colorWrite(rawDestination)' in renderer and 'effectCoverage.colorWrite(rawSurface)' in renderer
coverage = renderer[renderer.index('HRESULT effectCoverageDraw('):renderer.index('    template<class Draw> HRESULT projectedDraw(')]
assert 'ext->peekVertexShader(vertex)' in coverage and 'ext->GetVertexShader(&vertex)' in coverage
assert 'vsTags.find(vertex)' in coverage and 'if(releaseVertex)drop(vertex);' in coverage
assert '(entry&kUnlitTag)' in coverage and 'NorthlightSpellLayer::Family::Particle)' in coverage
assert 'NorthlightSpellLayer::Family::ParticleUnlit)' in coverage
assert 'const DWORD writes=drawRenderState(D3DRS_COLORWRITEENABLE);' in coverage
assert 'const bool marker=!replay&&questMarkerDraw;' in coverage
assert 'nameAlpha?Write::Alpha:classify(effectCoverage.active(),zWrite&&!marker&&!faded,blend,src,dst,op,writes,nativeOverlay||marker)' in coverage
assert 'lastVs' not in coverage and 'replay)' in coverage
# c79 is reused by the normals pass: bind it afresh for the final stage.
composite=fp.src('world_composite.h').read_text()
composite_input = world[world.index('const NorthlightWorldComposite::Input compositeInputs{'):world.index('const auto composition=composite.draw(')]
assert 'effectEmission,prelitDaylightCurrent' in composite_input and 'effectCoverage,materialOcclusion' in composite_input
assert composite.index('NorthlightEffectCoverage::Capture::bind(d,in.effectCoverage,in.effectEmission);') < composite.index('ok=check(quad(),"world composite");')
assert 'effectCoverage=nullptr;' in world

out = fp.output_dir()
source = out/'native.hlsl'
source.write_text('float4 Color:register(c0); float4 Native():COLOR0 {return Color;}\n'
                  'struct O {float4 c:COLOR0;float4 m:COLOR1;}; O NativeMRT(){O o;o.c=Color;o.m=Color;return o;}\n')
compiler = Compiler(allow_compatible_binary=True)
for sm in (2, 3):
    compiler.compile(source, 'Native', f'ps_{sm}_0', out/f'native{sm}.bin')
    compiler.compile(source, 'NativeMRT', f'ps_{sm}_0', out/f'native-mrt{sm}.bin')
exe = out/'effect-coverage.exe'
x64 = os.environ.get('NORTHLIGHT_TEST_X64') == '1'
fp.build_fixture([str(fp.zig()), 'c++', '-target', 'x86_64-windows-gnu' if x64 else 'x86-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
                '-Wno-return-type', *fp.include_flags(), str(fp.TESTS/'effect_coverage_gpu.cpp'),
                '-luser32', '-o', str(exe)])
backend = os.environ.get('NORTHLIGHT_TEST_D3D9', str(Path(os.environ['WINDIR'])/('System32' if x64 else 'SysWOW64')/'d3d9.dll'))
run = subprocess.run([str(exe), str(fp.COMPILED), backend, str(out), os.environ.get('NORTHLIGHT_TEST_MRT_MSAA', '0')], cwd=out, text=True, capture_output=True, timeout=120)
(out/'gpu.log').write_text(run.stdout+run.stderr)
print(run.stdout+run.stderr, end='')
run.check_returncode()
assert 'EFFECT_COVERAGE_PASS' in run.stdout
if os.environ.get('NORTHLIGHT_TEST_MRT_MSAA') == '1':
    assert 'EFFECT_COVERAGE_ATTACHMENT_PASS' in run.stdout
