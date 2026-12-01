// Reuse the existing nonblocking query oracle, including assertions on flags.
#define main original_gpu_profile_main
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreturn-type"
#include "test_gpu_profile.cpp"
#pragma clang diagnostic pop
#undef main
#include "material_profile.h"
static uint64_t nanos=0,clockReads=0;
static uint64_t clockNow(){++clockReads;return nanos;}
int main(){
    using P=NorthlightMaterialProfile;IDirect3DDevice9 d;
    {P p(&d,clockNow);p.beginFrame(1,false);{P::Scope off(&p,P::CaptureDraw,17,true);off.work(4,64);off.next(P::CaptureSetup);}{P::Scope off(&p,P::PoseLocal);}p.endFrame();assert(!d.creates&&!clockReads);
     p.beginFrame(127,true);nanos=100;{P::Scope parent(&p,P::Admission,17);nanos=150;{P::Scope child(&p,P::Snapshot);nanos=200;}nanos=300;}p.endFrame();
     findLog("stage=admission domain=4 mode=1 calls=1 exclusiveMs=0.000150");findLog("stage=snapshot domain=4 mode=1 calls=1 exclusiveMs=0.000050");
     logs.clear();p.beginFrame(128,true);nanos=400;{P::Scope cached(&p,P::PoseEnvelope,19);nanos=450;}{P::Scope local(&p,P::PoseLocal,19);nanos=525;}p.endFrame();
     findLog("stage=poseEnvelope domain=4 mode=3 calls=1 exclusiveMs=0.000050");findLog("stage=poseLocal domain=4 mode=3 calls=1 exclusiveMs=0.000075");
     unsigned before=d.reads;p.poll();assert(d.reads-before==2);d.ready=true;p.poll();
     logs.clear();p.beginFrame(2032,true);{P::Scope a(&p,P::CaptureDraw,17,true);a.work(100);}{P::Scope b(&p,P::NativeDraw,17,true);b.work(100);}p.endFrame();p.poll();
     findLog("stage=captureDraw domain=4 mode=1 spans=1 ms=1.000000 items=100");findLog("attempted=2 measured=2 complete=1 sumIntervalsMs=2.000000");
     p.reset();assert(!d.live);d.ready=false;
     for(unsigned i=0;i<3;++i){p.beginFrame(1000+i,true);{P::Scope a(&p,P::CaptureDraw,17,true);}p.endFrame();}
     before=d.creates;p.beginFrame(1003,true);logs.clear();nanos=1000;const auto beforeClock=clockReads;{P::Scope a(&p,P::NativeDraw,17,true);nanos=1250;}assert(clockReads-beforeClock==2);p.endFrame();findLog("stage=nativeDraw domain=4 mode=1 calls=1 exclusiveMs=0.000250");assert(d.creates==before);before=d.reads;p.poll();assert(d.reads-before==3);
     d.ready=true;p.poll();p.reset();assert(!d.live);
     logs.clear();p.beginFrame(2000,true);for(unsigned i=0;i<4100;++i){P::Scope a(&p,P::CaptureDraw,17,true);}p.endFrame();p.poll();findLog("attempted=4100 measured=256 complete=0");
     p.reset();
     for(unsigned frame=0;frame<16;++frame){
         logs.clear();p.beginFrame(frame*127,true);
         const auto nativeClockStart=clockReads;
         for(unsigned i=0;i<1600;++i){P::Scope a(&p,P::NativeDraw,7,true);a.work(1);}
         for(unsigned i=0;i<16;++i){P::Scope a(&p,P::NativeDraw,19,true);a.work(1);}
         assert(clockReads-nativeClockStart==606); // 101 measured scopes, six reads each.
         p.endFrame();p.poll();findLog("attempted=1616 measured=101 complete=0");
         findLog("stage=nativeDraw calls=101");
         findLog("stage=nativeDraw domain=1 mode=3 spans=100");
         findLog("stage=nativeDraw domain=4 mode=3 spans=1");
     }
     p.reset();d.failCreate=true;logs.clear();p.beginFrame(3000,true);{P::Scope a(&p,P::Admission);}p.endFrame();findLog("MATERIAL_CPU");assert(!d.live);d.failCreate=false;p.reset();
     logs.clear();p.beginFrame(4000,true);{P::Scope a(&p,P::CaptureDraw,17,true);}p.endFrame();d.disjoint=true;p.poll();findLog("discarded=disjoint");d.disjoint=false;p.reset();
     p.beginFrame(5000,true);{P::Scope a(&p,P::CaptureDraw,17,true);p.reset();}assert(!d.live);
     logs.clear();p.beginFrame(6000,true);nanos=0;
     {P::Scope bounds(&p,P::BoundsPose,19);nanos=100;{P::Scope envelope(&p,P::PoseEnvelope);nanos=150;}nanos=200;{P::Scope fallback(&p,P::PoseFallback);nanos=300;}nanos=500;}
     p.endFrame();findLog("stage=boundsPose domain=4 mode=3 calls=1 exclusiveMs=0.000350");
     findLog("stage=poseEnvelope domain=4 mode=3 calls=1 exclusiveMs=0.000050");findLog("stage=poseFallback domain=4 mode=3 calls=1 exclusiveMs=0.000100");
     logs.clear();p.reset();p.beginFrame(6127,true);nanos=0;
     {P::Scope scope(&p,P::Admission,17);nanos=100;const auto before=clockReads;scope.next(P::CaptureSetup);assert(clockReads==before+1);nanos=300;scope.work(7,28);}
     p.endFrame();findLog("stage=admission domain=4 mode=1 calls=1 exclusiveMs=0.000100");findLog("stage=captureSetup domain=4 mode=1 calls=1 exclusiveMs=0.000200 inclusiveMs=0.000200 items=7 bytes=28");
     logs.clear();p.beginFrame(6254,true);nanos=0;
     {
         P::Scope reused(&p,P::GeometryPrepare,19);nanos=100;
     }
     {
         P::Scope cold(&p,P::GeometryPrepare,19);nanos=200;
         {P::Scope subdivide(&p,P::Subdivide);nanos=500;subdivide.work(4,172);}
         nanos=600;cold.next(P::GeometryUpload);cold.work(0,124);cold.work(4,24);nanos=800;
     }
     p.endFrame();
     findLog("stage=geometryPrepare domain=4 mode=3 calls=2 exclusiveMs=0.000300");
     findLog("stage=subdivide domain=4 mode=3 calls=1 exclusiveMs=0.000300 inclusiveMs=0.000300 items=4 bytes=172");
     findLog("stage=geometryUpload domain=4 mode=3 calls=1 exclusiveMs=0.000200 inclusiveMs=0.000200 items=4 bytes=148");
    }assert(!d.live);
#ifdef _WIN32
    _putenv_s("NORTHLIGHT_PROFILE_GAME_SCENE","1");
#else
    setenv("NORTHLIGHT_PROFILE_GAME_SCENE","1",1);
#endif
    {P deep(&d,clockNow);d.ready=true;logs.clear();deep.beginFrame(127,true);
     for(unsigned i=0;i<320;++i){P::Scope draw(&deep,P::NativeDraw,17,true);}
     deep.sceneBoundary();{P::Scope late(&deep,P::CaptureDraw,17,true);}deep.effectsBoundary();deep.endFrame();deep.poll();
     findLog("SCENE_GPU_COVERAGE frame=127 attempted=320 measured=320 complete=1");
     findLog("SCENE_SUBMISSION frame=127");logs.clear();deep.beginFrame(254,true);deep.endFrame();deep.poll();
     findLog("SCENE_GPU_COVERAGE frame=254 attempted=0 measured=0 complete=0");
     logs.clear();deep.beginFrame(255,false,false);deep.endFrame();assert(logs.empty());}
    std::puts("MATERIAL_PROFILE_PASS disabled_zero_work exclusive_nested_cpu domains_modes nonblocking_gpu saturation coverage failure_reset");
}
