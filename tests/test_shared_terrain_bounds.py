#!/usr/bin/env python3
# northlight-test: requires=zig
"""Compile the production terrain publisher and DIP routing with real CPU snapshots."""
import argparse
import ast
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import northlight_paths as fp

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--output', type=Path)
args = p.parse_args()
world = fp.src('world_renderer.h').read_text()
start = world.index('    void capture(D3DPRIMITIVETYPE type,INT base,UINT min,UINT vertexTotal,')
publisher = world[start:world.index('#include "world_replay_upload.inl"', start)]
device = fp.src('renderer.cpp').read_text()
start = device.index('template<NorthlightWaterRenderer::UserPointer UserPointer,class Raw,class Draw> void captureGameDraw(')
end=device.index('{',start)+1;depth=1
while depth:depth+=(device[end]=='{')-(device[end]=='}');end+=1
alpha=device[device.index('    bool hybridNormalAlpha()'):device.index('    bool nativeModelNormalDomain()')]
preparation=device[device.index('        IDirect3DSurface9* modelTarget=nullptr;'):device.index('        NorthlightM2Receiver::Scope receiverScope(')]
planner=device[device.index('    enum class NativeCapture {'):device.rindex('#endif',0,start)]
route=planner+device[start:end]
material=fp.src('auto_bump_renderer.h').read_text()
def material_method(name):
    start=material.index('    bool '+name+'(')
    return material[start:material.index('\n    }',start)+6]
capture=fp.src('draw_capture_route.h').read_text()
capture_namespace=capture[capture.index('namespace NorthlightDrawCapture {'):]
fixture = ast.parse((fp.TESTS / 'test_terrain_snapshot.py').read_text())
values = {n.targets[0].id: ast.literal_eval(n.value) for n in fixture.body
          if isinstance(n, ast.Assign) and isinstance(n.targets[0], ast.Name)
          and n.targets[0].id in ('stub', 'harness')}
if os.name=='nt':
    values['stub']=values['stub'].replace('#include <climits>','#include <climits>\n#include <windows.h>\n#undef E_POINTER\n#undef FAILED\n#undef SUCCEEDED').replace('using DWORD=unsigned;using HRESULT=std::int32_t;','')
values['stub']=values['stub'].replace('enum D3DFORMAT{','enum D3DFORMAT{D3DFMT_FORCE_DWORD=0x7fffffff,D3DFMT_UNKNOWN=0,')
source = values['harness'].split('int main(){')[0] + r'''
#include <cmath>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <string>
#include "adt_draw_bounds.h"
#include "actor_draw_policy.h"
#include "backend_policy.h"
#include "captured_constant_epoch.h"
#ifndef MAKEFOURCC
constexpr unsigned MAKEFOURCC(unsigned a,unsigned b,unsigned c,unsigned d){
 return a|(b<<8)|(c<<16)|(d<<24);
}
#endif
struct IDirect3DVertexShader9 {unsigned refs=0;void AddRef(){++refs;}};
struct IDirect3DSurface9 {};
enum {D3DMULTISAMPLE_NONE};
enum {D3DRS_ZWRITEENABLE,D3DRS_ALPHABLENDENABLE,D3DRS_ALPHATESTENABLE,D3DRS_COLORWRITEENABLE,D3DRS_ALPHAFUNC,D3DRS_ZENABLE,D3DRS_ZFUNC,D3DRS_ALPHAREF,D3DRS_STENCILENABLE};
using D3DRENDERSTATETYPE=unsigned;
enum {D3DCMP_LESS=2,D3DCMP_LESSEQUAL=4,D3DCMP_GREATER=5,D3DCMP_GREATEREQUAL=7};
namespace NorthlightDrawSnapshot {struct Mesh;}
namespace NorthlightPoseBounds {struct Handoff {};}
static unsigned adtSummaries=0,adtCompared=0,adtContained=0,adtExamples=0;
static void logf(const char* format,...){
 if(std::strncmp(format,"NATIVE_ADT_EXTENTS ",19)==0){++adtExamples;return;}
 if(std::strcmp(format,"NATIVE_ADT_COVERAGE producerFrame=%llu compared=%u contained=%u"))return;
 va_list args;va_start(args,format);
 const auto stamp=va_arg(args,unsigned long long);assert(stamp==127+adtSummaries);
 adtCompared=va_arg(args,unsigned);adtContained=va_arg(args,unsigned);va_end(args);
 ++adtSummaries;
}
struct CpuScope {explicit CpuScope(long long*){}};
namespace NorthlightRenderThreadProbe {static bool sampleFrame(unsigned){return true;}}
namespace NorthlightWaterRenderer {enum UserPointer:unsigned{NoUserPointer,UserVertices,UserVerticesAndIndices};}
struct CaptureDevice:Device {
 bool projectionBad=false;
 unsigned viewGets=0,projectionGets=0;
 HRESULT GetVertexShaderConstantF(UINT first,float* out,UINT count)override{
  if(first==0)++viewGets;else ++projectionGets;
  assert((first==0||first==4)&&count==4);std::memcpy(out,view,64);if(first==4&&projectionBad)out[0]=2;return 0;
 }
};
struct CameraMirror {
 using Row=float[4];
 Row rows[8]{};bool viewKnown=true,projectionKnown=true;
 const Row* borrowKnownVertexFloats(unsigned first,unsigned count)const{
  assert((first==0||first==4)&&count==4);
  return (first==0?viewKnown:projectionKnown)?rows+first:nullptr;
 }
};
struct World {
 struct {bool shadows=true;} effects;
 using TerrainSnapshot=std::shared_ptr<const MeshSnapshot>;
 CaptureDevice* d;FrameCache terrainBoundsCache;std::vector<int> replays;
 NorthlightAdtBounds::Coverage nativeAdtCoverage;
 bool readyValue=true,terrain=true,constantSelfCheck=false,captureSampled=false;
 unsigned calls=0,models=0,terrainCaptureCalls=0,terrainAttempts=0,terrainFailures=0;
 long long terrainCaptureTicks=0;float projection[3]={1,1,0};struct {float view[16];} context;
 struct {const CameraMirror* mirror=nullptr;} constantEpochSource;
 TerrainSnapshot accepted;std::vector<std::string>* events=nullptr;
 explicit World(CaptureDevice& device):d(&device){std::memcpy(context.view,d->view,64);}
 bool ready()const{return readyValue;}
 struct Shader {bool terrain;};Shader lookupShader(IDirect3DVertexShader9*)const{return {terrain};}
 bool terrainShader(IDirect3DVertexShader9* shader){return lookupShader(shader).terrain;}
 bool prop=false;
 bool blendedCaptureEmpty(IDirect3DVertexShader9*,unsigned count)const{return !terrain&&!prop&&count==1;}
 template<class... T>void captureModel(T...){++models;}
 template<class... T>void captureUP(T...){assert(false);}
 void appendTerrain(TerrainSnapshot snapshot){accepted=std::move(snapshot);}
 PUBLISHER
};
struct Geometry {struct {D3DPRIMITIVETYPE topology;INT base;UINT minimum,vertices,start,primitives;bool indexed;} draw;const void* indices=nullptr;D3DFORMAT format=D3DFMT_UNKNOWN;const void* vertices=nullptr;UINT stride=0;};
struct NormalSource {
 bool captured=false;
 std::shared_ptr<const NorthlightDrawSnapshot::Mesh> mesh;
 IDirect3DVertexDeclaration9* declaration=nullptr;
 NorthlightPoseBounds::Handoff pose;
 NorthlightConstantEpoch::BankHandoff bank;
};
namespace NorthlightAutoDisplacement {using Args=Geometry;using CaptureSource=NormalSource;}
struct DeviceMirror {
 bool targetWrites=false,renderStateKnown[9]={true,true,true,true,true,true,true,true,true};
 unsigned renderStates[9]={0,0,0,7,0,1,2,0,0};
 bool live=true,held=true;
 struct Plan {
  unsigned calls=0;bool warmInputs=true;
  void material(const DeviceMirror&,IDirect3DVertexShader9*,unsigned color,unsigned write){
   assert((color&7)==7&&write);++calls;
  }
 } plan{};
 Plan* m2Receiver=nullptr;
 bool vertexShaderKnown=true,pixelShaderKnown=true;
 IDirect3DVertexShader9* vertexShader=nullptr;
 unsigned pixelShader=1;
 bool active()const{return live;}
 bool heldByThisThread()const{return held;}
 bool bound=true,declaration=true,indices=true,scene=true,opaque=true;
 struct Stream {bool buffer=true;} streams[1]{};
 bool knownIndexedStreamZero(IDirect3DVertexShader9*,bool)const{return bound;}
 const bool* heldSceneDiffuse(bool,unsigned,unsigned)const{return scene?&scene:nullptr;}
 bool heldOpaqueMaterial(bool depth,DWORD&,DWORD&)const{return opaque&&depth&&live&&held;}
 const DeviceMirror* constantMirror()const{return this;}
};
struct Bump {
 std::vector<std::string>* events;unsigned calls=0;bool hint=false,activeValue=true;
 bool active()const{return activeValue;}
 bool overlay=false;
 bool overlayRange=false;
 bool readOnlyMaterialEmpty(IDirect3DVertexShader9*,const decltype(Geometry::draw)* range=nullptr)const{
  return !overlay&&(!overlayRange||(range&&range->indexed&&range->base==-3&&range->start==1));
 }
 struct Vertex {unsigned kind=4;bool patched=true;};
 std::map<IDirect3DVertexShader9*,Vertex> vertices{};
 unsigned modes[4]={0,0,0,1},modelMinPixels=0,width=32,heightPixels=32;
 struct {struct {unsigned Width=32,Height=32,MultiSampleType=0;} desc;bool owner=true;} sceneColor{};
 bool retainFusedM2Target=true,useSceneDepthScratch=true;
 struct {bool normal=false;} fusedM2{};
 struct {bool p=true;} spareColor{},spareDepth{};
 HELD_GEOMETRY
 bool captureNeeded(unsigned kind)const{return kind==4;}
 const DeviceMirror* drawStateSource=nullptr;
 struct {bool available=false;bool cannotAdmit(const bool*,bool model)const{return model&&!available;}} normals{};
 struct {
  bool skin=true,empty=false;
  bool skinned(IDirect3DVertexShader9*)const{return skin;}
  bool rangeCannotPublish(IDirect3DVertexShader9*,const Geometry&,const DeviceMirror*,bool)const{return empty;}
 } displacement{};
 bool directInputs=true,allowFusedM2=true,rasterReader=true,planReady=true;
 struct Profile { bool recording()const{return true;} };
 Profile* profile=nullptr;
 unsigned profileTag=0,profilePrimitives=0,plans=0;
 std::map<unsigned,unsigned> pixels{{1,1}};
 float captureRange(unsigned k)const{assert(k==4);return 24.f;}
 template<class D> bool planResidentM2(const D& draw,IDirect3DVertexShader9*,const Vertex&,unsigned pixel,
         const DeviceMirror&,unsigned func,float nearest,float farthest,float distance){
  assert(draw.indexed&&pixel==1&&(func==2||func==4)&&nearest==0&&farthest==INFINITY&&distance==24);
  ++plans;return planReady;
 }
 WARM_MODEL
 MAP_REFUSAL
 NORMAL_ONLY
 void setSceneDepthScratch(bool,void*){}
 bool nativeMaterialPending()const{return false;}
 void allowNativeM2Fusion(bool,void*,float,bool=false){}
 template<class Draw>void capture(IDirect3DVertexShader9* vs,Draw draw,bool up,const Geometry* geometry,const NorthlightCaptureMetadata::PositionBounds* bounds,NormalSource* source,const std::shared_ptr<const NorthlightDrawSnapshot::Mesh>* batchSource=nullptr){
  assert(source&&!batchSource);source->captured=true;
  events->push_back("bump");++calls;assert(!up&&bounds&&bounds->owner==geometry&&bounds->shader==vs&&"SHARED_BOUND_OWNER_MISMATCH");hint=bounds->known;assert(draw()==42);
 }
};
struct Native {
 std::vector<std::string>* events;unsigned calls=0;
 IDirect3DSurface9* current=nullptr;
 bool peekRenderTarget(unsigned index,IDirect3DSurface9*& out)const{assert(index==0);out=current;return current!=nullptr;}
 int DrawIndexedPrimitive(D3DPRIMITIVETYPE t,INT base,UINT min,UINT vertices,UINT start,UINT count){
  assert(t==D3DPT_TRIANGLELIST&&base==-3&&min==7&&vertices==3&&start==1&&count==1);events->push_back("native");++calls;return 42;
 }
};
CAPTURE_NAMESPACE
struct Route {
 World* world;Bump* autoBump;Native* ext;std::vector<std::string>* events;
 struct {
  bool started=true;
  bool hybridStarted()const{return started;}
  bool hybridStartedFor(void* depth)const{return started&&depth;}
  bool beginHybridMrt(void*){return false;}
 } normals{};
 decltype(normals)* modelNormals=&normals;
 struct {unsigned warmMaterials=0;}receiverStats{};
 bool modelNormalsNeeded=false;
 struct HybridDraw {struct{IDirect3DVertexShader9* p;}shader;NormalSource handoff;bool terrain=false;IDirect3DVertexShader9* emptyLayer=nullptr;};
 HybridDraw* hybridNormalDraw=nullptr;
 struct ShaderClass{bool skinned;unsigned family;bool terrain=false;};
 bool skinned=false,streamStats=false,drawWaterVS=false,worldDebug=false,debugMode=false;
 bool diagnostics()const{return diagnostic;}
 DeviceMirror mirrorState{};
 ShaderClass classifyVs(IDirect3DVertexShader9* vs)const{return {skinned,0,world&&world->lookupShader(vs).terrain};}
 unsigned drawRenderState(unsigned key)const{return mirrorState.renderStates[key];}
 bool enabled=true,applied=false,failed=false,retainM2MaterialTargets=false;unsigned frame=127;
 NorthlightBackend::Kind selectedBackend=NorthlightBackend::Kind::Dxvk;
 struct{bool active=false,dxvk=false,stream=false,nativeOutput=false;struct{unsigned MultiSampleType=0;}logical;}hdr{};
 bool hdrUiPhase=false;IDirect3DSurface9* hdrLegacyBack=nullptr;
    IDirect3DSurface9* hdrWorldBack()const{return hdrLegacyBack;}
    bool hdrEncodedDraw()const{return false;}
 bool backendX86Dxvk32=false;
 bool nativeLocalDomain=true,terrain=true,ordinary=true,diagnostic=false;
 bool ordinaryHdrActor()const{return ordinary;}
 bool receiverEnabled()const{return true;}
 bool receiverShader(IDirect3DVertexShader9*)const{return skinned;}
 bool receiverScope(bool hybrid)const{
  RECEIVER_PREPARATION
  return prepare;
 }
 bool indexedPairGate=false,particlePairGate=false;void* worldDepth=nullptr;
 bool standaloneM2Normals=false;
 struct IndexedPair {bool rejectsShader(IDirect3DVertexShader9*)const{return false;}} indexedPair{};
 IndexedPair* gameIndexedPair=&indexedPair;
 unsigned indexedPairMaterialScalar=0;
 void flushIndexedPair(){assert(false);}
 void* depthTex=nullptr;D3DFORMAT depthSnapshotFormat=D3DFMT_UNKNOWN;bool captured=false;float nearZ=.22f;
 template<class T>void captureWater(IDirect3DVertexShader9*,unsigned,T){events->push_back("water");}
 template<class Source>void noteIndexedPairSource(IDirect3DVertexShader9*,const Source&){}
 template<class Draw>std::shared_ptr<const NorthlightDrawSnapshot::Mesh> pendingIndexedSource(const Draw&,IDirect3DVertexShader9*){return {};}
 template<class Draw>void captureModelNormals(IDirect3DVertexShader9*,Draw,bool up,const Geometry&,const NormalSource* source){
  assert(!up&&source&&source->captured==bool(autoBump&&enabled&&!applied&&!failed));events->push_back("normals");
 }
#define NORTHLIGHT_M2_RECEIVER 1
 ALPHA_RECEIVER
#ifndef _WIN32
#undef NORTHLIGHT_M2_RECEIVER
#endif
 ROUTE
#undef NORTHLIGHT_M2_RECEIVER
 void run(IDirect3DVertexShader9* vs){
  D3DPRIMITIVETYPE t=D3DPT_TRIANGLELIST;INT base=-3;UINT min=7,vertices=3,start=1,count=1;
  Geometry geometry{{t,base,min,vertices,start,count,true}};auto draw=[]{};auto raw=[&]{return ext->DrawIndexedPrimitive(t,base,min,vertices,start,count);};
  captureGameDraw<NorthlightWaterRenderer::NoUserPointer>(vs,geometry,raw,draw);
 }
};
static void fill(CaptureDevice& d){d.put(4,{-10200,-1180,3});d.put(5,{-10198,-1180,4});d.put(6,{-10200,-1178,5});}
int main(){
 IDirect3DVertexShader9 vs;
 // Exact capture path with a closed skin envelope. Failed admissions must
 // never publish a partial material or bypass the ordinary world capture.
 for(unsigned i=0;i<20;++i){
  DeviceMirror m;
  Bump b{nullptr};
  b.drawStateSource=&m;b.vertices[&vs]={};b.displacement.empty=true;
  m.vertexShader=&vs;m.m2Receiver=&m.plan;m.renderStates[D3DRS_ZWRITEENABLE]=1;
  Bump::Profile profile;
  Geometry geometry{{D3DPT_TRIANGLELIST,0,0,9,0,3,true}};
  switch(i){
  case 1:m.renderStates[D3DRS_ZFUNC]=D3DCMP_LESSEQUAL;break;
  case 2:b.directInputs=false;break;
  case 3:b.allowFusedM2=false;break;
  case 4:b.modes[3]=3;break;
  case 5:b.modelMinPixels=1;break;
  case 6:b.profile=&profile;break;
  case 7:m.held=false;break;
  case 8:m.live=false;break;
  case 9:m.pixelShaderKnown=false;break;
  case 10:m.vertexShader=nullptr;break;
  case 11:m.m2Receiver=nullptr;break;
  case 12:b.vertices[&vs].patched=false;break;
  case 13:b.displacement.empty=false;break;
  case 14:b.pixels.clear();break;
  case 15:m.renderStateKnown[D3DRS_ALPHAFUNC]=false;break;
  case 16:m.renderStates[D3DRS_ZFUNC]=0;break;
  case 17:m.renderStates[D3DRS_STENCILENABLE]=1;break;
  case 18:m.renderStates[D3DRS_COLORWRITEENABLE]=1;break;
  case 19:b.planReady=false;break;
  }
  assert(b.captureWarmModel(&vs,geometry,m)==(i<2));
  assert(b.plans==unsigned(i<2||i==19)&&m.plan.calls==unsigned(i<2));
  assert(b.profilePrimitives==(i<2?3u:0u));
 }
 for(unsigned i=0;i<17;++i){
  Bump b{};DeviceMirror m{};m.m2Receiver=&m.plan;
  switch(i){
   case 1:b.directInputs=false;break;
   case 2:b.retainFusedM2Target=false;break;
   case 3:b.useSceneDepthScratch=false;break;
   case 4:b.allowFusedM2=false;break;
   case 5:m.m2Receiver=nullptr;break;
   case 6:b.fusedM2.normal=true;break;
   case 7:b.spareColor.p=false;break;
   case 8:b.sceneColor.owner=false;break;
   case 9:b.sceneColor.desc.Width++;break;
   case 10:b.sceneColor.desc.Height++;break;
   case 11:b.sceneColor.desc.MultiSampleType=1;break;
   case 12:m.scene=false;break;
   case 13:m.opaque=false;break;
   case 14:b.spareDepth.p=false;break;
   case 15:m.live=false;break;
   case 16:m.held=false;break;
  }
  assert(b.heldModelGeometry(m)==(i==0));
 }
 // The DXVK alpha path must stay confined to the prepared skinned draw.
 for(auto kind:{NorthlightBackend::Kind::Native,NorthlightBackend::Kind::Dxvk,NorthlightBackend::Kind::Dxvk2,NorthlightBackend::Kind::Legacy})
 for(unsigned bits=0;bits<16;++bits)for(unsigned func:{0u,5u,7u}){
  Route r{nullptr,nullptr,nullptr,nullptr};
  auto& m=r.mirrorState;
  r.selectedBackend=kind;r.hdr.active=bits&8;
  m.m2Receiver=(bits&1)?&m.plan:nullptr;m.held=bits&2;m.live=bits&4;
  m.renderStates[D3DRS_ALPHATESTENABLE]=1;
  m.renderStates[D3DRS_ALPHAFUNC]=func;
  const bool supported=kind==NorthlightBackend::Kind::Native||(kind==NorthlightBackend::Kind::Dxvk&&bits==7);
  assert(r.hybridNormalAlpha()==(sizeof(void*)==4&&func!=0&&supported));
  m.renderStates[D3DRS_ALPHATESTENABLE]=0;
  assert(r.hybridNormalAlpha());
 }
 // The HDR receiver is scoped to the current single-sample legacy back buffer.
 for(unsigned failure=0;failure<15;++failure)for(unsigned func:{2u,4u,5u,7u}){
  IDirect3DSurface9 scene,other;
  Native native{nullptr};
  Route r{nullptr,nullptr,&native,nullptr};
  auto& m=r.mirrorState;
  Route::HybridDraw hybrid{};
  r.hdr.active=r.hdr.dxvk=r.hdr.stream=true;
  r.skinned=r.modelNormalsNeeded=r.backendX86Dxvk32=true;
  native.current=r.hdrLegacyBack=&scene;r.hybridNormalDraw=&hybrid;
  m.vertexShader=&vs;
  m.renderStates[D3DRS_ALPHATESTENABLE]=1;
  m.renderStates[D3DRS_ALPHAFUNC]=func;
  switch(failure){
  case 1:r.backendX86Dxvk32=false;break;
  case 2:r.hdr.dxvk=false;break;
  case 3:r.hdr.stream=false;break;
  case 4:r.hdrUiPhase=true;break;
  case 5:r.applied=true;break;
  case 6:r.hdrLegacyBack=nullptr;break;
  case 7:native.current=&other;break;
  case 8:native.current=nullptr;break;
  case 9:r.hdr.logical.MultiSampleType=2;break;
  case 10:m.held=false;break;
  case 11:r.skinned=false;break;
  case 12:r.hybridNormalDraw=nullptr;break;
  case 13:r.modelNormalsNeeded=false;break;
  case 14:r.selectedBackend=NorthlightBackend::Kind::Dxvk2;break;
  }
  if(r.receiverScope(r.hybridNormalDraw!=nullptr))m.m2Receiver=&m.plan;
  assert(r.hybridNormalAlpha()==(sizeof(void*)==4&&!failure&&(func==5||func==7)));
 }
 {CaptureDevice d;fill(d);World w(d);NorthlightCaptureMetadata::PositionBounds out;out.known=true;
  const auto capture=[&]{w.capture(D3DPT_TRIANGLELIST,-3,7,3,1,1,true,&vs,false,true,&out);};
  capture();assert(out.known&&out.stream0Float3&&out.low[2]==3&&out.high[2]==5&&w.accepted);
  assert(d.viewGets==1&&d.projectionGets==1);
  CameraMirror live;std::memcpy(live.rows,d.view,64);std::memcpy(live.rows+4,d.view,64);w.constantEpochSource.mirror=&live;
  capture();assert(out.known&&out.low[2]==3&&out.high[2]==5&&d.viewGets==1&&d.projectionGets==1);
  live.rows[3][0]=1;capture();assert(!out.known&&d.viewGets==1&&d.projectionGets==1&&"FAILED_CAPTURE_PUBLISHED_BOUND");
  live.viewKnown=false;capture();assert(out.known&&d.viewGets==2&&d.projectionGets==1);
  live.rows[4][0]=2;capture();assert(!out.known&&d.viewGets==2&&d.projectionGets==1&&"FAILED_CAPTURE_PUBLISHED_BOUND");
  live.projectionKnown=false;capture();assert(out.known&&d.viewGets==3&&d.projectionGets==2);
  w.constantEpochSource.mirror=nullptr;
  NorthlightAdtBounds::Evidence native{{-10201,-1181,2},{-10197,-1177,6},127};
  {NorthlightAdtBounds::Scope scope(&native);capture();assert(out.high[2]==5);}
  native.high[2]=4;
  {NorthlightAdtBounds::Scope scope(&native);capture();capture();assert(out.high[2]==5&&adtSummaries==0);}
  native.producerFrame=128;native.high[2]=6;
  {NorthlightAdtBounds::Scope scope(&native);capture();}
  assert(adtSummaries==1&&adtCompared==3&&adtContained==1&&adtExamples==1);
  w.nativeAdtCoverage.flush(&logf);
  w.nativeAdtCoverage.flush(&logf);
  assert(adtSummaries==2&&adtCompared==1&&adtContained==1&&adtExamples==1);
  d.put(4,{-10200,-1180,30});capture();assert(out.known&&out.low[2]==4&&out.high[2]==30&&"STALE_SHARED_BOUND");
  for(unsigned fail=0;fail<5;++fail){out.known=true;w.readyValue=fail!=0;d.projectionBad=fail==1;d.vb.failLock=fail==2;d.view[12]=fail==3?1.f:0.f;w.terrain=fail!=4;capture();assert(!out.known&&"FAILED_CAPTURE_PUBLISHED_BOUND");}
 }
#if defined(_WIN32)
 for(auto kind:{NorthlightBackend::Kind::Native,NorthlightBackend::Kind::Dxvk,NorthlightBackend::Kind::Dxvk2})
 for(unsigned i=0;i<45;++i){
  CaptureDevice d;fill(d);World w(d);std::vector<std::string> events;w.events=&events;w.terrain=false;
  Bump bump{&events};Native native{&events};Route r{&w,&bump,&native,&events};
  Route::HybridDraw hybrid{};r.hybridNormalDraw=&hybrid;r.modelNormalsNeeded=r.skinned=r.streamStats=true;
  r.selectedBackend=kind;r.worldDepth=&d;
  bump.vertices[&vs]={};bump.drawStateSource=&r.mirrorState;
  auto& raster=r.mirrorState.renderStates;
  raster[D3DRS_ZWRITEENABLE]=i>=8&&i<32;raster[D3DRS_ALPHABLENDENABLE]=i<8||i>=32;
  if(i>=32){
   r.hdr.active=r.hdr.dxvk=r.hdr.stream=true;
   r.mirrorState.vertexShader=&vs;r.ordinary=kind==NorthlightBackend::Kind::Dxvk;
   bump.overlayRange=true;
  }
  switch(i){
   case 33:r.ordinary=false;break;
   case 34:r.terrain=false;break;
   case 35:r.nativeLocalDomain=false;break;
   case 36:r.skinned=false;break;
   case 37:r.mirrorState.vertexShader=nullptr;break;
   case 38:r.hybridNormalDraw=nullptr;break;
   case 39:r.diagnostic=true;break;
   case 40:w.prop=true;break;
   case 41:bump.overlay=true;break;
   case 42:r.normals.started=false;break;
   case 43:r.mirrorState.targetWrites=true;break;
   case 44:raster[D3DRS_ZWRITEENABLE]=1;break;
   case 1:w.prop=true;break;
   case 2:bump.overlay=true;break;
   case 3:r.drawWaterVS=true;break;
   case 4:r.mirrorState.renderStateKnown[D3DRS_ALPHABLENDENABLE]=false;break;
   case 5:r.normals.started=false;break;
   case 6:raster[D3DRS_ZWRITEENABLE]=1;break;
   case 7:r.selectedBackend=NorthlightBackend::Kind::Legacy;break;
   case 9:r.worldDepth=nullptr;break;
   case 10:bump.normals.available=true;break;
   case 11:r.skinned=false;break;
   case 12:r.mirrorState.targetWrites=true;break;
   case 13:raster[D3DRS_ALPHATESTENABLE]=1;break;
   case 14:raster[D3DRS_COLORWRITEENABLE]=1;break;
   case 15:r.streamStats=false;break;
   case 16:r.mirrorState.bound=false;break;
   case 17:r.mirrorState.indices=false;break;
   case 18:r.mirrorState.streams[0].buffer=false;break;
   case 19:r.mirrorState.declaration=false;break;
   case 20:bump.modes[3]=3;break;
   case 21:bump.displacement.skin=false;break;
   case 22:bump.width=64;break;
   case 23:r.mirrorState.scene=false;break;
   case 24:bump.drawStateSource=nullptr;break;
   case 25:bump.vertices.clear();break;
   case 26:r.mirrorState.bound=false;bump.displacement.empty=true;break;
   case 27:case 28:case 29:case 30:case 31:
    bump.normals.available=true;bump.displacement.empty=true;
    r.mirrorState.vertexShader=&vs;r.mirrorState.m2Receiver=&r.mirrorState.plan;
    r.mirrorState.plan.warmInputs=i!=31;
    bump.planReady=i!=28;r.worldDebug=i==29;r.skinned=i!=30;break;
  }
  const auto refs=vs.refs;r.run(&vs);
  const bool worldOnly=i==8||i==26||i==27;
  assert(bump.plans==unsigned(i==27||i==28));
  assert(r.receiverStats.warmMaterials==unsigned(i==27));
  assert(r.mirrorState.plan.calls==unsigned(i==27));
  assert(vs.refs==refs+worldOnly&&hybrid.shader.p==(worldOnly?&vs:nullptr));
  const bool empty=i==0||(i==32&&sizeof(void*)==4&&kind==NorthlightBackend::Kind::Dxvk);
  assert(hybrid.emptyLayer==(empty?&vs:nullptr));
  if(empty)assert(events.empty());
  else if(worldOnly)assert(events==std::vector<std::string>{"world"}&&w.models==1);
  else assert((events==std::vector<std::string>{"bump","native","normals","world","water"}));
 }
#endif
 unsigned cases=0;
 for(unsigned bits=0;bits<128;++bits){CaptureDevice d;fill(d);World w(d);std::vector<std::string> events;w.events=&events;
  Bump bump{&events};Native native{&events};Route r{&w,(bits&1)?&bump:nullptr,&native,&events};
  r.enabled=bits&2;r.applied=bits&4;r.failed=bits&8;w.terrain=bits&16;w.readyValue=bits&32;
  bump.activeValue=bits&64;
  const bool active=r.autoBump&&r.enabled&&!r.applied&&!r.failed,shared=active&&bump.active()&&w.terrain;
  const auto refs=vs.refs;r.run(&vs);assert(vs.refs==refs);
  assert(w.calls==1&&bump.calls==unsigned(active)&&native.calls==unsigned(active)&&"SHARED_CAPTURE_COUNT_MISMATCH");
  assert(bump.hint==(shared&&w.readyValue));
  std::vector<std::string> expected;if(shared)expected.push_back("world");if(active){expected.push_back("bump");expected.push_back("native");}expected.push_back("normals");if(!shared)expected.push_back("world");expected.push_back("water");
  assert(events==expected&&"SHARED_CAPTURE_ORDER_MISMATCH");assert(d.vb.refs==1&&d.ib.refs==1&&d.declaration.refs==1&&d.vb.locks==d.vb.unlocks&&d.ib.locks==d.ib.unlocks);++cases;
 }
 std::printf("PASS shared terrain publisher: current XYZ/failure invalidation; %u production DIP routes, exact native arguments, one world capture, original model/disabled order and balanced references\n",cases);
}
'''
publisher = publisher.replace('        if(positions)positions->known=false;',
                              '        ++calls;if(events)events->push_back("world");\n        if(positions)positions->known=false;')
assert publisher.count('++calls;') == 1
source = source.replace('PUBLISHER', publisher).replace('CAPTURE_NAMESPACE', capture_namespace).replace('ALPHA_RECEIVER',alpha).replace('RECEIVER_PREPARATION',preparation).replace('ROUTE', route)
source = source.replace('HELD_GEOMETRY',material_method('heldModelGeometry'))
source = '#include <map>\n'+source.replace('MAP_REFUSAL',material_method('modelMapUnavailable')).replace('NORMAL_ONLY',material_method('normalOnlyCaptureEmpty')).replace('WARM_MODEL',material_method('captureWarmModel'))
with tempfile.TemporaryDirectory(prefix='shared-terrain-bounds-') as tmp:
    out = args.output or Path(tmp)
    out.mkdir(parents=True, exist_ok=True)
    (out / 'd3d9.h').write_text(values['stub'])
    (out / 'shared.cpp').write_text(source)
    compiler=[str(fp.zig()),'c++','-target',fp.zig_target()] if os.name=='nt' else ['clang++']
    modes=[('O2', ['-O2']), ('O0', ['-O0'])]+([] if os.name=='nt' else [('asan', ['-O1', '-g', '-fsanitize=address,undefined'])])
    for label, flags in modes:
        binary = out / (label+('.exe' if os.name=='nt' else ''))
        subprocess.run([*compiler, '-std=c++17', '-UNDEBUG', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', *flags,
                        '-I', str(out), *fp.test_include_flags(), str(out / 'shared.cpp'), '-o', str(binary)],env=fp.zig_env(),check=True)
        result = subprocess.check_output([str(binary)], text=True)
        (out / (label + '.log')).write_text(result)
        print(label, result, end='', flush=True)
    for label, old, new, marker in [
        ('failed-proof', 'if(positions)positions->known=false;', '(void)positions;', 'FAILED_CAPTURE_PUBLISHED_BOUND'),
        ('route', 'if(sharedTerrain)captureWorld(&positions);', 'if(false)captureWorld(&positions);', 'SHARED_CAPTURE_COUNT_MISMATCH'),
    ]:
        assert source.count(old) == 1
        cpp = out / (label + '.cpp')
        cpp.write_text(source.replace(old, new))
        binary = out / (label+('.exe' if os.name=='nt' else ''))
        subprocess.run([*compiler, '-std=c++17', '-O2', '-UNDEBUG', '-I', str(out), *fp.test_include_flags(), str(cpp), '-o', str(binary)],env=fp.zig_env(),check=True)
        result = subprocess.run([str(binary)], capture_output=True, text=True)
        (out / (label + '.log')).write_text(result.stdout + result.stderr)
        assert result.returncode != 0 and marker in result.stderr, result
    print('PASS stale failed proof and missing terrain publisher controls rejected')
    (out / 'validation.json').write_text(json.dumps({'pass': True, 'world_source_sha256': hashlib.sha256(world.encode()).hexdigest(),
        'renderer_source_sha256': hashlib.sha256(device.encode()).hexdigest(),
        'capture_source_sha256': hashlib.sha256(capture.encode()).hexdigest(), 'game_launched': False}, indent=2) + '\n')
