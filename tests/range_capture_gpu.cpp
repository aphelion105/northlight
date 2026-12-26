#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <cassert>
#include <cstdio>
#include <cstdarg>
#include <chrono>
#include <cstring>
#include <vector>
#include "forwarders.h"
static void logf(const char*,...){}
#include "tracked_buffers.h"
#include "position_bounds.h"
#include "terrain_capture_bounds.h"
#ifndef NORTHLIGHT_RANGE_BASELINE
#include "liquid_bounds_cache.h"
#include "../tideglass/src/liquid_draw.h"
#endif

template<class T> static void drop(T*& p){if(p)p->Release();p=nullptr;}
static void ok(HRESULT hr){assert(SUCCEEDED(hr));}
constexpr unsigned Groups=96,Vertices=768,Stride=48,Block=Vertices*Stride,IndexBlock=4096,Frames=64;
struct Fixture {
 IDirect3DDevice9* d;
 IDirect3DVertexBuffer9 *rawVB=nullptr,*vb=nullptr;
 IDirect3DIndexBuffer9 *rawIB=nullptr,*ib=nullptr;
 IDirect3DVertexDeclaration9* declaration=nullptr;
 IDirect3DSurface9 *target=nullptr,*readback=nullptr;
 std::vector<unsigned char> vertices=std::vector<unsigned char>(Groups*Block+4096);
 std::vector<unsigned char> indices=std::vector<unsigned char>((Groups+1)*IndexBlock);
 explicit Fixture(IDirect3DDevice9* device):d(device){
  for(unsigned group=0;group<Groups;++group)for(unsigned i=0;i<Vertices;++i){
   const float xyz[3]={i%3==0?-.8f:i%3==1?.8f:0.f,i%3==2?.8f:-.8f,.3f};
   auto* p=vertices.data()+group*Block+i*Stride;std::memcpy(p,xyz,12);
   const DWORD color=0xff000000u|((group*913+i*77)&0xffffff);std::memcpy(p+12,&color,4);
   const uint16_t index=uint16_t(i);std::memcpy(indices.data()+group*IndexBlock+i*2,&index,2);
  }
  ok(d->CreateVertexBuffer(UINT(vertices.size()),D3DUSAGE_DYNAMIC,0,D3DPOOL_DEFAULT,&rawVB,nullptr));
  ok(d->CreateIndexBuffer(UINT(indices.size()),D3DUSAGE_DYNAMIC,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&rawIB,nullptr));
  vb=rawVB;ib=rawIB;
  NorthlightTrackedBuffers::wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,d,false);
  NorthlightTrackedBuffers::wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(&ib,d,true);
  assert(vb!=rawVB&&ib!=rawIB);
  write(vb,0,vertices.data(),UINT(vertices.size()),D3DLOCK_DISCARD);
  write(ib,0,indices.data(),UINT(indices.size()),D3DLOCK_DISCARD);
  const D3DVERTEXELEMENT9 elements[]={{0,0,D3DDECLTYPE_FLOAT3,0,D3DDECLUSAGE_POSITION,0},{0,12,D3DDECLTYPE_D3DCOLOR,0,D3DDECLUSAGE_COLOR,0},D3DDECL_END()};
  ok(d->CreateVertexDeclaration(elements,&declaration));
  ok(d->CreateRenderTarget(96,96,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&target,nullptr));
  ok(d->CreateOffscreenPlainSurface(96,96,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&readback,nullptr));
 }
 ~Fixture(){d->SetStreamSource(0,nullptr,0,0);d->SetIndices(nullptr);d->SetVertexDeclaration(nullptr);drop(declaration);drop(vb);drop(ib);drop(target);drop(readback);}
 template<class Buffer> static void write(Buffer* buffer,UINT begin,const void* bytes,UINT count,DWORD flags){void* ptr=nullptr;ok(buffer->Lock(begin,count,&ptr,flags));assert(ptr);std::memcpy(ptr,bytes,count);ok(buffer->Unlock());}
 void bind(){ok(d->SetStreamSource(0,rawVB,0,Stride));ok(d->SetStreamSourceFreq(0,1));ok(d->SetIndices(rawIB));ok(d->SetVertexDeclaration(declaration));}
 void update(unsigned frame,const char* pattern){
  if(!std::strcmp(pattern,"immutable"))return;
  const bool discard=!std::strcmp(pattern,"discard");
  const DWORD tail=frame+101;if(!discard){write(vb,Groups*Block,&tail,4,D3DLOCK_NOOVERWRITE);write(ib,Groups*IndexBlock,&tail,4,D3DLOCK_NOOVERWRITE);}
  // Two visible mesh ranges change; all other declared ranges retain bytes.
  const unsigned changed=!std::strcmp(pattern,"dense")?Groups:2;
  for(unsigned j=0;j<changed;++j){const unsigned group=(frame*7+j*13)%Groups;const float x=1.f+float(frame%7)*.1f;
   std::memcpy(vertices.data()+group*Block,&x,4);if(!discard)write(vb,group*Block,&x,4,D3DLOCK_NOOVERWRITE);
   const uint16_t index=uint16_t((frame+j)%Vertices);std::memcpy(indices.data()+group*IndexBlock,&index,2);if(!discard)write(ib,group*IndexBlock,&index,2,D3DLOCK_NOOVERWRITE);}
  if(discard){write(vb,0,vertices.data(),UINT(vertices.size()),D3DLOCK_DISCARD);write(ib,0,indices.data(),UINT(indices.size()),D3DLOCK_DISCARD);}
 }
 NorthlightDrawSnapshot::Draw draw(unsigned group)const{return {D3DPT_TRIANGLELIST,INT(group*Vertices),0,Vertices,group*(IndexBlock/2),Vertices/3,true};}
 void verify(const NorthlightDrawSnapshot::Mesh& mesh,unsigned group){
  assert(mesh.vertexCount<=Vertices&&mesh.streams[0].stride==Stride&&mesh.streams[0].bytes.size()==size_t(mesh.vertexCount)*Stride&&mesh.indices.size()==Vertices);
  // Compare effective indexed inputs, allowing production's dense compaction
  // to omit unreferenced vertices and remap their indices.
  for(unsigned i=0;i<Vertices;++i){uint16_t index;std::memcpy(&index,indices.data()+group*IndexBlock+i*2,2);assert(mesh.indices[i]<mesh.vertexCount);
   assert(!std::memcmp(mesh.streams[0].bytes.data()+mesh.indices[i]*Stride,vertices.data()+group*Block+index*Stride,Stride));}
 }
 std::vector<uint32_t> pixels(const NorthlightDrawSnapshot::Mesh* mesh,unsigned group,bool direct=false){
  ok(d->SetDepthStencilSurface(nullptr));ok(d->SetRenderTarget(0,target));D3DVIEWPORT9 viewport{0,0,96,96,0,1};ok(d->SetViewport(&viewport));
  ok(d->SetVertexShader(nullptr));ok(d->SetPixelShader(nullptr));ok(d->SetTexture(0,nullptr));
  ok(d->SetRenderState(D3DRS_LIGHTING,FALSE));ok(d->SetRenderState(D3DRS_ZENABLE,FALSE));ok(d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));
  ok(d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE));ok(d->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE));
  ok(d->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1));ok(d->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE));
  ok(d->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE));D3DMATRIX identity{};for(unsigned i=0;i<4;++i)identity.m[i][i]=1;
  for(auto state:{D3DTS_WORLD,D3DTS_VIEW,D3DTS_PROJECTION})ok(d->SetTransform(state,&identity));
  ok(d->Clear(0,nullptr,D3DCLEAR_TARGET,0xff010203,1,0));ok(d->BeginScene());
  if(direct){const auto args=draw(group);ok(d->DrawIndexedPrimitive(args.topology,args.base,args.minimum,args.vertices,args.start,args.primitives));}
  else if(mesh)ok(d->DrawIndexedPrimitiveUP(D3DPT_TRIANGLELIST,0,mesh->vertexCount,Vertices/3,mesh->indices.data(),D3DFMT_INDEX32,mesh->streams[0].bytes.data(),Stride));
  else{ok(d->SetStreamSource(0,rawVB,0,Stride));ok(d->SetIndices(rawIB));const auto args=draw(group);ok(d->DrawIndexedPrimitive(args.topology,args.base,args.minimum,args.vertices,args.start,args.primitives));}
  ok(d->EndScene());ok(d->GetRenderTargetData(target,readback));D3DLOCKED_RECT locked{};ok(readback->LockRect(&locked,nullptr,D3DLOCK_READONLY));
  std::vector<uint32_t> result(96*96);for(unsigned y=0;y<96;++y)std::memcpy(result.data()+y*96,static_cast<char*>(locked.pBits)+y*locked.Pitch,96*4);ok(readback->UnlockRect());return result;
 }
};

#ifndef NORTHLIGHT_RANGE_BASELINE
// Isolate the lookup after a caller has certified the bindings. Keep the
// same device, resident meshes, draw order and admission charges on both paths.
static void compareResidentReads(Fixture& fixture,NorthlightDrawSnapshot::Frame& snapshots){
 using namespace NorthlightDrawSnapshot;
 std::shared_ptr<const Mesh> expected[Groups];
 snapshots.clearFrame();fixture.bind();
 for(unsigned group=0;group<Groups;++group){
  Mesh output;
  assert(snapshots.read(fixture.d,fixture.declaration,fixture.draw(group),output,nullptr,false,&expected[group]));
  assert(expected[group]);fixture.verify(*expected[group],group);
 }
 const auto charge=snapshots.bytesRead();
 constexpr unsigned rounds=128;
 auto measure=[&](bool bound){
  const auto start=std::chrono::steady_clock::now();
  for(unsigned n=0;n<rounds;++n){
   snapshots.clearFrame();
   for(unsigned group=0;group<Groups;++group){
    const auto args=fixture.draw(group);Mesh output;std::shared_ptr<const Mesh> actual;
    if(bound){
     bool served=false;
     assert(snapshots.readBoundIndexed(fixture.declaration,args,fixture.rawVB,0,Stride,fixture.rawIB,actual,served,nullptr,false,false)&&served);
    }else assert(snapshots.read(fixture.d,fixture.declaration,args,output,nullptr,false,&actual));
    assert(actual==expected[group]);
   }
   assert(snapshots.bytesRead()==charge);
  }
  return std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/(rounds*Groups);
 };
 for(unsigned pair=0;pair<=8;++pair){
  const double first=measure(pair%2==1),second=measure(pair%2==0);
  std::printf("RESIDENT_LOOKUP pair=%u draws=%u regularNs=%.2f boundNs=%.2f\n",pair,rounds*Groups,pair%2?second:first,pair%2?first:second);
 }
}
#endif

#ifndef NORTHLIGHT_RANGE_BASELINE
static void liquidContracts(Fixture& fixture){
 struct State {
  struct Stream {bool known;IDirect3DVertexBuffer9* buffer;UINT offset,stride;} streams[1];
  bool indicesKnown=true,held=true,live=true;
  IDirect3DIndexBuffer9* indices=nullptr;
  uint64_t mutations=0;
  bool active()const{return live;}
  bool heldByThisThread()const{return held;}
 } state{};
 fixture.bind();state.indices=fixture.rawIB;state.streams[0]={true,fixture.rawVB,0,Stride};
 NorthlightLiquidBounds::Cache cache;
 LiquidDraw draw{0,0,Vertices,nullptr,0,0,3,nullptr,D3DFMT_UNKNOWN};
 unsigned reads=0;
 float bounds[6]{};
 auto take=[&](unsigned expected,bool change=false){
  std::memset(bounds,0,sizeof bounds);
  assert(cache.bounds(state,draw,NorthlightTrackedBuffers::captureMetadata,bounds,[&]{
   if(change)++state.mutations;
   ++reads;return LiquidDrawBounds<NorthlightReplayCopies::Reader>(fixture.d,draw,bounds);
  }));
  assert(reads==expected);
 };
 const uint16_t triangle[]={0,1,2};
 Fixture::write(fixture.ib,0,triangle,sizeof triangle,D3DLOCK_NOOVERWRITE);
 const float high=3000;
 Fixture::write(fixture.vb,3*Stride,&high,sizeof high,D3DLOCK_NOOVERWRITE);
 take(1);assert(bounds[3]<high);take(1);assert(bounds[3]<high);
 const uint16_t fourth=3;
 Fixture::write(fixture.ib,4,&fourth,2,D3DLOCK_NOOVERWRITE);
 take(2);assert(bounds[3]==high);take(2);assert(bounds[3]==high);
 const float higher=4000;
 Fixture::write(fixture.vb,3*Stride,&higher,sizeof higher,D3DLOCK_NOOVERWRITE);
 take(3,true);take(4);assert(bounds[3]==higher);take(4);assert(bounds[3]==higher);
 state.held=false;take(5);state.held=true;state.live=false;take(6);state.live=true;
 state.indicesKnown=false;take(7);state.indicesKnown=true;take(7);
 draw.indexCount=6;take(8);
 // Four ranges share the same starting addresses and differ only in
 // their counts. Hits must not mix bounds, even after the fifth evicts one.
 for(unsigned i=0;i<5;++i){
  const float x=5000.f+i;
  Fixture::write(fixture.vb,(8+3*i)*Stride,&x,sizeof x,D3DLOCK_NOOVERWRITE);
 }
 for(unsigned i=0;i<4;++i){
  draw.indexCount=9+3*i;
  take(9+i);assert(bounds[3]==5000.f+i);
 }
 for(unsigned i=0;i<4;++i){
  draw.indexCount=9+3*i;
  take(12);assert(bounds[3]==5000.f+i);
 }
 draw.indexCount=21;take(13);assert(bounds[3]==5004.f);
 draw.indexCount=9;take(14);assert(bounds[3]==5000.f);
 // A lock with an outstanding write has no reusable revision.
 void* pending=nullptr;ok(fixture.vb->Lock(8*Stride,4,&pending,D3DLOCK_NOOVERWRITE));
 bool fallback=false;
 assert(!cache.bounds(state,draw,NorthlightTrackedBuffers::captureMetadata,bounds,[&]{fallback=true;return false;}));
 assert(fallback);
 const float rewritten=6000.f;
 std::memcpy(pending,&rewritten,sizeof rewritten);ok(fixture.vb->Unlock());
 take(15);assert(bounds[3]==rewritten);take(15);
 // The streamed DXVK host can reuse the same proof as native D3D9.
 // Alternate exact rescans and cached lookups on stable, tracked VB/IBs.
 if(std::getenv("NORTHLIGHT_LIQUID_TIMING")){
  assert(NorthlightReplayCopies::enabled.load());
  constexpr unsigned rounds=24;
  float expected[Groups][6]{};
  auto measure=[&](bool cached){
   unsigned scans=0;
   const auto start=std::chrono::steady_clock::now();
   for(unsigned repeat=0;repeat<rounds;++repeat)for(unsigned group=0;group<Groups;++group){
    const LiquidDraw tile{INT(group*Vertices),0,Vertices,nullptr,0,group*(IndexBlock/2),Vertices};
    const auto read=[&]{++scans;return LiquidDrawBounds<NorthlightReplayCopies::Reader>(fixture.d,tile,bounds);};
    if(cached){
     assert(cache.bounds(state,tile,NorthlightTrackedBuffers::captureMetadata,bounds,read));
     assert(!std::memcmp(expected[group],bounds,sizeof bounds));
    }else{
     assert(read());
     std::memcpy(expected[group],bounds,sizeof bounds);
    }
   }
   const double ns=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/(rounds*Groups);
   std::printf("LIQUID_LOOKUP cached=%u draws=%u scans=%u ns=%.2f\n",unsigned(cached),rounds*Groups,scans,ns);
  };
  for(unsigned pair=0;pair<9;++pair){measure(pair%2);measure(!(pair%2));}
 }
 std::puts("LIQUID_BOUNDS_PASS exact indexed range, refreshed VB/IB, unknown state bypass and mutation");
}
#endif
static void terrainContracts(Fixture& fixture,const char* pattern){
 NorthlightTerrainCapture::FrameCache terrain;
#ifndef NORTHLIGHT_RANGE_BASELINE
 const bool streaming=sizeof(void*)==4&&std::getenv("NORTHLIGHT_RANGE_NATIVE_READS")&&NorthlightMappedRead::available();
 if(streaming){
  terrain.enableBoundsReuse();
  // The dense dynamic buffer exceeds the pressure budget for whole copies.
  NorthlightReplayCopies::setPressure(true);
 }
#endif
 terrain.setIdentityProvider(NorthlightTrackedBuffers::identity);terrain.setVersionProvider(NorthlightTrackedBuffers::version);terrain.setMetadataProvider(NorthlightTrackedBuffers::captureMetadata);
 // Move the authored clip-space triangles inside one ADT chunk. Terrain
 // deliberately rejects triangles straddling the chunk boundary at world 0.
 for(unsigned group=0;group<Groups;++group)for(unsigned i=0;i<Vertices;++i){auto* p=fixture.vertices.data()+group*Block+i*Stride;float xy[2];std::memcpy(xy,p,8);xy[0]+=1010;xy[1]+=1010;std::memcpy(p,xy,8);}
 Fixture::write(fixture.vb,0,fixture.vertices.data(),UINT(fixture.vertices.size()),D3DLOCK_DISCARD);
 unsigned hits=0;
 for(unsigned frame=0;frame<8;++frame){const unsigned serial=frame+100;fixture.update(serial,pattern);
  if(std::strcmp(pattern,"immutable")){const unsigned changed=!std::strcmp(pattern,"dense")?Groups:2;
   for(unsigned j=0;j<changed;++j){const unsigned group=(serial*7+j*13)%Groups;float x;std::memcpy(&x,fixture.vertices.data()+group*Block,4);x+=1010;std::memcpy(fixture.vertices.data()+group*Block,&x,4);Fixture::write(fixture.vb,group*Block,&x,4,D3DLOCK_NOOVERWRITE);}}
  fixture.bind();terrain.clearFrame();
  for(unsigned group=0;group<Groups;++group){const auto args=fixture.draw(group);NorthlightTerrainCapture::Diagnostics details;
   std::shared_ptr<const NorthlightTerrainCapture::MeshSnapshot> mesh;
   if(!terrain.readMeshShared(fixture.d,args.topology,args.base,args.minimum,args.vertices,args.start,args.primitives,nullptr,mesh,&details)||!mesh){std::fprintf(stderr,"TERRAIN capture failed frame=%u group=%u reason=%s\n",frame,group,NorthlightTerrainCapture::rejectName(details.reason));assert(false);}
   hits+=details.trackedCacheHit;size_t at=0;
   for(unsigned i=0;i<Vertices;i+=3){uint16_t sources[3];std::memcpy(sources,fixture.indices.data()+group*IndexBlock+i*2,6);
    if(sources[0]==sources[1]||sources[1]==sources[2]||sources[2]==sources[0])continue;
    for(auto source:sources){assert(at<mesh->indices.size());const auto actual=mesh->indices[at++];assert(actual<mesh->positions.size());
     assert(!std::memcmp(&mesh->positions[actual],fixture.vertices.data()+group*Block+source*Stride,12));}}
   assert(at==mesh->indices.size());
  }
#ifndef NORTHLIGHT_RANGE_BASELINE
  if(streaming&&!frame&&!std::strcmp(pattern,"immutable")){
   const auto& work=terrain.maintenance();
   assert(work.directColdMisses==Groups&&work.indexPlanHits>0&&work.rawVertexCopyBytes>0);
   std::printf("RANGE_TERRAIN_STAGE_PASS planned=%u stagedBytes=%llu positions=bitexact\n",
               unsigned(work.indexPlanHits),static_cast<unsigned long long>(work.rawVertexCopyBytes));
  }
#endif
 }
#ifndef NORTHLIGHT_RANGE_BASELINE
 if(streaming)NorthlightReplayCopies::setPressure(false);
 if(!std::strcmp(pattern,"sparse")||!std::strcmp(pattern,"immutable"))assert(hits>600);else assert(!hits);
#endif
 std::printf("RANGE_TERRAIN_PASS pattern=%s draws=768 trackedHits=%u indexed_positions=bitexact\n",pattern,hits);
}

#ifndef NORTHLIGHT_RANGE_BASELINE
namespace NorthlightDrawSnapshot {
struct SnapshotTestAccess {
    static void aliases(){
        if constexpr(sizeof(void*)==4){
            Frame::AliasHints hints;
            Frame::CacheKey a;
            a.vb[0]=23;a.ib=19;a.version[0]=97;a.version[4]=44;a.start=263;
            auto b=a;b.declaration=&a;b.privateDomain=&b;
            assert(!hints.possible(a));hints.add(a);assert(hints.possible(b));
            // An unexamined field must not suppress a possible alias.
            auto collision=a;collision.stride[0]=12;hints.add(collision);hints.remove(b);
            assert(hints.possible(a));hints.remove(collision);assert(!hints.possible(a));
            for(unsigned k=0;k<300;++k)hints.add(a);
            for(unsigned k=0;k<299;++k)hints.remove(b);
            assert(hints.possible(a));
        }
    }
};
}
#endif
int main(int argc,char** argv){
#ifndef NORTHLIGHT_RANGE_BASELINE
 NorthlightDrawSnapshot::SnapshotTestAccess::aliases();
#endif
 assert(argc>=2);const bool benchmark=argc>2&&!std::strcmp(argv[2],"benchmark");const char* pattern=argc>3?argv[3]:"sparse";std::setvbuf(stdout,nullptr,_IONBF,0);
 WNDCLASSW wc{};wc.lpfnWndProc=DefWindowProcW;wc.lpszClassName=L"NorthlightRangeCapture";wc.hInstance=GetModuleHandleW(nullptr);assert(RegisterClassW(&wc));
 HWND window=CreateWindowExW(0,wc.lpszClassName,L"",WS_OVERLAPPED,0,0,96,96,nullptr,nullptr,wc.hInstance,nullptr);assert(window);
 const auto module=LoadLibraryA(argv[1]);assert(module);const auto create=reinterpret_cast<IDirect3D9*(WINAPI*)(UINT)>(reinterpret_cast<void*>(GetProcAddress(module,"Direct3DCreate9")));assert(create);auto* api=create(D3D_SDK_VERSION);assert(api);
 D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=window;pp.BackBufferWidth=96;pp.BackBufferHeight=96;pp.BackBufferFormat=D3DFMT_A8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
 IDirect3DDevice9* d=nullptr;ok(api->CreateDevice(0,D3DDEVTYPE_HAL,window,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_FPU_PRESERVE,&pp,&d));
 size_t misses=0,hits=0,scans=0,readBytes=0,images=0,boundHits=0;uint64_t digest=0;double elapsed=0;
 {
  if(std::getenv("NORTHLIGHT_RANGE_NATIVE_READS")){
   NorthlightReplayCopies::configureNativeReads(true);
   NorthlightReplayCopies::enabled.store(true);
  }
  if(std::getenv("NORTHLIGHT_LIQUID_TIMING")&&!std::strcmp(pattern,"immutable"))NorthlightReplayCopies::enabled.store(true);
  Fixture fixture(d);NorthlightDrawSnapshot::Frame frames[3];
  for(auto& frame:frames){frame.setIdentityProvider(NorthlightTrackedBuffers::identity);frame.setVersionProvider(NorthlightTrackedBuffers::version);frame.setMetadataProvider(NorthlightTrackedBuffers::captureMetadata);}
  for(unsigned i=1;i<3;++i)assert(frames[i].joinSnapshotPool(frames[0].sharedSources()));
#ifndef NORTHLIGHT_RANGE_BASELINE
  frames[0].enableTrackedIndexReuse();
#endif
  NorthlightPositionBounds::Cache bounds;bounds.tracking(NorthlightTrackedBuffers::identity,NorthlightTrackedBuffers::version,NorthlightTrackedBuffers::captureMetadata);
  for(unsigned frame=0;frame<Frames;++frame){
   const auto begin=std::chrono::steady_clock::now();fixture.update(frame,pattern);fixture.bind();
   for(auto& snapshots:frames)snapshots.clearFrame();bounds.beginFrame();
   for(unsigned group=0;group<Groups;++group){const auto args=fixture.draw(group);float low[3],high[3];assert(bounds.read(d,args,0,low,high));
    if(!benchmark){float expectedLow=100,expectedHigh=-100;for(unsigned i=0;i<Vertices;++i){float x;std::memcpy(&x,fixture.vertices.data()+group*Block+i*Stride,4);expectedLow=std::min(expectedLow,x);expectedHigh=std::max(expectedHigh,x);}assert(low[0]==expectedLow&&high[0]==expectedHigh);}
    for(auto& snapshots:frames){NorthlightDrawSnapshot::Mesh output;std::shared_ptr<const NorthlightDrawSnapshot::Mesh> shared;
     bool served=false;
#ifndef NORTHLIGHT_RANGE_BASELINE
     // Probe before a different consumer can refresh the old generation.
     if(!benchmark&& &snapshots==&frames[0]){
      assert(snapshots.readBoundIndexed(fixture.declaration,args,fixture.rawVB,0,Stride,fixture.rawIB,shared,served,nullptr,false,false));
      boundHits+=served;
     }
#endif
     if(!served)assert(snapshots.read(d,fixture.declaration,args,output,nullptr,false,&shared));
     assert(shared);if(!benchmark)fixture.verify(*shared,group);
     digest=digest*33+shared->vertexCount+shared->indices.front();
     if(!benchmark&&group==(frame*7)%Groups&& &snapshots==&frames[2]&&frame%8==0){const auto expected=fixture.pixels(nullptr,group),actual=fixture.pixels(shared.get(),group);assert(expected==actual&&std::count_if(actual.begin(),actual.end(),[](uint32_t value){return value!=0xff010203;})>1000);++images;fixture.bind();}
    }
   }
   if(frame)elapsed+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
   for(auto& snapshots:frames){misses+=snapshots.snapshotCacheMisses();hits+=snapshots.snapshotCacheHits();}
   scans+=bounds.scans();readBytes+=bounds.bytesRead();
  }
#ifndef NORTHLIGHT_RANGE_BASELINE
  if(!benchmark){
   if(!std::strcmp(pattern,"immutable")){
    compareResidentReads(fixture,frames[0]);
    // Prove both addresses, a nonzero vertex base and an index subrange
    // against the same immutable bytes used by the fallback.
    constexpr unsigned group=7;
    auto& snapshots=frames[0];fixture.bind();snapshots.clearFrame();
    NorthlightDrawSnapshot::Mesh output;std::shared_ptr<const NorthlightDrawSnapshot::Mesh> shared;
    assert(snapshots.read(d,fixture.declaration,fixture.draw(group),output,nullptr,false,&shared)&&shared);
    NorthlightCaptureMetadata::IndexedSource source;
    assert(snapshots.indexedSource(*shared,fixture.declaration,source));
    const auto args=fixture.draw(group);
    assert(source.base==args.base&&source.minimum==args.minimum&&source.start==args.start);
    assert(source.offset==0&&source.stride==Stride);
    IDirect3DVertexBuffer9* vertex=nullptr;IDirect3DIndexBuffer9* index=nullptr;
    auto retain=[&]{return NorthlightTrackedBuffers::retainIndexedSource(source,vertex,index);};
    auto reject=[&]{assert(!retain()&&!vertex&&!index);};
    for(unsigned i=0;i<2;++i){
     ++source.identity[i];reject();--source.identity[i];
     ++source.revision[i];reject();--source.revision[i];
    }
    // A write elsewhere preserves both observed ranges.
    Fixture::write(fixture.ib,0,fixture.indices.data(),2,D3DLOCK_NOOVERWRITE);
    assert(retain()&&vertex==fixture.rawVB&&index==fixture.rawIB);
    ok(d->SetStreamSource(0,vertex,source.offset,source.stride));ok(d->SetIndices(index));
    const auto direct=fixture.pixels(nullptr,group,true);drop(vertex);drop(index);
    assert(direct==fixture.pixels(shared.get(),group));
    void* bytes=nullptr;ok(fixture.vb->Lock(group*Block,4,&bytes,D3DLOCK_NOOVERWRITE));
    reject();std::memcpy(bytes,fixture.vertices.data()+group*Block,4);ok(fixture.vb->Unlock());reject();
    fixture.bind();shared.reset();
    assert(snapshots.read(d,fixture.declaration,fixture.draw(group),output,nullptr,false,&shared)&&shared);
    assert(snapshots.indexedSource(*shared,fixture.declaration,source)&&retain());
    drop(vertex);drop(index);
    // The preceding VB-only write should reuse the decoded IB plan. A
    // complete plan eviction, an overlapping IB update or a metadata
    // provider change must revoke that proof independently.
    assert(snapshots.trackedIndexHits()==1);
    auto recapture=[&](unsigned hits){
     snapshots.clearFrame();fixture.bind();shared.reset();
     assert(snapshots.read(d,fixture.declaration,args,output,nullptr,false,&shared)&&shared);
     assert(snapshots.trackedIndexHits()==hits);
     fixture.verify(*shared,group);
    };
    auto rewrite=[&](){Fixture::write(fixture.vb,group*Block,fixture.vertices.data()+group*Block,4,D3DLOCK_NOOVERWRITE);};
    snapshots.setIndexCacheLimit(0);snapshots.setIndexCacheLimit(SIZE_MAX);
    rewrite();recapture(0);
    snapshots.setMetadataProvider(NorthlightTrackedBuffers::captureMetadata);
    rewrite();recapture(0);
    rewrite();recapture(1);
    const uint16_t replacement=7;
    std::memcpy(fixture.indices.data()+group*IndexBlock,&replacement,2);
    Fixture::write(fixture.ib,group*IndexBlock,&replacement,2,D3DLOCK_NOOVERWRITE);
    recapture(0);
    assert(snapshots.indexedSource(*shared,fixture.declaration,source)&&retain());
    drop(vertex);drop(index);
    assert(NorthlightTrackedBuffers::prepareVertexBacking(fixture.vb,0,0,0));
    reject();
    std::puts("LIVE_REPLAY_PASS pixels=exact address=offset locks=refused generations=checked rotating=refused");
   }
   assert(boundHits==Frames*Groups-misses);
  }
#endif
  if(!benchmark)terrainContracts(fixture,pattern);
#ifndef NORTHLIGHT_RANGE_BASELINE
  if(!benchmark&&!std::strcmp(pattern,"immutable"))liquidContracts(fixture);
#endif
 }
 assert(NorthlightTrackedBuffers::records.empty());
 assert(hits+misses==Frames*Groups*3&&misses<=Frames*Groups);
#ifndef NORTHLIGHT_RANGE_BASELINE
 if(!std::strcmp(pattern,"sparse")||!std::strcmp(pattern,"immutable"))assert(misses<Frames*Groups/8&&scans<Frames*Groups/8);
 else assert(misses==Frames*Groups&&scans==Frames*Groups);
#endif
 std::printf("RANGE_CAPTURE_PASS pattern=%s cpuMs=%.6f frames=%u consumers=3 draws=%u misses=%zu hits=%zu boundsScans=%zu positionBytes=%zu imagePairs=%zu boundHits=%zu digest=%llu\n",pattern,elapsed,Frames-1,Groups,misses,hits,scans,readBytes,images,boundHits,(unsigned long long)digest);
 d->Release();api->Release();DestroyWindow(window);
}
