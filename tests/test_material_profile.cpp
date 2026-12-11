// Reuse the existing nonblocking query oracle, including assertions on flags.
#define main original_gpu_profile_main
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wreturn-type"
#include "test_gpu_profile.cpp"
#pragma clang diagnostic pop
#undef main
#define NORTHLIGHT_PROFILE_BUILD 1
#include "material_profile.h"
static uint64_t nanos=0,clockReads=0;
static uint64_t clockNow(){++clockReads;return nanos;}
static void option(const char* key,const char* value){
#ifdef _WIN32
    _putenv_s(key,value);
#else
    if(*value)setenv(key,value,1);else unsetenv(key);
#endif
}
static void shaderCensusTest(IDirect3DDevice9& d){
    using C=NorthlightShaderDrawCensus;
    using P=NorthlightMaterialProfile;
    option("NORTHLIGHT_PROFILE_GAME_SCENE","");
    option("NORTHLIGHT_PROFILE_SHADER_TOP","2");
    option("NORTHLIGHT_PROFILE_SHADER_PAIR","0000000000000012:0000000000000034");
    P profile(&d,clockNow);
    profile.beginFrame(100,false);assert(!profile.shaderCensus());
    const auto draw=[&](uint64_t vs,uint64_t ps,unsigned known,C::Class kind,C::Route route,bool success){
        auto* census=profile.shaderCensus();assert(census);
        census->observe(vs,ps,known,kind,3);
        int span;
        {
            P::Scope native(&profile,P::NativeDraw,17,true);span=native.span;native.work(3);
            // Fusion is confirmed only after the underlying submit returns.
            census->draw.route=route;
        }
        profile.shaderSubmitted(span,success);
    };
    logs.clear();d.ready=false;profile.beginFrame(127,true);
    for(unsigned i=0;i<258;++i)draw(0x12,0x34,3,C::Skinned,C::Fused,true);
    draw(0x12,0,1,C::ModelUnknown,C::Deferred,true);
    draw(9,15,3,C::Wmo,C::Immediate,false);
    profile.sceneBoundary();assert(!profile.shaderCensus());profile.endFrame();profile.poll();
    findLog("class=skinned route=fused vs=0000000000000012 ps=0000000000000034 vsKnown=1 psKnown=1 calls=258 primitives=774");
    findLog("eligible=260 submitted=260 otherCalls=1 otherPrimitives=3 overflowCalls=0 keys=3 keyLimit=256 top=2 targetCalls=258");
    d.ready=true;profile.poll();
    findLog("SCENE_SHADER_GPU frame=127 class=skinned route=fused vs=0000000000000012 ps=0000000000000034 spans=256 ms=256.000000 primitives=768");
    findLog("SCENE_SHADER_GPU_COVERAGE frame=127 attempted=258 measured=256 complete=0 status=resolved");
    logs.clear();profile.beginFrame(254,true);
    for(unsigned i=0;i<258;++i)draw(i,0,1,C::Rigid,C::Native,true);
    profile.sceneBoundary();profile.endFrame();profile.poll();findLog("overflowCalls=2 keys=256");
    logs.clear();profile.beginFrame(381,true);draw(0x12,0x34,3,C::Skinned,C::Fallback,true);profile.sceneBoundary();profile.endFrame();
    d.disjoint=true;profile.poll();findLog("attempted=1 measured=0 complete=0 status=disjoint");d.disjoint=false;
    profile.reset();assert(!d.live);
    for(const char* invalid:{"0","8193","256x"}){
        option("NORTHLIGHT_PROFILE_SHADER_SPANS",invalid);assert(!C::configured());
    }
    option("NORTHLIGHT_PROFILE_SHADER_SPANS","2048");
    P targeted(&d,clockNow);logs.clear();targeted.beginFrame(508,true);
    for(unsigned i=0;i<1713;++i){
        {P::Scope other(&targeted,P::CaptureDraw,17,true);assert(other.span<0);}
        targeted.shaderCensus()->observe(0x12,0x34,3,C::Skinned,3);
        int span;
        {P::Scope native(&targeted,P::NativeDraw,17,true);span=native.span;assert(span>=0);}
        targeted.shaderSubmitted(span,true);
    }
    targeted.sceneBoundary();targeted.endFrame();targeted.poll();
    findLog("gpuSpanLimit=2048");
    findLog("SCENE_SHADER_GPU_COVERAGE frame=508 attempted=1713 measured=1713 complete=1");
    targeted.reset();assert(!d.live);option("NORTHLIGHT_PROFILE_SHADER_SPANS","");
    logs.clear();targeted.beginFrame(635,true);
    auto* census=targeted.shaderCensus();
    unsigned draws=0;
    for(unsigned n:{1u,2u}){
        census->observe(0x12,0x34,3,C::Skinned,60);
        int span;
        {
            P::Scope native(&targeted,P::NativeDraw,17,true);span=native.span;native.work(60);
            for(unsigned i=0;i<n;++i)
                assert(targeted.measureIndexedSubmit(42,0,[&]{++draws;return S_OK;})==S_OK);
        }
        targeted.shaderSubmitted(span,true);
    }
    targeted.sceneBoundary();targeted.endFrame();d.ready=false;targeted.poll();
    for(const auto& line:logs)assert(line.find("SCENE_SHADER_SUBMIT")==std::string::npos);
    d.ready=true;targeted.poll();
    findLog("submits=1 ordinal=1 vertices=42 startIndex=0 primitives=60 beforeMs=1.000000 physicalMs=1.000000 afterMs=1.000000");
    findLog("SCENE_SHADER_SUBMIT frame=635 span=1 submits=2");assert(draws==3);
    targeted.reset();assert(!d.live);
    targeted.beginFrame(762,true);targeted.shaderCensus()->observe(0x12,0x34,3,C::Skinned,60);
    {
        P::Scope native(&targeted,P::NativeDraw,17,true);assert(native.span>=0);
        d.failCreate=true;
        assert(targeted.measureIndexedSubmit(42,0,[&]{++draws;return E_FAIL;})==E_FAIL);
        d.failCreate=false;
    }
    assert(draws==4&&!d.live);
    option("NORTHLIGHT_PROFILE_SHADER_PIXELS","1");
    P pixels(&d,clockNow);
    for(unsigned frame:{889u,1016u}){
        if(frame==1016)pixels.observeGameOcclusion();
        logs.clear();pixels.beginFrame(frame,true);
        pixels.shaderCensus()->observe(0x12,0x34,3,C::Skinned,60);
        int span;
        {
            P::Scope native(&pixels,P::NativeDraw,17,true);span=native.span;
            pixels.shaderCensus()->draw.route=C::Immediate;
            pixels.measureIndexedSubmit(42,0,[&]{++draws;return S_OK;});
        }
        pixels.shaderSubmitted(span,true);pixels.sceneBoundary();pixels.endFrame();pixels.poll();
        findLog(frame==889?"route=immediate samplesKnown=1 passingSamples=19":"route=immediate samplesKnown=0 passingSamples=0");
    }
    pixels.reset();assert(draws==6&&!d.live);option("NORTHLIGHT_PROFILE_SHADER_PIXELS","");
}
static void materialRoutesTest(IDirect3DDevice9& d){
    using C=NorthlightShaderDrawCensus;
    using P=NorthlightMaterialProfile;
    const auto observe=[](P& profile,uint64_t ps,unsigned known=3){
        profile.shaderCensus()->observe(0x12,ps,known,C::Skinned,3);
    };
    const auto emit=[&](P& profile,uint64_t ps,P::MaterialExit exit,unsigned known=3){
        observe(profile,ps,known);
        {P::MaterialAttempt attempt(&profile);attempt.result=exit;}
        profile.shaderSubmitted(-1,true);
    };
    const auto hasReport=[]{
        return std::any_of(logs.begin(),logs.end(),[](const auto& line){return line.find("SCENE_SHADER_MATERIAL ")==0;});
    };
    option("NORTHLIGHT_PROFILE_GAME_SCENE","");
    option("NORTHLIGHT_PROFILE_SHADER_PAIR","0000000000000012:0000000000000034");
    option("NORTHLIGHT_PROFILE_SHADER_MATERIAL","");
    {
        P disabled(&d,clockNow);
        logs.clear();disabled.beginFrame(127,true);
        emit(disabled,0x34,P::NormalRefused);
        disabled.endFrame();
        assert(!hasReport());
    }
    option("NORTHLIGHT_PROFILE_SHADER_MATERIAL","1");
    P profile(&d,clockNow);
    logs.clear();profile.beginFrame(126,false);
    {P::MaterialAttempt unsampled(&profile);}
    profile.endFrame();
    assert(!hasReport());
    logs.clear();profile.beginFrame(127,true);
    const auto before=d.creates;
    emit(profile,0x34,P::OutsideRange);
    emit(profile,0x34,P::NormalRefused);
    emit(profile,0x35,P::NormalRefused);
    emit(profile,0x34,P::SmallModel,1);
    observe(profile,0x34);
    {
        P::MaterialAttempt attempt(&profile);
        attempt.fusionGate(P::SharedDepth);
        attempt.result=P::DeferredCapture;
    }
    profile.shaderSubmitted(-1,true);
    observe(profile,0x34);
    {P::MaterialAttempt attempt(&profile);attempt.result=P::PlannedFused;}
    profile.materialSubmitFallback(2);
    profile.materialSubmitFallback(5);
    profile.shaderSubmitted(-1,true);
    assert(d.creates==before);
    profile.sceneBoundary();
    profile.endFrame();
    findLog("SCENE_SHADER_MATERIAL frame=127 vs=0000000000000012 ps=0000000000000034 targetCalls=4");
    findLog("admission=0 range=1 noContribution=0 smallModel=0 normalRefused=1 normalUnavailable=0 captureUnavailable=0 plannedFused=1 deferred=1 immediate=0");
    findLog("fusionDisabled=0 sharedDepth=1 drawState=0 planFailed=0 submitState=0 submitTarget=0 submitShader=1 submitRaster=0 submitBinding=0");

    logs.clear();profile.beginFrame(254,true);
    emit(profile,0x34,P::ImmediateCapture);
    profile.endFrame();
    findLog("SCENE_SHADER_MATERIAL frame=254 vs=0000000000000012 ps=0000000000000034 targetCalls=1");
    findLog("admission=0 range=0 noContribution=0 smallModel=0 normalRefused=0 normalUnavailable=0 captureUnavailable=0 plannedFused=0 deferred=0 immediate=1");
    profile.reset();
    assert(!d.live);
}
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
    {
        option("NORTHLIGHT_PROFILE_GAME_SCENE","");
        P budgeted(&d,[]{return nanos+=1000000u;});
        logs.clear();budgeted.beginFrame(127,true);
        for(unsigned i=0;i<8;++i){P::Scope draw(&budgeted,P::CaptureDraw,17,true);assert(draw.span<0);}
        budgeted.endFrame();budgeted.poll();
        findLog("attempted=8 measured=0 complete=0");
        budgeted.reset();assert(!d.live);
    }
    shaderCensusTest(d);
    materialRoutesTest(d);
    std::puts("MATERIAL_PROFILE_PASS disabled_zero_work exclusive_nested_cpu domains_modes nonblocking_gpu saturation coverage failure_reset bounded_shader_routes material_capture_outcomes");
}
