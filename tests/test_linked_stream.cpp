// Use the real producer, queue and replay thread with the portable D3D9 target.
#ifdef _WIN32
// Load the platform runtime before switching the SDK stub to portable waits.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <set>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "utf8_path.h"
#undef _WIN32
#undef _WIN64
#endif
#define main unused_stream_main
#include "test_command_stream.cpp"
#undef main

static void linkedBuffers(bool ex){
    StreamDevice::Options options;
    options.exFactory=ex;
    options.creatorLifecycle=true;
    Rig rig(true,options);
    auto* dev=rig.dev;
    IDirect3DVertexBuffer9* vb=nullptr;
    IDirect3DIndexBuffer9* ib=nullptr;
    const auto vertex=[&](D3DPOOL pool){return dev->CreateVertexBuffer(256,D3::kUsageWriteOnly,0,pool,&vb,nullptr);};
    const auto index=[&](D3DPOOL pool){return dev->CreateIndexBuffer(64,D3::kUsageWriteOnly,(D3DFORMAT)D3::kFmtIndex16,pool,&ib,nullptr);};
    const auto managed=(D3DPOOL)D3::kPoolManaged;
    if(ex){
        // The engine can only retry if Create itself reports the failure.
        const auto proxies=liveProxyObjects.load();
        CHECK(vertex(managed)==D3DERR_INVALIDCALL&&!vb);
        CHECK(index(managed)==D3DERR_INVALIDCALL&&!ib);
        CHECK(liveProxyObjects.load()==proxies);
        CHECK(vertex((D3DPOOL)D3::kPoolDefault)==D3D_OK);
        CHECK(index((D3DPOOL)D3::kPoolDefault)==D3D_OK);
    }else{
        CHECK(vertex(managed)==D3D_OK);
        CHECK(index(managed)==D3D_OK);
    }
    CHECK(vb&&ib);
    void* data=nullptr;
    CHECK(vb->Lock(0,256,&data,0)==D3D_OK&&data);
    std::memset(data,1,256);
    CHECK(vb->Unlock()==D3D_OK);
    CHECK(ib->Lock(0,64,&data,0)==D3D_OK&&data);
    std::memset(data,0,64);
    CHECK(ib->Unlock()==D3D_OK);
    rig.sync();
    vb->Release();ib->Release();
    // A public outline shader reference pins the device. Once Gx releases
    // that reference, the last bind must drain with the device itself.
    const DWORD code[]={0xffff0300u,0x0000ffffu};
    IDirect3DPixelShader9* shader=nullptr;
    CHECK(dev->CreatePixelShader(code,&shader)==D3D_OK&&shader);
    CHECK(SUCCEEDED(dev->SetPixelShader(shader)));
    CHECK(shader->Release()==0);
    const auto deletes=gDeviceDeletes.load();
    rig.finish();
    CHECK(gDeviceDeletes.load()==deletes+1);
    checkClean();
}

static void linkedWorld(){
    StreamDevice::Options options;
    options.capture=[](GameSnapshot& s,Trigger,std::uint64_t draw){
        ScopedRecording recording(s);
        s.triggerDraw=draw;
        CHECK(s.copies()==0);
        return s.usable();
    };
    Rig rig(true,options);
    NorthlightNativeClient::Frame world{};
    std::strcpy(world.map,"Azeroth");
    world.zoneId=11;
    NorthlightCelestial::Snapshot sky{};
    sky.dayFraction=0.25f;
    publishedScene.publish(&world,&sky);
    const auto draw=[&]{rig.dev->DrawPrimitive((D3DPRIMITIVETYPE)4,0,2);};
    const auto inspect=[&](int bank,unsigned id){
        CHECK(runTask(rig.core(),[&](StreamCore&){
            CHECK(activeSnapshot&&activeSnapshot->mode==GameSnapshot::Mode::Playing);
            const auto& scene=linkedScene();
            CHECK(scene.frame&&scene.frame->zoneId==11);
            CHECK(scene.sky&&scene.sky->dayFraction==0.25f);
            CHECK(drawLiquid.bank==bank&&drawLiquid.id==id);
        }));
    };
    drawLiquid={0,1};draw();
    // The game can publish new data while the preceding frame is queued.
    world.zoneId=12;
    publishedScene.publish(&world,nullptr);
    CHECK(linkedScene().frame->zoneId==12&&!linkedScene().sky);
    inspect(0,1);
    draw();inspect(0,1);
    drawLiquid={0,2};draw();inspect(0,2);
    drawLiquid={2,2};draw();inspect(2,2);
    drawLiquid={};draw();inspect(-1,0);
    drawLiquid={3,15};draw();inspect(3,15);
    const auto present=[&]{
        rig.dev->Present(nullptr,nullptr,nullptr,nullptr);
        CHECK(!linkedScene().frame&&!linkedScene().sky&&drawLiquid.bank==-1&&drawLiquid.id==0);
        CHECK(runTask(rig.core(),[](StreamCore&){
            CHECK(!activeSnapshot&&!linkedScene().frame&&!linkedScene().sky);
            CHECK(drawLiquid.bank==-1&&drawLiquid.id==0);
        }));
    };
    present();
    publishedScene.publish(&world,nullptr);
    drawLiquid={3,15};draw();
    CHECK(runTask(rig.core(),[](StreamCore&){
        CHECK(linkedScene().frame&&linkedScene().frame->zoneId==12&&!linkedScene().sky);
        CHECK(drawLiquid.bank==3&&drawLiquid.id==15);
    }));
    present();
    world.map[0]=0;
    publishedScene.publish(&world,&sky);
    draw();
    CHECK(runTask(rig.core(),[](StreamCore&){CHECK(!activeSnapshot&&!linkedScene().frame&&!linkedScene().sky);}));
    present();
    rig.finish();checkClean();
}

int main(){
    linkedBuffers(false);
    linkedBuffers(true);
    linkedWorld();
    std::puts("PASS linked D3D9/Ex creation and shutdown, scene publication, liquid draws and frame retirement");
}
