#!/usr/bin/env python3
# northlight-test: requires=zig,windows-exe
"""Run production context gates: an unfogged actor must not hide later world fog."""
from pathlib import Path
import os
import runpy
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp


def main():
    test = runpy.run_path(str(ROOT / 'tests/test_model_world_context.py'))
    method = test['method']
    harness = test['HARNESS'].split('int main(){')[0]
    harness = harness.replace('#include <map>', '#include <map>\n#include <memory>\n#include "legacy_fog.h"')
    harness = harness.replace('struct World {', '''struct World {
    NorthlightLegacyFog::Constants legacyFog;
    NorthlightLegacyFog::Hold legacyFogHold;
    struct Active {std::string map="Northrend";} activeValue;Active* active=&activeValue;
    DWORD parityTime=0;
    DWORD visualTime()const{return parityTime?parityTime:GetTickCount();}
''')
    harness = harness.replace('Ext* d;bool', 'explicit World(Ext* device):d(device){}\nExt* d;bool')
    harness = harness.replace('std::map<IDirect3DVertexShader9*,Capture> captureShaders;',
                              'std::map<IDirect3DVertexShader9*,Capture> captureShaders;\nstd::map<IDirect3DVertexShader9*,Capture> wmoShaders;')
    harness = harness.replace('assert(reg==30)', 'assert(reg==12||reg==30)')
    terrain = method('src/world/world_renderer.h', 'void terrainContext(').split('float view[16]')[0] + 'valid=true;}'
    wmo = method('src/world/world_renderer.h', 'template<class AdmitDepth> bool wmoContext(')
    wmo = wmo.split('char map[64]')[0] + 'valid=admitDepth();return valid;}'
    harness = harness.replace('void terrainContext(){valid=true;}', terrain)
    harness = harness.replace(method('tests/test_model_world_context.py', 'template<class AdmitDepth> bool wmoContext('), wmo)
    getter = method('src/world/world_renderer.h', 'const NorthlightLegacyFog::Constants& legacyFogConstants(')
    harness = harness.replace('__MODEL__', test['MODEL'] + '\n' + getter)
    harness = (harness.replace('__MENU__', test['MENU']).replace('__BEFORE__', test['BEFORE'])
               .replace('__ORDINARY__', test['ORDINARY']).replace('__MATERIAL__', test['MATERIAL'])
               .replace('__PROJECTION__', test['PROJECTION']).replace('__TERRAIN_DEPTH__', test['TERRAIN_DEPTH']))
    # Model-context reads are injected as in the existing production-gate test.
    # Only the already-valid terrain/WMO prefix is under test here.
    harness += r'''
int main(){
    const bool expectBug=EXPECT_FOG_BUG;unsigned cases=0;
    auto* shader=reinterpret_cast<IDirect3DVertexShader9*>(1);
    for(unsigned kind=0;kind<2;++kind){
        Device p;p.world->captureShaders[shader].fog=false;p.beforeDraw(shader);
        assert(p.world->hasContext()&&!p.world->legacyFogKnown);
        p.vc.skinned=false;p.vc.entry=kind?0:1;p.vc.wmo=kind!=0;
        p.world->wmoShaders[shader]=World::Capture{};
        p.beforeDraw(shader);
        assert(p.world->hasContext()&&p.terrain);
        assert(p.world->legacyFogKnown!=expectBug);++cases;
    }
    {Device p;p.world->captureShaders[shader].fog=false;p.beforeDraw(shader);
     p.vc.skinned=false;p.vc.entry=1;p.viewportOK=false;p.beforeDraw(shader);
     assert(!p.world->legacyFogKnown);++cases;}
    {Device p;p.world->captureShaders[shader].fog=false;p.beforeDraw(shader);
     p.vc.skinned=false;p.vc.wmo=true;p.viewportOK=false;
     p.world->wmoShaders[shader]=World::Capture{};p.beforeDraw(shader);
     assert(!p.world->legacyFogKnown);++cases;}
    {Device p;auto& w=*p.world;NorthlightLegacyFog::Constants fog;
     fog.parameters[0]=-.02f;fog.parameters[3]=1;fog.color[0]=.55f;fog.color[1]=.32f;fog.color[2]=.12f;
     w.legacyFogHold.update("Northrend",fog,true,GetTickCount());
     assert((w.legacyFogConstants().parameters[3]>.99f)!=expectBug);++cases;
     w.activeValue.map="Kalimdor";assert(w.legacyFogConstants().parameters[3]==0);++cases;
     w.activeValue.map="Northrend";w.legacyFogKnown=true;w.legacyFog=NorthlightLegacyFog::Constants{};
     assert(w.legacyFogConstants().parameters[3]==0);++cases;
     w.legacyFogKnown=false;w.legacyFogHold.lastUpdate=GetTickCount()-NorthlightLegacyFog::Hold::HoldMs-1;
     assert(w.legacyFogConstants().parameters[3]==0);++cases;}
    if(!expectBug){Device p;auto& w=*p.world;NorthlightLegacyFog::Constants fog;
     fog.parameters[3]=1;w.parityTime=1200;w.legacyFogHold.update("Northrend",fog,true,w.parityTime-16);
     assert(w.legacyFogConstants().parameters[3]==1);++cases;
     w.parityTime+=NorthlightLegacyFog::Hold::HoldMs;
     assert(w.legacyFogConstants().parameters[3]==0);++cases;}
    std::printf("AO fog capture: %u cases, %s\n",cases,expectBug?"original regression reproduced":"PASS");
}
'''
    output = fp.output_dir()
    output.mkdir(parents=True, exist_ok=True)
    cpp, exe = output / 'fog-capture.cpp', output / 'fog-capture.exe'
    cpp.write_text(harness, encoding='utf-8')
    expected = '--expect-bug' in sys.argv
    subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17', '-O2', '-UNDEBUG',
                    '-DEXPECT_FOG_BUG=' + str(int(expected)), *fp.include_flags(), str(cpp), '-luser32', '-o', str(exe)],
                   env=fp.zig_env(), check=True)
    subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    main()
