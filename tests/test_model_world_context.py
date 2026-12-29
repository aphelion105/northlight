#!/usr/bin/env python3
# northlight-test: requires=windows-exe,zig
"""Execute the production context/gate bodies with injected camera/device reads.

No game or GPU is started. Camera matrix validation has its own native test.
"""
from pathlib import Path
import os
import shlex
import subprocess
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
import northlight_paths as fp


def method(file, signature):
    source = (ROOT / file).read_text()
    start = source.index(signature)
    opening = source.index('{', start)
    depth = 1
    end = opening + 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]


MODEL = method('src/world/world_renderer.h', 'bool modelContext(')
MENU = method('src/world/world_renderer.h', 'bool menuContext(')
BEFORE = method('src/proxy/renderer.cpp', 'void beforeDraw(')
ORDINARY = method('src/proxy/renderer.cpp', 'bool ordinaryHdrActor(') + '\n' + method('src/proxy/renderer.cpp', 'bool ordinaryActor(')
MATERIAL = method('src/water/auto_bump_renderer.h', 'bool ordinaryModel(')
TERRAIN_DEPTH = method('src/proxy/renderer.cpp', 'void beginTerrainDepth(')
PROJECTION = method('src/proxy/renderer.cpp', 'bool readProjection(')
assert 'metadata.fog=NorthlightSpellFog::vsFogProven' in (ROOT / 'src/world/world_renderer.h').read_text()

HARNESS = r'''
#include <windows.h>
#include <d3d9.h>
#include <cassert>
#include <cstdio>
#include <map>
#include <set>
#define NORTHLIGHT_REPLAY_STAND 1
#include "projection.h"
#include "world_camera.h"
#include "wmo_context.h"
#include "world_draw_domain.h"
#include "backend_policy.h"
#include "draw_world_state.h"
#include "frame_requirements.h"
#include "ui_boundary.h"
void logf(const char*,...){}
namespace NorthlightDiagnostics {bool enabled(){return false;}}
namespace NorthlightDrawSnapshot {
template<class T>struct Ref {T* p=nullptr;~Ref(){if(p)p->Release();}};
}
template<class T>void drop(T*& p){p=nullptr;}
bool cameraOK=true,lightOK=true,contextOK=true;
float angle=0;
namespace TestCamera {
using NorthlightWorldCamera::Camera;using NorthlightWorldCamera::Diagnostics;
bool read(char (&map)[64],float sign,Camera& out,Diagnostics*){
    if(!cameraOK)return false;
    float data[12]={5800,300,1041,std::cos(angle),std::sin(angle),0,-std::sin(angle),std::cos(angle),0,0,0,1};
    float view[16]={};view[15]=1;
    for(unsigned k=0;k<3;++k){view[k*4]=data[6+k];view[k*4+1]=data[9+k];view[k*4+2]=data[3+k]*sign;}
    std::strcpy(map,"Northrend");return NorthlightWorldCamera::decode(data,view,sign,out);
}}
namespace TestLight {
using NorthlightWmoContext::Lighting;using NorthlightWmoContext::LightingHold;
bool readGlobalLighting(const float*,Lighting& l){l.lightDirection[2]=1;l.ambient[0]=.1f;l.direct[0]=1;return lightOK;}
bool context(const float* view,const Lighting& l,NorthlightWorldContext::TerrainContext& out){return contextOK&&NorthlightWmoContext::context(view,l,out);}
}
struct Ext {
    D3DVIEWPORT9 vp={0,0,1920,1080,0,.94f};DWORD z=1,zf=D3DCMP_LESSEQUAL;
    float rows[16]={};bool states=true,constants=true;
    Ext(){rows[0]=1.2f;rows[5]=1.7f;rows[10]=1000.f/999.f;rows[11]=1;rows[14]=-1000.f/999.f;}
    HRESULT GetVertexShaderConstantF(UINT reg,float* p,UINT n){
        if(!constants)return E_FAIL;
        if(reg==10){assert(n==3);const float bank[12]={.6f,.5f,.4f,0,.1f,.2f,.3f,0,0,0,-1,0};std::copy_n(bank,12,p);return S_OK;}
        for(unsigned r=0;r<n;++r)for(unsigned c=0;c<4;++c)p[r*4+c]=reg==2?rows[c*4+r]:rows[r*4+c];return S_OK;}
    HRESULT GetViewport(D3DVIEWPORT9* p){*p=vp;return S_OK;}
    HRESULT GetRenderState(D3DRENDERSTATETYPE t,DWORD* p){*p=t==D3DRS_ZENABLE?z:t==D3DRS_ZFUNC?zf:0;return states?S_OK:E_FAIL;}
    bool peekPixelShader(IDirect3DPixelShader9*& p){p=nullptr;return true;}
    IDirect3DSurface9* target=nullptr;
    bool peekRenderTarget(DWORD,IDirect3DSurface9*& out){out=target;return target!=nullptr;}
    HRESULT GetPixelShader(IDirect3DPixelShader9** p){*p=nullptr;return E_FAIL;}
};
struct World {
    bool hasOriginalFog()const{return legacyFogKnown;}
    Ext* d;bool failed=false,valid=false,legacyFogKnown=false,fogProof=false;
    bool fogRequested=false,skyRequested=false,weatherRequested=false;
    NorthlightFrameRequirements::Plan frameRequirements()const{NorthlightFrameRequirements::Plan plan;plan.fog=fogRequested;plan.sky=skyRequested;plan.weather=weatherRequested;return plan;}
    struct Capture {bool skinned=true;unsigned projectionKind=2;bool fog=true;};
    std::map<IDirect3DVertexShader9*,Capture> captureShaders;
    std::set<IDirect3DVertexShader9*> nativeLightingShaders;
    NorthlightNativeLights::Snapshot menuLights;
    NorthlightWorldContext::TerrainContext context;
    NorthlightWmoContext::LightingHold globalLightHold;
    unsigned traceContext=0,traceFog=0,modelContexts=0,updates=0;
    float projection[3]={};bool hasContext()const{return valid&&!failed;}
    void readOriginalFog(unsigned reg,bool proof){assert(reg==30);fogProof=proof;legacyFogKnown=proof;}
    void updateWorldContext(const char* map,const float* eye,const NorthlightWmoContext::Lighting*,const NorthlightMenu::Snapshot* menu=nullptr){
        if(menu){assert(!std::strncmp(map,"Menu:",5));assert(eye[2]==6);}
        else {assert(!std::strcmp(map,"Northrend"));assert(eye[2]==1041);}++updates;}
    bool readWorldLighting(const char*,const float* eye,NorthlightWmoContext::Lighting& light){return TestLight::readGlobalLighting(eye,light);}
    template<class AdmitDepth> bool wmoContext(IDirect3DVertexShader9*,const float*,AdmitDepth admitDepth){
        valid=cameraOK&&lightOK&&admitDepth();return valid;
    }
    void terrainContext(){valid=true;}
__MENU__
#define NorthlightWorldCamera TestCamera
#define NorthlightWmoContext TestLight
__MODEL__
#undef NorthlightWorldCamera
#undef NorthlightWmoContext
};
struct Device {
    struct ActorAO {unsigned resumes=0;void resume(){++resumes;}} actorAO;
    ActorAO* aoActorMask=&actorAO;bool aoActorOn=false;
    struct MaterialProjection {void setProjection(float,float,float){}};
    MaterialProjection* autoBump=nullptr;
    Ext state;Ext* ext=&state;World owned{&state};World* world=&owned;
    static constexpr int kTagMask=3,kWaterTag=4;
    struct VsClass{int entry=0;bool world=false,wmo=false,skinned=true;} vc;
    struct Counts{unsigned wmo=0,fullPasses=0;} gateCounts;
    bool gateFrame=false,projectionValid=false,terrain=false,captured=false,drawWaterVS=false,drawUiHashVS=false;
    bool viewportOK=true,depthOK=true,hashBoundaryThisFrame=false,zFuncAware=true;
    bool worldDepthDescKnown=false;
    IDirect3DSurface9* worldDepth=nullptr;
    NorthlightDrawPreparation::TerrainAdmission terrainAdmission;
    NorthlightDrawSnapshot::Ref<IDirect3DSurface9> terrainAdmissionTarget;
    struct {
        unsigned targetWrites=0,viewportWrites=0;
        bool targetKnown[1]{},depthKnown=false,viewportKnown=false;
        IDirect3DSurface9* targets[1]{};
        IDirect3DSurface9* depth=nullptr;
        D3DVIEWPORT9 viewport{};
        const float* projection=nullptr;
        const float* borrowKnownVertexFloats(unsigned,unsigned) const{return projection;}
    } mirrorState;
    bool skySeen=false,applied=false,hdrAtUiBoundary=false,menuScene=false;
    UINT skyProjectionWidth=0,skyProjectionHeight=0;
    static constexpr unsigned SsaoView=6;
    unsigned worldDebug=0;
    bool contactAO=true;
    bool ortho=false,uiInputs=false,backTarget=true;struct {bool active=false,dxvk=false,stream=false;D3DPRESENT_PARAMETERS logical{};} hdr;
    bool orthographicUiGeometry(){return ortho;}bool hdrUiInputs(){return uiInputs;}
    bool hdrBackTarget(){return backTarget;}
    unsigned terrainDraws=0,projectionRejects=0,earlyResolveUndone=0,earlyResolveUndoneTotal=0,uiDraws=0,uiAfterTerrain=0,frame=0,drawCalls=0,binds=0,allocations=0;
    unsigned terrainSubmitDraw=0,terrainSubmitBase=0,terrainSubmitAttempts=0;
    enum class SceneBoundary {Terrain,Depth,Lighting};
    void submitSceneBeforeEffects(SceneBoundary stage){assert(stage==SceneBoundary::Terrain);++terrainSubmitAttempts;}
    float nearZ=0,farZ=0,scaleX=0,scaleY=0,fogForward=1,worldMinDepth=0,worldMaxDepth=.94f;
    struct Early{bool earlyCaptured=false;void undo(){}}earlyDepth;
    std::map<IDirect3DPixelShader9*,int> psTags;
    const VsClass& classifyVs(IDirect3DVertexShader9*){return vc;}
    // This fixture tests context admission, not the read-only shadow observer.
    unsigned nativeShadowObservations=0;
    void observeNativeShadow(IDirect3DVertexShader9*,const VsClass&){++nativeShadowObservations;}
    void observeNativeLocalLights(IDirect3DVertexShader9*,const VsClass&){}
    void syncNativeShadowMode(){} // Provider transactions have a separate native-code stand.
    bool uiTextVs(IDirect3DVertexShader9*,int){return false;}
    bool fullViewport(D3DSURFACE_DESC& d,D3DVIEWPORT9* p=nullptr,bool=false){d.Width=1920;d.Height=1080;d.Format=D3DFMT_A8R8G8B8;if(p)*p=state.vp;return viewportOK;}
    bool bindWorldDepth(const D3DSURFACE_DESC&){++binds;return depthOK;}
    bool resources(UINT,UINT,D3DFORMAT){++allocations;return true;}
    void uiFallbackDraw(const VsClass&,IDirect3DVertexShader9*){}
    unsigned effects=0,spells=0;
    bool sampled(){return false;}void renderEffects(){++effects;applied=true;}void spellReplay(){++spells;}
__PROJECTION__
__TERRAIN_DEPTH__
__BEFORE__
};
struct OpaqueTest : Device {
    using Kind=NorthlightBackend::Kind;
    Kind selectedBackend=Kind::Native;
    bool streamStats=true,indexedPairGate=false,particlePairGate=false,hdrSkyReplaying=false,hdrUiPhase=false;
    bool auroraDrawProven=false,questMarkerDraw=false,spellTraceFrame=false,failed=false,enabled=true;
    bool nativeLocalDomain=true,debugMode=false,diagnostic=false;
    bool backendX86Dxvk32=false,hdrWorldSeen=false,hdrRainDraw=false,worldBand=false;
    IDirect3DSurface9* hdrLegacyBack=nullptr;
    IDirect3DSurface9* hdrWorldBack()const{return hdrLegacyBack;}
    bool hdrEncodedDraw()const{return false;}
    bool hdrNeedsLegacyBlend(){return false;}
    struct {bool learned=false;bool isBoundary(std::uintptr_t,unsigned)const{return learned;}} uiFallback;
    bool knownWorldViewport()const{return worldBand;}
    bool diagnostics()const{return diagnostic;}
    struct Gate {bool on=false;bool ready()const{return on;}bool active()const{return on;}} skyPlanet,effectCoverage;
    struct Draw {struct {IDirect3DVertexShader9* p=nullptr;} shader;} draw,*hybridNormalDraw=&draw;
    struct Mirror {
        bool valid=true,vertexShaderKnown=true,renderStateKnown[256]={};
        unsigned renderStates[256]={},targetWrites=0;
        IDirect3DVertexShader9* vertexShader=nullptr;
        bool active()const{return valid;}
    } mirrorState;
    struct Material {
        struct Program {unsigned kind=4;};
        std::map<IDirect3DVertexShader9*,Program> vertices;
        unsigned modes[4]={0,0,0,1};
        struct {bool on=false;bool shared()const{return on;}} parallax;
        struct {bool on=false;bool prepared()const{return on;}} displacement;
        bool directInputs=false;
        struct {IDirect3DVertexShader9* originalVertex=nullptr;} fusedM2;
        bool pending=false,singleSampleBatch=false,drawDeferred=false;
        std::set<int> deferred;
        bool nativeMaterialPending()const{return pending;}
        __MATERIAL__
    } material,*autoBump=&material;
    __ORDINARY__
    void check(IDirect3DVertexShader9* vs){
        terrain=projectionValid=true;draw.shader.p=mirrorState.vertexShader=vs;
        mirrorState.renderStateKnown[D3DRS_ZWRITEENABLE]=mirrorState.renderStateKnown[D3DRS_ALPHABLENDENABLE]=true;
        mirrorState.renderStates[D3DRS_ZWRITEENABLE]=1;
        assert(!ordinaryActor());material.vertices[vs]={};assert(ordinaryActor());
        for(bool* gate:{&streamStats,&mirrorState.valid,&mirrorState.vertexShaderKnown,&vc.skinned,&nativeLocalDomain,
                       &mirrorState.renderStateKnown[D3DRS_ZWRITEENABLE],&mirrorState.renderStateKnown[D3DRS_ALPHABLENDENABLE],
                       &hdr.active,&questMarkerDraw,&effectCoverage.on,&diagnostic,&indexedPairGate,&particlePairGate,
                       &material.pending,&material.displacement.on,&material.parallax.on}){
            *gate=!*gate;assert(!ordinaryActor());*gate=!*gate;
        }
        for(auto kind:{Kind::Invalid,Kind::Legacy}){selectedBackend=kind;assert(!ordinaryActor());}
        for(auto kind:{Kind::Dxvk,Kind::Dxvk2,Kind::Native}){selectedBackend=kind;assert(ordinaryActor());}
        mirrorState.vertexShader=nullptr;assert(!ordinaryActor());mirrorState.vertexShader=vs;
        mirrorState.renderStates[D3DRS_ZWRITEENABLE]=0;assert(!ordinaryActor());mirrorState.renderStates[D3DRS_ZWRITEENABLE]=1;
        mirrorState.renderStates[D3DRS_ALPHABLENDENABLE]=1;assert(!ordinaryActor());mirrorState.renderStates[D3DRS_ALPHABLENDENABLE]=0;
        material.modes[3]=2;assert(!ordinaryActor());material.modes[3]=1;
        material.pending=true;material.fusedM2.originalVertex=vs;
        assert(!ordinaryActor());
        material.directInputs=true;assert(ordinaryActor());
        material.fusedM2.originalVertex=nullptr;assert(!ordinaryActor());
        material.fusedM2.originalVertex=vs;
        for(bool* gate:{&material.displacement.on,&material.parallax.on,&effectCoverage.on,
                        &hdr.active,&indexedPairGate,&particlePairGate,&questMarkerDraw}){
            *gate=true;assert(!ordinaryActor());*gate=false;
        }
        material.modes[3]=3;assert(!ordinaryActor());
        hdr.active=hdr.dxvk=hdr.stream=backendX86Dxvk32=hdrWorldSeen=worldBand=true;
        selectedBackend=Kind::Dxvk;
        state.target=hdrLegacyBack=reinterpret_cast<IDirect3DSurface9*>(1);
#if defined(_WIN32) && defined(__i386__)
        assert(ordinaryActor());
        for(bool* gate:{&hdr.dxvk,&hdr.stream,&hdrWorldSeen,&hdrAtUiBoundary,&hdrSkyReplaying,&hdrUiPhase,
                        &uiFallback.learned,&backendX86Dxvk32,&hdrRainDraw,&worldBand,&drawUiHashVS,&gateFrame,
                        &material.displacement.on,&material.parallax.on,&material.directInputs,&effectCoverage.on,
                        &mirrorState.vertexShaderKnown,&mirrorState.valid,&vc.skinned,&diagnostic}){
            *gate=!*gate;assert(!ordinaryActor());*gate=!*gate;
        }
        for(unsigned tag:{2u,4u}){vc.entry=tag;assert(!ordinaryActor());}vc.entry=0;
        hdr.logical.MultiSampleType=D3DMULTISAMPLE_2_SAMPLES;assert(!ordinaryActor());
        hdr.logical.MultiSampleType=D3DMULTISAMPLE_NONE;
        state.target=nullptr;assert(!ordinaryActor());
        state.target=reinterpret_cast<IDirect3DSurface9*>(2);assert(!ordinaryActor());state.target=hdrLegacyBack;
        material.fusedM2.originalVertex=nullptr;assert(!ordinaryActor());material.fusedM2.originalVertex=vs;
        material.modes[3]=2;assert(!ordinaryActor());material.modes[3]=1;assert(ordinaryActor());
#else
        assert(!ordinaryActor());
#endif
        hdr.active=false;material.modes[3]=1;
        material.singleSampleBatch=true;material.deferred.insert(1);assert(!ordinaryActor());
        material.drawDeferred=true;assert(ordinaryActor());
    }
};
int main(){
    auto* shader=reinterpret_cast<IDirect3DVertexShader9*>(1);unsigned cases=0;
    OpaqueTest{}.check(shader);
    for(float a:{0.f,.01f,.1f,1.f,3.f}){
        angle=a;Device p;p.world->captureShaders[shader]={};p.beforeDraw(shader);
        assert(p.terrain&&p.projectionValid&&p.world->hasContext()&&p.binds==1&&p.allocations==1);
        assert(p.world->traceContext==4&&p.world->traceFog==1&&p.world->updates==1);
        assert(p.skyProjectionWidth==1920&&p.skyProjectionHeight==1080);
        assert(std::fabs(p.world->context.view[2]-std::cos(a))<1e-6f);
        p.beforeDraw(shader);assert(p.binds==1&&p.world->updates==1);++cases;
    }
    for(unsigned reject=0;reject<17;++reject){
        Device p;p.world->captureShaders[shader]={};cameraOK=lightOK=contextOK=true;
        switch(reject){
        case 0:p.vc.skinned=false;break;
        case 1:p.state.vp.MinZ=.9990234375f;p.state.vp.MaxZ=1;break;
        case 2:p.state.vp.MinZ=.998046875f;p.state.vp.MaxZ=.9990234375f;break;
        case 3:p.state.vp.MaxZ=1;p.backTarget=false;break;
        case 4:p.state.z=0;break;
        case 5:p.state.zf=D3DCMP_ALWAYS;break;
        case 6:p.viewportOK=false;break;
        case 7:p.state.states=false;break;
        case 8:p.state.rows[15]=1;break;
        case 9:p.state.constants=false;break;
        case 10:p.world->captureShaders.clear();break;
        case 11:p.world->captureShaders[shader].projectionKind=1;break;
        case 12:cameraOK=false;break;
        case 13:lightOK=false;break;
        case 14:contextOK=false;break;
        case 15:p.world->failed=true;break;
        case 16:p.world->captureShaders[shader].skinned=false;break;
        }
        p.beforeDraw(shader);assert(!p.terrain&&!p.projectionValid&&p.binds==0&&p.allocations==0);++cases;
    }
    cameraOK=lightOK=contextOK=true;
    // Execute the production menu reader with an owned snapshot and the real
    // M2 direct/ambient constant order, independently of CWorld availability.
    {auto snapshot=std::make_unique<NorthlightStream::GameSnapshot>();auto& menu=snapshot->menu;
        menu.valid=1;menu.scene=0x20000;menu.model=0x30000;menu.data=0x40000;std::strcpy(menu.name,"UI_Scourge");
        for(unsigned i=0;i<4;++i)menu.view[i*5]=menu.inverseView[i*5]=1;
        menu.view[14]=-6;menu.inverseView[14]=6;
        NorthlightStream::ScopedPlayback playback(*snapshot);cameraOK=lightOK=contextOK=false;
        Device p;p.state.vp.MaxZ=1;p.world->captureShaders[shader]={};p.world->nativeLightingShaders.insert(shader);
        p.beforeDraw(shader);assert(p.menuScene&&p.world->hasContext()&&p.world->updates==1);
        assert(p.world->context.camera[2]==6&&p.world->context.ambient[0]==.1f&&p.world->context.direct[0]==.6f);
        p.beforeDraw(shader);assert(p.world->updates==1&&p.binds==1);
        menu.inverseView[0]=2;p.world->valid=false;assert(!p.world->menuContext(shader));++cases;
    }
    cameraOK=lightOK=contextOK=true;
    // A menu uses its own model camera and native light. No map/light read is
    // required and no world context is published for a 0..1 backbuffer scene.
    {Device p;p.state.vp.MaxZ=1;cameraOK=lightOK=contextOK=false;
        p.beforeDraw(shader);
        assert(p.menuScene&&p.projectionValid&&p.terrain&&p.binds==1&&p.allocations==1);
        assert(!p.world->hasContext()&&p.world->updates==0);
        p.beforeDraw(shader);assert(p.binds==1&&p.allocations==1);
        p.vc.entry=2;p.vc.skinned=false;p.state.rows[11]=0;p.state.rows[14]=0;p.state.rows[15]=1;p.state.zf=D3DCMP_ALWAYS;
        p.beforeDraw(shader);assert(p.applied&&p.effects==1);++cases;
    }
    cameraOK=lightOK=contextOK=true;
    for(unsigned reject=0;reject<8;++reject){
        Device p;p.state.vp.MaxZ=1;
        switch(reject){
        case 0:p.backTarget=false;break;
        case 1:p.viewportOK=false;break;
        case 2:p.state.z=0;break;
        case 3:p.state.zf=D3DCMP_ALWAYS;break;
        case 4:p.state.constants=false;break;
        case 5:p.state.rows[15]=1;break;
        case 6:p.vc.skinned=false;break;
        case 7:p.depthOK=false;break;
        }
        p.beforeDraw(shader);assert(!p.menuScene&&!p.terrain&&p.allocations==0);++cases;
    }
    {Device p;p.state.vp.MaxZ=1;p.beforeDraw(shader);assert(p.menuScene);
        p.state.vp.MaxZ=.94f;p.world->captureShaders[shader]={};p.beforeDraw(shader);
        assert(!p.menuScene&&p.world->hasContext()&&p.world->updates==1&&p.binds==2);++cases;
    }
    {Device p;p.world->captureShaders[shader].fog=false;p.beforeDraw(shader);assert(p.terrain&&!p.world->fogProof&&p.world->traceFog==0);++cases;}
    {Device p;p.depthOK=false;p.world->captureShaders[shader]={};p.beforeDraw(shader);assert(!p.terrain&&p.allocations==0);++cases;}
    for(int tag:{1,0}){Device p;p.vc.entry=tag;p.vc.wmo=tag==0;p.vc.skinned=false;p.beforeDraw(shader);assert(p.terrain&&p.projectionValid);++cases;}
    cameraOK=false;
    // A missing WMO camera must not discard the main projection and depth
    // requested by the sky or weather alone. Unrelated targets remain ineligible.
    for(bool sky:{false,true})for(bool back:{false,true})for(bool depth:{false,true}){
        Device p;p.vc.wmo=true;p.vc.skinned=false;p.contactAO=false;
        p.world->skyRequested=sky;p.world->weatherRequested=!sky;
        p.backTarget=back;p.depthOK=depth;p.beforeDraw(shader);
        assert(!p.world->hasContext()&&!p.menuScene);
        assert(p.projectionValid==(back&&depth)&&p.terrain==(back&&depth));++cases;
    }
    for(unsigned check=0;check<9;++check){
        Device p;p.vc.wmo=true;p.vc.skinned=false;
        if(check==1){p.contactAO=false;p.worldDebug=Device::SsaoView;}
        if(check==2)p.contactAO=false;
        if(check==3)p.backTarget=false;
        if(check==4)p.state.constants=false;
        if(check==5)p.depthOK=false;
        if(check==6)p.state.z=0;
        if(check>=7){p.contactAO=false;p.world->fogRequested=true;p.backTarget=check==7;}
        p.beforeDraw(shader);
        const bool admitted=check<2||check==7;
        assert(!p.world->hasContext()&&!p.menuScene&&p.terrain==admitted&&p.projectionValid==admitted);
        if(admitted){
            assert(p.projectionValid&&p.binds==1);
            p.vc.entry=2;p.vc.wmo=false;p.state.rows[11]=0;p.state.rows[14]=0;p.state.rows[15]=1;
            p.state.zf=D3DCMP_ALWAYS;p.beforeDraw(shader);assert(p.applied&&p.effects==1);
        }
        ++cases;
    }
    for(bool backTarget:{false,true}){
        Device p;p.vc.wmo=true;p.vc.skinned=false;p.contactAO=false;p.world->fogRequested=true;
        p.beforeDraw(shader);assert(p.terrain&&p.projectionValid);
        const float initialScale=p.scaleX;
        p.state.rows[0]=1.7f;p.state.vp.MaxZ=.93995f;p.backTarget=backTarget;p.depthOK=false;
        p.beforeDraw(shader);
        assert(p.binds==1u+unsigned(backTarget)&&p.scaleX==initialScale&&p.worldMaxDepth==.94f&&p.projectionValid&&p.terrain);++cases;
    }
    cameraOK=true;
    for(bool backTarget:{false,true}){
        Device p;p.vc.wmo=true;p.vc.skinned=false;p.backTarget=backTarget;p.depthOK=false;
        p.beforeDraw(shader);
        assert(p.binds==unsigned(backTarget)&&!p.world->hasContext()&&!p.projectionValid);++cases;
    }
    for(bool on:{false,true}){Device p;p.aoActorOn=on;p.captured=true;p.vc.entry=1;p.vc.skinned=false;
        p.beforeDraw(shader);assert(p.terrain&&!p.captured&&p.actorAO.resumes==unsigned(on));++cases;}
    {Device p;p.vc.entry=1;p.vc.skinned=false;p.terrain=p.projectionValid=true;
        p.world->valid=p.world->legacyFogKnown=true;
        p.captured=p.aoActorOn=p.earlyDepth.earlyCaptured=true;
        p.terrainAdmission.target=p.mirrorState.targets[0]=reinterpret_cast<IDirect3DSurface9*>(1);
        p.terrainAdmission.depth=p.mirrorState.depth=p.worldDepth=reinterpret_cast<IDirect3DSurface9*>(2);
        p.worldDepthDescKnown=p.mirrorState.targetKnown[0]=p.mirrorState.depthKnown=p.mirrorState.viewportKnown=true;
        p.terrainAdmission.viewport=p.mirrorState.viewport=p.state.vp;
        std::copy_n(p.state.rows,16,p.terrainAdmission.projection);
        p.mirrorState.projection=p.state.rows;
        p.terrainSubmitDraw=2;p.terrainDraws=p.terrainSubmitBase=1000;
        p.beforeDraw(shader);
        assert(!p.binds&&!p.allocations&&!p.captured&&p.earlyResolveUndone==1&&p.actorAO.resumes==1&&!p.terrainSubmitAttempts);
        p.state.rows[0]=1.3f;
        p.beforeDraw(shader);assert(p.binds==1&&p.allocations==1&&p.scaleX==1.3f&&p.terrainSubmitAttempts==1);
        p.beforeDraw(shader);assert(p.terrainSubmitAttempts==1);++cases;
    }
    std::printf("production context/gate: %u cases passed; no terrain dependency; sky/UI/bad camera rejected\n",cases);
}
'''

def context_harness():
    methods = {
        'MODEL': MODEL, 'MENU': MENU, 'BEFORE': BEFORE, 'ORDINARY': ORDINARY,
        'MATERIAL': MATERIAL, 'PROJECTION': PROJECTION, 'TERRAIN_DEPTH': TERRAIN_DEPTH,
    }
    source = HARNESS
    for name, body in methods.items():
        marker = '__' + name + '__'
        assert source.count(marker) == 1, marker
        source = source.replace(marker, body)
    return source


if __name__ == '__main__':
    includes = [v for p in sorted((ROOT / 'src').iterdir()) if p.is_dir() for v in ('-I', str(p))]
    zig = os.environ.get('NORTHLIGHT_ZIG') or str(fp.zig())
    compiler = [zig, 'c++', '-target', fp.zig_target()] if zig else shlex.split(os.environ.get('CXX', 'c++'))
    with tempfile.TemporaryDirectory(prefix='model-context-', dir=fp.output_dir()) as tmp:
        source = Path(tmp) / 'test.cpp'
        source.write_text(context_harness())
        binary = Path(tmp) / ('test.exe' if os.name == 'nt' else 'test')
        subprocess.run([*compiler, '-std=c++17', '-O2', '-UNDEBUG', *includes, str(source), '-luser32', '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
