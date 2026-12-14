// Compare the client-sized dynamic streams on a real D3D9 device.
#include <d3d9.h>
#include "command_queue.h"
#include "command_stream.inl"
#include "replay_thread.h"
#include <cassert>
#include <chrono>
#include <array>
namespace NorthlightStream {
struct ReplayUploadTestAccess {
    static void upload(Replayer& r,const CommandHeader* h){r.unlockBuffer(h);}
    static void start(Replayer& r){r.replayProfile_.begin(true,127);}
    static void validateRun(Replayer& r,unsigned expected){
        assert(r.quads_.begin==r.quads_.end);
        const auto& u=r.replayProfile_.upload;
        assert(u.calls+u.coalesced==expected&&!u.failed);
        assert(bool(u.coalesced)==r.quadUploads);
        r.replayProfile_.begin(false,128);
    }
};
}
using namespace NorthlightStream;
static void check(HRESULT hr){assert(SUCCEEDED(hr));}
struct Vertex {float x,y,z,rhw;DWORD diffuse,specular;};
static_assert(sizeof(Vertex)==24);
constexpr unsigned W=96,H=64,N=64;
static void run(IDirect3DDevice9* d){
    StreamCore core;Replayer replay(core);
    auto& q=core.q;
    constexpr unsigned usage=D3DUSAGE_WRITEONLY|D3DUSAGE_DYNAMIC;
    IDirect3DVertexBuffer9* vb=nullptr;IDirect3DIndexBuffer9* ib=nullptr;
    constexpr unsigned vbSize=2883584,ibSize=262144;
    constexpr DWORD fvf=D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_SPECULAR;
    check(d->CreateVertexBuffer(vbSize,usage,fvf,D3DPOOL_DEFAULT,&vb,nullptr));
    check(d->CreateIndexBuffer(ibSize,usage,D3DFMT_INDEX16,D3DPOOL_DEFAULT,&ib,nullptr));
    ProxyBase vp(&core,Kind::VertexBuffer),ip(&core,Kind::IndexBuffer);
    vp.inner=vb;ip.inner=ib;vp.info.length=vbSize;ip.info.length=ibSize;ip.info.fmt=D3DFMT_INDEX16;
    vp.info.usage=ip.info.usage=usage;vp.info.pool=ip.info.pool=D3DPOOL_DEFAULT;
    check(d->SetFVF(fvf));check(d->SetStreamSource(0,vb,0,sizeof(Vertex)));check(d->SetIndices(ib));
    check(d->SetRenderState(D3DRS_LIGHTING,FALSE));check(d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE));
    check(d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE));
    check(d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA));check(d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA));
    IDirect3DSurface9* target=nullptr,*read=nullptr;
    check(d->GetRenderTarget(0,&target));check(d->CreateOffscreenPlainSurface(W,H,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&read,nullptr));
    auto put=[&](ProxyBase* p,unsigned off,unsigned size,const void* bytes){
        auto* a=static_cast<UnlockBufferArgs*>(q.reserve(unsigned(Cmd::UnlockBuffer),sizeof(UnlockBufferArgs)+size));
        *a={p,off,size,D3DLOCK_NOOVERWRITE,1};std::memcpy(a+1,bytes,size);q.commit();
    };
    std::vector<std::array<unsigned char,W*H*4>> references(4);
    for(unsigned block=0;block<16;++block){
        replay.quadUploads=block%4==1||block%4==2;
        double submit=0;
        for(unsigned iteration=0;iteration<=24;++iteration){
            void* ptr=nullptr;
            check(vb->Lock(0,96,&ptr,D3DLOCK_DISCARD));std::memset(ptr,0,96);check(vb->Unlock());
            check(ib->Lock(0,12,&ptr,D3DLOCK_DISCARD));std::memset(ptr,0,12);check(ib->Unlock());
            for(unsigned k=1;k<=N;++k){
                float x=float((k*11)%80)-.5f,y=float((k*9)%52)-.5f;
                DWORD c=0x9f000000u|((k*76543u+iteration*873947u+(block/4)*2700001u)&0xffffffu);
                Vertex quad[]={{x,y,.5f,1,c,0},{x+16,y,.5f,1,c,0},{x+16,y+12,.5f,1,c,0},{x,y+12,.5f,1,c,0}};
                unsigned short idx[]={0,1,2,2,3,0};
                put(&vp,k*96,96,quad);put(&ip,k*12,12,idx);
                record_Device_DrawIndexedPrimitive(q,D3DPT_TRIANGLELIST,4*k,0,4,6*k,2);
            }
            q.publish();check(d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0));check(d->BeginScene());
            if(!iteration)ReplayUploadTestAccess::start(replay);
            const auto start=std::chrono::steady_clock::now();
            unsigned drawn=0;
            while(auto* h=q.next(false)){
                if(h->id==unsigned(Cmd::UnlockBuffer))ReplayUploadTestAccess::upload(replay,h);
                else{
                    assert(h->id==unsigned(Cmd::Device_DrawIndexedPrimitive));
                    const auto& a=*reinterpret_cast<const Args_Device_DrawIndexedPrimitive*>(h+1);
                    check(d->DrawIndexedPrimitive(a.arg0,a.BaseVertexIndex,a.MinVertexIndex,a.NumVertices,a.startIndex,a.primCount));
                    ++drawn;
                }
                q.retire(h);
            }
            if(iteration)submit+=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
            else ReplayUploadTestAccess::validateRun(replay,2*N);
            assert(drawn==N&&!get(q.stats.replayFailures));check(d->EndScene());
        }
        auto& reference=references[block/4];
        check(d->GetRenderTargetData(target,read));D3DLOCKED_RECT lock{};
        check(read->LockRect(&lock,nullptr,D3DLOCK_READONLY));
        for(unsigned y=0;y<H;++y){
            const auto* row=static_cast<const unsigned char*>(lock.pBits)+lock.Pitch*y;
            auto* wanted=reference.data()+y*W*4;
            if(block%4)assert(!std::memcmp(wanted,row,W*4));else std::memcpy(wanted,row,W*4);
        }
        check(read->UnlockRect());assert(std::count(reference.begin(),reference.end(),0)<int(W*H*3));
        std::printf("block=%u joined=%u submitUs=%.3f\n",block,unsigned(replay.quadUploads),submit/24);
    }
    vp.inner=ip.inner=nullptr;
    read->Release();target->Release();vb->Release();ib->Release();
}
int main(int argc,char** argv){
    assert(argc==2);
    auto library=LoadLibraryA(argv[1]);assert(library);
    auto create=reinterpret_cast<decltype(&Direct3DCreate9)>(GetProcAddress(library,"Direct3DCreate9"));assert(create);
    auto* api=create(D3D_SDK_VERSION);assert(api);
    auto w=CreateWindowA("STATIC","Northlight quad uploads",WS_POPUP,0,0,W,H,nullptr,nullptr,GetModuleHandleA(nullptr),nullptr);assert(w);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=w;pp.BackBufferWidth=W;pp.BackBufferHeight=H;
    pp.BackBufferFormat=D3DFMT_A8R8G8B8;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    IDirect3DDevice9* d=nullptr;
    check(api->CreateDevice(0,D3DDEVTYPE_HAL,w,D3DCREATE_HARDWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED|D3DCREATE_FPU_PRESERVE,&pp,&d));
    run(d);d->Release();api->Release();DestroyWindow(w);FreeLibrary(library);
    std::puts("PASS quad streams, all draws submitted and final alpha accumulations matched");
}
