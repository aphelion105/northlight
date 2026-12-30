#!/usr/bin/env python3
# northlight-test: requires=zig
"""Bounded native-light bridge: executable checks and actual renderer wiring."""

from source_units import source_text
from pathlib import Path
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

with tempfile.TemporaryDirectory(prefix='northlight-equipment-') as tmp:
    world = fp.src('world_renderer.h').read_text()
    capture = world[world.index('    void captureEquipmentLights('):world.index('    const NorthlightNativeLights::Point* nativeDirectSource(')]
    (Path(tmp)/'equipment_capture_body.inc').write_text(capture, encoding='utf-8')
    for flags in (['-O0'], ['-O2']):
        exe = Path(tmp)/('test.exe' if sys.platform == 'win32' else 'test')
        for source in ('test_equipment_lights.cpp', 'equipment_capture_mirror.cpp'):
            if source=='equipment_capture_mirror.cpp' and sys.platform!='win32':continue
            target=['-target',fp.zig_target()] if sys.platform=='win32' else []
            if source=='equipment_capture_mirror.cpp':target+=['-Wno-microsoft-exception-spec']
            subprocess.run([str(fp.zig()), 'c++', *target, '-std=c++17', *flags, '-UNDEBUG', '-Wall', '-Wextra', '-Werror',
                            *fp.test_include_flags(), '-I'+tmp, str(fp.TESTS/source), '-o', str(exe)],
                           check=True, env=fp.zig_env())
            subprocess.run([str(exe)], check=True)

renderer = source_text(fp.src('renderer.cpp'))
world = source_text(fp.src('world_renderer.h'))
assert 'NorthlightNativeLights::requested.store(enabled&&world&&world->sceneLightsOn(),' in renderer
assert 'if(sceneLightsOn()&&active)NorthlightNativeLights::frame(' in world
assert 'const bool terrainLights=extraTerrain||contains(kTerrainVS,h);' in renderer
assert 'const bool receiver=m2ShaderFamily(h)==3||world->recognizesWmo(*out)||terrainLights;' in renderer
assert 'world->registerNativePointShader(*out,receiver?words.data():nullptr,receiver?words.size():0,m2ShaderFamily(h)==3,extraTerrain);' in renderer
assert 'if(count&&world->equipmentLightsOn())world->captureEquipmentLights(vs,worldDepth);' in renderer
capture = world[world.index('    void captureEquipmentLights('):world.index('    unsigned spellLayerSetting()')]
assert capture.index('equipmentCapture.take(actor,') < capture.index('GetVertexShaderConstantF(Equipment::BankFirst,readBank,Equipment::BankRows)')
assert 'const bool actor=isSkinnedShader(shader)' in capture
assert 'equipmentLights.admit(bank,it->second,actor)' in capture
assert capture.index('ds.p!=mainDepth') < capture.index('GetVertexShaderConstantF(Equipment::BankFirst,readBank,Equipment::BankRows)')
assert capture.index('std::isfinite(q[i])') < capture.index('GetVertexShaderConstantF(Equipment::BankFirst,readBank,Equipment::BankRows)')
assert 'equipmentLights.output.data()' in world and 'equipmentLights.publish(visualTime(),' in world
assert 'equipmentLights.observe(values[i],now,' in capture and 'const auto now=visualTime();' in capture
assert 'GetRenderTargetData' not in capture and 'LockRect' not in capture
bank = fp.src('world_frame_constants.inl').read_text()
assert 'actorCandidates=%u' in bank and 'domainRejected=%u' in bank and 'selfYards=%.2f' in bank
print('actual renderer: cached live banks without admission cutoff, main depth/projection gates, bounded native fallback, source diagnostics, existing local/fog batches, no texture/GPU readback PASS')
