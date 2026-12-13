#!/usr/bin/env python3
# northlight-test: requires=cxx
"""Horizon haze: numeric reference of the WorldComposite term, native tests of the
real CPU policy (horizon_haze.h, clang++ plain and ASan/UBSan) and source/manifest
integration checks. Not a GPU or appearance benchmark; no game, Wine or GPU.

Checks the current shader manifest and bytecode alongside the haze integration.
"""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from scripts.shaders.shader_sources import world_source_bytes, world_source_text
import hashlib
import json
import math
import random
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
LOG2E = 1.44269504

# northlight-renderer.log of 0.3.153: the two known terrain fog sets (Pz=+1) and far clip.
FOG_SETS = {'default': (-0.0017645, 1.0, 1.0), 'tanaris': (-0.0015527, 0.690, 1.0)}
FAR = 727.12


def clamp(v, lo, hi):
    return min(max(v, lo), hi)


# ---- CPU policy mirror (horizon_haze.h) ----
def fog_end(p, pz, known=True):
    if not known:
        return 0.
    slope = -p[0]*pz
    return p[1]/slope if slope > 0 and p[1] > 0 else 0.


def effective_end(end, far):
    return clamp(end if end > 0 else far, min(100, far), far)


def shape(end, start=75, band=6, terrain=1):
    s0 = end*start*.01
    return s0, (1/max(end-s0, 1) if terrain else 0.), LOG2E/math.sin(math.radians(band))


# ---- Shader mirror (world_effects.hlsl horizonHaze) ----
def amount(elevation, view_z, sky, s0, ramp, band_k, tau2):
    r = 1. if sky else clamp((view_z-s0)*ramp, 0., 1.)
    if r <= 0 or tau2 <= 0:
        return 0.
    band = 2**(-max(elevation, 0)*band_k)
    return r*r*(3-2*r)*(1-2**(-tau2*band))


def lift(world_xy, sun_zw):
    lobe = math.hypot(*sun_zw)
    horizontal = math.hypot(*world_xy)
    az = (world_xy[0]*sun_zw[0]+world_xy[1]*sun_zw[1])/max(horizontal, 1e-6)/max(lobe, 1e-6)
    return min(lobe*.64*(1.36-1.2*az)**-1.5, .25)


def composite(scene, haze, a, local_rgb, local_t):
    background = scene+(haze-scene)*a
    return background*local_t+local_rgb


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def cross(a, b):
    return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])


def unit(v):
    return tuple(x/math.sqrt(dot(v, v)) for x in v)


NATIVE = r'''
#include "horizon_haze.h"
#include <cassert>
#include <cstdio>
#include <random>
using namespace NorthlightHorizonHaze;
static bool near(float a,float b,float e=1e-4f){return std::fabs(a-b)<=e*std::max(1.f,std::fabs(b));}
int main(){
    {
        float rows[68][4];
        for(auto& row:rows)std::fill_n(row,4,-9.f);
        Constants packed{{1,2,3,4},{5,6,7},{8,9},{10,11,12}};
        applyAppearance(packed,{.5f,-.5f,0,1});
        writeShapeRows(rows,packed);
        for(float value:rows[34])assert(value==-9);
        writeRows(rows,packed);
        assert(rows[34][0]==1.5f&&rows[34][1]==1&&rows[34][2]==3&&rows[34][3]==4);
        for(unsigned i=0;i<3;++i)assert(rows[35][1+i]==10+i&&rows[57][1+i]==5+i);
        assert(rows[67][2]==8&&rows[67][3]==9);
        assert(rows[35][0]==-9&&rows[57][0]==-9&&rows[64][3]==-9&&rows[67][0]==-9&&rows[67][1]==-9);
    }
    const float Pz=1,farZ=727.12f,color[3]={.6f,.5f,.35f},colorB[3]={.2f,.3f,.5f},unknown[4]={0,1,1,0};
    const float fogDefault[4]={-0.0017645f,1,1,1},fogTanaris[4]={-0.0015527f,.69f,1,1};
    // Fog end: signed Z, both handednesses, unknown / disabled / zero slope / wrong sign.
    assert(near(fogEnd(fogDefault,1),566.73f)&&near(fogEnd(fogTanaris,1),444.39f));
    const float mirrored[4]={0.0017645f,1,1,1};assert(near(fogEnd(mirrored,-1),566.73f));
    const float flat[4]={0,1,1,1},wrong[4]={.001f,1,1,1},noEnd[4]={-.001f,0,1,1},off[4]={-.001f,1,1,0};
    assert(fogEnd(unknown,1)==0&&fogEnd(flat,1)==0&&fogEnd(wrong,1)==0&&fogEnd(noEnd,1)==0&&fogEnd(off,1)==0&&fogEnd(nullptr,1)==0);
    const float huge[4]={-1e-30f,1e30f,1,1};assert(fogEnd(huge,1)==0); /* infinite */
    Settings q;const float sun[3]={.8f,.6f,0};
    // No fog seen yet: far-clip end, but NO haze (colour unknown).
    State s;s.update("Kalimdor",unknown,color,Pz,1);
    assert(s.valid&&!s.colorKnown&&s.effectiveEnd(farZ)==farZ);
    auto c=constants(s,q,farZ,1,true,true,sun,1);
    assert(c.haze[3]==0&&c.haze[0]==0&&c.sun[0]==0&&c.sun[1]==0);
    assert(near(c.shape[0],.75f*farZ)&&near(c.shape[1],1/(.25f*farZ)));
    // First known fog snaps; defaults give tau .7 and the Tanaris start 333 yd.
    s.update("Kalimdor",fogTanaris,color,Pz,2);
    assert(s.colorKnown&&near(s.end,444.39f)&&s.color[0]==color[0]);
    c=constants(s,q,farZ,1,true,true,sun,1);
    assert(near(c.haze[3],.7f*Log2e)&&near(c.shape[0],333.29f)&&near(c.shape[1],1/111.1f)&&near(c.shape[2],Log2e/std::sin(6*3.14159265f/180)));
    assert(near(c.sun[0],.8f*SunLobe)&&near(c.sun[1],.6f*SunLobe));
    // Smoothing (1 s) toward the other context's fog; monotone, no jump; held while unknown.
    float previous=s.end;
    for(int i=1;i<=240;++i){s.update("Kalimdor",fogDefault,colorB,Pz,2+i/60.);assert(s.end>=previous&&s.end<=566.74f);previous=s.end;}
    assert(near(s.end,566.73f,.02f)&&near(s.color[2],.5f,.02f));
    const float held=s.end;for(int i=1;i<=60;++i)s.update("Kalimdor",unknown,nullptr,Pz,6+i/60.);assert(s.end==held&&s.colorKnown);
    // A long pause advances at most .25 s; a clock step back or map change snaps.
    s.update("Kalimdor",fogTanaris,color,Pz,100);assert(s.end>445&&s.end<held);
    s.update("Kalimdor",fogTanaris,color,Pz,50);assert(near(s.end,444.39f));
    s.update("Azeroth",unknown,nullptr,Pz,51);assert(s.end==0&&!s.colorKnown);
    // Clamp to [100, far]; far below 100 wins.
    State n;const float nearFog[4]={-.02f,1,1,1};n.update("A",nearFog,color,Pz,0);assert(n.effectiveEnd(farZ)==100&&n.effectiveEnd(50)==50);
    const float farFog[4]={-.0005f,1,1,1};n.update("B",farFog,color,Pz,0);assert(n.effectiveEnd(farZ)==farZ);
    // Strength 0, fog off, zone 0: optical depth 0 (exact scene colour).
    State t;t.update("Kalimdor",fogTanaris,color,Pz,0);
    Settings zero;zero.strength=0;
    for(auto k:{constants(t,zero,farZ,1,true,true,sun,1),constants(t,q,farZ,1,false,true,sun,1),constants(t,q,farZ,0,true,true,sun,1)})
        assert(k.haze[3]==0&&k.haze[0]==0&&k.sun[0]==0);
    // Terrain 0: sky band only. Range/zone clamps. Night: no sun lobe.
    Settings sky;sky.terrain=0;assert(constants(t,sky,farZ,1,true,true,sun,1).shape[1]==0);
    Settings wide;wide.strength=100;wide.startPercent=10;wide.bandDegrees=40;
    auto w=constants(t,wide,farZ,9,true,true,sun,1);
    assert(near(w.haze[3],1.4f*4*Log2e)&&near(w.shape[0],.5f*444.39f)&&near(w.shape[2],Log2e/std::sin(15*3.14159265f/180)));
    assert(constants(t,q,farZ,1,true,true,sun,0).sun[0]==0&&constants(t,q,farZ,1,true,false,sun,1).sun[0]==0);
    const float nanSun[3]={NAN,0,0};assert(constants(t,q,farZ,1,true,true,nanSun,1).sun[0]==0);
    assert(constants(t,q,farZ,NAN,true,true,sun,1).haze[3]==constants(t,q,farZ,1,true,true,sun,1).haze[3]);
    // Asymmetric fog end: a longer end (surfacing, leaving an interior) snaps; beyond
    // +30% the colour snaps too; a shorter end approaches over ~1 s. After every known
    // frame the end is at least the newest measured end: the start never lags inside.
    {
        const float water[4]={-1.f/60,1,1,1},blue[3]={.05f,.2f,.3f};
        State u;u.update("Azeroth",fogDefault,color,Pz,0);
        float last=u.end;
        for(int i=1;i<=120;++i){u.update("Azeroth",water,blue,Pz,i/60.);assert(u.end<=last&&u.end>=60);last=u.end;
            if(i==1)assert(u.end>500&&u.color[2]<.35f&&u.color[2]>.34f);}                 /* diving: smooth */
        assert(u.end<130);
        u.update("Azeroth",fogDefault,color,Pz,2.1);                                            /* surfacing: snap */
        assert(u.end==fogEnd(fogDefault,Pz)&&u.color[0]==color[0]&&u.color[2]==color[2]);
        assert(near(constants(u,q,farZ,1,true,true,sun,1).shape[0],.75f*566.73f));
        u.update("Azeroth",fogTanaris,colorB,Pz,2.2);                                           /* shorter: smooth */
        assert(u.end>444.4f&&u.end<566.7f&&u.color[0]>colorB[0]&&u.color[0]<color[0]);
        u.update("Azeroth",fogDefault,colorB,Pz,2.21);                                          /* +<30%: end snaps, colour smooth */
        assert(u.end==fogEnd(fogDefault,Pz)&&u.color[0]!=colorB[0]);
        std::mt19937 rng(9);const float* sets[]={fogDefault,fogTanaris,water,unknown};
        for(int i=0;i<20000;++i){const float* p=sets[rng()%4];u.update("Azeroth",p,color,Pz,3+i/60.);
            const float m=fogEnd(p,Pz);if(m>0)assert(u.end>=m);}
    }
    // Haze colour stays <= 1 toward the sun for any fog colour (shader literals mirrored);
    // fog up to .8 keeps the unchanged lobe.
    for(float bright:{0.f,.3f,.8f,.81f,.9f,.97f,1.f})for(float elevation:{0.f,.2f,.6f,1.2f}){
        const float fog[3]={bright,bright*.9f,bright*.7f},dir[3]={std::cos(elevation),0,std::sin(elevation)};
        State b;b.update("Northrend",fogDefault,fog,Pz,0);
        auto k=constants(b,q,farZ,4,true,true,dir,1);
        const float lobe=std::hypot(k.sun[0],k.sun[1]);
        if(bright<=.8f)assert(near(lobe,SunLobe*std::cos(elevation),1e-6f));
        for(int a=0;a<=360;++a){const float az=std::cos(a*3.14159265f/180);
            const float lift=std::min(lobe*.64f*std::pow(1.36f-1.2f*az,-1.5f),LiftCap);
            for(unsigned i=0;i<3;++i)assert(k.haze[i]*(1+lift*Warm[i])<=1+1e-6f);}
    }
    // lift colour (c35.yzw): default Warm; a given colour is clamped to [0,1], NaN falls back
    // to Warm, a zero channel is safe, and the <=1 limit holds for that colour.
    {
        auto k=constants(t,q,farZ,1,true,true,sun,1);
        assert(k.lift[0]==Warm[0]&&k.lift[1]==Warm[1]&&k.lift[2]==Warm[2]);
        const float bad[3]={NAN,2,-1};k=constants(t,q,farZ,1,true,true,sun,1,bad);
        assert(k.lift[0]==Warm[0]&&k.lift[1]==1&&k.lift[2]==0);
        const float orange[3]={1,.57f,0},green[3]={.76f,1,.64f};
        for(const float* hue:{orange,green})for(float bright:{.3f,.85f,.97f,1.f})for(float elevation:{0.f,.3f}){
            const float fog[3]={bright,bright,bright},dir[3]={std::cos(elevation),0,std::sin(elevation)};
            State b;b.update("Kalimdor",fogDefault,fog,Pz,0);
            auto h=constants(b,q,farZ,4,true,true,dir,1,hue);
            const float lobe=std::hypot(h.sun[0],h.sun[1]);assert(std::isfinite(lobe));
            for(int a=0;a<=360;++a){const float az=std::cos(a*3.14159265f/180);
                const float lift=std::min(lobe*.64f*std::pow(1.36f-1.2f*az,-1.5f),LiftCap);
                for(unsigned i=0;i<3;++i)assert(h.haze[i]*(1+lift*h.lift[i])<=1+1e-6f);}
        }
    }
    // At the seam the original camera far plane and the first WDL depth
    // use the same gradient origin, with daylight and weather kept separate.
    const float proj[]={1.1f,1.96f,1.f},nightSky[]={.00304f,.00421f,.0109f};
    float inv[]={1.f,0.f,0.f,0.f,0.f,0.f,1.f,0.f,0.f,1.f,0.f,0.f,0.f,0.f,827.f,1.f};
    const float east[]={1.f,0.f,0.f},west[]={-1.f,0.f,0.f};
    auto terrain=[&](float night,float rain,float water,float sw,float mw,const float* palette){
        return ridge(1327.f,1.f/3840,1.f/2160,proj,inv,palette,night,rain,water,1.f,east,sw,west,mw);
    };
    const auto full=terrain(1,0,1,0,1,nightSky),day=terrain(0,0,1,1,0,nightSky),storm=terrain(1,1,1,0,1,nightSky);
    assert(full.strength==1&&day.strength<full.strength&&storm.strength<full.strength);
    assert(near(full.gradient[0],1.6f,.01f)&&near(full.gradient[1],1.9f,.01f)&&near(full.gradient[2],1.4f));
    assert(storm.gradient[0]!=full.gradient[0]&&terrain(1,0,1,0,1,color).gradient[0]!=full.gradient[0]);
    assert(full.rows[2][0]<0&&day.rows[2][0]>0&&near(terrain(1,0,1,0,0,nightSky).rows[2][0],0));
    assert(storm.rows[2][3]>full.rows[2][3]&&std::abs(storm.rows[2][0])<std::abs(full.rows[2][0]));
    assert(terrain(1,0,0,0,1,nightSky).strength==0);
    // The projected horizon follows camera pitch and roll, including sign
    // flips and D3D9's offset between texture and raster centres.
    const auto altitude=[](const Ridge& r,float u,float v){
        return r.rows[3][0]*u+r.rows[3][1]*v+r.rows[3][2];
    };
    assert(near(altitude(full,0.f,1080.5f/2160),0.f,1e-6f));
    const float flipped[]={-1.1f,1.96f,-1.f};
    const float tilted[]={.8f,-.48f,.36f,0.f,0.f,.6f,.8f,0.f,-.6f,-.64f,.48f,0.f,0.f,0.f,827.f,1.f};
    const auto angled=ridge(1327.f,1.f/1279,1.f/719,flipped,tilted,nightSky,1,0,1,1,east,0,west,1);
    for(float x:{0.f,639.f,1278.f})for(float y:{0.f,359.f,718.f}){
        float expected=(2*x/1279-1)/flipped[0]*tilted[2]+(1-2*y/719)/flipped[1]*tilted[6]-tilted[10];
        assert(near(altitude(angled,(x+.5f)/1279,(y+.5f)/719),expected,1e-6f));
    }
    // D3D11 and both Vulkan hosts must agree at the pixel centre, without
    // touching the engine shadow rows or leaking a previous valid frame.
    float camera[32][4]={},modern[6][4]={};
    camera[0][3]=1327;
    std::copy_n(proj,3,camera[1]);camera[2][0]=1.f/.94f;
    for(int row=0;row<4;++row)std::copy_n(inv+4*row,4,camera[3+row]);
    camera[13][0]=9;camera[14][3]=10;camera[15][2]=11;
    const auto upload=[&](float power){
        return atmosphereRidgeRows(camera,color,color,-.01f,2,power,1,.4f,1,east,0,west,1);
    };
    assert(upload(1));
    assert(ridgeRows(modern,camera,color,color,1,.4f,1,1,east,0,west,1));
    for(unsigned row=0;row<6;++row)for(unsigned j=0;j<4;++j)
        assert(modern[row][j]==camera[row==5?29:8+row][j]);
    assert(camera[13][0]==9&&camera[14][3]==10&&camera[15][2]==11);
    assert(near(camera[11][1]*.5f+camera[11][2],0.f,1e-6f));
    assert(camera[12][3]>0&&near(camera[29][0],linearChannel(color[0])));
    assert(camera[30][0]==-.01f&&camera[30][1]==2&&camera[30][2]==1);
    assert(!upload(0)&&camera[12][3]==0);
    camera[2][0]=1;
    assert(!upload(1)&&!ridgeRows(modern,camera,color,color,1,.4f,1,1,east,0,west,1));
    assert(modern[4][3]==0);
    const float wdlZ=1277.f/(1-.5f*full.rows[0][3]);
    const auto low=[&](const Ridge& r,float eye,float z){
        return std::clamp(r.rows[1][3]+r.rows[1][1]*(z-eye)/1277.f,0.f,1.f);
    };
    assert(wdlZ>1327.f&&wdlZ<1327.f*4);
    inv[14]=327.f;
    assert(near(low(full,827,400),low(terrain(1,0,1,0,1,nightSky),327,400)));
    assert(low(full,827,200)>low(full,827,750)&&low(full,827,1000)==0);
    auto d=constants(t,q,farZ,1,true,true,sun,1);
    std::printf("{\"tanaris_start\":%.4f,\"tanaris_inverse_ramp\":%.8f,\"band_k\":%.6f,\"tau2\":%.6f}\n",d.shape[0],d.shape[1],d.shape[2],d.haze[3]);
}
'''


def native():
    with tempfile.TemporaryDirectory(prefix='fr-horizon-haze-') as temp:
        folder = Path(temp)
        (folder/'test.cpp').write_text(NATIVE)
        out = None
        for flags in (['-O2'], ['-O1', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all']):
            subprocess.run(['clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror', *flags, *fp.test_include_flags(),
                            str(folder/'test.cpp'), '-o', str(folder/'test')], check=True)
            out = json.loads(subprocess.run([str(folder/'test')], check=True, capture_output=True, text=True).stdout)
        return out


def block(text, start):
    a = text.index(start)
    b = text.index('{', a)
    depth, end = 1, b+1
    while depth:
        depth += (text[end] == '{')-(text[end] == '}')
        end += 1
    return text[a:end]


def main():
    tanaris_end = effective_end(fog_end(FOG_SETS['tanaris'], 1), FAR)
    s0, ramp, band_k = shape(tanaris_end)
    tau2 = .7*LOG2E

    # 1. Identity: at or nearer than the start, at ANY elevation, and with strength 0.
    for deg10 in range(-900, 901, 5):
        e = math.sin(math.radians(deg10/10))
        for z in [0, 1, 50, 100, 200, 300, s0-1e-6, s0]:
            assert amount(e, z, False, s0, ramp, band_k, tau2) == 0
        for z in [0, 400, 1e4]:
            assert amount(e, z, False, s0, ramp, band_k, 0) == 0 and amount(e, z, True, s0, ramp, band_k, 0) == 0
    for name, fog in FOG_SETS.items():  # the 0.3.108 complaint: mid landscape untouched
        end = effective_end(fog_end(fog, 1), FAR)
        start, r, k = shape(end)
        assert start > .74*end and all(amount(0, z, False, start, r, k, tau2) == 0 for z in range(0, int(start)))
    scene_values = [0., .123, .5, 1., 3.7]
    for v in scene_values:  # the shader returns the scene colour itself; with a=0 even the mix is exact
        assert composite(v, .6, 0., 0., 1.) == v

    # 2. Monotonic in distance (terrain) and decreasing with elevation above the horizon.
    for deg in range(-90, 91):
        e = math.sin(math.radians(deg))
        previous = 0
        for z in range(0, 1500):
            a = amount(e, z, False, s0, ramp, band_k, tau2)
            assert previous-1e-15 <= a < 1
            previous = a
        # 3. Ridge/sky: terrain at or beyond the game's fog end equals sky at the same elevation.
        assert amount(e, tanaris_end, False, s0, ramp, band_k, tau2) == amount(e, 5000, True, s0, ramp, band_k, tau2)
    previous = 1
    for tenth in range(0, 901):
        a = amount(math.sin(math.radians(tenth/10)), 0, True, s0, ramp, band_k, tau2)
        assert a <= previous
        previous = a
    below = {amount(math.sin(math.radians(-d)), 0, True, s0, ramp, band_k, tau2) for d in range(0, 91)}
    assert len(below) == 1  # full below the horizon: distance alone protects near ground
    # Continuity at both ramp ends and across the horizon.
    for edge in (s0, tanaris_end):
        assert abs(amount(0, edge-1e-3, False, s0, ramp, band_k, tau2)-amount(0, edge+1e-3, False, s0, ramp, band_k, tau2)) < 1e-6
    assert abs(amount(-1e-7, 0, True, s0, ramp, band_k, tau2)-amount(1e-7, 0, True, s0, ramp, band_k, tau2)) < 1e-5
    sky_t = {str(d): 1-amount(math.sin(math.radians(d)), 0, True, s0, ramp, band_k, tau2) for d in (0, 2, 5, 10, 15, 20, 30)}
    assert abs(sky_t['0']-.4966) < 1e-3 and abs(sky_t['5']-.738) < 2e-3 and abs(sky_t['10']-.875) < 2e-3
    assert abs(sky_t['20']-.973) < 2e-3 and sky_t['30'] > .99

    # 4. Camera orientation: 10k views, both handednesses, projection scales. The shader's
    # world ray (elevation and horizontal azimuth) equals the true world direction.
    rng = random.Random(154)
    max_error = 0
    sun = (.8*.03, .6*.03)
    for _ in range(10000):
        forward = unit(tuple(rng.uniform(-1, 1) for _ in range(3)))
        right = unit(cross(forward, (0, 0, 1)))
        up = cross(right, forward)
        angle = rng.uniform(-math.pi, math.pi)
        rolled_right = tuple(a*math.cos(angle)+b*math.sin(angle) for a, b in zip(right, up))
        rolled_up = tuple(b*math.cos(angle)-a*math.sin(angle) for a, b in zip(right, up))
        world = unit(tuple(rng.uniform(-1, 1) for _ in range(3)))
        for sign in (-1, 1):
            axes = (rolled_right, rolled_up, tuple(sign*x for x in forward))
            view = tuple(dot(world, axis) for axis in axes)
            if view[2]*sign < .01:
                continue
            sx, sy = rng.uniform(.5, 3), rng.uniform(.5, 3)
            ndc = (view[0]*sx/(view[2]*sign), view[1]*sy/(view[2]*sign))
            ray = (ndc[0]/sx, ndc[1]/sy, sign)
            w = tuple(sum(ray[i]*axes[i][j] for i in range(3)) for j in range(3))
            elevation = w[2]/math.sqrt(dot(ray, ray))
            max_error = max(max_error, abs(elevation-world[2]))
            assert abs(elevation-world[2]) < 1e-12
            if math.hypot(world[0], world[1]) > 1e-3:
                assert abs(lift(w[:2], sun)-lift(world[:2], sun)) < 1e-9
            assert abs(amount(elevation, 0, True, s0, ramp, band_k, tau2)-amount(world[2], 0, True, s0, ramp, band_k, tau2)) < 1e-12

    # 5. Sun lobe: capped, largest toward the sun, symmetric, zero at night, straight up safe.
    lifts = [lift((math.cos(math.radians(a)), math.sin(math.radians(a))), (.03, 0)) for a in range(0, 360)]
    assert max(lifts) == lifts[0] <= .25 and lifts[180] == min(lifts) > 0
    assert all(abs(lifts[a]-lifts[360-a]) < 1e-12 for a in range(1, 180))
    assert lift((1, 0), (0, 0)) == 0 and lift((0, 0), sun) >= 0
    assert lift((1, 0), (.03*math.cos(math.radians(60)), 0)) < lift((1, 0), (.03, 0))  # high sun: weaker

    # 6. Order: haze extinguishes the scene, local scattering stays in front (never attenuated).
    for _ in range(1000):
        scene, haze, local, a, lt = (rng.random() for _ in range(5))
        background = scene+(haze-scene)*a
        assert min(scene, haze)-1e-15 <= background <= max(scene, haze)+1e-15
        assert composite(scene, haze, a, local, lt) >= local*1-1e-15

    # 7. The real CPU policy (fog end, smoothing/hold/snap, clamps, off switches).
    cpp = native()
    assert abs(cpp['tanaris_start']-s0) < 1e-2 and abs(cpp['tanaris_inverse_ramp']-ramp) < 1e-7
    assert abs(cpp['band_k']-band_k) < 1e-4 and abs(cpp['tau2']-tau2) < 1e-5

    # 8. Source integration.
    shader = world_source_text(fp.src('world_effects.hlsl'))
    cpu = fp.src('world_renderer.h').read_text()
    composite_src = shader.split('float4 worldCompositeInputs(', 1)[1].split('// Separate geometry pass:', 1)[0]
    helper = block(shader, 'float3 horizonHaze(')
    haze_call = 'horizonHaze(color,centerUV,viewZ,d>=.99999&&liquid<=0,true,coverageTransmission)'
    assert composite_src.index(haze_call) < composite_src.index('color=mad(hazed,fog.a,fog.rgb*coverageTransmission)')
    assert '[branch]if(range<=0||HorizonHaze.w<=0)return color;' in helper
    assert helper.index('[branch]') < helper.index('viewPositionDistance') and 'tex2D' not in helper and 'loop' not in helper
    assert 'float range=horizonRange(viewZ,sky,HorizonShape.yzw);' in helper
    assert 'return lerp(color,haze*coverageTransmission,amount);' in helper
    # Literals mirrored by horizon_haze.h (LiftCap, LobePeak, Warm) for the haze colour <= 1 cap.
    sun = block(shader, 'float horizonSunLift(')
    assert 'float lift=0.0;' in sun and 'HAZE_BRANCH if(lobeSquared>0.0)' in sun
    assert 'lift=min(lobe*.64*pow(1.36-1.2*azimuth,-1.5),.25);' in sun
    assert 'horizonScatter(hdrMode?worldHdrDecode(HorizonHaze.rgb):HorizonHaze.rgb,ShadowRange.yzw,lift)' in helper
    glsl = (fp.REPO / 'scripts/integrations/wowdecomp/shaders/HorizonHaze.frag').read_text()
    assert '#include "world_effects_haze.hlsl"' in glsl
    for name in ('horizonRange(', 'horizonAmount(', 'horizonSunLift(', 'horizonScatter('):
        assert helper.count(name) == glsl.count(name) == 1
    assert shader.count('ShadowRange.yzw') == 1 and 'float3(1,.8,.55)' not in shader
    policy = fp.src('horizon_haze.h').read_text()
    assert 'LiftCap=.25f,LobePeak=10.01f' in policy and 'Warm[3]={1,.8f,.55f}' in policy
    assert 'SunLobe=.06f;' in policy  # the warm lobe toward a low sun doubled
    assert shader.count('horizonHaze(') == 2  # defined once, used only by WorldComposite
    for decl in ('float4 HorizonHaze : register(c34);', 'float4 HorizonShape : register(c57);', 'float4 HorizonSun : register(c67);'):
        assert decl in shader
    # Shared fog starts before the WDL interval. Slope samples stay inside
    # the distant branch. Clear sky gets only the band at the world horizon.
    ridge_fn = block(shader, 'float3 applyRidgeAtmosphere(')
    ridge = 'color=mad(fogPart,adjust+glow*rim*rim*1.34,color);'
    assert 'float4 RidgeHorizon : register(c87);' in shader
    assert 'float altitude=dot(float3(centerUV,1),RidgeHorizon.xyz);' in ridge_fn
    assert 'float glow=rawDepth>.9999999&&liquid<=0?strength:0;' in ridge_fn
    assert 'rsqrt(mad(rise*rise,5.25,1))' in ridge_fn
    assert 'float rim=saturate(min(mad(altitude,-22,.82),mad(altitude,5.25,1.08)));' in ridge_fn
    rise = [(i/100)**2 for i in range(101)]
    rolled = [r/math.sqrt(1+5.25*r*r) for r in rise]
    assert rolled[0] == 0 and rolled[-1] == .4 and all(b > a for a, b in zip(rolled, rolled[1:]))
    def band(z):
        return clamp(min(.82-22*z, 1.08+5.25*z), 0, 1)**2
    assert band(-.21) == band(.04) == 0 and 0 < band(0) < band(-.005) < band(-.01) == 1
    assert ridge_fn.count(ridge) == 1
    assert composite_src.index('color=applyRidgeAtmosphere(') < composite_src.index(haze_call)
    assert 'float farLayer=saturate(mad(rawDepth,1280,-1277.7));' in ridge_fn
    assert 'float tint=max(rawDepth-.99902338,liquid)<=0?strength:0;' in ridge_fn
    assert 'if(ridgeAtmosphere&&farLayer>0&&tint>0)' in ridge_fn
    assert block(shader,'float ridgeRelief(').count('tex2Dlod(Depth,') == 4
    assert shader.count('HorizonHaze.') == helper.count('HorizonHaze.') + 1
    for other in ('HorizonShape.', 'HorizonSun.'):
        assert shader.count(other) == helper.count(other), other
    bank = fp.src('world_frame_constants.inl').read_text()
    assert 'skyBackgroundDrawn&&!menuDomain&&!debug&&effects.fog&&atmosphere.imported.valid' in bank
    assert 'frame.haze.haze[3]==0&&in.minZ==0.f&&std::fabs(in.maxZ-.94f)<1e-4f' in bank
    for depth, liquid, expected in ((.94,0,True),(.998046875,0,True),(.9984,0,True),
                                    (.9984,2,False),(.9990234375,0,False),(1,0,False)):
        assert (max(depth-.99902338,liquid)<=0) == expected
    assert clamp(.94*1280-1277.7,0,1)==clamp(.998046875*1280-1277.7,0,1)==0
    screen_lighting = fp.src('world_screen_lighting.h').read_text()
    assert (cpu+bank+screen_lighting).count('d->SetPixelShaderConstantF(0,rows[0],68)') == 1  # One complete world upload; later restores keep c53..67.
    local_restore=fp.src('world_local_lighting.h').read_text()
    assert cpu.index('if(profile)profile->mark("TemporalLight");')<cpu.index('if(!renderLocalLighting(')
    assert 'd->SetPixelShaderConstantF(7,&c[7][0],21);' in local_restore
    assert 'd->SetPixelShaderConstantF(0,&c[0][0],53);' in local_restore
    assert cpu.index('prepareFrameShaderBank(') < cpu.index('publishFrameShaderBank(')
    upload = bank.index('screenLighting.bindFrameBank(d,c,shadowTuning,textures);')
    assert bank.index('NorthlightHorizonHaze::writeShapeRows(c,haze);') < upload
    fog = fp.src('world_atmospheric_fog.inl').read_text()
    blur = block(fp.src('world_fog_screen.h').read_text(), 'bool blur(')
    assert blur.index('"volume blur horizontal"))return false;') < blur.index('"volume blur vertical"')
    assert fog.index('if(!fogScreen.blur(') < fog.index('profile->mark("FogBlur")')
    assert cpu.index('if(!renderAtmosphericFog(') < cpu.index('composite.draw(')
    composite_host = fp.src('world_composite.h').read_text()
    assert 'in.ridge.strength' in composite_host and 'SetPixelShaderConstantF(84,in.ridge.rows[0],4)' in composite_host
    assert 'MaxPixelShader30InstructionSlots>=kWorldRidgeMaterialCompositeHdrShaderSlots' in composite_host
    assert composite_host.index('d->SetPixelShaderConstantF(34,in.haze,1);') < composite_host.index('"world composite"')
    assert 'farZ,frame.hazeZone,effects.fog&&!atmosphere.imported.valid,celestialValid,hazeSun,hazeSunWeight,hazeLift,wx.hazeTauScale());' in bank
    assert 'float hazeLift[3];NorthlightSunHue::horizonLift(glowHueFrame,hazeLift);' in bank
    assert bank.index('NorthlightHorizonHaze::applyAppearance(frame.haze,look);') < bank.index('NorthlightHorizonHaze::writeShapeRows(c,haze);')
    assert 'horizonHazeState.update(frameMap,legacyFog.parameters,legacyFog.color,projection[2],' in bank
    assert 'NorthlightCelestialProfiles::horizonHaze(volumePalette,c[31][3])' in bank

    # 9. Compiled output (after compile_world_shaders.py): the others byte-identical.
    manifest = json.loads(fp.src('world-shader-build.json').read_text())
    source_sha = hashlib.sha256(world_source_bytes(fp.src('world_effects.hlsl'))).hexdigest()
    compiled = manifest['source_sha256'] == source_sha
    assert compiled, 'World shader manifest is stale; run compile_world_shaders.py'
    composite_info = manifest['shaders']['WorldComposite']
    assert composite_info['static_instruction_slots'] <= 512
    assert composite_info['temporary_registers'] <= 32
    verified = []
    for name, info in manifest['shaders'].items():
        data = (fp.COMPILED / (name+'.bin')).read_bytes()
        assert hashlib.sha256(data).hexdigest() == info['sha256'], name
        assert len(data) == info['bytes'], name
        verified.append(name)

    result = dict(
        game_launched=False, gpu_tested=False, numeric_reference_passed=True, native_policy_passed=True,
        compiled=compiled, compile_pending=not compiled, camera_cases=10000, max_elevation_error=max_error,
        verified_shader_passes=verified,
        composite_slots_after=manifest['shaders']['WorldComposite']['static_instruction_slots'] if compiled else None,
        composite_temps_after=manifest['shaders']['WorldComposite']['temporary_registers'] if compiled else None,
        defaults=dict(strength=50, optical_depth=.7, start_percent=75, band_degrees=6, terrain=1),
        fog_end_yards={k: effective_end(fog_end(v, 1), FAR) for k, v in FOG_SETS.items()},
        terrain_start_yards={k: shape(effective_end(fog_end(v, 1), FAR))[0] for k, v in FOG_SETS.items()},
        unknown_fog_start_yards=shape(FAR)[0],
        sky_transmission_by_degrees=sky_t,
        tanaris_terrain_amount_by_yards={str(z): amount(0, z, False, s0, ramp, band_k, tau2) for z in (300, 333, 350, 400, 444, 600)},
        sun_lift_max=max(lifts), sun_lift_opposite=min(lifts))
    (fp.output_dir()/'horizon-haze-validation.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result, indent=2))
    if not compiled:
        print('PASS (source + numeric + native); compiled-output checks PENDING until compile_world_shaders.py')


if __name__ == '__main__':
    main()
