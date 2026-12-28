#!/usr/bin/env python3
# northlight-test: requires=cxx
"""Run the production Replay ownership/pool functions without a game/device."""
import sys; from pathlib import Path; sys.path.insert(0, str(Path(__file__).resolve().parents[1]))  # repo root
import northlight_paths as fp
from pathlib import Path
import ast,subprocess,tempfile
import argparse
parser=argparse.ArgumentParser(__doc__)
parser.add_argument('--zig',action='store_true',help='Run the Windows CPU oracle with the pinned Zig compiler; native sanitizer runs remain the default.')
parser.add_argument('--x64',action='store_true',help='Target x64 instead of x86 with --zig.')
parser.add_argument('--benchmark',action='store_true',help='Compare dirty constant spans, repeated crowd and camera-turn workloads in the optimized build.')
args=parser.parse_args()
if args.x64 and not args.zig:parser.error('--x64 requires --zig')
HERE=Path(__file__).resolve().parent
source=fp.src('world_renderer.h').read_text()
def block(needle):
 start=source.index(needle);first=source.index('{',start);depth=1;end=first+1
 while depth:
  depth+=(source[end]=='{')-(source[end]=='}');end+=1
 if source[end:end+1]==';':end+=1
 return source[start:end]
def literal(file,key):
 return next(ast.literal_eval(n.value)for n in ast.parse(file.read_text()).body if isinstance(n,ast.Assign)and any(isinstance(t,ast.Name)and t.id==key for t in n.targets))
stub=literal(HERE/'test_terrain_snapshot.py','stub')
if args.zig:
 # Match the Win32 aliases also included by cpu_retirement.h.
 stub=stub.replace('using DWORD=unsigned;using HRESULT=std::int32_t;', 'using DWORD=unsigned long;using HRESULT=long;')
fixture=literal(HERE/'test_draw_snapshot.py','harness').split('int main()')[0]
# Fields before methods are declared as in the real owner; only this small
# dependency shell is synthetic. Tested implementations are extracted verbatim.
replay=block('struct Replay {')
methods='\n'.join(block(needle)for needle in ['std::unique_ptr<Replay> acquireReplay(){','void recycleReplay(Replay* raw){',
    'void trimReplayPool(){','void recycleReplayList(','struct ReplayRecycle {'])
text=fixture+r'''
#include <memory>
#include <cmath>
#include <chrono>
#include "shader_constant_usage.h"
#include "replay_capture_constants.h" /* Replay::constantStamp, releaseResources() (0.3.136) */
#include "world_gi.h"
using V=NorthlightGI::Vec3;
namespace NorthlightLightAttachments {struct Attachment;}
namespace NorthlightReplayBounds {struct Bounds {float low[3]={},high[3]={};bool valid=false;};struct WorkInfo {};struct Prepared {};}
namespace NorthlightLightAttachments {struct Attachment {}; struct AttachmentBatch {};}
namespace NorthlightActorDeformation {struct Program {};} /* 0.3.177: the Replay's program */
namespace NorthlightActorPrepare {struct DeclCopy {UINT count=0;D3DVERTEXELEMENT9 elements[MAXD3DDECLLENGTH+1]={};};} /* 0.3.179: the Replay's declaration copy */
using BOOL=int;constexpr DWORD D3DTADDRESS_WRAP=1;
struct ModelRef:IRef{unsigned refs=1,releases=0;unsigned AddRef()override{return ++refs;}unsigned Release()override{++releases;return --refs;}};
using IDirect3DVertexShader9=ModelRef;using IDirect3DBaseTexture9=ModelRef;
template<class T>void drop(T*& pointer){if(pointer){pointer->Release();pointer=nullptr;}}
class WorldRenderer {public:
'''+replay+r'''
 std::vector<std::unique_ptr<Replay>> replays,freeReplays;size_t pooledSnapshotBytes=0,trimmedReplayCount=0;
 std::vector<std::unique_ptr<Replay>> prepareQuarantine;bool prepareHeld(const Replay& p)const{return p.prepareStamp==7;}
 size_t poolLimit=48u*1024u*1024u;
 size_t replayPoolLimit()const{return poolLimit;}
'''+methods+r'''
};
void checkTrim(){
 WorldRenderer w;
 using Replay=WorldRenderer::Replay;
 for(unsigned i=0;i<32;++i){
  auto p=std::make_unique<Replay>();
  p->attachmentBatch=std::make_unique<NorthlightLightAttachments::AttachmentBatch>();
  p->elements.reserve(8);p->snapshot.indices.resize(128);
  if(i%3==0)p->writableConstants()[0]=float(i);
  else p->shareConstants(*w.replays.back());
  w.replays.emplace_back(std::move(p));
 }
 w.recycleReplayList(w.replays);
 w.trimReplayPool();
 assert(w.freeReplays.size()==32&&w.trimmedReplayCount==32);
 assert(w.pooledSnapshotBytes==11*sizeof(Replay::FloatBank));
 for(unsigned i=0;i<6;++i){
  auto p=w.acquireReplay();
  assert(!p->geometryBytes());
  assert(!p->attachmentBatch);
  assert(bool(p->constantBank)==(i%3==0));
  if(p->constantBank)assert(p->constants[0]==float(i));
  w.replays.emplace_back(std::move(p));
 }
 // A rejected draw can return storage before the frame retires.
 auto rejected=w.acquireReplay();rejected->snapshot.indices.resize(256);
 w.recycleReplay(rejected.release());w.trimReplayPool();
 assert(w.freeReplays.size()==26&&w.pooledSnapshotBytes==9*sizeof(Replay::FloatBank));
 // A worker still owns a borrower. Recycling the donor must leave the
 // quarantined data live without charging its bank to the free stack.
 w.replays[2]->shareConstants(*w.replays[0]);
 w.replays[2]->snapshot.indices.resize(12);
 w.replays[2]->prepareStamp=7;
 w.recycleReplayList(w.replays);
 assert(w.prepareQuarantine.size()==1&&w.prepareQuarantine.front()->prepareStamp==7);
 assert(w.prepareQuarantine.front()->constantBank.use_count()==1);
 assert(w.prepareQuarantine.front()->snapshot.indices.size()==12);
 assert(w.pooledSnapshotBytes==10*sizeof(Replay::FloatBank));
 w.trimReplayPool();w.poolLimit=4*sizeof(Replay);w.trimReplayPool();
 assert(w.freeReplays.size()*sizeof(Replay)+w.pooledSnapshotBytes<=w.poolLimit);
 // The pressure guard can clear the entire stack between trims.
 w.poolLimit=48u<<20;w.freeReplays.clear();w.pooledSnapshotBytes=0;
 auto fresh=w.acquireReplay();fresh->snapshot.indices.resize(512);fresh->elements.reserve(9);
 w.recycleReplay(fresh.release());w.trimReplayPool();
 assert(w.trimmedReplayCount==1&&!w.pooledSnapshotBytes&&!w.freeReplays.back()->geometryBytes());
}
#ifdef BENCHMARK_POOL
// Compare the previous copy-then-compare path with the same held rows and
// replay pool. The mixed case repeats one bank out of seven. Other cases
// separate the best case from the cost of a new animation every draw.
template<bool CompareFirst>
unsigned long long benchmarkDirtySpans(unsigned period,unsigned pair){
 namespace Capture=NorthlightReplayCaptureConstants;
 namespace Epoch=NorthlightConstantEpoch;
 using Replay=WorldRenderer::Replay;
 using Banks=Capture::SharedFloatBanks;
 struct Mirror{bool active()const{return true;}bool heldByThisThread()const{return true;}} mirror;
 Epoch::Clock clock;
 Capture::ClockSource<Mirror> source{&clock,&mirror};
 constexpr unsigned packets=280,frames=256;
 auto pool=std::make_unique<Replay[]>(packets);
 Replay previous;previous.constantUsage.floats={0,256};
 auto* floats=previous.writableConstants();assert(floats);
 for(unsigned i=0;i<1024;++i)floats[i]=float(i);
 previous.constantStamp=source.snapshot();
 Replay::FloatBank live=*previous.constantBank;
 Capture::SelfCheck check;
 unsigned long long digest=0;
 unsigned matches=0;
 const auto start=std::chrono::steady_clock::now();
 for(unsigned frame=0;frame<frames;++frame)for(unsigned j=0;j<packets;++j){
  auto& p=pool[j];p.constantUsage=previous.constantUsage;
  const bool same=period&&j%period==0;
  live[64]=same?floats[64]:float(1024+frame+j);
  clock.writeFloat(16,32);
  const auto& stamp=clock.live();
  Epoch::BankHandoff loan{live.data(),stamp.reset,stamp.floats,stamp.booleans,stamp.integers,16,32};
  auto borrow=[&](unsigned first,unsigned count){return source.borrow(&loan,first,count);};
  auto copy=[&](unsigned first,unsigned count,float* out){return source.copy(&loan,first,count,out);};
  auto fail=[](){return false;};
  bool ok;
  if constexpr(CompareFirst)ok=Capture::captureBlocks<Banks>(p,&previous,source,fail,copy,nullptr,false,check,copy,borrow);
  else ok=Capture::captureBlocks<Banks>(p,&previous,source,fail,copy,nullptr,false,check,copy);
  assert(ok&&(p.constants==floats)==same);
  matches+=same;digest+=unsigned(p.constants[64]);
 }
 const auto ns=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count();
 for(unsigned j=0;j<packets;++j){
  live[64]=period&&j%period==0?floats[64]:float(1024+frames-1+j);
  assert(!std::memcmp(pool[j].constants,live.data(),4096));
 }
 std::printf("DIRTY_SPAN pair=%u period=%u compareFirst=%u draws=%u matches=%u digest=%llu nsPerDraw=%.2f\n",
             pair,period,unsigned(CompareFirst),packets*frames,matches,digest,ns/(packets*frames));
 return digest;
}
// Same ownership operations on both sides. The reference scans all idle
// packets and pushes in draw order, as in 5b6befcc.
unsigned long long benchmark(bool reference,unsigned active,unsigned pair){
 WorldRenderer w;
 for(unsigned i=0;i<1400;++i)w.recycleReplay(new WorldRenderer::Replay);
 unsigned allocations=0,firstFrameAllocations=0;
 unsigned long long digest=0;
 const auto start=std::chrono::steady_clock::now();
 for(unsigned frame=0;frame<128;++frame){
  for(unsigned i=0;i<active;++i){
   auto p=w.acquireReplay();
   // Fixed irregular groups with about two distinct banks per three packets.
   const unsigned key=(i*2654435761u)^((i*811u)<<16);
   if(i&&key%3==0)p->shareConstants(*w.replays.back());
   else{
    allocations+=!p->constantBank;
    float* rows=p->writableConstants();
    assert(rows);rows[0]=float(frame+i);
   }
   w.replays.emplace_back(std::move(p));
  }
  if(!frame)firstFrameAllocations=allocations;
  for(auto& p:w.replays)digest+=unsigned(p->constants[0]);
  if(reference){
   for(auto& p:w.freeReplays){
    w.pooledSnapshotBytes-=p->retainedBytes();
    p->snapshot=NorthlightDrawSnapshot::Mesh{};
    std::vector<D3DVERTEXELEMENT9>().swap(p->elements);
    w.pooledSnapshotBytes+=p->retainedBytes();
   }
   for(auto& p:w.replays)w.recycleReplay(p.release());
   w.replays.clear();
  }else{
   w.trimReplayPool();w.recycleReplayList(w.replays);
  }
 }
 const auto elapsed=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
 assert(w.freeReplays.size()==1400);
 if(!reference)assert(allocations==firstFrameAllocations);
 std::printf("REPLAY_POOL pair=%u active=%u reference=%u allocations=%u digest=%llu usPerFrame=%.3f\n",
             pair,active,unsigned(reference),allocations,digest,elapsed/128);
 return digest;
}
#endif
int main(){WorldRenderer owner;ModelRef shader,texture;Device device;WorldRenderer::Replay* first=nullptr;
 checkTrim();
#ifdef BENCHMARK_POOL
 for(unsigned period:{1u,7u,0u})for(unsigned pair=0;pair<=8;++pair){
  const auto a=pair%2?benchmarkDirtySpans<true>(period,pair):benchmarkDirtySpans<false>(period,pair);
  const auto b=pair%2?benchmarkDirtySpans<false>(period,pair):benchmarkDirtySpans<true>(period,pair);
  assert(a==b);
 }
 for(unsigned active:{1400u,320u,0u})for(unsigned pair=0;pair<=8;++pair){
  const auto a=benchmark(pair%2==0,active,pair);
  const auto b=benchmark(pair%2!=0,active,pair);
  assert(a==b);
 }
#endif
 for(unsigned draw=0;draw<10000;++draw){
  std::unique_ptr<WorldRenderer::Replay,WorldRenderer::ReplayRecycle> p(owner.acquireReplay().release(),{&owner});
  if(!first)first=p.get();assert(first==p.get());assert(owner.pooledSnapshotBytes==0);
  p->shader=&shader;shader.AddRef();p->texture=&texture;texture.AddRef();p->stream[0]=&device.vb[0];device.vb[0].AddRef();p->index=&device.ib;device.ib.AddRef();p->decl=&device.decl;device.decl.AddRef();
  p->snapshot.streams[0].bytes.resize(4096);p->snapshot.indices.resize(300); // simulated later capture rejection
 }
 assert(owner.freeReplays.size()==1&&owner.pooledSnapshotBytes==5296);
 assert(shader.refs==1&&shader.releases==10000&&texture.refs==1&&device.vb[0].refs==1&&device.ib.refs==1&&device.decl.refs==1);
 {std::unique_ptr<WorldRenderer::Replay,WorldRenderer::ReplayRecycle> p(owner.acquireReplay().release(),{&owner});p->shader=&shader;shader.AddRef();owner.replays.emplace_back(p.release());}
 assert(owner.freeReplays.empty()&&owner.pooledSnapshotBytes==0&&owner.replays.size()==1&&shader.refs==2);
 owner.replays.clear();assert(shader.refs==1); // accepted record transfers ownership exactly once.
 {std::unique_ptr<WorldRenderer::Replay,WorldRenderer::ReplayRecycle> p(owner.acquireReplay().release(),{&owner});p->snapshot.streams[0].bytes.resize(49u*1024u*1024u);}
 assert(owner.pooledSnapshotBytes==0&&owner.freeReplays.size()==1&&owner.freeReplays[0]->snapshot.capacityBytes()==0);
 owner.freeReplays.clear();owner.pooledSnapshotBytes=0;owner.poolLimit=3*sizeof(WorldRenderer::Replay);
 for(unsigned i=0;i<12;++i)owner.recycleReplay(new WorldRenderer::Replay);
 assert(owner.freeReplays.size()==3&&owner.pooledSnapshotBytes==0);
 owner.poolLimit=sizeof(WorldRenderer::Replay)-1;owner.recycleReplay(new WorldRenderer::Replay);
 assert(owner.freeReplays.size()==3); // A lowered cap cannot grow an already oversized pool.
 owner.freeReplays.clear();owner.poolLimit=sizeof(WorldRenderer::Replay)+4096;
 {auto p=owner.acquireReplay();p->snapshot.streams[0].bytes.reserve(8192);owner.recycleReplay(p.release());}
 assert(owner.freeReplays.size()==1&&owner.pooledSnapshotBytes==0);
 owner.freeReplays.clear();owner.poolLimit=sizeof(WorldRenderer::Replay)+4096;
 {auto p=owner.acquireReplay();p->elements.reserve(65);const auto bytes=p->retainedBytes();assert(bytes==65*sizeof(D3DVERTEXELEMENT9));owner.recycleReplay(p.release());assert(owner.pooledSnapshotBytes==bytes);}
 {auto p=owner.acquireReplay();assert(owner.pooledSnapshotBytes==0&&p->elements.capacity()>=65);owner.recycleReplay(p.release());}
 owner.freeReplays.clear();owner.pooledSnapshotBytes=0;owner.poolLimit=sizeof(WorldRenderer::Replay)+1;
 {auto p=owner.acquireReplay();p->elements.reserve(65);owner.recycleReplay(p.release());}assert(owner.freeReplays.empty()&&owner.pooledSnapshotBytes==0);
 using Banks=NorthlightReplayCaptureConstants::SharedFloatBanks;
 using Replay=WorldRenderer::Replay;
 {
  namespace Capture=NorthlightReplayCaptureConstants;
  namespace Epoch=NorthlightConstantEpoch;
  struct Packet:Replay{
   unsigned writes=0;
   float* writableConstants(){++writes;return Replay::writableConstants();}
  } src,dst;
  struct Mirror{bool active()const{return true;}bool heldByThisThread()const{return true;}} mirror;
  Epoch::Clock clock;
  Capture::ClockSource<Mirror> source{&clock,&mirror};
  src.constantUsage.floats={2,254};src.constantUsage.booleans={0,1};src.constantUsage.integers={0,1};
  src.boolStorage[0]=1;src.intStorage[0]=42;dst.constantUsage=src.constantUsage;
  auto* a=src.writableConstants();assert(a);
  for(unsigned i=8;i<1024;++i)a[i]=float(i);
  const uint32_t negativeZero=0x80000000u,nan=0x7fc00abcu;
  a[64]=0;std::memcpy(a+127,&nan,4);
  src.constantStamp=source.snapshot();clock.writeFloat(16,16);
  Replay::FloatBank live=*src.constantBank;
  const auto stamp=source.snapshot();
  Epoch::BankHandoff loan{live.data(),stamp.reset,stamp.floats,stamp.booleans,stamp.integers,16,16};
  Capture::Stats stats;Capture::SelfCheck audit;
  unsigned reads=0;
  auto read=[&](unsigned first,unsigned count,float* out){
   ++reads;std::memcpy(out,live.data()+4*first,count*16);return true;
  };
  auto capture=[&]{
   return Capture::captureBlocks<Banks>(dst,&src,source,[]{return false;},read,&stats,false,audit,read,
    [&](unsigned first,unsigned count){return source.borrow(&loan,first,count);});
  };
  // An identical NaN payload may share a bank without first acquiring one.
  assert(capture()&&dst.constants==a&&!dst.writes&&!reads);
  assert(stats.borrowedSpans==1&&stats.borrowedMatches==1&&stats.writeRowsAvoided==16);
  assert(dst.bools[0]==1&&dst.ints[0]==42&&dst.bools!=src.bools&&dst.ints!=src.ints);
  // A signed zero difference forces an owned copy including both clean sides.
  std::memcpy(live.data()+64,&negativeZero,4);clock.writeFloat(16,1);loan.floats=source.snapshot().floats;
  assert(capture()&&dst.constants!=a&&dst.writes==1&&!reads);
  assert(!std::memcmp(dst.constants+8,live.data()+8,254*16)&&!std::signbit(a[64]));
  live[64]=1;clock.writeFloat(16,1);assert(std::signbit(dst.constants[64]));
  // A stale loan must fall back, even for an otherwise identical range.
  assert(capture()&&reads==1&&dst.writes==2&&dst.constants[64]==1);
  assert(stats.borrowedSpans==2&&stats.borrowedMatches==1);
  loan.floats=source.snapshot().floats;loan.count=15;
  assert(capture()&&reads==2&&dst.writes==3&&stats.borrowedSpans==2);
  loan.first=2;loan.count=254;
  unsigned full=0;
  assert(Capture::captureBlocks<Banks>(dst,&src,source,[]{return false;},read,&stats,false,audit,read,
   [&](unsigned first,unsigned count){full+=first==2&&count==254;return source.borrow(&loan,first,count);}));
  assert(full==1&&reads==2&&dst.writes==4&&dst.constants!=a&&dst.constants!=live.data());
  assert(!std::memcmp(dst.constants+8,live.data()+8,254*16));
  live[64]=2;assert(dst.constants[64]==1);
 }
 owner.poolLimit=48u*1024u*1024u;
 auto book=owner.acquireReplay();
 assert(!book->constantBank&&book->retainedBytes()==0&&book->constants[31*4]==0.f);
 book->constantUsage.floats={31,1};book->constantUsage.booleans={2,1};book->constantUsage.integers={3,1};
 book->writableConstants()[31*4]=2.f;book->boolStorage[2]=1;book->intStorage[12]=7;
 auto held=owner.acquireReplay();held->constantUsage=book->constantUsage;
 Banks::begin(*held);Banks::reuse(*held,*book,true);
 assert(held->constants==book->constants&&held->bools!=book->bools&&held->ints!=book->ints);
 assert(held->bools[2]==1&&held->ints[12]==7);
 owner.recycleReplay(book.release());
 assert(owner.pooledSnapshotBytes==0&&held->constants[31*4]==2.f);
 book=owner.acquireReplay();book->writableConstants()[31*4]=4.f;
 assert(held->constants[31*4]==2.f&&held->constants!=book->constants);
 auto repaired=owner.acquireReplay();repaired->constantUsage=held->constantUsage;
 Banks::begin(*repaired);Banks::reuse(*repaired,*held,true);
 auto audit=[](unsigned first,unsigned count,float* out){assert(first==31&&count==1);out[0]=-0.f;out[1]=out[2]=out[3]=0;return true;};
 NorthlightReplayCaptureConstants::Stats stats;
 assert(NorthlightReplayCaptureConstants::verify<Banks>(*repaired,audit,&stats));
 assert(stats.selfCheckMismatches==1&&std::signbit(repaired->constants[31*4]));
 assert(held->constants[31*4]==2.f&&repaired->constants!=held->constants);
 repaired.reset();held.reset();
 owner.recycleReplay(book.release());
 assert(owner.pooledSnapshotBytes==sizeof(Replay::FloatBank));
 book=owner.acquireReplay();assert(book->constantBank&&owner.pooledSnapshotBytes==0);
 owner.poolLimit=sizeof(Replay);
 owner.recycleReplay(book.release());
 assert(owner.freeReplays.size()==1&&!owner.freeReplays[0]->constantBank&&owner.pooledSnapshotBytes==0);
 std::puts("PASS lazy float bank, borrower survives owner recycle, self-check copies before repair, pooled banks charged and released under pressure");
 std::puts("Production replay pool: 10000 rejected draws, COM refs balanced, ownership transfer, record+snapshot cap, lowered cap and empty-record bound passed");
}
'''
with tempfile.TemporaryDirectory(prefix='northlight-model-pool-',dir=fp.output_dir())as tmp:
 p=Path(tmp);(p/'d3d9.h').write_text(stub);(p/'test.cpp').write_text(text)
 for flags in (['-O2'],) if args.zig else (['-O2'],['-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer']):
  if args.benchmark and '-O2' in flags:flags.append('-DBENCHMARK_POOL')
  compiler=[str(fp.zig()),'c++','-target','x86_64-windows-gnu' if args.x64 else 'x86-windows-gnu'] if args.zig else ['clang++']
  exe=p/('test.exe' if args.zig else 'test')
  subprocess.run([*compiler,'-std=c++17','-Wall','-Wextra','-Werror',*flags,'-UNDEBUG','-I',str(p),*fp.test_include_flags(),str(p/'test.cpp'),'-o',str(exe)],check=True,env=fp.zig_env() if args.zig else None)
  subprocess.run([str(exe)],check=True)
