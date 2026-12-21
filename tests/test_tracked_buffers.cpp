#define NORTHLIGHT_TEST_REPLAY_UPLOAD 1
// Native fake-COM contract test; no D3D, Wine or game is executed.
#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <new>
#include <type_traits>
#include <thread>
#include <vector>
#include <mutex>
#include <random>
// Fake COM types below also need the portable gate implementation on Windows.
#ifdef _WIN32
#undef _WIN32
#endif
#ifdef __uuidof
#undef __uuidof
#endif
using LONG=int;using ULONG=unsigned;using UINT=unsigned;using DWORD=unsigned;using HRESULT=int;using REFIID=const void*;
#define STDMETHODCALLTYPE
#define __uuidof(T) iid<T>()
template<class T>const void* iid(){static char tag;return &tag;}
constexpr HRESULT D3D_OK=0,S_OK=0,E_POINTER=-1,E_NOINTERFACE=-2,D3DERR_INVALIDCALL=-3;
constexpr DWORD D3DLOCK_READONLY=16,D3DLOCK_DISCARD=8192,D3DLOCK_NOOVERWRITE=4096;
enum D3DFORMAT {D3DFMT_UNKNOWN=0,D3DFMT_INDEX16=101,D3DFMT_INDEX32=102,D3DFMT_VERTEXDATA=100};
struct GUID {uint32_t a;uint16_t b,c;unsigned char d[8];};
enum D3DPOOL {D3DPOOL_DEFAULT=0,D3DPOOL_MANAGED=1};constexpr DWORD D3DUSAGE_DYNAMIC=512,D3DUSAGE_WRITEONLY=8;
struct D3DVERTEXBUFFER_DESC {D3DFORMAT Format=D3DFMT_VERTEXDATA;UINT Size=4096;DWORD Usage=8;D3DPOOL Pool=D3DPOOL_DEFAULT;};
struct D3DINDEXBUFFER_DESC {D3DFORMAT Format=D3DFMT_INDEX16;UINT Size=1024;DWORD Usage=512;D3DPOOL Pool=D3DPOOL_DEFAULT;};
bool FAILED(HRESULT h){return h<0;}bool SUCCEEDED(HRESULT h){return h>=0;}
LONG InterlockedIncrement(LONG* p){return __atomic_add_fetch(p,1,__ATOMIC_SEQ_CST);}LONG InterlockedDecrement(LONG* p){return __atomic_sub_fetch(p,1,__ATOMIC_SEQ_CST);}
struct IUnknown{virtual HRESULT QueryInterface(REFIID,void**)=0;virtual ULONG AddRef()=0;virtual ULONG Release()=0;};
struct IDirect3DDevice9:IUnknown{};
struct IDirect3DResource9:IUnknown{virtual HRESULT GetDevice(IDirect3DDevice9**)=0;virtual HRESULT GetPrivateData(const GUID&,void*,DWORD*)=0;virtual HRESULT SetPrivateData(const GUID&,const void*,DWORD,DWORD)=0;};
struct IDirect3DVertexBuffer9:IDirect3DResource9{virtual HRESULT Lock(UINT,UINT,void**,DWORD)=0;virtual HRESULT Unlock()=0;virtual HRESULT GetDesc(D3DVERTEXBUFFER_DESC*)=0;};
struct IDirect3DIndexBuffer9:IDirect3DResource9{virtual HRESULT Lock(UINT,UINT,void**,DWORD)=0;virtual HRESULT Unlock()=0;virtual HRESULT GetDesc(D3DINDEXBUFFER_DESC*)=0;};
template<class T>struct Forward:T{
 using Desc=std::conditional_t<std::is_same<T,IDirect3DIndexBuffer9>::value,D3DINDEXBUFFER_DESC,D3DVERTEXBUFFER_DESC>;
 T* real;explicit Forward(T* p):real(p){}
 HRESULT QueryInterface(REFIID id,void** out)override{return real->QueryInterface(id,out);}ULONG AddRef()override{return real->AddRef();}ULONG Release()override{return real->Release();}
 HRESULT GetDevice(IDirect3DDevice9** out)override{return real->GetDevice(out);}HRESULT Lock(UINT o,UINT n,void** p,DWORD f)override{return real->Lock(o,n,p,f);}HRESULT Unlock()override{return real->Unlock();}
 HRESULT GetDesc(Desc* out)override{return real->GetDesc(out);}
 HRESULT GetPrivateData(const GUID& k,void* data,DWORD* size)override{return real->GetPrivateData(k,data,size);}
 HRESULT SetPrivateData(const GUID& k,const void* data,DWORD size,DWORD flags)override{return real->SetPrivateData(k,data,size,flags);}
};
using ForwardIDirect3DVertexBuffer9=Forward<IDirect3DVertexBuffer9>;using ForwardIDirect3DIndexBuffer9=Forward<IDirect3DIndexBuffer9>;
#include "tracked_buffers.h"
#define NORTHLIGHT_REPLAY_STAND
#include "replay_copy_reader.h"
#include "windows_timer_period.h"  // µs sleep_for on Windows
#undef NORTHLIGHT_REPLAY_STAND
struct Device:IDirect3DDevice9{unsigned refs=1;HRESULT QueryInterface(REFIID,void**)override{return E_NOINTERFACE;}ULONG AddRef()override{return ++refs;}ULONG Release()override{return --refs;}};
template<class T>struct Raw final:T{
 using Desc=typename Forward<T>::Desc;
 std::vector<unsigned char> mem;unsigned readLocks=0,lockCalls=0,unlockCalls=0;UINT lastReadSize=0;DWORD lastFlags=0; // mem: a byte-backed buffer (replay copy tests); empty = the single int below
 unsigned refs=1,descGets=0,privateGets=0,privateSets=0;bool failLock=false,failOrdinaryLock=false,failUnlock=false,failDesc=false,failPrivateSet=false,placement=false;int data=42;uint64_t token=0;DWORD tokenSize=8;Desc desc;
 std::mutex privateMutex;
 HRESULT QueryInterface(REFIID,void**)override{return E_NOINTERFACE;}ULONG AddRef()override{return ++refs;}ULONG Release()override{unsigned n=--refs;if(!n){if(placement)this->~Raw();else delete this;}return n;}
 HRESULT GetDevice(IDirect3DDevice9**)override{return E_NOINTERFACE;}
 HRESULT Lock(UINT off,UINT bytes,void** out,DWORD f)override{if(failLock||(!f&&failOrdinaryLock))return D3DERR_INVALIDCALL;++lockCalls;lastFlags=f;if(f&D3DLOCK_READONLY){++readLocks;lastReadSize=bytes;}*out=mem.empty()?static_cast<void*>(&data):static_cast<void*>(mem.data()+off);return S_OK;}
 HRESULT Unlock()override{++unlockCalls;return failUnlock?D3DERR_INVALIDCALL:S_OK;}
 HRESULT GetDesc(Desc* out)override{++descGets;if(failDesc)return D3DERR_INVALIDCALL;*out=desc;return S_OK;}
 static void checkToken(const GUID& k){const unsigned char tail[]={0x9a,0x55,0x0f,0x7e,0x21,0x66,0x9d,0x4b};assert(k.a==0x6f1d2a4c&&k.b==0x3b7e&&k.c==0x4c21&&!std::memcmp(k.d,tail,8));}
 HRESULT GetPrivateData(const GUID& k,void* out,DWORD* size)override{checkToken(k);std::lock_guard<std::mutex> lock(privateMutex);++privateGets;if(!token)return D3DERR_INVALIDCALL;assert(*size>=tokenSize);std::memcpy(out,&token,tokenSize);*size=tokenSize;return S_OK;}
 HRESULT SetPrivateData(const GUID& k,const void* in,DWORD size,DWORD flags)override{checkToken(k);std::lock_guard<std::mutex> lock(privateMutex);++privateSets;assert(size==8&&flags==0);if(failPrivateSet)return D3DERR_INVALIDCALL;std::memcpy(&token,in,8);tokenSize=8;return S_OK;}
};

static NorthlightCaptureMetadata::Info metadata(void* buffer,bool index){
 NorthlightCaptureMetadata::Request request{buffer,index};NorthlightCaptureMetadata::Info result;
 NorthlightTrackedBuffers::captureMetadata(&request,&result,1);return result;
}
static void metadataTests(){
 using namespace NorthlightTrackedBuffers;using namespace NorthlightCaptureMetadata;Device owner;
 auto* raw=new Raw<IDirect3DVertexBuffer9>;auto* ri=new Raw<IDirect3DIndexBuffer9>;
 IDirect3DVertexBuffer9* vb=raw;IDirect3DIndexBuffer9* ib=ri;
 wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&owner,false);
 wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(&ib,&owner,true);
 bool wrapped=false;
 assert(resolveInput(vb,wrapped)==raw&&wrapped);
 assert(resolveInput(ib,wrapped)==ri&&wrapped);
 assert(resolveInput(raw,wrapped)==raw&&!wrapped);
 assert(resolveInput(ri,wrapped)==ri&&!wrapped);
 assert(resolveInput(static_cast<IDirect3DVertexBuffer9*>(nullptr),wrapped)==nullptr&&!wrapped);
 auto* untracked=new Raw<IDirect3DVertexBuffer9>;
 assert(resolveInput(untracked,wrapped)==untracked&&!wrapped);untracked->Release();
 // 0.3.136 lock-free input resolution: the first wrapper class publishes its
 // shape; a differently laid-out wrapper class for the same interface and
 // every raw/untracked input still resolve through the registry map.
 assert(Shape<IDirect3DVertexBuffer9>::info.load()&&Shape<IDirect3DIndexBuffer9>::info.load());
 {struct Padded:ForwardIDirect3DVertexBuffer9{using ForwardIDirect3DVertexBuffer9::ForwardIDirect3DVertexBuffer9;char pad[40]={};};
  auto* other=new Raw<IDirect3DVertexBuffer9>;IDirect3DVertexBuffer9* padded=other;wrap<IDirect3DVertexBuffer9,Padded>(&padded,&owner,false);
  assert(padded!=other&&!Shape<IDirect3DVertexBuffer9>::match(padded)&&Shape<IDirect3DVertexBuffer9>::match(vb));
  assert(resolveInput(padded,wrapped)==other&&wrapped);assert(resolveInput(vb,wrapped)==raw&&wrapped);
  std::vector<std::thread> readers;for(unsigned t=0;t<4;++t)readers.emplace_back([&]{bool w=false;for(unsigned n=0;n<20000;++n){assert(resolveInput(vb,w)==raw&&w);assert(resolveInput(padded,w)==other&&w);assert(resolveInput(raw,w)==raw&&!w);}});
  for(unsigned n=0;n<2000;++n){auto* churn=new Raw<IDirect3DVertexBuffer9>;IDirect3DVertexBuffer9* q=churn;wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&q,&owner,false);bool w=false;assert(resolveInput(q,w)==churn&&w);q->Release();}
  for(auto& reader:readers)reader.join();padded->Release();}
 assert(raw->descGets==1&&raw->privateGets==2&&raw->privateSets==1&&ri->descGets==1&&ri->privateGets==2&&ri->privateSets==1);
 int unknown=0;Request requests[]={{raw,false},{vb,false},{ri,true},{ib,false},{&unknown,false}};Info out[5];
 for(unsigned repeat=0;repeat<100;++repeat){captureMetadata(requests,out,5);
  assert(out[0].known&&out[0].identity&&out[0].revision==version(raw,false)&&out[0].size==4096&&out[0].usage==8&&out[0].format==D3DFMT_VERTEXDATA);
  assert(out[1].known&&out[1].identity==out[0].identity&&out[1].revision==out[0].revision);
  assert(out[2].known&&out[2].identity!=out[0].identity&&out[2].size==1024&&out[2].usage==512&&out[2].format==D3DFMT_INDEX16);
  assert(!out[3].known&&!out[4].known&&out[3].identity==0&&out[4].revision==0);
 }
 assert(raw->descGets==1&&raw->privateGets==2&&raw->privateSets==1&&ri->descGets==1&&ri->privateGets==2&&ri->privateSets==1);
 const auto id=out[0].identity;auto generation=out[0].revision;void* data=nullptr;
 assert(vb->Lock(0,4,&data,D3DLOCK_READONLY)==S_OK);auto active=metadata(raw,false);assert(active.known&&active.identity==id&&active.size==4096&&!active.revision);
 assert(vb->Unlock()==S_OK&&metadata(raw,false).revision==generation);
 raw->failLock=true;assert(FAILED(vb->Lock(0,4,&data,0)));raw->failLock=false;
 assert(metadata(raw,false).revision&&metadata(raw,false).revision!=generation);generation=metadata(raw,false).revision;
 assert(vb->Lock(0,4,&data,D3DLOCK_DISCARD)==S_OK);raw->failLock=true;assert(FAILED(vb->Lock(0,4,&data,0)));raw->failLock=false;assert(!metadata(vb,false).revision);
 assert(vb->Unlock()==S_OK&&metadata(vb,false).revision!=generation);generation=metadata(vb,false).revision;
 written(vb);assert(metadata(raw,false).revision!=generation);generation=metadata(raw,false).revision;
 invalidateAll();assert(metadata(raw,false).revision!=generation&&metadata(raw,false).identity==id);
 assert(ib->Lock(0,4,&data,0)==S_OK&&!metadata(ri,true).revision);assert(ib->Unlock()==S_OK&&metadata(ri,true).revision);
 raw->failUnlock=true;assert(vb->Lock(0,4,&data,0)==S_OK&&FAILED(vb->Unlock()));assert(metadata(raw,false).known&&!metadata(raw,false).revision);
 // A subsequent failed write must not hide the still-outstanding lock.
 raw->failLock=true;assert(FAILED(vb->Lock(0,4,&data,0)));assert(!metadata(raw,false).revision);raw->failLock=false;
 captureMetadata(nullptr,out,5);for(const auto& info:out)assert(!info.known&&!info.identity&&!info.revision);
 captureMetadata(requests,nullptr,5);captureMetadata(nullptr,nullptr,0);
 vb->Release();ib->Release();assert(owner.refs==1&&records.empty());
 assert(!metadata(raw,false).known&&!metadata(ri,true).known);
 assert(!metadata(vb,false).known&&!metadata(ib,true).known);
 // Rapid replacement can recycle both the driver's pointer and the wrapper.
 // A lookup after the final Release must never return the previous identity.
 for(unsigned i=0;i<512;++i){
  auto* p=new Raw<IDirect3DVertexBuffer9>;IDirect3DVertexBuffer9* proxy=p;
  wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&proxy,&owner,false);
  auto info=metadata(p,false);
  assert(info.known&&info.identity&&info.identity!=id&&metadata(proxy,false).identity==info.identity);
  proxy->Release();assert(!metadata(p,false).known&&!metadata(proxy,false).known);
 }

 // Failed unpaired Unlock makes tracking unsafe; a failed write or successful
 // READONLY lock cannot repair it. Only a completed real write can recover.
 auto* unsafe=new Raw<IDirect3DVertexBuffer9>;IDirect3DVertexBuffer9* uv=unsafe;
 wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&uv,&owner,false);
 const auto stableIdentity=metadata(uv,false).identity;unsafe->failUnlock=true;
 assert(FAILED(uv->Unlock())&&!version(uv,false)&&!metadata(uv,false).revision);
 unsafe->failUnlock=false;unsafe->failLock=true;
 assert(FAILED(uv->Lock(0,4,&data,0))&&!version(uv,false)&&!metadata(uv,false).revision&&unsafe->data==42);
 unsafe->failLock=false;assert(uv->Lock(0,4,&data,D3DLOCK_READONLY)==S_OK&&*static_cast<int*>(data)==42);
 assert(uv->Unlock()==S_OK&&!metadata(uv,false).revision);
 assert(uv->Lock(0,4,&data,0)==S_OK&&!metadata(uv,false).revision);*static_cast<int*>(data)=84;
 assert(uv->Unlock()==S_OK&&metadata(uv,false).revision&&metadata(uv,false).identity==stableIdentity&&unsafe->data==84);uv->Release();

 // GetDesc or token setup failure keeps the COM wrapper, with legacy fallback.
 for(unsigned failure=0;failure<3;++failure){auto* r=new Raw<IDirect3DVertexBuffer9>;r->failDesc=failure==0;r->failPrivateSet=failure==1;if(failure==2)r->desc.Size=0;
  IDirect3DVertexBuffer9* p=r;wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&p,&owner,false);
  assert(p!=r&&version(r,false)&&!metadata(p,false).known&&r->descGets==1);p->Release();
 }
 // Real pointer reuse is forced, not left to allocator behavior.
 using R=Raw<IDirect3DVertexBuffer9>;alignas(R) unsigned char storage[sizeof(R)];uint64_t oldIdentity=0,oldRevision=0;
 for(unsigned lifetime=0;lifetime<2;++lifetime){auto* r=new(storage) R;r->placement=true;IDirect3DVertexBuffer9* p=r;
  wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&p,&owner,false);auto info=metadata(r,false);
  assert(info.known&&info.identity!=oldIdentity&&info.revision!=oldRevision);oldIdentity=info.identity;oldRevision=info.revision;
  p->Release();assert(!metadata(r,false).known);
 }
 // Concurrent first sight returns one object-owned token, not racing tokens.
 auto* r=new Raw<IDirect3DVertexBuffer9>;std::vector<uint64_t> ids(8);std::vector<std::thread> workers;
 for(unsigned i=0;i<ids.size();++i)workers.emplace_back([&,i]{ids[i]=identity(r,false);});
 for(auto& thread:workers)thread.join();for(auto value:ids)assert(value&&value==ids[0]);assert(r->privateSets==1);
 // Existing-token lookup does not acquire identityMutex or write private data.
 const unsigned previousGets=r->privateGets;{std::lock_guard<std::mutex> held(identityMutex);assert(identity(r,false)==ids[0]);}
 assert(r->privateGets==previousGets+1&&r->privateSets==1);
 IDirect3DVertexBuffer9* p=r;wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&p,&owner,false);assert(metadata(p,false).identity==ids[0]&&r->privateSets==1);p->Release();
 auto* malformed=new Raw<IDirect3DIndexBuffer9>;malformed->token=31;malformed->tokenSize=4;
 auto repaired=identity(malformed,true);assert(repaired&&repaired!=31&&malformed->privateSets==1&&malformed->tokenSize==8);malformed->Release();
 assert(identity(nullptr,false)==0&&owner.refs==1&&records.empty());
 puts("PASS lock-free shape resolution with registry fallback; cached VB/IB descriptors and GUID identity, 100 five-request batches without driver reads, live generations, lock/failure suppression, fallback, forced pointer reuse, concurrent first identity and balanced lifetime");
}
static unsigned unsafeReads=0;
static void unsafeRead(IDirect3DDevice9* owner,const char* reason){assert(owner&&reason);++unsafeReads;}
static void mirrorExposure(){
 using namespace NorthlightTrackedBuffers;Device owner;
 auto* raw=new Raw<IDirect3DVertexBuffer9>;IDirect3DVertexBuffer9* p=raw;
 wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&p,&owner,false,&unsafeRead);
 assert(isWrapped(p)&&!isWrapped(raw)&&!isWrapped(nullptr)&&unsafeReads==0);
 // Extension metadata access stays raw and does not trigger an escape.
 auto id=identity(raw,false);assert(id&&unsafeReads==0);
 const GUID key={0x6f1d2a4c,0x3b7e,0x4c21,{0x9a,0x55,0x0f,0x7e,0x21,0x66,0x9d,0x4b}};
 uint64_t value=0;DWORD size=sizeof value;
 assert(p->GetPrivateData(key,&value,&size)==S_OK&&value==id&&unsafeReads==1);
 p->Release();assert(owner.refs==1&&records.empty());
 puts("PASS mirror escape before game private-data access, raw extension metadata unaffected");
}
// 0.3.192 (DXVK3): only a DISCARD lock of a DEFAULT|DYNAMIC (direct-mapped) wrapper is charged to the Game meter, at the buffer size.
static void discardMeterTests(){
 using namespace NorthlightTrackedBuffers;Device owner;auto& frame=NorthlightLockMeter::state().frameSite[NorthlightLockMeter::Game];
 for(bool index:{false,true}){
  struct Case {D3DPOOL pool;DWORD usage;DWORD flags;bool charged;};
  const Case cases[]={{D3DPOOL_DEFAULT,D3DUSAGE_DYNAMIC,D3DLOCK_DISCARD,true},{D3DPOOL_DEFAULT,D3DUSAGE_DYNAMIC,D3DLOCK_DISCARD|D3DLOCK_NOOVERWRITE,true},
   {D3DPOOL_DEFAULT,D3DUSAGE_DYNAMIC,0,false},{D3DPOOL_DEFAULT,D3DUSAGE_DYNAMIC,D3DLOCK_NOOVERWRITE,false},{D3DPOOL_DEFAULT,D3DUSAGE_DYNAMIC,D3DLOCK_READONLY,false},
   {D3DPOOL_MANAGED,D3DUSAGE_DYNAMIC,D3DLOCK_DISCARD,false},{D3DPOOL_MANAGED,0,D3DLOCK_DISCARD,false},{D3DPOOL_DEFAULT,0,D3DLOCK_DISCARD,false}}; // DEFAULT without DYNAMIC is BUFFER mode: no direct-mapped charge
  for(const auto& c:cases){
   frame.store(0);void* data=nullptr;
   if(index){auto* raw=new Raw<IDirect3DIndexBuffer9>;raw->desc.Size=2048;raw->desc.Pool=c.pool;raw->desc.Usage=c.usage;IDirect3DIndexBuffer9* ib=raw;wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(&ib,&owner,true);
    assert(ib->Lock(0,4,&data,c.flags)==S_OK);assert(ib->Unlock()==S_OK);assert(ib->Lock(0,4,&data,c.flags)==S_OK);assert(ib->Unlock()==S_OK);ib->Release();}
   else{auto* raw=new Raw<IDirect3DVertexBuffer9>;raw->desc.Size=4096;raw->desc.Pool=c.pool;raw->desc.Usage=c.usage;IDirect3DVertexBuffer9* vb=raw;wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&owner,false);
    assert(vb->Lock(0,4,&data,c.flags)==S_OK);assert(vb->Unlock()==S_OK);assert(vb->Lock(0,4,&data,c.flags)==S_OK);assert(vb->Unlock()==S_OK);vb->Release();}
   assert(frame.load()==(c.charged?2u*(index?2048u:4096u):0u));
  }
 }
 // A failed GetDesc leaves the size unknown: nothing to charge.
 {frame.store(0);auto* raw=new Raw<IDirect3DVertexBuffer9>;raw->failDesc=true;raw->desc.Usage=D3DUSAGE_DYNAMIC;IDirect3DVertexBuffer9* vb=raw;wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&owner,false);
  void* data=nullptr;assert(vb->Lock(0,4,&data,D3DLOCK_DISCARD)==S_OK&&vb->Unlock()==S_OK);vb->Release();assert(frame.load()==0);}
 assert(owner.refs==1);puts("PASS Game DISCARD meter: charged only for DISCARD of DEFAULT|DYNAMIC wrappers, at the buffer size");
}

// 0.3.192 (CS): the replay-side CPU copies (replay_copies.h) against a byte-backed fake backend. The backend always holds the buffer at the
// REPLAY position (the writes below are what the stream replays: Lock, memcpy, Unlock through the wrapper); the Reader must return exactly its bytes.
namespace C=NorthlightReplayCopies;
struct VB {Raw<IDirect3DVertexBuffer9>* raw;IDirect3DVertexBuffer9* vb;};
static VB makeVB(Device& owner,UINT size,DWORD usage=D3DUSAGE_DYNAMIC){
 auto* raw=new Raw<IDirect3DVertexBuffer9>;raw->desc.Size=size;raw->desc.Usage=usage;raw->mem.assign(size,0);IDirect3DVertexBuffer9* vb=raw;
 NorthlightTrackedBuffers::wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&owner,false);raw->AddRef();return {raw,vb};}
static void freeVB(VB b){b.vb->Release();b.raw->Release();}
static void replayWrite(VB b,UINT off,UINT n,DWORD flags,unsigned seed){ // UnlockBuffer: Lock(off,n,flags), memcpy, Unlock
 void* p=nullptr;assert(b.vb->Lock(off,n,&p,flags)==S_OK);for(UINT i=0;i<(n?n:b.raw->desc.Size-off);++i)static_cast<unsigned char*>(p)[i]=(unsigned char)(seed*131u+i*7u+off);assert(b.vb->Unlock()==S_OK);}
// readSame reads through the RAW pointer, exactly what the capture gets from ext->GetStreamSource/GetIndices (the wrapper is only the stream's write path)
static bool readSame(VB b,UINT off,UINT n){C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(off,n,&p)==S_OK&&p);const bool same=!std::memcmp(p,b.raw->mem.data()+off,n);assert(r.unlock()==S_OK);return same;}

static void replayDiscardFlags(){
 Device owner;
 C::configureNativeReads(true);
 C::enabled.store(true);
 VB buffer=makeVB(owner,32u<<20);
 const unsigned char data[4096]={1,2,3,4};
 auto& discarded=NorthlightLockMeter::state().frameSite[NorthlightLockMeter::Game];
 const auto start=discarded.load();
 buffer.raw->failOrdinaryLock=true;
 const auto before=NorthlightTrackedBuffers::version(buffer.raw,false);
 auto upload=[&](UINT offset,bool retired,const unsigned char* bytes,DWORD driverFlags){
  C::UnlockSourceScope source(bytes,offset,sizeof data,buffer.vb,retired);
  void* mapped=nullptr;
  const unsigned calls=buffer.raw->lockCalls;
  assert(buffer.vb->Lock(offset,sizeof data,&mapped,D3DLOCK_DISCARD)==S_OK);
  assert(buffer.raw->lastFlags==driverFlags&&buffer.raw->lockCalls==calls+1&&!source.skipped());
  std::memcpy(mapped,bytes,sizeof data);
  assert(buffer.vb->Unlock()==S_OK);
  assert(readSame(buffer,offset,sizeof data)&&buffer.raw->lockCalls==calls+1);
 };
 upload(0,false,data,D3DLOCK_DISCARD);
 assert(discarded.load()==start+(32u<<20));
 const auto first=NorthlightTrackedBuffers::version(buffer.raw,false);
 assert(first!=before);
 const unsigned char next[4096]={5,6,7,8};
 upload(8192,true,next,D3DLOCK_NOOVERWRITE);
 assert(discarded.load()==start+(32u<<20));
 assert(NorthlightTrackedBuffers::version(buffer.raw,false)!=first);
 assert(std::memcmp(buffer.raw->mem.data()+8192,next,sizeof next)==0);

 freeVB(buffer);
 C::enabled.store(false);
 C::configureNativeReads(false);
 puts("PASS replay DISCARD and retired NOOVERWRITE publish exact capture bytes and advance the logical generation");
}

static void nativeUploadRanges(){
 Device owner;
 C::configureNativeReads(true);C::enabled.store(true);
 VB buffer=makeVB(owner,1u<<20,0); // A fresh static grass buffer, before its first draw.
 auto write=[&](UINT offset,UINT size,DWORD flags,unsigned char value){
  std::vector<unsigned char> input(size,value);
  C::UnlockSourceScope source(input.data(),offset,size,buffer.vb);
  void* mapped=nullptr;
  assert(buffer.vb->Lock(offset,size,&mapped,flags)==S_OK);
  std::memcpy(mapped,input.data(),size);assert(buffer.vb->Unlock()==S_OK);
 };
 write(128,64,0,17);write(192,64,0,23);
 assert(C::store().uploadBytes==(sizeof(void*)==4?1024u:NorthlightStream::RangeShadowMinAllocation));
 auto calls=buffer.raw->lockCalls;
 // Draw-time particle reads can span adjacent uploads, never gaps or stale bytes.
 unsigned char probe[90]={};bool present=false;
 assert(C::copy(buffer.raw,150,sizeof(probe),probe,&present)&&present);
 assert(probe[0]==17&&probe[41]==17&&probe[42]==23&&probe[89]==23);
 assert(!C::copy(buffer.raw,127,2,probe)&&!C::copy(buffer.vb,255,2,probe));
 assert(readSame(buffer,150,90)&&buffer.raw->lockCalls==calls);
 C::Reader<IDirect3DVertexBuffer9> held(buffer.raw);void* bytes=nullptr;
 assert(held.lock(128,64,&bytes)==S_OK);
 write(128,64,0,91);
 assert(static_cast<unsigned char*>(bytes)[0]==17&&held.unlock()==S_OK);
 assert(readSame(buffer,128,64));
 write(8192,8192,0,19);
 const auto readBefore=C::uploadStats();
 calls=buffer.raw->lockCalls;
 assert(held.lock(8192,8192,&bytes)==S_OK&&buffer.raw->lockCalls==calls);
 assert(C::uploadStats().leasedBytes==readBefore.leasedBytes+8192);
 write(8192,4096,0,8);
 const auto* old=static_cast<const unsigned char*>(bytes);
 assert(std::all_of(old,old+8192,[](auto b){return b==19;}));
 calls=buffer.raw->lockCalls;
 assert(readSame(buffer,8192,8192)&&buffer.raw->lockCalls==calls);
 NorthlightTrackedBuffers::written(buffer.raw);
 assert(std::all_of(old,old+8192,[](auto b){return b==19;}));
 assert(held.unlock()==S_OK);
 freeVB(buffer);buffer=makeVB(owner,1u<<20);
 write(512,32,D3DLOCK_DISCARD,5);calls=buffer.raw->lockCalls;
 assert(C::copy(buffer.vb,512,32,probe)&&probe[0]==5);
 assert(!C::copy(buffer.raw,128,64,probe)&&buffer.raw->lockCalls==calls);
 assert(readSame(buffer,128,64)&&buffer.raw->lockCalls==calls+1);
 calls=buffer.raw->lockCalls;assert(readSame(buffer,512,32)&&buffer.raw->lockCalls==calls);
 replayWrite(buffer,512,32,0,1);calls=buffer.raw->lockCalls;
 assert(!C::copy(buffer.raw,512,32,probe));
 assert(readSame(buffer,512,32)&&buffer.raw->lockCalls==calls+1);
 write(512,32,0,7);assert(C::store().uploadBytes);
 C::setPressure(true);
 if(sizeof(void*)==4){
  calls=buffer.raw->lockCalls;
  assert(readSame(buffer,512,32)&&buffer.raw->lockCalls==calls);
  write(512,32,D3DLOCK_DISCARD,9);
  calls=buffer.raw->lockCalls;
  assert(readSame(buffer,512,32)&&buffer.raw->lockCalls==calls);
  assert(readSame(buffer,128,64)&&buffer.raw->lockCalls==calls+1);
 }else assert(!C::store().uploadBytes);
 C::setPressure(false);write(512,32,0,11);
 NorthlightTrackedBuffers::written(buffer.raw);calls=buffer.raw->lockCalls;
 assert(readSame(buffer,512,32)&&buffer.raw->lockCalls==calls+1);
 freeVB(buffer);assert(!C::store().uploadBytes);
 // Reading the first slot makes the second one oldest. A new upload must
 // evict that slot without allocating beyond the capture budget.
 constexpr unsigned slots=sizeof(void*)==8?32:24;
 constexpr unsigned amount=1u<<20;
 std::vector<VB> cached;
 std::vector<unsigned char> input(amount,37);
 auto createUploaded=[&]{
  cached.push_back(makeVB(owner,amount,0));const auto b=cached.back();
  C::UnlockSourceScope source(input.data(),0,amount,b.vb);
  void* data=nullptr;assert(b.vb->Lock(0,amount,&data,0)==S_OK);
  std::memcpy(data,input.data(),amount);assert(b.vb->Unlock()==S_OK);
 };
 for(unsigned i=0;i<slots;++i)createUploaded();
 if(sizeof(void*)==4)assert(C::store().cap+C::store().uploadLimit()==40u<<20);
 assert(C::store().uploadBytes==size_t(slots)*amount);
 auto& first=cached.front();calls=first.raw->lockCalls;
 assert(readSame(first,0,64)&&first.raw->lockCalls==calls);
 createUploaded();assert(C::store().uploadBytes==size_t(slots)*amount);
 for(unsigned i:{0u,1u,slots}){
  const auto b=cached[i];calls=b.raw->lockCalls;
  assert(readSame(b,0,64)&&b.raw->lockCalls==calls+unsigned(i==1));
 }
 C::setPressure(true);
 constexpr auto uploadPressureCap=sizeof(void*)==4?6u<<20:0;
 assert(C::store().uploadBytes==uploadPressureCap);
 assert(C::store().cap+uploadPressureCap==C::kCapBytes/2);
 createUploaded();assert(C::store().uploadBytes==uploadPressureCap);
 if(sizeof(void*)==4){
  const auto b=cached.back();calls=b.raw->lockCalls;
  assert(readSame(b,0,64)&&b.raw->lockCalls==calls);
 }
 if(sizeof(void*)==4){
  C::setPressureUploadHeadroom(true);
  for(unsigned i=0;i<5;++i)createUploaded();
  assert(C::store().uploadBytes==10*amount&&C::store().cap==2*amount);
  C::setPressureUploadHeadroom(false);
  assert(C::store().uploadBytes==uploadPressureCap&&C::store().cap==2*amount);
 }
 C::setPressure(false);
 NorthlightTrackedBuffers::invalidateAll();assert(!C::store().uploadBytes);
 for(auto b:cached)freeVB(b);
 if(sizeof(void*)==4){
  // Exact dynamic IB data wins over newer static and dynamic VB uploads.
  // Evictions still obey the shared cap and the last index can be replaced.
  C::setPressure(true);
  C::Slot entries[9];
  auto admit=[&](unsigned i,bool vertex,bool dynamic){
   auto& c=entries[i];c.attached=c.captureUploads=c.wantUploads=true;
   c.vertex=vertex;c.nativeDynamic=dynamic;c.size=amount;
   C::publishUpload(c,0,amount,input.data(),false);
   assert(c.uploads&&C::store().uploadBytes<=uploadPressureCap);
  };
  admit(0,false,true);admit(1,true,true);admit(2,true,false);
  for(unsigned i=3;i<7;++i)admit(i,false,true);
  assert(!entries[2].uploads&&entries[0].uploads&&entries[1].uploads);
  admit(7,false,true);assert(!entries[1].uploads&&entries[0].uploads);
  admit(8,false,true);assert(!entries[0].uploads&&entries[3].uploads);
  for(auto& c:entries)C::invalidate(c);
  assert(!C::store().uploadBytes&&!C::store().oldestUpload());
  C::setPressure(false);
 }
 // Leave 192 KiB free. A real 144 KiB grass upload needs a 256 KiB span.
 // The cache must evict for the allocation instead of losing the new range.
 cached.clear();
 for(unsigned i=0;i<slots-1;++i)createUploaded();
 VB tail=makeVB(owner,amount,0);
 auto part=[&](VB b,UINT off,UINT n){
  C::UnlockSourceScope source(input.data(),off,n,b.vb);
  void* data=nullptr;assert(b.vb->Lock(off,n,&data,0)==S_OK);
  std::memcpy(data,input.data(),n);assert(b.vb->Unlock()==S_OK);
 };
 part(tail,0,512u<<10);part(tail,512u<<10,256u<<10);part(tail,768u<<10,64u<<10);
 assert(C::store().uploadBytes==(size_t(slots)<<20)-(192u<<10));
 auto grass=makeVB(owner,7667712);part(grass,1622016,147456);
 calls=grass.raw->lockCalls;
 assert(readSame(grass,1622016,41628)&&grass.raw->lockCalls==calls);
 assert(C::store().uploadBytes<=(size_t(slots)<<20));
 freeVB(grass);freeVB(tail);for(auto b:cached)freeVB(b);
 // Repeated cold slices of a dynamic grass ring must never promote a full
 // driver read. A consumer explicitly requesting the whole ring still works.
 constexpr UINT ringBytes=7667712,spanBytes=80976;
 for(unsigned i=0;i<=C::kLargeBackoffFrames;++i)C::advanceFrame(); // Earlier pressure tests have ended.
 auto ring=makeVB(owner,ringBytes);
 for(unsigned i=0;i<4;++i){
  C::advanceFrame();
  assert(readSame(ring,i*147456,spanBytes)&&ring.raw->lastReadSize==spanBytes);
 }
 C::advanceFrame();assert(readSame(ring,0,ringBytes));
 calls=ring.raw->lockCalls;assert(readSame(ring,0,64)&&ring.raw->lockCalls==calls);
 freeVB(ring);
 // The first shadow capture can request indices immediately after the upload.
 {
  constexpr UINT bytes=8192;
  for(const UINT capacity:{bytes,416u<<10}){
   const UINT offset=capacity==bytes?0:64u<<10;
   auto* raw=new Raw<IDirect3DIndexBuffer9>;
   raw->desc.Size=capacity;raw->desc.Usage=D3DUSAGE_DYNAMIC;raw->mem.assign(capacity,0);
   IDirect3DIndexBuffer9* index=raw;
   NorthlightTrackedBuffers::wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(&index,&owner,true);
   const std::vector<unsigned char> indices(bytes,0x33);
   {
    C::UnlockSourceScope source(indices.data(),offset,bytes,index);
    void* data=nullptr;
    assert(index->Lock(offset,bytes,&data,D3DLOCK_DISCARD)==S_OK);
    std::memcpy(data,indices.data(),bytes);assert(index->Unlock()==S_OK);
   }
   if(sizeof(void*)==4){
    // Managed scenery streaming must not displace a dynamic index upload.
    // Exercise both normal eviction and the pressure transition.
    cached.clear();
    for(unsigned i=0;i<slots+1;++i)createUploaded();
    assert(C::store().uploadBytes<=C::store().uploadLimit());
    C::setPressure(true);
    createUploaded();
    assert(C::store().uploadBytes<=C::store().uploadLimit());
    for(auto b:cached)freeVB(b);
    C::setPressure(false);
    assert(C::store().uploadBytes==bytes);
   }
   const auto before=raw->lockCalls;
   C::Reader<IDirect3DIndexBuffer9> reader(raw);
   void* data=nullptr;
   assert(reader.lock(offset,bytes,&data)==S_OK&&data);
   assert(raw->lockCalls==before);
   assert(!std::memcmp(data,indices.data(),bytes));
   assert(reader.unlock()==S_OK);
   index->Release();
  }
 }
 // Two adjacent uploads backed by separate spans gather directly into the snapshot.
 {
  constexpr UINT span=8192;
  auto source=makeVB(owner,span*4);
  std::vector<unsigned char> payload(span,0x13);
  for(unsigned i=0;i<2;++i){
   const UINT offset=i*span;
   C::UnlockSourceScope upload(payload.data(),offset,span,source.vb);
   void* written=nullptr;
   assert(source.vb->Lock(offset,span,&written,i?D3DLOCK_NOOVERWRITE:D3DLOCK_DISCARD)==S_OK);
   std::memcpy(written,payload.data(),span);assert(source.vb->Unlock()==S_OK);
   payload.front()=0xc4;
  }
  std::vector<unsigned char> snapshot;
  snapshot.reserve(2*span);
  C::Reader<IDirect3DVertexBuffer9> reader(source.raw);
  const auto before=C::uploadStats().directBytes;
  const auto locks=source.raw->lockCalls;
  void* data=nullptr;
  assert(reader.lock(0,span*2,&data,&snapshot)==S_OK&&data==snapshot.data());
  assert(snapshot.size()==2*span&&snapshot[0]==0x13&&snapshot[span]==0xc4);
  assert(!std::memcmp(data,source.raw->mem.data(),2*span));
  assert(reader.lock(0,span,&data)==D3DERR_INVALIDCALL&&source.raw->lockCalls==locks);
  assert(reader.unlock()==S_OK&&C::uploadStats().directBytes==before+2*span);
  freeVB(source);
 }
 C::configureNativeReads(false);C::enabled.store(false);
 puts("PASS native geometry upload ranges, held reads, DISCARD, unmapped writes, pressure and GPU invalidation");
}

static void nativeStreamedVertexUploads(){
 {
  Device owner;
  constexpr UINT tileBytes=147456, tiles=52;
  C::configureNativeReads(true);
  C::enabled.store(true);
  VB buffer=makeVB(owner,tileBytes*tiles,D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY);
  std::vector<unsigned char> data(tileBytes);
  const auto upload=[&](UINT tile,DWORD flags){
   const auto offset=tile*tileBytes;
   std::fill(data.begin(),data.end(),static_cast<unsigned char>(tile+1));
   C::UnlockSourceScope source(data.data(),offset,tileBytes,buffer.vb);
   void* mapped=nullptr;
   assert(buffer.vb->Lock(offset,tileBytes,&mapped,flags)==S_OK);
   std::memcpy(mapped,data.data(),data.size());
   assert(buffer.vb->Unlock()==S_OK);
  };
  for(UINT tile=0;tile<tiles;++tile)upload(tile,tile?D3DLOCK_NOOVERWRITE:D3DLOCK_DISCARD);
  assert(C::uploadStats().resident==tileBytes*tiles);
  const auto reads=buffer.raw->readLocks;
  for(UINT tile=0;tile<tiles;++tile){
   C::Reader<IDirect3DVertexBuffer9> reader(buffer.raw);
   void* vertex=nullptr;
   assert(reader.lock(tile*tileBytes,85104,&vertex)==S_OK);
   assert(static_cast<unsigned char*>(vertex)[0]==tile+1&&reader.unlock()==S_OK);
  }
  assert(buffer.raw->readLocks==reads);
  upload(0,D3DLOCK_DISCARD);
  assert(readSame(buffer,tileBytes,85104)&&buffer.raw->readLocks>reads);
  freeVB(buffer);
  C::enabled.store(false);
  C::configureNativeReads(false);
  puts("PASS native streamed vertex uploads: all tile ranges retained, DISCARD invalidates previous ranges");
 }
}

static void readerLifetimeTests(){
 Device owner;
 C::enabled.store(false);
 VB direct=makeVB(owner,4096);
 void* bytes=nullptr;
 {
  C::Reader<IDirect3DVertexBuffer9> reader(direct.raw);
  assert(reader.lock(0,64,&bytes)==S_OK);
  assert(reader.lock(0,64,&bytes)==D3DERR_INVALIDCALL&&direct.raw->lockCalls==1);
 }
 assert(direct.raw->unlockCalls==1);
 {
  C::Reader<IDirect3DVertexBuffer9> reader(direct.raw);
  assert(reader.lock(0,64,&bytes)==S_OK);
  direct.raw->failUnlock=true;
  assert(reader.unlock()==D3DERR_INVALIDCALL);
 }
 assert(direct.raw->unlockCalls==2);
 freeVB(direct);

 C::enabled.store(true);
 VB cached=makeVB(owner,4096);
 const auto* slot=C::store().registry.at(cached.raw);
 const auto resident=C::store().used;
 C::Reader<IDirect3DVertexBuffer9> reader(cached.raw);
 {
  using namespace NorthlightCaptureWork;
  Route route;
  route.reportRead=[](void*,Route::Lane,const void*,bool,Route::ReadPath path,unsigned,unsigned,bool ok){
   assert(path==Route::ReadPath::Fill&&ok);
   throw std::bad_alloc{};
  };
  BufferReads audit(&route,Route::World);
  bool threw=false;
  try{reader.lock(0,64,&bytes);}catch(const std::bad_alloc&){threw=true;}
  assert(threw);
 }
 assert(cached.raw->lockCalls==1&&cached.raw->unlockCalls==1);
 assert(slot->state.load()==C::Slot::None&&slot->pins==0&&C::store().used==resident);
 assert(reader.lock(0,64,&bytes)==S_OK&&bytes&&reader.unlock()==S_OK);
 assert(cached.raw->lockCalls==2&&cached.raw->unlockCalls==2&&slot->state.load()==C::Slot::Valid);
 {
  C::Reader<IDirect3DVertexBuffer9> hit(cached.raw);
  assert(hit.lock(0,64,&bytes)==S_OK&&slot->pins==1);
 }
 assert(slot->pins==0&&cached.raw->unlockCalls==2);
 freeVB(cached);
 C::enabled.store(false);
 assert(owner.refs==1);
 puts("PASS replay read ownership: early exit, Unlock HRESULT, failed fill rollback and retry, cache pin release");
}
template<class T> static void replayUploadTests(){
 // D3D9 locks, shadow offsets and packet storage can all have different
 // alignment. Compare both complete destinations, including their guards.
 for(unsigned n:{1u,15u,16u,31u,32u,63u,64u,127u,128u,129u,143u,144u,255u,256u,257u,4095u,8193u,65536u}){
  for(unsigned off=0;off<32;++off){
   const unsigned m=(off*7+1)%32, r=(off*11+3)%32;
   std::vector<unsigned char> data(n+off),mapped(n+m+13,17),mirror(n+r+29,41);
   for(unsigned i=0;i<n;++i)data[i+off]=static_cast<unsigned char>(i*31+n);
   auto a=mapped,b=mirror;
   std::memcpy(a.data()+m,data.data()+off,n);
   std::memcpy(b.data()+r,data.data()+off,n);
   C::copyUpload(mapped.data()+m,mirror.data()+r,data.data()+off,n);
   assert(a==mapped&&b==mirror);
  }
 }
 using namespace NorthlightTrackedBuffers;Device owner;C::enabled.store(true);
 constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 auto* raw=new Raw<T>;raw->desc.Size=4096;raw->desc.Usage=D3DUSAGE_DYNAMIC;raw->mem.assign(4096,0x55);T* buffer=raw;
 wrap<T,Forward<T>>(&buffer,&owner,index);
 std::vector<unsigned char> payload(raw->mem);
 auto verify=[&]{
  assert(raw->mem==payload);
  C::Reader<T> reader(raw);void* data=nullptr;
  assert(reader.lock(0,4096,&data)==S_OK&&!std::memcmp(data,payload.data(),4096)&&reader.unlock()==S_OK);
 };
 verify();
 C::uploadWork={true};
 for(UINT n=1;n<=257;++n){
  const UINT off=n%31;
  for(UINT j=0;j<n;++j)payload[off+j]^=static_cast<unsigned char>(1+j%251);
  const unsigned calls=C::uploadWork.copies;
  void* data=nullptr;C::UnlockSourceScope source(payload.data()+off,off,n,buffer);
  assert(buffer->Lock(off,n,&data,0)==S_OK&&!source.skipped());
  assert(!source.deferCopy(payload.data()));
  const bool deferred=source.deferCopy(data);assert(deferred==(n>=64));
  if(!deferred)std::memcpy(data,payload.data()+off,n);
  assert(buffer->Unlock()==S_OK&&C::uploadWork.copies==calls+unsigned(deferred));
  verify();
 }
 // Equality still needs a driver write on a dynamic buffer. Then invalidate
 // the mirror between Lock and Unlock and finally fail a real Unlock.
 for(int i=0;i<3;++i){
  if(i)payload[11]^=1;
  C::UnlockSourceScope source(payload.data()+7,7,129,buffer);void* data=nullptr;
  assert(buffer->Lock(7,129,&data,0)==S_OK&&source.deferCopy(data));
  std::memset(data,0xef,129);
  if(i==1)invalidateAll();
  raw->failUnlock=i==2;const auto calls=C::uploadWork.copies;
  assert(FAILED(buffer->Unlock())==raw->failUnlock&&raw->mem==payload);
  assert(C::uploadWork.copies==calls+unsigned(i==2));
  if(i==2)assert(!version(raw,index));
  raw->failUnlock=false;verify();
 }
 C::uploadWork={};buffer->Release();C::enabled.store(false);assert(owner.refs==1&&records.empty());
}
template<class T> static void sharedGeometryTests(){
 using namespace NorthlightTrackedBuffers;
 Device owner;C::enabled.store(true);
 constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 auto* raw=new Raw<T>;raw->desc.Size=4096;raw->desc.Usage=D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY;
 raw->mem.assign(4096,0x55);T* buffer=raw;wrap<T,Forward<T>>(&buffer,&owner,index);
 auto prime=[&]{
  C::Reader<T> reader(raw);void* data=nullptr;
  assert(reader.lock(0,4096,&data)==S_OK&&!std::memcmp(data,raw->mem.data(),4096)&&reader.unlock()==S_OK);
 };
 prime();
 NorthlightGeometry::Loan loan;
 std::vector<unsigned char> slice(4096,0x72),dst(4096);
 auto upload=[&](UINT off,UINT n,DWORD flags,bool audit=false){
  C::UnlockSourceScope source(slice.data()+off,off,n,buffer);
  C::unlockSource.loan=&loan;C::unlockSource.audit=audit;
  loan.high=std::max(loan.high,off+n);
  void* data=nullptr;
  assert(buffer->Lock(off,n,&data,flags)==S_OK&&!source.skipped());
  if(!source.deferCopy(data))std::memcpy(data,slice.data()+off,n);
  assert(buffer->Unlock()==S_OK);
  assert(!std::memcmp(raw->mem.data()+off,slice.data()+off,n));
 };
 auto check=[&](unsigned off,unsigned n){
  assert(C::copy(raw,off,n,dst.data()));
  assert(!std::memcmp(dst.data(),raw->mem.data()+off,n));
 };
 for(bool defer:{false,true}){
  C::uploadWork={defer};
  for(bool audit:{false,true}){
   loan.release();loan.high=0;
   upload(0,144,D3DLOCK_DISCARD,audit);
   assert(loan.revoke.load());
   loan.beforeWrite(144);assert(loan.revoke.load());
   upload(144,272,D3DLOCK_NOOVERWRITE,audit);
   check(24,388);assert(loan.revoke.load());
   // Future producer data cannot be read at this replay position.
   std::thread writer([&]{
    loan.beforeWrite(16);
    std::memset(slice.data()+16,0xd4,256);
   });
   for(unsigned k=0;k<64;++k)check(0,416);
   writer.join();assert(!loan.revoke.load());
   upload(16,256,D3DLOCK_NOOVERWRITE,audit);
   check(0,416);assert(!loan.revoke.load());
   upload(512,256,D3DLOCK_NOOVERWRITE,audit);
   C::Slot* slot=nullptr;const auto* pinned=C::read(raw,512,256,slot);
   assert(pinned&&slot&&!loan.revoke.load());
   std::memset(slice.data()+512,0x3c,256);
   assert(!std::memcmp(pinned,raw->mem.data()+512,256));C::unpin(*slot);
   upload(0,384,D3DLOCK_DISCARD,audit);
   upload(512,128,D3DLOCK_NOOVERWRITE,audit);
   check(0,384);check(512,128);assert(loan.revoke.load());
   // Do not import data that the game placed in the gap ahead of replay.
   std::memset(slice.data()+384,0x88,128);
   check(0,640);assert(!loan.revoke.load());
   upload(640,128,D3DLOCK_NOOVERWRITE,audit);
   upload(800,144,D3DLOCK_NOOVERWRITE,audit);
   upload(960,144,D3DLOCK_NOOVERWRITE,audit);
   check(640,128);check(800,144);check(960,144);
   assert(loan.revoke.load());loan.release();check(640,464);
   assert(!NorthlightGeometry::errors.load());
  }
 }
 upload(0,512,D3DLOCK_DISCARD);
 invalidateAll();assert(!loan.revoke.load());
 C::uploadWork={};buffer->Release();C::enabled.store(false);assert(owner.refs==1&&records.empty());
 std::puts("PASS geometry loans: ordered appends, concurrent rewrite, pin, partial read, invalidation and audit");
}
template<class T> static void skippedUploadTests(){
 using namespace NorthlightTrackedBuffers;Device owner;C::enabled.store(true);
 constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 auto* raw=new Raw<T>;raw->desc.Size=4096;raw->desc.Usage=D3DUSAGE_DYNAMIC;raw->mem.assign(4096,0x55);T* buffer=raw;
 wrap<T,Forward<T>>(&buffer,&owner,index);
 {C::Reader<T> reader(raw);void* data=nullptr;assert(reader.lock(0,4096,&data)==S_OK&&reader.unlock()==S_OK);}
 std::vector<unsigned char> payload(raw->mem);
 auto upload=[&](UINT off,UINT size,DWORD flags,bool allow=true){
  const auto locks=raw->lockCalls;void* data=nullptr;C::UnlockSourceScope source(payload.data()+off,off,size,allow?buffer:nullptr);
  assert(buffer->Lock(off,size,&data,flags)==S_OK);
  if(source.skipped()){assert(raw->lockCalls==locks&&data==payload.data()+off);return true;}
  assert(raw->lockCalls==locks+1);std::memcpy(data,payload.data()+off,size);assert(buffer->Unlock()==S_OK);return false;
 };
 const auto revision=version(raw,index),skips=skippedWrites.load();
 assert(!upload(0,4096,0)&&!upload(0,4096,D3DLOCK_DISCARD)); // keep dynamic synchronization/rename boundaries
 assert(upload(0,4096,D3DLOCK_NOOVERWRITE)&&upload(17,100,D3DLOCK_NOOVERWRITE));
 assert(!upload(17,100,0));
 assert(version(raw,index)==revision&&skippedWrites.load()==skips+2);
 assert(!upload(0,4096,0,false)&&version(raw,index)==revision); // no opt-in: normal Lock/Unlock contract
 payload.back()^=1;assert(!upload(0,4096,D3DLOCK_NOOVERWRITE)&&raw->mem==payload&&version(raw,index)!=revision);assert(upload(0,4096,D3DLOCK_NOOVERWRITE));
 // Model a driver rename on partial DISCARD: retained CPU bytes outside the
 // write differ from the physical buffer, even if the next payload matches them.
 assert(!upload(17,100,D3DLOCK_DISCARD));std::fill(raw->mem.begin()+117,raw->mem.end(),0xcd);
 assert(!upload(0,4096,D3DLOCK_NOOVERWRITE)&&raw->mem==payload);assert(upload(0,4096,D3DLOCK_NOOVERWRITE));
 {void* data=nullptr;const auto locks=raw->lockCalls;C::UnlockSourceScope source(payload.data(),0,4096,&owner);
  assert(buffer->Lock(0,4096,&data,D3DLOCK_NOOVERWRITE)==S_OK&&!source.skipped()&&raw->lockCalls==locks+1);
  std::memset(data,0x33,4096);assert(buffer->Unlock()==S_OK);payload=raw->mem;
  C::Reader<T> reader(raw);assert(reader.lock(0,4096,&data)==S_OK&&!std::memcmp(data,payload.data(),4096)&&reader.unlock()==S_OK);}
 assert(upload(0,4096,D3DLOCK_NOOVERWRITE)); // a scope for another buffer cannot supply bytes or elide a lock
 void* data=nullptr;assert(buffer->Lock(0,4,&data,D3DLOCK_READONLY)==S_OK);
 assert(!upload(0,4096,D3DLOCK_NOOVERWRITE));assert(buffer->Unlock()==S_OK); // outstanding lock disables the proof
 {C::Reader<T> reader(raw);assert(reader.lock(0,4096,&data)==S_OK&&reader.unlock()==S_OK);}
 assert(!upload(0,4096,D3DLOCK_READONLY)&&!upload(0,4096,0x40000000));
 assert(!upload(0,0,0));
 invalidateAll();assert(!upload(0,4096,D3DLOCK_NOOVERWRITE));
 {C::Reader<T> reader(raw);assert(reader.lock(0,4096,&data)==S_OK&&reader.unlock()==S_OK);}
 C::enabled.store(false);assert(!upload(0,4096,D3DLOCK_NOOVERWRITE));C::enabled.store(true);
 written(buffer);assert(!upload(0,4096,D3DLOCK_NOOVERWRITE)); // ProcessVertices permanently removes the proof
 buffer->Release();C::enabled.store(false);assert(owner.refs==1&&records.empty());
 assert(!C::unlockSource.target&&!C::unlockSource.skipped&&!C::unlockSource.bytes);
 std::printf("PASS skipped %s uploads: no driver calls, exact bytes, partial DISCARD repair, changed/nested/untracked/disabled fallbacks\n",index?"IB":"VB");
}
template<class T> static void unchangedWriteTests(){
 using namespace NorthlightTrackedBuffers;Device owner;C::enabled.store(true);
 constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 auto* raw=new Raw<T>;raw->desc.Size=4096;raw->mem.assign(4096,0x55);T* buffer=raw;
 wrap<T,Forward<T>>(&buffer,&owner,index);
 auto fill=[&]{C::Reader<T> reader(raw);void* bytes=nullptr;assert(reader.lock(0,4096,&bytes)==S_OK);assert(!std::memcmp(bytes,raw->mem.data(),4096));assert(reader.unlock()==S_OK);};
 fill();const auto start=noChangeWrites.load();void* bytes=nullptr;
 for(unsigned i=0;i<100;++i){
  const auto before=version(raw,index);assert(before);
  const DWORD flags=i%3==0?D3DLOCK_DISCARD:i%3==1?D3DLOCK_NOOVERWRITE:0;
  assert(buffer->Lock(0,i%2?0:4096,&bytes,flags)==S_OK&&version(raw,index)==0);
  std::memset(bytes,0x55,4096);assert(buffer->Unlock()==S_OK&&version(raw,index)==before);
  assert(metadata(buffer,index).revision==before);fill();
 }
 assert(noChangeWrites.load()==start+100);
 auto before=version(raw,index);
 assert(buffer->Lock(17,100,&bytes,D3DLOCK_NOOVERWRITE)==S_OK&&buffer->Unlock()==S_OK&&version(raw,index)==before);
 assert(buffer->Lock(17,100,&bytes,D3DLOCK_DISCARD)==S_OK&&buffer->Unlock()==S_OK&&version(raw,index)!=before); // outside the range is undefined
 before=version(raw,index);assert(buffer->Lock(0,4096,&bytes,0)==S_OK);static_cast<unsigned char*>(bytes)[4095]^=1;
 assert(buffer->Unlock()==S_OK&&version(raw,index)!=before);fill(); // a one-byte change must invalidate
 before=version(raw,index);assert(buffer->Lock(0,4096,&bytes,D3DLOCK_READONLY)==S_OK&&buffer->Unlock()==S_OK&&version(raw,index)==before);
 assert(buffer->Lock(0,4096,&bytes,0)==S_OK);raw->failUnlock=true;assert(FAILED(buffer->Unlock())&&version(raw,index)==0);raw->failUnlock=false;
 assert(buffer->Unlock()==S_OK&&version(raw,index)==0); // finish the failed outstanding lock; tracking is still unsafe
 assert(buffer->Lock(0,4096,&bytes,0)==S_OK&&buffer->Unlock()==S_OK&&version(raw,index));fill(); // unsafe generation cannot be restored
 before=version(raw,index);void* nested=nullptr;
 assert(buffer->Lock(0,4096,&bytes,0)==S_OK&&buffer->Lock(0,4,&nested,0)==S_OK&&buffer->Unlock()==S_OK&&buffer->Unlock()==S_OK&&version(raw,index)!=before);fill();
 before=version(raw,index);assert(buffer->Lock(0,4096,&bytes,0)==S_OK);raw->failLock=true;
 assert(FAILED(buffer->Lock(0,4,&nested,0)));raw->failLock=false;
 assert(buffer->Unlock()==S_OK&&version(raw,index)!=before);fill();
 before=version(raw,index);assert(buffer->Lock(0,4096,&bytes,0)==S_OK);invalidateAll();assert(buffer->Unlock()==S_OK&&version(raw,index)!=before);fill();
 for(unsigned i=0;i<=C::kBackoffFrames;++i)C::advanceFrame();fill(); // earlier failures may have parked the copy
 before=version(raw,index);assert(buffer->Lock(0,4096,&bytes,0)==S_OK);
 {auto& store=C::store();std::lock_guard<std::mutex> lock(store.m);assert(C::detail::evictOne(store));}
 assert(buffer->Unlock()==S_OK&&version(raw,index)!=before);fill();
 written(buffer);before=version(raw,index);assert(buffer->Lock(0,4096,&bytes,0)==S_OK&&buffer->Unlock()==S_OK&&version(raw,index)!=before); // GPU write permanently disables the proof
 buffer->Release();C::enabled.store(false);assert(owner.refs==1&&records.empty());
 std::printf("PASS unchanged %s writes: exact tokens, full/partial/discard, changed byte, readonly, failures, nested locks, reset, eviction, GPU writes\n",index?"IB":"VB");
}
static void copiesTests(){
 using namespace NorthlightTrackedBuffers;Device owner;auto& m=NorthlightLockMeter::state();
 const auto served=[&]{return m.copyServed.load();};const auto fallback=[&]{return m.copyFallback.load();};
 // gate off: no slot attached, the Reader is exactly Lock(readBackLock())/Unlock, the wrapper hooks copy nothing
 {C::enabled.store(false);VB b=makeVB(owner,4096);using Wrapped=Buffer<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>;assert(!static_cast<Wrapped*>(b.vb)->hasCopySlotForTest());
  replayWrite(b,0,64,0,1);const auto s0=served();b.raw->lockCalls=0;b.raw->unlockCalls=0;
  NorthlightUpload::ReadBackNoOverwrite.store(true);
  for(int i=0;i<3;++i){assert(readSame(b,0,64));assert(b.raw->lastFlags==(D3DLOCK_READONLY|D3DLOCK_NOOVERWRITE));}
  NorthlightUpload::ReadBackNoOverwrite.store(false);
  assert(b.raw->lockCalls==3&&b.raw->unlockCalls==3&&b.raw->readLocks==3&&served()==s0&&m.copyFills.load()==0&&b.raw->lastFlags==(D3DLOCK_READONLY|D3DLOCK_NOOVERWRITE));
  freeVB(b);}
 C::enabled.store(true);
 // fill once, then served from the copy with no backend lock; writes at the replay position keep it exact (partial, NOOVERWRITE ring, whole DISCARD, size 0)
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,D3DLOCK_DISCARD,1);
  b.raw->readLocks=0;assert(readSame(b,16,100));assert(b.raw->readLocks==1&&m.copyFills.load()==1); // the fill: ONE read of the whole buffer
  const auto base=served();b.raw->readLocks=0;
  assert(readSame(b,0,4096)&&readSame(b,200,10)&&b.raw->readLocks==0&&served()==base+2);
  unsigned char immediate[32];
  assert(C::copy(b.raw,128,sizeof immediate,immediate)&&!std::memcmp(immediate,b.raw->mem.data()+128,sizeof immediate));
  bool hasCopy=false;
  assert(!C::copy(b.raw,4090,sizeof immediate,immediate,&hasCopy)&&hasCopy);
  replayWrite(b,128,64,D3DLOCK_NOOVERWRITE,2);assert(readSame(b,0,4096)&&b.raw->readLocks==0);
  assert(C::copy(b.vb,128,sizeof immediate,immediate)&&!std::memcmp(immediate,b.raw->mem.data()+128,sizeof immediate));
  replayWrite(b,1000,500,0,3);assert(readSame(b,990,520)&&b.raw->readLocks==0);
  replayWrite(b,0,0,D3DLOCK_DISCARD,4);assert(readSame(b,0,4096)&&b.raw->readLocks==0); // size 0 = to the end
  replayWrite(b,4000,96,0,5);assert(readSame(b,3990,106)&&b.raw->readLocks==0);
  // a partial DISCARD: the copy keeps the old bytes outside the range (undefined in D3D9; this fake keeps them too); the written range is exact
  replayWrite(b,64,32,D3DLOCK_DISCARD,6);assert(readSame(b,64,32)&&readSame(b,0,4096)&&b.raw->readLocks==0);
  // the game thread already overwrote the ring for the NEXT frame: nothing is replayed yet, the copy still equals the backend (replay position)
  std::vector<unsigned char> at(b.raw->mem);assert(readSame(b,0,4096)&&!std::memcmp(at.data(),b.raw->mem.data(),4096));
  // out of range: an ordinary lock (the backend decides)
  const auto f0=fallback();{C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(4090,100,&p)==S_OK&&r.unlock()==S_OK);}assert(fallback()==f0+1&&b.raw->readLocks==1);
  freeVB(b);}
 // Small requests in two frames alone cannot justify a full regular copy.
 // A quiet period discards old demand. A dense recent sequence still fills.
 {const UINT bytes=512u<<10,threshold=bytes/4;
  VB b=makeVB(owner,bytes);const auto fills=m.copyFills.load();
  assert(readSame(b,0,threshold)&&b.raw->readLocks==1&&m.copyFills.load()==fills);
  for(unsigned frame=0;frame<=C::kRecentFrames;++frame)C::advanceFrame();
  assert(readSame(b,0,4096));C::advanceFrame();assert(readSame(b,0,4096)&&m.copyFills.load()==fills);
  assert(readSame(b,4096,threshold-8193)&&m.copyFills.load()==fills);
  assert(readSame(b,threshold,1)&&m.copyFills.load()==fills+1&&b.raw->readLocks==5);
  assert(readSame(b,0,8192)&&b.raw->readLocks==5);
  freeVB(b);}
 // the stream's own replayed write names its source bytes (UnlockSourceScope): the copy is fed from them, not read back from the mapped pointer. The two are made to
 // differ here (a real replay writes the same bytes to both) so the test can tell which one the copy took; a pass-through write outside a scope reads the mapped pointer.
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,D3DLOCK_DISCARD,1);assert(readSame(b,0,64)&&m.copyFills.load()>0);
  std::vector<unsigned char> src(100,0xC3);void* p=nullptr;
  {C::UnlockSourceScope scope(src.data(),200,100);assert(b.vb->Lock(200,100,&p,0)==S_OK);std::memset(p,0x5A,100);assert(b.vb->Unlock()==S_OK);}
  b.raw->readLocks=0;{C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* q=nullptr;assert(r.lock(200,100,&q)==S_OK);for(int i=0;i<100;++i)assert(static_cast<unsigned char*>(q)[i]==0xC3);assert(r.unlock()==S_OK);}
  assert(b.raw->readLocks==0&&b.raw->mem[200]==0x5A); // served from the copy (no backend read), and it holds the source bytes; the backend got what the mapped pointer was written with
  // a scope for another range does not apply: the mapped pointer is read
  {C::UnlockSourceScope scope(src.data(),0,100);assert(b.vb->Lock(300,100,&p,0)==S_OK);std::memset(p,0x7E,100);assert(b.vb->Unlock()==S_OK);}
  assert(readSame(b,300,100)&&b.raw->readLocks==0);
  // outside any scope (a pass-through lock the game writes through): the mapped pointer
  assert(b.vb->Lock(500,50,&p,0)==S_OK);std::memset(p,0x11,50);assert(b.vb->Unlock()==S_OK);assert(readSame(b,500,50)&&b.raw->readLocks==0);
  freeVB(b);}
 // a write lock outstanding (pass-through): not served; the pointer the game writes through is mirrored at Unlock
 {VB b=makeVB(owner,1024);replayWrite(b,0,1024,0,7);assert(readSame(b,0,8));b.raw->readLocks=0;
  void* p=nullptr;assert(b.vb->Lock(100,50,&p,0)==S_OK);std::memset(p,0x5a,50);
  unsigned char immediate=0xff;
  assert(!C::copy(b.raw,100,sizeof immediate,&immediate)&&immediate==0xff);
  const auto f0=fallback();{C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* q=nullptr;assert(r.lock(0,8,&q)==S_OK&&r.unlock()==S_OK);}assert(fallback()==f0+1&&b.raw->readLocks==1);
  // the read-back lock goes to the RAW buffer (invisible to the wrapper), so the pending write is closed by its own Unlock and mirrored exactly: the copy stays valid
  assert(b.vb->Unlock()==S_OK);b.raw->readLocks=0;assert(readSame(b,90,70)&&b.raw->readLocks==0&&readSame(b,90,70)&&b.raw->readLocks==0);
  // without a read in between the pass-through write is mirrored exactly and no backend lock is needed
  assert(b.vb->Lock(300,50,&p,0)==S_OK);std::memset(p,0x33,50);assert(b.vb->Unlock()==S_OK);b.raw->readLocks=0;assert(readSame(b,280,100)&&b.raw->readLocks==0);
  // a READONLY pass-through lock does not touch the copy
  assert(b.vb->Lock(0,10,&p,D3DLOCK_READONLY)==S_OK&&b.vb->Unlock()==S_OK&&readSame(b,0,1024)&&b.raw->readLocks==1);
  // a nested write lock cannot be mirrored: the copy is dropped, the next read fills again
  const auto inv=m.copyInvalidations.load();assert(b.vb->Lock(0,10,&p,0)==S_OK);void* p2=nullptr;assert(b.vb->Lock(20,10,&p2,0)==S_OK);assert(b.vb->Unlock()==S_OK&&b.vb->Unlock()==S_OK);
  assert(m.copyInvalidations.load()==inv+1);b.raw->readLocks=0;assert(readSame(b,0,1024)&&b.raw->readLocks==1);assert(readSame(b,0,1024)&&b.raw->readLocks==1);
  // a failed write lock / failed Unlock drop it as well
  b.raw->failLock=true;assert(FAILED(b.vb->Lock(0,4,&p,0)));b.raw->failLock=false;assert(m.copyInvalidations.load()==inv+2);
  assert(readSame(b,0,1024));b.raw->failUnlock=true;assert(b.vb->Lock(0,4,&p,0)==S_OK&&FAILED(b.vb->Unlock()));b.raw->failUnlock=false;assert(m.copyInvalidations.load()==inv+3);
  freeVB(b);}
 // 0.3.196 (task 12): a Lock..Unlock pair takes the store mutex ONCE (at Unlock): Lock records into wrapper-private fields while another thread holds it
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,0,60);assert(readSame(b,0,8));auto& st=C::store();void* p=nullptr;
  std::unique_lock<std::mutex> hold(st.m);
  std::atomic<bool> locked{false};std::thread t([&]{void* q=nullptr;assert(b.vb->Lock(64,32,&q,0)==S_OK);std::memset(q,0x66,32);locked.store(true);assert(b.vb->Unlock()==S_OK);});
  for(int i=0;i<500&&!locked.load();++i)std::this_thread::sleep_for(std::chrono::milliseconds(1));
  assert(locked.load()); // the Lock completed with the mutex held elsewhere (the old writeLocked would have blocked here)
  hold.unlock();t.join();b.raw->readLocks=0;assert(readSame(b,0,4096)&&b.raw->readLocks==0);(void)p; // Unlock mirrored the bytes
  freeVB(b);}
 // evict between Lock and Unlock: the slot is gone at Unlock, which only clears the record; the next read fills again and is exact
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,0,61);assert(readSame(b,0,8));void* p=nullptr;const auto ev=m.copyEvictions.load(),inv=m.copyInvalidations.load();
  assert(b.vb->Lock(10,20,&p,0)==S_OK);std::memset(p,0x42,20);
  {auto& st=C::store();std::lock_guard<std::mutex> g(st.m);assert(C::detail::evictOne(st));}
  assert(b.vb->Unlock()==S_OK&&m.copyEvictions.load()==ev+1&&m.copyInvalidations.load()==inv);
  b.raw->readLocks=0;assert(readSame(b,0,4096)&&b.raw->readLocks==1&&readSame(b,0,4096)&&b.raw->readLocks==1);
  // a further write pair after the refill is mirrored normally (the stale record did not leak into it)
  replayWrite(b,200,50,0,62);assert(readSame(b,0,4096)&&b.raw->readLocks==1);
  freeVB(b);}
 // nested locks: READONLY outside a write, a write inside a READONLY, two writes; each drops exactly once, the record never leaks into the next pair
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,0,63);assert(readSame(b,0,8));void *p=nullptr,*p2=nullptr;auto inv=m.copyInvalidations.load();
  assert(b.vb->Lock(0,10,&p,0)==S_OK&&b.vb->Lock(0,10,&p2,D3DLOCK_READONLY)==S_OK&&b.vb->Unlock()==S_OK&&b.vb->Unlock()==S_OK&&m.copyInvalidations.load()==inv+1); // write, then READONLY: the first Unlock cannot tell which it closes
  b.raw->readLocks=0;assert(readSame(b,0,4096)&&b.raw->readLocks==1);inv=m.copyInvalidations.load();
  assert(b.vb->Lock(0,10,&p2,D3DLOCK_READONLY)==S_OK&&b.vb->Lock(20,10,&p,0)==S_OK&&b.vb->Unlock()==S_OK&&b.vb->Unlock()==S_OK&&m.copyInvalidations.load()==inv+1); // a write nested in a READONLY: dropped
  b.raw->readLocks=0;assert(readSame(b,0,4096)&&b.raw->readLocks==1);
  replayWrite(b,300,40,D3DLOCK_DISCARD,64);assert(readSame(b,0,4096)&&b.raw->readLocks==1); // a plain pair afterwards is mirrored
  // READONLY alone and a rejected nested write leave a valid copy alone / dropped as before
  b.raw->readLocks=0;assert(b.vb->Lock(0,10,&p,D3DLOCK_READONLY)==S_OK&&b.vb->Unlock()==S_OK&&readSame(b,0,4096)&&b.raw->readLocks==1); // the READONLY lock itself counts 1, the read is served
  assert(b.vb->Lock(0,4,&p,0)==S_OK);b.raw->failLock=true;assert(FAILED(b.vb->Lock(8,4,&p2,0)));b.raw->failLock=false;assert(b.vb->Unlock()==S_OK);
  b.raw->readLocks=0;assert(readSame(b,0,4096)&&b.raw->readLocks==1);
  freeVB(b);}
 // DISCARD with a source scope and size 0 (to the end) through the one-pair path
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,D3DLOCK_DISCARD,65);assert(readSame(b,0,8));void* p=nullptr;std::vector<unsigned char> src(4096-100,0x9C);
  {C::UnlockSourceScope scope(src.data(),100,4096-100);assert(b.vb->Lock(100,0,&p,D3DLOCK_DISCARD)==S_OK);std::memset(p,0x2D,4096-100);assert(b.vb->Unlock()==S_OK);}
  b.raw->readLocks=0;{C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* q=nullptr;assert(r.lock(100,4096-100,&q)==S_OK&&static_cast<unsigned char*>(q)[0]==0x9C&&static_cast<unsigned char*>(q)[4096-101]==0x9C&&r.unlock()==S_OK);}
  assert(b.raw->readLocks==0);freeVB(b);}
 // a GPU-side write (ProcessVertices): invalidated for good, every read is an ordinary lock
 {VB b=makeVB(owner,1024);replayWrite(b,0,1024,0,8);assert(readSame(b,0,8)&&readSame(b,0,8));written(b.vb);b.raw->readLocks=0;
  for(int i=0;i<3;++i)assert(readSame(b,0,1024));assert(b.raw->readLocks==3);freeVB(b);}
 // a read failure of the fill: ordinary path, nothing resident
 {VB b=makeVB(owner,1024);b.raw->failLock=true;{C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(FAILED(r.lock(0,8,&p)));}b.raw->failLock=false;assert(readSame(b,0,8));freeVB(b);}
 // eviction (LRU by last read, cap 16 MiB), thrash guard, per-buffer limit, pressure shrink, pins
 {const UINT big=3u<<20;std::vector<VB> v;for(int i=0;i<6;++i){v.push_back(makeVB(owner,big));replayWrite(v.back(),0,4096,0,10+i);}
  const auto ev=m.copyEvictions.load();
  for(auto& b:v){assert(readSame(b,0,big/16)&&readSame(b,0,big/16));assert(b.raw->readLocks==2);} // the first frame accumulates demand
  C::advanceFrame();for(auto& b:v){assert(readSame(b,0,big/8));C::advanceFrame();} // a read in a second frame fills it once it reaches the threshold
  assert(m.copyResidentBytes.load()<=C::kCapBytes&&m.copyEvictions.load()>ev&&m.copyResidentBuffers.load()==5);
  // the evicted one (the first, least recently read) is back on the ordinary lock; it fills again on its second read after the oldest of the rest is evicted
  v[0].raw->readLocks=0;assert(readSame(v[0],0,big/8)&&v[0].raw->readLocks==1);C::advanceFrame();assert(readSame(v[0],0,big/8));assert(m.copyResidentBytes.load()<=C::kCapBytes);
  for(auto& b:v)replayWrite(b,100,10,0,99);for(auto& b:v)assert(readSame(b,0,big)); // every copy stayed exact through the eviction churn
  // pins: a Reader holding a copy keeps it through a pressure shrink; the bytes stay valid (ASan)
  {VB& b=v[5];assert(readSame(b,0,64));C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(0,128,&p)==S_OK);
   C::setPressure(true);assert(m.copyCapBytes.load()==C::kCapBytes/2);assert(!std::memcmp(p,b.raw->mem.data(),128));assert(r.unlock()==S_OK);}
  assert(m.copyResidentBytes.load()<=C::kCapBytes/2);
  // under pressure a 3 MiB buffer is above cap/4 (2 MiB): no copy; at full cap it is allowed again
  {unsigned plain=0;for(auto& b:v){b.raw->readLocks=0;assert(readSame(b,0,64));C::advanceFrame();assert(readSame(b,0,64));assert(b.raw->readLocks==0||b.raw->readLocks==2);plain+=b.raw->readLocks==2;}
   assert(plain>=4&&m.copyResidentBuffers.load()==v.size()-plain);} // the survivors of the shrink stay served; no 3 MiB buffer is filled any more
  C::setPressure(false);assert(m.copyCapBytes.load()==C::kCapBytes);
  for(auto& b:v)freeVB(b);assert(m.copyResidentBytes.load()==0&&m.copyResidentBuffers.load()==0);}
 {VB b=makeVB(owner,5u<<20);replayWrite(b,0,64,0,1);for(int i=0;i<4;++i){C::advanceFrame();b.raw->readLocks=0;assert(readSame(b,0,64)&&b.raw->readLocks==1);}freeVB(b);} // above cap/4: ordinary while the large allowance is blocked (the pressure edges above start its back-off)
 // L1: the largest allowed buffer gets a copy outside the regular cap, without memory pressure.
 {const UINT L=UINT(C::kLargeCopyBytes);for(unsigned i=0;i<C::kLargeBackoffFrames+2;++i)C::advanceFrame();   // the back-off of the pressure edges above is over
  VB b=makeVB(owner,L);replayWrite(b,0,4096,0,41);const auto g0=m.copyLargeGrants.load(),d0=m.copyLargeDrops.load(),res0=m.copyResidentBytes.load();
  b.raw->readLocks=0;assert(readSame(b,0,64)&&b.raw->readLocks==1&&m.copyLargeBytes.load()==0);   // frame 1: a read-back lock, no whole-buffer fill (not even for a whole-buffer request)
  {C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(0,L,&p)==S_OK&&r.unlock()==S_OK);assert(m.copyLargeBytes.load()==0&&b.raw->readLocks==2);}
  C::advanceFrame();assert(readSame(b,0,64)&&b.raw->readLocks==3);   // frame 2: ONE whole-buffer read fills it
  assert(m.copyLargeBytes.load()==L&&m.copyLargeGrants.load()==g0+1&&m.copyResidentBytes.load()==res0&&m.copyFillBytes.load()>=L);   // separate budget: `resident` is the regular cap only
  b.raw->readLocks=0;const auto s0=served();assert(readSame(b,0,L)&&readSame(b,100000,200)&&b.raw->readLocks==0&&served()==s0+2);   // served through the raw pointer
  replayWrite(b,5000,300,D3DLOCK_NOOVERWRITE,42);replayWrite(b,L-100,100,0,43);assert(readSame(b,0,L)&&b.raw->readLocks==0);   // kept current from the replayed writes
  // A second buffer that would exceed the total cap cannot evict a recently read holder.
  {VB c2=makeVB(owner,UINT(C::kLargeCopyBytes));replayWrite(c2,0,64,0,44);for(int i=0;i<4;++i){C::advanceFrame();c2.raw->readLocks=0;assert(readSame(c2,0,64)&&readSame(b,0,64));assert(c2.raw->readLocks==1);}assert(m.copyLargeBytes.load()==L);freeVB(c2);}
  // pressure: dropped (a pinned one at its unpin: its bytes stay valid until then), no re-grant within the back-off, then granted again
  {assert(readSame(b,0,64));C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(0,128,&p)==S_OK);
   C::setPressure(true);assert(m.copyLargeBytes.load()==L&&m.copyLargeDrops.load()==d0);assert(!std::memcmp(p,b.raw->mem.data(),128));   // pinned: kept until the unpin
   assert(r.unlock()==S_OK);assert(m.copyLargeBytes.load()==0&&m.copyLargeDrops.load()==d0+1);}
  b.raw->readLocks=0;assert(readSame(b,0,64)&&b.raw->readLocks==1);
  C::setPressure(false);
  for(unsigned i=0;i<C::kLargeBackoffFrames-2;++i){C::advanceFrame();if(i%97==0){assert(readSame(b,0,64));assert(m.copyLargeBytes.load()==0);}}   // reads in many frames: still no 16 MB fill
  assert(m.copyLargeGrants.load()==g0+1);
  for(int i=0;i<5;++i){C::advanceFrame();assert(readSame(b,0,64));}
  assert(m.copyLargeGrants.load()==g0+2&&m.copyLargeBytes.load()==L);   // the back-off is over: one fill again
  // a GPU write invalidates it for good
  written(b.vb);assert(m.copyLargeBytes.load()==0);b.raw->readLocks=0;for(int i=0;i<3;++i){C::advanceFrame();assert(readSame(b,0,64));}assert(b.raw->readLocks==3&&m.copyLargeGrants.load()==g0+2);
  freeVB(b);assert(m.copyLargeBytes.load()==0&&m.copyResidentBytes.load()==res0);}
 // The observed large working set stays exact through partial writes, without further driver reads.
 {VB a=makeVB(owner,16633856),b=makeVB(owner,18874368),c=makeVB(owner,4672512);
  replayWrite(a,0,4096,D3DLOCK_DISCARD,71);replayWrite(b,0,4096,D3DLOCK_DISCARD,72);replayWrite(c,0,4096,D3DLOCK_DISCARD,73);
  assert(readSame(a,0,64)&&readSame(b,0,64)&&readSame(c,0,64));C::advanceFrame();
  const auto grants=m.copyLargeGrants.load();b.raw->readLocks=c.raw->readLocks=0;
  assert(readSame(a,0,64)&&readSame(b,0,64)&&readSame(c,0,64));
  assert(m.copyLargeGrants.load()==grants+1&&b.raw->readLocks==1&&c.raw->readLocks==1);
  C::advanceFrame();assert(readSame(b,0,64)&&readSame(c,0,64));assert(m.copyLargeGrants.load()==grants+2);
  C::advanceFrame();assert(readSame(c,0,64));assert(m.copyLargeGrants.load()==grants+3);
  assert(m.copyLargeBytes.load()==UINT(16633856+18874368+4672512));a.raw->readLocks=b.raw->readLocks=c.raw->readLocks=0;
  for(int i=0;i<5;++i){C::advanceFrame();replayWrite(a,100,300,D3DLOCK_NOOVERWRITE,73+i);replayWrite(b,4096,512,D3DLOCK_NOOVERWRITE,79+i);assert(readSame(a,0,8192)&&readSame(b,0,8192)&&readSame(c,0,8192));}
  assert(a.raw->readLocks==0&&b.raw->readLocks==0&&c.raw->readLocks==0);freeVB(a);freeVB(b);freeVB(c);assert(m.copyLargeBytes.load()==0);
  C::takeRefusals();VB huge=makeVB(owner,UINT(C::kLargeCopyBytes+1));for(int i=0;i<3;++i){C::advanceFrame();assert(readSame(huge,0,64));}assert(huge.raw->readLocks==3);freeVB(huge);
  const auto refusals=C::takeRefusals();assert(refusals.tooLarge==2&&refusals.largestBuffer==C::kLargeCopyBytes+1);}
 // One fill may reclaim several cold holders; active readers and the total byte cap remain protected.
 {std::vector<VB> cold;for(int i=0;i<4;++i){cold.push_back(makeVB(owner,8u<<20));assert(readSame(cold.back(),0,64));}
  for(std::size_t i=0;i<cold.size();++i){C::advanceFrame();assert(readSame(cold[i],0,64));}
  assert(m.copyLargeBytes.load()==(32u<<20));
  VB next=makeVB(owner,24u<<20);assert(readSame(next,0,64));for(unsigned i=0;i<C::kLargeRefillFrames+1;++i)C::advanceFrame();
  assert(readSame(next,0,64));C::advanceFrame(); // The long gap restarts the two-recent-frame admission proof.
  const auto drops=m.copyLargeDrops.load();assert(readSame(next,0,64));assert(m.copyLargeDrops.load()==drops+2&&m.copyLargeBytes.load()==C::kLargeCapBytes);
  for(auto& b:cold)freeVB(b);freeVB(next);assert(m.copyLargeBytes.load()==0);}
 // R1: the lookup accepts the RAW pointer (what ext->GetStreamSource/GetIndices return) as well as the wrapper; both reach the same slot
 {VB b=makeVB(owner,4096);replayWrite(b,0,4096,D3DLOCK_DISCARD,1);const auto s0=served(),f0=fallback();
  {C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(0,128,&p)==S_OK&&!std::memcmp(p,b.raw->mem.data(),128)&&r.unlock()==S_OK);} // the fill, through the raw pointer
  assert(m.copyFills.load()>0);b.raw->readLocks=0;
  for(int i=0;i<3;++i){C::Reader<IDirect3DVertexBuffer9> r(b.raw);void* p=nullptr;assert(r.lock(64,256,&p)==S_OK&&!std::memcmp(p,b.raw->mem.data()+64,256)&&r.unlock()==S_OK);}
  {C::Reader<IDirect3DVertexBuffer9> r(b.vb);void* p=nullptr;assert(r.lock(0,16,&p)==S_OK&&!std::memcmp(p,b.raw->mem.data(),16)&&r.unlock()==S_OK);} // the wrapper pointer too
  assert(served()==s0+5&&fallback()==f0&&b.raw->readLocks==0);
  // an index buffer, raw as well
  freeVB(b);}
 // A turn after a long stretch of snapshot hits can reuse a large buffer on its first read.
 {constexpr UINT bytes=8u<<20;VB idle=makeVB(owner,bytes);
  assert(readSame(idle,0,64));C::advanceFrame();assert(readSame(idle,0,64));
  assert(m.copyLargeBytes.load()==bytes);idle.raw->readLocks=0;
  for(unsigned f=0;f<600;++f){
   if(f%37==0)replayWrite(idle,0,64,D3DLOCK_NOOVERWRITE,f);
   C::advanceFrame();}
  assert(readSame(idle,0,64)&&idle.raw->readLocks==0&&m.copyLargeBytes.load()==bytes);
  freeVB(idle);assert(m.copyLargeBytes.load()==0);}
 // R2: a working set above the cap does not refill every frame: fills per frame are bounded, the rest takes the small-range locks
 {C::setPressure(true);const UINT big=1u<<20;std::vector<VB> v;for(int i=0;i<12;++i){v.push_back(makeVB(owner,big));replayWrite(v.back(),0,4096,0,30+i);} // 12 MiB > the 8 MiB pressure cap; each is <= cap/4
  const auto fills0=m.copyFills.load(),fb0=fallback();unsigned frames=100,maxPerFrame=0;
  for(unsigned f=0;f<frames;++f){const auto fillsBefore=m.copyFills.load();for(auto& b:v){assert(readSame(b,0,big/16)&&readSame(b,4096,big/16));}
   const auto n=m.copyFills.load()-fillsBefore;if(n>maxPerFrame)maxPerFrame=unsigned(n);C::advanceFrame();}
  const auto fills=m.copyFills.load()-fills0;std::printf("  thrash: fills=%llu max/frame=%u fallbackLocks=%llu\n",(unsigned long long)fills,maxPerFrame,(unsigned long long)(fallback()-fb0));
  assert(fills>0&&fills<=v.size()*(1+C::kMaxStrikes)+v.size()*frames/C::kBackoffFrames+8&&fills<frames); // far fewer fills than frames (a refill-per-frame policy would give ~frames*12/2)
  assert(fallback()-fb0>frames*4); // most reads are the small-range read-back locks
  // after the back-off the parked buffers are admitted again (frames pass, nothing is stuck)
  for(unsigned f=0;f<C::kBackoffFrames+10;++f)C::advanceFrame();const auto f1=m.copyFills.load();for(int i=0;i<3;++i){for(auto& b:v)assert(readSame(b,0,big/8));C::advanceFrame();}assert(m.copyFills.load()>f1);
  C::setPressure(false);for(auto& b:v)freeVB(b);}
 // R3: a pin keeps the wrapper (and the slot inside it) alive: the game releasing it while the Reader holds bytes is safe, the last unpin destroys it
 {Device d2;auto* raw=new Raw<IDirect3DVertexBuffer9>;raw->desc.Size=4096;raw->desc.Usage=D3DUSAGE_DYNAMIC;raw->mem.assign(4096,0);IDirect3DVertexBuffer9* vb=raw;
  NorthlightTrackedBuffers::wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&d2,false);raw->AddRef();VB b{raw,vb};replayWrite(b,0,4096,D3DLOCK_DISCARD,1);
  {C::Reader<IDirect3DVertexBuffer9> r(raw);void* p=nullptr;assert(r.lock(0,64,&p)==S_OK&&d2.refs==2);vb->Release(); // the game's last reference goes while the Reader pins: the Reader's reference keeps the wrapper
   assert(!std::memcmp(p,raw->mem.data(),64)&&d2.refs==2&&NorthlightTrackedBuffers::records.size()==2);
   assert(r.unlock()==S_OK);}  // the last reference goes here: ~Buffer, detach, owner released
  assert(d2.refs==1&&NorthlightTrackedBuffers::records.empty());raw->Release();}
 // 0.3.196 (task 12): a copy-cache miss is ONE store mutex acquisition (readOrBeginFill) and a fill that evicts a slot takes over its allocation when the size is close
 {auto slotOf=[&](VB& b){return C::store().registry.at(b.raw);};
  const UINT big=3u<<20;std::vector<VB> v;for(int i=0;i<5;++i){v.push_back(makeVB(owner,big));replayWrite(v.back(),0,4096,0,70+i);}
  for(auto& b:v){assert(readSame(b,0,big/8));}C::advanceFrame();for(auto& b:v){assert(readSame(b,0,big/8));assert(slotOf(b)->state.load()==C::Slot::Valid);} // 5 x 3 MiB: fills, the oldest read first
  assert(slotOf(v[0])->data.capacity()==big);
  // a 3 MiB - 4 KiB buffer (within 1/8): its fill evicts v[0] and keeps that allocation
  VB near=makeVB(owner,big-4096);replayWrite(near,0,4096,0,80);assert(readSame(near,0,big/8));C::advanceFrame();assert(readSame(near,0,big/8));
  C::Slot* sn=slotOf(near);assert(sn->state.load()==C::Slot::Valid&&slotOf(v[0])->state.load()==C::Slot::None&&sn->data.size()==big-4096&&sn->data.capacity()==big);
  assert(readSame(near,0,big-4096)&&readSame(v[0],0,64)); // exact bytes in the recycled storage, and the evicted buffer reads fine through its fallback
  // a very different size does not inherit it: its capacity is its own size
  VB small=makeVB(owner,512u<<10);replayWrite(small,0,4096,0,81);assert(readSame(small,0,512u<<10));
  C::Slot* ss=slotOf(small);assert(ss->state.load()==C::Slot::Valid&&ss->data.capacity()==512u<<10);
  // the whole fill is one mutex acquisition: with the mutex held elsewhere readOrBeginFill blocks, and a miss never needs the lock twice (no re-entry: the call returns)
  {C::Slot* sl=nullptr;bool fill=false;auto& st=C::store();std::unique_lock<std::mutex> hold(st.m);std::atomic<bool> done{false};
   std::thread t([&]{C::Slot* x=nullptr;bool f=false;const unsigned char* r=C::readOrBeginFill(small.raw,0,64,x,f);assert(r&&x&&!f);C::unpin(*x);done.store(true);});
   std::this_thread::sleep_for(std::chrono::milliseconds(20));assert(!done.load());hold.unlock();t.join();assert(done.load());(void)sl;(void)fill;}
  // Reserved but unwritten storage cannot become a live copy or leak a pin.
  VB incomplete=makeVB(owner,4096);C::Slot* si=slotOf(incomplete);
  assert(C::beginFill(*si,4096)&&si->data.empty()&&si->data.capacity()==4096);
  assert(!C::endFill(*si,true)&&si->state.load()==C::Slot::None&&!si->pins);
  assert(readSame(incomplete,0,4096)&&incomplete.raw->readLocks==1);
  freeVB(incomplete);
  // spare memory is not kept after the call
  assert(C::store().spare.capacity()==0&&!C::store().recycling);
  freeVB(small);freeVB(near);for(auto& b:v)freeVB(b);assert(m.copyResidentBytes.load()==0);}
 // randomized equivalence (20000 steps): partial/whole writes of all lock flags, pending locks, reads at random ranges, GPU writes, pressure toggles
 {std::mt19937 rng(20260);const UINT sizes[]={512,4096,60000,70000,3u<<20,3u<<20,3u<<20,3u<<20};std::vector<VB> v;for(UINT s:sizes)v.push_back(makeVB(owner,s));
  unsigned reads=0,mismatch=0;const auto servedBefore=served(),fillsBefore=m.copyFills.load(),evictBefore=m.copyEvictions.load();
  for(unsigned step=0;step<20000;++step){
   VB& b=v[rng()%v.size()];const UINT len=b.raw->desc.Size;const UINT n=1+rng()%(len>8192?8192:len),off=rng()%(len-n+1);
   switch(rng()%12){
   case 0:case 1:case 2:replayWrite(b,off,n,DWORD(rng()%3==0?D3DLOCK_DISCARD:rng()%2?D3DLOCK_NOOVERWRITE:0),step);break;
   case 3:replayWrite(b,off,0,DWORD(rng()%2?D3DLOCK_DISCARD:0),step);break;
   case 4:if(rng()%8)break;{void* p=nullptr;assert(b.vb->Lock(off,n,&p,0)==S_OK);const UINT a=rng()%n;if(!readSame(b,off,n))++mismatch;std::memset(p,int(step),a);assert(b.vb->Unlock()==S_OK);break;} // reads while pending go to the backend
   case 5:if(&b==&v[0]&&rng()%25==0)written(b.vb);break; // only the first (tiny) buffer is ever GPU-written
   case 6:if(rng()%60==0)C::setPressure(rng()%2);break;
   case 7:if(rng()%10==0)C::advanceFrame();break; // a frame is ~10 steps
   default:++reads;if(!readSame(b,off,n))++mismatch;break;}
   assert(m.copyResidentBytes.load()<=m.copyCapBytes.load()||m.copyCapBytes.load()==0);
  }
  std::printf("  random run: reads=%u served=%llu fills=%llu evictions=%llu\n",reads,(unsigned long long)(served()-servedBefore),(unsigned long long)(m.copyFills.load()-fillsBefore),(unsigned long long)(m.copyEvictions.load()-evictBefore));
  assert(mismatch==0&&reads>5000&&served()-servedBefore>1500&&m.copyFills.load()>fillsBefore&&m.copyEvictions.load()>evictBefore); // the copies really did the serving
C::setPressure(false);for(auto& b:v)freeVB(b);}
 C::enabled.store(false);assert(owner.refs==1&&records.empty());
 puts("PASS replay copies: exact at the replay position through partial/NOOVERWRITE/DISCARD writes, pending and nested locks, GPU write, eviction, pressure, pins, gate off = plain lock; 20000-step equivalence");
}
// Task 34: the spell layer's write hook in Buffer::Lock. Marked buffers only, non-READONLY only, BEFORE the real lock (and before the lock count moves),
// with the raw buffer, the game's range and flags, the creation usage and the outstanding locks; unmarking (markSpellGuard) or an unset hook = the plain lock.
static void spellHookTests(){
 using namespace NorthlightTrackedBuffers;Device owner;
 struct Call{void* raw;UINT offset,size;DWORD flags,usage;unsigned locks,realLocksAtCall;};
 struct Ctx{std::vector<Call> calls;Raw<IDirect3DVertexBuffer9>* real=nullptr;} ctx;
 auto* raw=new Raw<IDirect3DVertexBuffer9>;raw->desc.Usage=D3DUSAGE_DYNAMIC;ctx.real=raw;IDirect3DVertexBuffer9* vb=raw;
 wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&owner,false);
 spellHook.write=[](void* c,void* r,UINT o,UINT n,DWORD f,DWORD u,unsigned l){auto* x=static_cast<Ctx*>(c);x->calls.push_back({r,o,n,f,u,l,x->real->lockCalls});};spellHook.context=&ctx;
 void* data=nullptr;
 assert(vb->Lock(16,32,&data,0)==S_OK&&ctx.calls.empty()&&vb->Unlock()==S_OK);                       // unmarked: the plain lock, no call
 markSpellGuard(static_cast<void*>(raw),true);                                                          // the layer marks the RAW buffer
 assert(vb->Lock(0,4,&data,D3DLOCK_READONLY)==S_OK&&ctx.calls.empty()&&vb->Unlock()==S_OK);            // READONLY never reports
 const unsigned locksBefore=raw->lockCalls;
 assert(vb->Lock(64,128,&data,D3DLOCK_NOOVERWRITE)==S_OK&&ctx.calls.size()==1);
 assert(ctx.calls[0].raw==static_cast<void*>(raw)&&ctx.calls[0].offset==64&&ctx.calls[0].size==128&&ctx.calls[0].flags==D3DLOCK_NOOVERWRITE&&ctx.calls[0].usage==D3DUSAGE_DYNAMIC&&ctx.calls[0].locks==0);
 assert(ctx.calls[0].realLocksAtCall==locksBefore&&raw->lockCalls==locksBefore+1);                      // the hook ran before the real lock
 assert(vb->Lock(0,0,&data,D3DLOCK_DISCARD)==S_OK&&ctx.calls.size()==2&&ctx.calls[1].locks==1&&ctx.calls[1].size==0&&ctx.calls[1].flags==D3DLOCK_DISCARD); // nested: one lock outstanding
 assert(vb->Unlock()==S_OK&&vb->Unlock()==S_OK);
 raw->failLock=true;assert(FAILED(vb->Lock(0,4,&data,0))&&ctx.calls.size()==3);raw->failLock=false;     // reported before the driver can refuse
 markSpellGuard(static_cast<void*>(raw),false);
 assert(vb->Lock(0,4,&data,0)==S_OK&&ctx.calls.size()==3&&vb->Unlock()==S_OK);                          // unmarked again
 markSpellGuard(static_cast<void*>(raw),true);spellHook=SpellHook{};
 assert(vb->Lock(0,4,&data,0)==S_OK&&ctx.calls.size()==3&&vb->Unlock()==S_OK);                          // no hook installed (device gone): the plain lock
 int unrelated=0;markSpellGuard(&unrelated,true);                                                        // an unknown pointer is ignored
 raw->AddRef();vb->Release();assert(raw->refs==1);raw->Release();
 puts("PASS spell layer write hook: marked buffers only, non-READONLY only, before the real lock, raw key, usage and outstanding locks, unmark and removal");
}
template<class T> static void materialReadLeaseTests(){
 using namespace NorthlightTrackedBuffers;
 constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 Device owner;
 auto* raw=new Raw<T>;raw->desc.Pool=D3DPOOL_MANAGED;raw->desc.Usage=0;raw->desc.Size=64;
 T* buffer=raw;wrap<T,Forward<T>>(&buffer,&owner,index);
 unsigned writes=0;
 struct Context {
  Raw<T>* raw;unsigned* writes;unsigned before;NorthlightCaptureMetadata::ReadLease lease{nullptr,nullptr};
 } context{raw,&writes,0};
 const MaterialWriteHook hook{+[](void* value){
  auto& state=*static_cast<Context*>(value);
  assert(state.raw->lockCalls==state.before&&materialWriter(state.raw).beforeWrite);
  ++*state.writes;state.lease.reset();
 },&context};
 const unsigned exact=index?32:64;
 assert(!guardMaterialRead(raw,!index,exact,hook)&&!guardMaterialRead(raw,index,exact+1,hook));
 context.lease=guardMaterialRead(raw,index,exact,hook);assert(context.lease&&materialWriter(raw).beforeWrite);
 void* data=nullptr;
 assert(buffer->Lock(0,4,&data,D3DLOCK_READONLY)==S_OK&&writes==0);
 assert(!guardMaterialRead(raw,index,exact,hook)&&buffer->Unlock()==S_OK);
 context.before=raw->lockCalls;
 assert(buffer->Lock(0,4,&data,0)==S_OK&&writes==1&&!materialWriter(raw).beforeWrite&&buffer->Unlock()==S_OK);
 context.lease=guardMaterialRead(raw,index,exact,hook);assert(context.lease);
 buffer->Release();assert(owner.refs==1&&materialWriter(raw).beforeWrite);
 buffer=raw;raw->AddRef();wrap<T,Forward<T>>(&buffer,&owner,index);
 context.before=raw->lockCalls;
 assert(buffer->Lock(0,4,&data,0)==S_OK&&writes==2&&!materialWriter(raw).beforeWrite&&buffer->Unlock()==S_OK);
 buffer->Release();assert(owner.refs==1);
}
template<class T> static void managedResetTests(){
 using namespace NorthlightTrackedBuffers;Device owner;constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 for(unsigned kind=0;kind<3;++kind){auto* raw=new Raw<T>;raw->desc.Pool=kind==0?D3DPOOL_DEFAULT:D3DPOOL_MANAGED;raw->desc.Usage=0;raw->failDesc=kind==2;T* buffer=raw;wrap<T,Forward<T>>(&buffer,&owner,index);
  const auto before=version(raw,index);assert(before);invalidateAll(true);assert((version(raw,index)==before)==(kind==1));
  const auto resetVersion=version(raw,index);invalidateAll();assert(version(raw,index)!=resetVersion);
  void* data=nullptr;assert(buffer->Lock(0,4,&data,0)==S_OK);*static_cast<int*>(data)+=1;invalidateAll(true);assert(!version(raw,index));assert(buffer->Unlock()==S_OK&&version(raw,index));buffer->Release();}
 std::puts("PASS Reset buffer generations: only proven unlocked managed bytes persist; default/unknown/locked and ordinary invalidation remain conservative");
}
template<class T> static void rangeRevisionTests(){
 using namespace NorthlightTrackedBuffers;Device owner;constexpr bool index=std::is_same<T,IDirect3DIndexBuffer9>::value;
 const auto charged=NorthlightBufferRanges::residentBytes.load();
 auto* raw=new Raw<T>;raw->desc.Size=5*4096;raw->mem.resize(raw->desc.Size);T* buffer=raw;wrap<T,Forward<T>>(&buffer,&owner,index);
 auto range=[&](uint64_t begin,uint64_t bytes){const NorthlightCaptureMetadata::Request request{raw,index,begin,bytes};NorthlightCaptureMetadata::Info result;captureMetadata(&request,&result,1);return result.revision;};
 unsigned serial=0;
 auto write=[&](UINT offset,UINT size,DWORD flags){void* ptr=nullptr;assert(buffer->Lock(offset,size,&ptr,flags)==S_OK);assert(!range(128,512));std::memset(ptr,int(++serial*97),size?size:raw->desc.Size-offset);assert(buffer->Unlock()==S_OK);};
 assert(range(128,512)&&NorthlightBufferRanges::residentBytes.load()==charged);
 write(0,raw->desc.Size,0);
 const auto first=range(128,512);assert(first&&NorthlightBufferRanges::residentBytes.load()==charged);
 write(3*4096,128,D3DLOCK_NOOVERWRITE);assert(range(128,512)==first&&version(raw,index)!=first);
 assert(NorthlightBufferRanges::residentBytes.load()>charged);
 write(0,4,0);const auto samePage=range(128,512);assert(samePage!=first); // Conservative even outside the exact bytes.
 const auto across=range(4096-4,8);write(4096,4,0);assert(range(4096-4,8)!=across&&range(128,512)==samePage);
 if constexpr(index){
  const NorthlightCaptureMetadata::Request elements{raw,true,2048,2,true};NorthlightCaptureMetadata::Info info;
  captureMetadata(&elements,&info,1);assert(info.revision==range(4096,4));const auto before=info.revision;
  write(4096,4,0);captureMetadata(&elements,&info,1);assert(info.revision!=before&&info.revision==range(4096,4));
  auto invalid=elements;invalid.begin=UINT64_MAX;captureMetadata(&invalid,&info,1);assert(!info.revision);
 }
 void* ptr=nullptr;assert(buffer->Lock(0,4,&ptr,D3DLOCK_READONLY)==S_OK&&buffer->Unlock()==S_OK&&range(128,512)==samePage);
 write(3*4096,128,D3DLOCK_DISCARD);assert(range(128,512)!=samePage);
 const auto tail=range(4*4096,512);write(3*4096,0,0);assert(range(4*4096,512)!=tail);
 const auto nested=range(128,512);assert(buffer->Lock(3*4096,4,&ptr,0)==S_OK);assert(buffer->Lock(4*4096,4,&ptr,D3DLOCK_READONLY)==S_OK);
 assert(buffer->Unlock()==S_OK&&buffer->Unlock()==S_OK&&range(128,512)!=nested);
 const auto failed=range(128,512);raw->failLock=true;assert(FAILED(buffer->Lock(3*4096,4,&ptr,0)));raw->failLock=false;assert(range(128,512)&&range(128,512)!=failed);
 raw->failUnlock=true;assert(buffer->Lock(0,4,&ptr,0)==S_OK&&FAILED(buffer->Unlock())&&!range(128,512));raw->failUnlock=false;
 // The driver can accept a new lock without a second Unlock of the failed one.
 write(3*4096,4,0);assert(range(128,512));
 const auto gpu=range(128,512);written(buffer);assert(range(128,512)!=gpu);
 const auto reset=range(128,512);invalidateAll();assert(range(128,512)!=reset);
 assert(!range(UINT64_MAX,4)&&!range(0,UINT64_MAX)&&!range(raw->desc.Size,1));
 // A retained token must never grant stale bytes. Writes cover partial, tail,
 // DISCARD, overlapping-page and disjoint-page cases with an independent copy.
 std::mt19937 rng(7291);uint64_t stamps[8]={};std::vector<unsigned char> saved[8];
 for(unsigned step=0;step<1000;++step){const UINT offset=rng()%raw->desc.Size,size=1+rng()%std::min<UINT>(1024,raw->desc.Size-offset);write(offset,size,step%37?D3DLOCK_NOOVERWRITE:D3DLOCK_DISCARD);
  for(unsigned i=0;i<8;++i){const UINT begin=i*2309;const auto stamp=range(begin,333);const std::vector<unsigned char> actual(raw->mem.begin()+begin,raw->mem.begin()+begin+333);
   assert(stamp);if(stamps[i]==stamp)assert(actual==saved[i]);stamps[i]=stamp;saved[i]=actual;}}
 buffer->Release();assert(owner.refs==1&&NorthlightBufferRanges::residentBytes.load()==charged);
 // Allocation is optional and globally bounded; refusal keeps whole-resource
 // generations. Clock rewind clears stamps from the previous epoch.
 std::vector<std::unique_ptr<NorthlightBufferRanges::Revisions>> held;
 while(auto pages=NorthlightBufferRanges::Revisions::create(16u<<20,101))held.push_back(std::move(pages));
 assert(!NorthlightBufferRanges::Revisions::create(16u<<20,101)&&NorthlightBufferRanges::residentBytes.load()<=NorthlightBufferRanges::Budget);
 auto* fallbackRaw=new Raw<T>;fallbackRaw->desc.Size=16u<<20;T* fallback=fallbackRaw;wrap<T,Forward<T>>(&fallback,&owner,index);
 const NorthlightCaptureMetadata::Request request{fallbackRaw,index,0,64};NorthlightCaptureMetadata::Info info;captureMetadata(&request,&info,1);assert(info.revision==version(fallbackRaw,index));fallback->Release();
 held.clear();assert(NorthlightBufferRanges::residentBytes.load()==charged);
 auto pages=NorthlightBufferRanges::Revisions::create(8192,100);assert(pages);pages->publish(100,200,0,1,false);assert(pages->revision(200,4096,1)==100);
 pages->invalidate(1);assert(pages->revision(1,0,1)==1);pages.reset();assert(NorthlightBufferRanges::residentBytes.load()==charged);
 std::printf("PASS range generations index=%u disjoint overlap page_edges tail readonly discard nested failures GPU Reset budget rewind randomized=1000\n",unsigned(index));
}
int main(){using namespace NorthlightTrackedBuffers;Device owner;
 auto* raw=new Raw<IDirect3DVertexBuffer9>;IDirect3DVertexBuffer9* vb=raw;wrap<IDirect3DVertexBuffer9,ForwardIDirect3DVertexBuffer9>(&vb,&owner,false);
 assert(vb!=raw&&unwrap(vb)==raw&&unwrap(raw)==raw&&owner.refs==2);uint64_t start=version(raw,false);assert(start&&version(raw,true)==0);
 void* data=nullptr;assert(vb->Lock(0,4,&data,D3DLOCK_READONLY)==S_OK&&version(raw,false)==0);assert(vb->Unlock()==S_OK&&version(raw,false)==start);
 for(DWORD flags:{0u,D3DLOCK_DISCARD,D3DLOCK_NOOVERWRITE}){auto old=version(raw,false);assert(vb->Lock(0,4,&data,flags)==S_OK&&version(raw,false)==0);*static_cast<int*>(data)+=1;assert(vb->Unlock()==S_OK&&version(raw,false)!=old);}
 // A failed nested lock must not make an outstanding writable pointer cacheable.
 assert(vb->Lock(0,4,&data,0)==S_OK);raw->failLock=true;assert(FAILED(vb->Lock(0,4,&data,0)));assert(version(raw,false)==0);raw->failLock=false;assert(vb->Unlock()==S_OK&&version(raw,false));
 auto before=version(raw,false);written(vb);assert(version(raw,false)!=before);before=version(raw,false);invalidateAll();assert(version(raw,false)!=before);
 IDirect3DDevice9* dev=nullptr;assert(vb->GetDevice(&dev)==S_OK&&dev==&owner);dev->Release();
 void* q=nullptr;assert(vb->QueryInterface(iid<IUnknown>(),&q)==S_OK&&q==vb);static_cast<IUnknown*>(static_cast<IDirect3DVertexBuffer9*>(q))->Release();assert(vb->QueryInterface(iid<int>(),&q)==E_NOINTERFACE&&q==nullptr);
 IDirect3DVertexBuffer9* got=raw;raw->AddRef();expose(&got);assert(got==vb&&raw->refs==1);got->Release();
 raw->failUnlock=true;assert(vb->Lock(0,4,&data,0)==S_OK);assert(FAILED(vb->Unlock())&&version(raw,false)==0);
 raw->AddRef();vb->Release();assert(owner.refs==1&&version(raw,false)==0&&unwrap(raw)==raw);raw->Release();
 auto* ri=new Raw<IDirect3DIndexBuffer9>;IDirect3DIndexBuffer9* ib=ri;wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(&ib,&owner,true);assert(version(ri,true)&&!version(ri,false));ib->Release();assert(owner.refs==1&&records.empty());
 puts("PASS buffer COM ownership, VB/IB identity, normal/DISCARD/NOOVERWRITE writes, READONLY, nested failed lock, failed unlock, ProcessVertices invalidation and reset");
 metadataTests();mirrorExposure();discardMeterTests();copiesTests();readerLifetimeTests();nativeUploadRanges();nativeStreamedVertexUploads();replayDiscardFlags();unchangedWriteTests<IDirect3DVertexBuffer9>();unchangedWriteTests<IDirect3DIndexBuffer9>();skippedUploadTests<IDirect3DVertexBuffer9>();skippedUploadTests<IDirect3DIndexBuffer9>();replayUploadTests<IDirect3DVertexBuffer9>();replayUploadTests<IDirect3DIndexBuffer9>();spellHookTests();
 managedResetTests<IDirect3DVertexBuffer9>();managedResetTests<IDirect3DIndexBuffer9>();
 materialReadLeaseTests<IDirect3DVertexBuffer9>();materialReadLeaseTests<IDirect3DIndexBuffer9>();
 rangeRevisionTests<IDirect3DVertexBuffer9>();rangeRevisionTests<IDirect3DIndexBuffer9>();
 sharedGeometryTests<IDirect3DVertexBuffer9>();sharedGeometryTests<IDirect3DIndexBuffer9>();
 {Device device;auto* raw=new Raw<IDirect3DIndexBuffer9>;raw->desc.Format=D3DFMT_INDEX32;raw->desc.Size=8192;IDirect3DIndexBuffer9* buffer=raw;wrap<IDirect3DIndexBuffer9,ForwardIDirect3DIndexBuffer9>(&buffer,&device,true);
  const auto before=rangeStats();
  NorthlightCaptureMetadata::Request queries[]={{raw,true,1024,1,true},{raw,true,4096,4}};NorthlightCaptureMetadata::Info result[2];captureMetadata(queries,result,2);assert(result[0].revision==result[1].revision&&result[0].revision);
  void* ptr=nullptr;assert(buffer->Lock(4096,4,&ptr,0)==S_OK&&buffer->Unlock()==S_OK);captureMetadata(queries,result,2);assert(result[0].revision==result[1].revision&&result[0].revision);
  const auto after=rangeStats();assert(after.queries==before.queries+4&&after.preserved==before.preserved&&after.fallbacks==before.fallbacks);
  buffer->Release();}
}
