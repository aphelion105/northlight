#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Exercise the actual Tideglass end-of-world copy decisions with tagged colour targets."""
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

root = fp.REPO / 'tideglass' / 'src' / 'render'
renderer = (root / 'renderer.cpp').read_text()
dive = (root / 'renderer_underwater.cpp').read_text().split('void Renderer::DrawUnderwater(', 1)[1]
finish = renderer.split('bool Renderer::Render(', 1)[1]
aa = renderer.split('void Renderer::Antialias(', 1)[1]
sky_gate = finish[finish.index('const bool needsSky ='):finish.index('const bool airDue =')]
copy = finish[finish.index('const bool observeAir ='):finish.index('if (copied)')]
passes = finish[finish.index('if (underwater)'):finish.index('if (overlay)')]
assert 'RememberSky(dev, depthTexture, m_sceneWithWater,' in finish
assert finish.index('RememberSky(') < finish.index('if (underwater)')
assert 'SetTarget(dev, m_sky[next])' in (root / 'renderer_sky.cpp').read_text()
# Use the production conditionals around the copy and both draw calls. A
# failed first copy must never publish a stale target to either consumer.
dive_gate = dive[dive.index('FAILED(target->GetDesc'):dive.index('++m_work')].strip()
aa_gate = aa[aa.index('if (!copied'):aa.index('dev->SetRenderTarget')].strip()
src = r"""
#include <cassert>
#include <cstdio>
#define FAILED(x) ((x)<0)
#define SUCCEEDED(x) ((x)>=0)
struct Surface {
    int value=0;
    int GetDesc(int* out){*out=1;return 0;}
};
struct Case {
    Surface colour{123},texture{-1};
    Surface* m_sceneWithWater=&texture;
    bool m_snapshotValid,failFirst;
    int attempts=0,under=-1,aa=-1;
    struct Options {bool antiAliasing,waterAtmosphere;} cfg;
    struct Environment {bool Available()const{return true;}} environment;
    Environment* m_environment=&environment;
    bool m_slimeCaptured=false;
    struct Lava {bool drewThisFrame=false;} m_lava;
    struct Capture {bool empty()const{return true;}} m_reflectionCaptureDirectory;
    bool EnsureSceneTargets(int,int){return true;}
    bool CopyToTexture(int,Surface* from,Surface* to){
        if(++attempts==1&&failFirst)return false;
        to->value=from->value;
        return true;
    }
    void DrawUnderwater(int dev,int,Surface* target,int,Options,int,bool copied){
        int desc=0;
        if (false || """ + dive_gate + r"""
        under=texture.value;
        target->value=under+76;
    }
    void Antialias(int dev,Surface* target,int,int,int,int,bool copied){
        int desc=0;
        """ + aa_gate + r"""
        aa=texture.value;
        target->value=aa*2;
    }
    void render(bool underwater,bool airDue,float highestRay){
        Surface* target=&colour;
        int dev=0,depthTexture=0,boundDepth=0,stencilBit=0,in=0,constants=0,targetDesc=0;
        """ + sky_gate + copy + r"""
        if(copied)assert(texture.value==colour.value);
        """ + passes + r"""
    }
};
int main(){
    for(unsigned flags=0;flags<256;++flags){
        Case c{};
        c.m_snapshotValid=flags&1;c.failFirst=flags&2;
        const bool dive=flags&4,aa=flags&8;
        c.cfg.antiAliasing=aa;
        c.cfg.waterAtmosphere=flags&16;
        c.m_slimeCaptured=flags&32;
        const bool due=flags&64,above=flags&128;
        c.render(dive,c.m_snapshotValid&&due,above?1.f:-1.f);
        const bool remember=c.m_snapshotValid&&(!c.cfg.waterAtmosphere||c.m_slimeCaptured||(due&&above));
        const int copies=int(remember)+dive+aa-(remember&&!c.failFirst&&(dive||aa));
        assert(c.attempts==copies);
        const bool failed=!remember&&c.failFirst;
        const int first=dive&&!failed?199:123;
        const bool applied=aa&&(dive||!failed);
        assert(c.under==(dive&&!failed?123:-1));
        assert(c.aa==(applied?first:-1));
        assert(c.colour.value==(applied?first*2:first));
    }
    std::puts("PASS 256 finished scene cases, exact inputs, refresh after underwater and retry on copy failure");
}
"""
out = fp.output_dir()
out.mkdir(parents=True, exist_ok=True)
unit = out / 'water_scene_copy.cpp'
unit.write_bytes(src.encode())
exe = unit.with_suffix('.exe')
subprocess.run([str(fp.zig()), 'c++', '-target', 'x86-windows-gnu', '-std=c++17',
                '-O2', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', str(unit), '-o', str(exe)],
               env=fp.zig_env(), check=True)
subprocess.run([str(exe)], check=True, timeout=30)
