# northlight-test: requires=cxx
"""Exercise the production resource path and frame-boundary AO switch with observed lifetimes."""

from source_units import source_text
from pathlib import Path
import re
import subprocess
import sys
import tempfile
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

source = source_text(fp.src('renderer.cpp'), encoding='utf-8')

def extract(marker):
    start = source.index(marker)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]

# HDR must request only the resources that its color conversion consumes.
assert 'resources(desc.Width,desc.Height,desc.Format,true)' in re.sub(r'\s+', '', extract('    HRESULT hdrBegin('))
live_settings = extract('if(settingsService)if(auto update=settingsService->after(settingsRevision))')
ao_update = re.search(r'selectAO\(world->aoMethod\(\),world->aoQuality\(\)\);\s*contactAO=world->contactAO\(\);aoStrength=world->aoStrength\(\);aoRadius=world->aoRadius\(\);', live_settings)[0]
assert live_settings.index('world->applyLiveSettings(update->config)') < live_settings.index(ao_update) < live_settings.index('settingsRevision=update->revision')

harness = r'''
#include "quality_settings.h"
#include <cassert>
#include <iostream>
#include <vector>
using UINT=unsigned;using DWORD=unsigned;using HRESULT=int;using D3DFORMAT=unsigned;
constexpr unsigned MAKEFOURCC(char a,char b,char c,char d){return unsigned(a)|(unsigned(b)<<8)|(unsigned(c)<<16)|(unsigned(d)<<24);}
constexpr unsigned D3DFMT_UNKNOWN=0,D3DFMT_A16B16G16R16F=1,D3DUSAGE_RENDERTARGET=1,D3DUSAGE_DEPTHSTENCIL=2,D3DPOOL_DEFAULT=0,D3DMULTISAMPLE_NONE=0;
constexpr unsigned D3DFMT_R32F=114;
bool FAILED(int hr){return hr<0;}
bool SUCCEEDED(int hr){return hr>=0;}
namespace NorthlightBackend {bool isPackagedDxvk(int backend){return backend==1;}}
const DWORD kAoShader[]={1},kAoContactBloomShader[]={2},kHdaoContactBloomShader[]={3},kHbaoPlusContactBloomShader[]={4},kGtaoContactBloomShader[]={5},kAoBlurShader[]={6},kContactBloomShader[]={7},kCompositeShader[]={8};
const DWORD kHdaoContactBloomMediumShader[]={9},kHbaoPlusContactBloomMediumShader[]={10},kGtaoContactBloomMediumShader[]={11},kHdaoContactBloomLowShader[]={12},kHbaoPlusContactBloomLowShader[]={13},kGtaoContactBloomLowShader[]={14};
const DWORD kAoOnlyShader[]={15},kHdaoOnlyShader[]={16},kHbaoPlusOnlyShader[]={17},kGtaoOnlyShader[]={18};
const DWORD kHdaoOnlyMediumShader[]={19},kHbaoPlusOnlyMediumShader[]={20},kGtaoOnlyMediumShader[]={21},kHdaoOnlyLowShader[]={22},kHbaoPlusOnlyLowShader[]={23},kGtaoOnlyLowShader[]={24};
const DWORD kAssaoContactBloomShader[]={25},kAssaoContactBloomMediumShader[]={26},kAssaoContactBloomLowShader[]={27};
const DWORD kAssaoOnlyShader[]={28},kAssaoOnlyMediumShader[]={29},kAssaoOnlyLowShader[]={30};
const DWORD kAoBlurNoWaterShader[]={31},kAssaoOnlyPairedShader[]={32};
const DWORD kVbaoContactBloomShader[]={33},kVbaoContactBloomMediumShader[]={34},kVbaoContactBloomLowShader[]={35};
const DWORD kVbaoOnlyShader[]={36},kVbaoOnlyMediumShader[]={37},kVbaoOnlyLowShader[]={38};
bool backendX86Dxvk32=false;
struct D3DCAPS9 {unsigned MaxPixelShader30InstructionSlots;};
unsigned alive=0;std::size_t textureBytes=0;
struct Surface {
    unsigned* parentLevels;
    explicit Surface(unsigned* levels=nullptr):parentLevels(levels){++alive;if(parentLevels)++*parentLevels;}
    void Release(){if(parentLevels)--*parentLevels;--alive;delete this;}
};
struct Texture {
    unsigned id,levels=0;std::size_t bytes;bool* failSurface;bool* populateFailedOutput;
    Texture(unsigned serial,unsigned w,unsigned h,unsigned format,bool* fail,bool* populate=nullptr):id(serial),bytes(std::size_t(w)*h*(format==D3DFMT_A16B16G16R16F?8:4)),failSurface(fail),populateFailedOutput(populate){++alive;textureBytes+=bytes;}
    void Release(){assert(levels==0);--alive;textureBytes-=bytes;delete this;}
    int GetSurfaceLevel(unsigned,Surface** out){
        if(!*failSurface||(populateFailedOutput&&*populateFailedOutput))*out=new Surface(&levels);
        return *failSurface?-1:0;
    }
};
struct Shader {const DWORD* code;Shader(const DWORD* p):code(p){++alive;}void Release(){--alive;delete this;}};
using IDirect3DTexture9=Texture;using IDirect3DSurface9=Surface;using IDirect3DPixelShader9=Shader;
#include "device_effect_targets.h"
template<class T>void drop(T*& p){if(p){p->Release();p=nullptr;}}
struct Device {
    unsigned textures=0,shaders=0,failTextureAt=0;bool failShader=false,failSurface=false,failDF24=false,populateFailedOutput=false;
    struct Allocation {unsigned w,h,usage,format;};std::vector<Allocation> allocations;
    unsigned slots=512,capsQueries=0;bool failPaired=false,failCaps=false;
    int GetDeviceCaps(D3DCAPS9* caps){++capsQueries;caps->MaxPixelShader30InstructionSlots=slots;return failCaps?-1:0;}
    int CreatePixelShader(const DWORD* code,Shader** out){
        if(failShader)return -1;
        ++shaders;*out=new Shader(code);
        return failPaired&&code==kAssaoOnlyPairedShader?-1:0;
    }
    int CreateTexture(unsigned w,unsigned h,unsigned,unsigned usage,unsigned format,unsigned,Texture** out,void*){
        ++textures;allocations.push_back({w,h,usage,format});
        const bool fail=textures==failTextureAt||(failDF24&&format==MAKEFOURCC('D','F','2','4'));
        if(!fail||populateFailedOutput)*out=new Texture(textures,w,h,format,&failSurface,&populateFailedOutput);
        return fail?-1:0;
    }
};
struct Service {};
struct World {unsigned method=0,quality=0;bool enabled=true;unsigned aoMethod()const{return method;}unsigned aoQuality()const{return quality;}bool contactAO()const{return enabled;}float aoStrength()const{return 1.f;}float aoRadius()const{return 2.f;}};
struct Renderer : NorthlightDeviceEffectTargets {
    Device* ext;Service* settingsService;World* world;
    unsigned aoMethod=0,aoQuality=0,selectedBackend=0;
    float aoStrength=0,aoRadius=0;
    bool nativeDepthSampling=false;
    bool worldDepthDescKnown=false,rainDepthOk=false,rainMaskCleared=false,rainMaskDrawn=false,rainMaskFailed=false,captured=false,contactAO=true,failed=false;
    struct {unsigned MultiSampleType=0;}worldDepthDesc;
    struct {bool active=false;}hdr;
    bool aoActorShaderFailed=false;
    Surface *rainMaskMS=nullptr,*rainMaskSurface=nullptr;
    Texture *rainDepth=nullptr,*rainMask=nullptr;
    struct {void discardSceneDepthScratch(Texture*){}} *autoBump=nullptr;
    Shader *aoActorPS=nullptr,*aoActorAlphaPS=nullptr;
    bool error(int hr,const char*){if(hr<0)failed=true;return hr<0;}
    void rainMrtUnbind(){}
    void releaseRainColor(){} // This device only owns the rain mask and depth.
    template<class...T>void logf(const char*,T...){}
    __SELECT__
    __DEPTH_USAGE__
    __RESOURCES__
    void nextFrame(){__FRAME__}
    ~Renderer(){drop(aoSurface);drop(aoRawSurface);drop(ao);drop(aoRaw);drop(depthTex);drop(rainMaskMS);drop(rainMaskSurface);drop(rainMask);drop(rainDepth);drop(aoPS);drop(aoContactBloomPS);drop(aoOnlyPS);drop(aoActorPS);drop(aoActorAlphaPS);drop(aoBlurPS);drop(aoBlurNoWaterPS);drop(contactBloomPS);drop(compositePS);}
};
int main(){
    backendX86Dxvk32=true;
    for(unsigned mode=0;mode<4;++mode){
        Device d;Renderer r;r.ext=&d;
        d.failPaired=mode==1;d.failCaps=mode==2;if(mode==3)d.slots=511;
        r.selectAO(4,0);
        assert(r.resources(800,600,10)&&!r.failed);
        assert(r.aoOnlyPS->code==(mode?kAssaoOnlyShader:kAssaoOnlyPairedShader));
        assert(r.aoContactBloomPS->code==kAssaoContactBloomShader);
        const auto count=d.shaders;
        assert(r.resources(800,600,10)&&d.shaders==count&&d.capsQueries==1);
        r.selectAO(4,1);
        assert(r.resources(800,600,10)&&r.aoOnlyPS->code==kAssaoOnlyMediumShader&&d.capsQueries==1);
    }
    backendX86Dxvk32=false;
    assert(alive==0&&textureBytes==0);
    {
        Device d;Renderer r;r.ext=&d;
        assert(r.resources(3840,2160,10,true));
        assert(d.textures==1&&d.shaders==0&&textureBytes==33177600);
        assert(r.scene&&r.sceneSurface&&!r.depthTex&&!r.ao&&!r.aoRaw&&r.depthSnapshotFormat==D3DFMT_UNKNOWN);
        const auto color=r.scene.get();const auto colorSurface=r.sceneSurface.get();
        r.selectedBackend=1;r.worldDepthDescKnown=true;
        for(unsigned i=0;i<32;++i)assert(r.resources(3840,2160,10,true));
        assert(d.textures==1&&d.shaders==0);
        assert(r.resources(3840,2160,10));
        assert(r.scene.get()==color&&r.sceneSurface.get()==colorSurface&&d.textures==4&&d.shaders==6&&textureBytes==99532800);
        assert(r.depthSnapshotFormat==MAKEFOURCC('D','F','2','4'));
        assert(d.allocations[1].usage==D3DUSAGE_DEPTHSTENCIL&&d.allocations[1].w==3840&&d.allocations[1].h==2160);
        for(unsigned i=2;i<4;++i)assert(d.allocations[i].w==1920&&d.allocations[i].h==1080&&d.allocations[i].format==D3DFMT_A16B16G16R16F);
        const auto depthId=r.depthTex->id;
        r.worldDepthDesc.MultiSampleType=2;r.captured=r.rainDepthOk=r.rainMaskCleared=r.rainMaskDrawn=true;
        r.rainDepth=new Texture(0,3840,2160,10,&d.failSurface);r.rainMaskMS=new Surface;
        assert(r.resources(3840,2160,10,true)&&d.textures==4&&r.depthTex->id==depthId);
        assert(r.captured&&r.rainDepthOk&&r.rainMaskCleared&&r.rainMaskDrawn&&r.rainDepth&&r.rainMaskMS);
        assert(r.resources(3840,2160,10)&&d.textures==7&&r.depthTex->id!=depthId);
        assert(r.scene.get()==color&&r.sceneSurface.get()==colorSurface&&r.depthSnapshotFormat==MAKEFOURCC('I','N','T','Z'));
        assert(!r.captured&&!r.rainDepthOk&&!r.rainMaskCleared&&!r.rainMaskDrawn&&!r.rainDepth&&!r.rainMaskMS&&textureBytes==99532800);
        const auto retainedDepth=r.depthTex;
        assert(r.resources(3840,2160,20,true)&&d.textures==8&&r.depthTex==retainedDepth&&textureBytes==99532800);
        r.worldDepthDescKnown=false;
        assert(r.resources(3840,2160,20)&&d.textures==8&&r.depthTex==retainedDepth);
        assert(r.resources(800,600,20,true)&&d.textures==9&&!r.depthTex&&!r.ao&&!r.aoRaw&&textureBytes==1920000);
        assert(r.resources(800,600,20)&&d.textures==12&&d.shaders==6&&textureBytes==5760000);
    }
    assert(alive==0&&textureBytes==0);
    {
        Device d;Renderer r;r.ext=&d;r.selectedBackend=1;r.worldDepthDescKnown=true;d.failDF24=true;
        assert(r.resources(800,600,10,true)&&d.textures==1);
        assert(r.resources(800,600,10)&&d.textures==5&&r.df24Refused&&r.depthSnapshotFormat==MAKEFOURCC('I','N','T','Z'));
        assert(r.resources(800,600,10)&&d.textures==5);
    }
    assert(alive==0&&textureBytes==0);
    {
        Device d;Renderer r;r.ext=&d;r.nativeDepthSampling=true;r.worldDepthDescKnown=true;
        assert(!r.hdr.active&&r.resources(800,600,10));
        assert(r.depthSnapshotFormat==D3DFMT_R32F);
        assert(d.allocations[1].format==D3DFMT_R32F&&d.allocations[1].usage==D3DUSAGE_RENDERTARGET);
        r.hdr.active=true;
        assert(r.resources(800,600,10)&&d.textures==4);
    }
    assert(alive==0&&textureBytes==0);
    {
        Device d;Renderer r;r.ext=&d;d.failTextureAt=1;d.populateFailedOutput=true;
        assert(!r.resources(800,600,10,true)&&!r.scene&&!r.sceneSurface&&d.shaders==0&&alive==0);
        d.failTextureAt=0;d.failSurface=true;r.failed=false;
        assert(!r.resources(800,600,10,true)&&r.scene&&!r.sceneSurface&&d.textures==2&&alive==1);
        const auto color=r.scene.get();d.failSurface=false;d.populateFailedOutput=false;r.failed=false;
        assert(r.resources(800,600,10,true)&&r.scene.get()==color&&d.textures==2);
        d.failShader=true;assert(!r.resources(800,600,10)&&r.scene.get()==color&&d.textures==2);
        d.failShader=false;d.failTextureAt=3;r.failed=false;
        assert(!r.resources(800,600,10)&&r.scene.get()==color&&!r.depthTex&&d.textures==3&&d.shaders==6);
        d.failTextureAt=5;r.failed=false;
        assert(!r.resources(800,600,10)&&r.scene.get()==color&&r.depthTex&&!r.ao&&d.textures==5);
        d.failTextureAt=0;r.failed=false;
        assert(r.resources(800,600,10)&&r.scene.get()==color&&d.textures==7&&d.shaders==6);
    }
    assert(alive==0&&textureBytes==0);
    Device device;Service service;World world;
    {
        Renderer r;r.ext=&device;r.settingsService=&service;r.world=&world;
        assert(r.resources(800,600,10));assert(device.textures==4&&device.shaders==6);
        const auto scene=r.scene.get();const auto depth=r.depthTex;const auto ao=r.ao;const auto raw=r.aoRaw;
        const DWORD* qualityShaders[3][6]={
            {kAoContactBloomShader,kHdaoContactBloomShader,kHbaoPlusContactBloomShader,kGtaoContactBloomShader,kAssaoContactBloomShader,kVbaoContactBloomShader},
            {kAoContactBloomShader,kHdaoContactBloomMediumShader,kHbaoPlusContactBloomMediumShader,kGtaoContactBloomMediumShader,kAssaoContactBloomMediumShader,kVbaoContactBloomMediumShader},
            {kAoContactBloomShader,kHdaoContactBloomLowShader,kHbaoPlusContactBloomLowShader,kGtaoContactBloomLowShader,kAssaoContactBloomLowShader,kVbaoContactBloomLowShader}};
        for(unsigned pass=0;pass<200;++pass){
            world.method=pass%6;world.enabled=bool(pass&4);r.nextFrame();assert(r.aoMethod==world.method&&r.contactAO==bool(pass&4));
            assert(r.aoStrength==1.f&&r.aoRadius==2.f);
            assert(r.resources(800,600,10));assert(r.aoPS&&r.aoContactBloomPS&&r.aoContactBloomPS->code==qualityShaders[0][world.method]);
            assert(r.scene.get()==scene&&r.depthTex==depth&&r.ao==ao&&r.aoRaw==raw&&device.textures==4);
            auto count=device.shaders;r.nextFrame();assert(r.resources(800,600,10)&&device.shaders==count);
        }
        world.method=2;world.enabled=false;r.nextFrame();assert(r.aoMethod==2&&!r.contactAO);assert(r.resources(800,600,10));
        assert(r.aoContactBloomPS->code==kHbaoPlusContactBloomShader&&device.textures==4);
        for(unsigned method=0;method<6;++method)for(unsigned quality=0;quality<3;++quality){
            r.selectAO(method,quality);assert(r.resources(800,600,10));
            assert(r.aoContactBloomPS->code==qualityShaders[quality][method]);
            const auto shader=r.aoContactBloomPS;const auto count=device.shaders;
            r.selectAO(method,quality);assert(r.resources(800,600,10)&&r.aoContactBloomPS==shader&&device.shaders==count);
            assert(r.scene.get()==scene&&r.depthTex==depth&&r.ao==ao&&r.aoRaw==raw&&device.textures==4);
        }
        r.selectAO(0,0);assert(r.resources(800,600,10));
        const auto ssao=r.aoContactBloomPS;const auto ssaoCount=device.shaders;
        r.selectAO(0,2);assert(r.resources(800,600,10)&&r.aoContactBloomPS==ssao&&device.shaders==ssaoCount);
        r.selectAO(2,0);assert(r.resources(800,600,10));
        world.method=3;world.enabled=true;r.nextFrame();device.failShader=true;assert(!r.resources(800,600,10)&&r.failed);
        device.failShader=false;r.failed=false;assert(r.resources(800,600,10)&&r.aoContactBloomPS->code==kGtaoContactBloomShader&&device.textures==4);
        const DWORD* hdrShaders[3][6]={
            {kAoOnlyShader,kHdaoOnlyShader,kHbaoPlusOnlyShader,kGtaoOnlyShader,kAssaoOnlyShader,kVbaoOnlyShader},
            {kAoOnlyShader,kHdaoOnlyMediumShader,kHbaoPlusOnlyMediumShader,kGtaoOnlyMediumShader,kAssaoOnlyMediumShader,kVbaoOnlyMediumShader},
            {kAoOnlyShader,kHdaoOnlyLowShader,kHbaoPlusOnlyLowShader,kGtaoOnlyLowShader,kAssaoOnlyLowShader,kVbaoOnlyLowShader}};
        assert(r.aoOnlyPS&&r.aoOnlyPS->code==kGtaoOnlyShader);r.hdr.active=true;
        for(unsigned method=0;method<6;++method)for(unsigned quality=0;quality<3;++quality){
            r.selectAO(method,quality);assert(r.resources(800,600,10));
            assert(r.aoOnlyPS&&r.aoOnlyPS->code==hdrShaders[quality][method]);
            const auto shader=r.aoOnlyPS;const auto count=device.shaders;
            r.selectAO(method,quality);assert(r.resources(800,600,10)&&r.aoOnlyPS==shader&&device.shaders==count);
            r.hdr.active=false;assert(r.resources(800,600,10)&&r.aoOnlyPS==shader&&device.shaders==count);
            r.hdr.active=true;assert(r.resources(800,600,10)&&r.aoOnlyPS==shader&&device.shaders==count);
            assert(r.scene.get()==scene&&r.depthTex==depth&&r.ao==ao&&r.aoRaw==raw&&device.textures==4);
        }
        r.selectAO(1,0);device.failShader=true;assert(!r.resources(800,600,10));
        device.failShader=false;r.failed=false;assert(r.resources(800,600,10)&&r.aoOnlyPS->code==kHdaoOnlyShader);
    }
    assert(alive==0);
    std::cout<<"AO live switch and lazy HDR: 200 frame transitions, exact allocation bytes, retained targets, depth-format changes, failure/retry and lifetimes passed\n";
}
'''.replace('__SELECT__', extract('    void selectAO(')).replace('__DEPTH_USAGE__', extract('    DWORD depthSnapshotUsage()')).replace('__RESOURCES__', extract('    bool resources(UINT w, UINT h, D3DFORMAT format,').replace('#ifndef _WIN64', '#if 1')).replace('__FRAME__', ao_update)
with tempfile.TemporaryDirectory(prefix='northlight-ao-live-') as tmp:
    cpp = Path(tmp) / 'ao_live.cpp'
    exe = Path(tmp) / 'ao_live.exe'
    cpp.write_text(harness, encoding='utf-8')
    subprocess.run(['clang++', '-std=c++17', '-O2', '-UNDEBUG', *fp.test_include_flags(), str(cpp), '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
