#include <d3d9.h>
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
static std::vector<std::string> logs;
static void logf(const char* f,...){char b[2000];va_list a;va_start(a,f);vsnprintf(b,sizeof b,f,a);va_end(a);logs.emplace_back(b);}
#include "gpu_profile.h"
#include "d3d9_effect_timing.h"
HRESULT IDirect3DDevice9::CreateQuery(D3DQUERYTYPE t,IDirect3DQuery9** out){++creates;if(failCreate){*out=nullptr;return E_FAIL;}*out=new IDirect3DQuery9{this,t};++live;return S_OK;}
HRESULT IDirect3DQuery9::Issue(DWORD flags){++d->issues;if(d->failIssue)return E_FAIL;assert(flags==D3DISSUE_BEGIN||flags==D3DISSUE_END);if(type!=D3DQUERYTYPE_TIMESTAMPDISJOINT&&type!=D3DQUERYTYPE_OCCLUSION)assert(flags==D3DISSUE_END);ended=flags==D3DISSUE_END;if(type==D3DQUERYTYPE_TIMESTAMP){d->time+=1000;stamp=d->time;}return S_OK;}
HRESULT IDirect3DQuery9::GetData(void* out,DWORD size,DWORD flags){assert(flags==0);++d->reads;if(d->failRead)return E_FAIL;if(!ended||!d->ready)return S_FALSE;
    if(type==D3DQUERYTYPE_TIMESTAMPDISJOINT){assert(size==4);BOOL result=d->disjoint;std::memcpy(out,&result,4);}else if(type==D3DQUERYTYPE_OCCLUSION){assert(size==4);DWORD result=19;std::memcpy(out,&result,4);}else{assert(size==8);uint64_t result=type==D3DQUERYTYPE_TIMESTAMPFREQ?d->frequency:stamp;std::memcpy(out,&result,8);}return S_OK;}
unsigned IDirect3DQuery9::Release(){--d->live;delete this;return 0;}
static void findLog(const char* s){bool found=false;for(auto& l:logs)if(l.find(s)!=std::string::npos)found=true;assert(found);}
int main(){
    {
        using NorthlightD3D9Timing::Recorder;
        using NorthlightPerformance::Family;
        static uint64_t ns=0;
        const auto clock=[]()->uint64_t{return ns;};
        IDirect3DDevice9 device;
        {
            NorthlightGpuProfile passes(&device);
            Recorder monitor(&device,clock);
            {Recorder::Scope off(nullptr,"Overlay",&passes);passes.mark("AO");}
            assert(!device.issues&&!device.creates);
            {
                Recorder::Scope effects(&monitor,"EffectsFinish",&passes);
                assert(!passes.recording()&&!passes.timing());
                ns+=2000000;passes.mark("AO");
                ns+=3000000;passes.mark("WorldLightingGI");
                ns+=1000000;passes.mark("FogAtlasPrefix1");
                ns+=1000000;passes.mark("FogAtlasPrefix2");
                ns+=4000000;passes.mark("FogAtlasResolve","FogMarch",3);
                ns+=1000000;
            }
            const auto issues=device.issues;
            ns+=500000000;passes.mark("WorldLighting");
            assert(device.issues==issues);
            {Recorder::Scope hud(&monitor,"Overlay");ns+=2000000;}
            monitor.sample.effectsCpuMs=17;monitor.sample.effectsGpuMs=13;
            monitor.finish();
            auto& frame=monitor.sample;
            assert(device.reads==1&&logs.empty());
            assert(frame.effectFamilyTiming&&frame.familyCpuAvailable&&!frame.familyGpuAvailable);
            assert(frame.effectsCpuMs==17&&frame.effectsGpuMs==13);
            assert(frame.effectsCpuByFamilyMs[unsigned(Family::Gi)]==3);
            assert(frame.effectsCpuByFamilyMs[unsigned(Family::Fog)]==6);
            assert(frame.effectsCpuByFamilyMs[unsigned(Family::Settings)]==2);
            assert(frame.effectsCpuByFamilyMs[unsigned(Family::Other)]==1);
            assert(frame.details.find(Family::Fog,"Fog volume integration")->cpuMs==2);
            assert(frame.details.find(Family::Gi,"Directional lighting + GI (fused)")->gpuMs<0);
            frame={};device.ready=true;monitor.finish();
            assert(frame.familyGpuAvailable&&!frame.familyCpuAvailable&&logs.empty());
            assert(frame.effectsGpuByFamilyMs[unsigned(Family::Fog)]==3);
            assert(frame.effectsGpuByFamilyMs[unsigned(Family::Gi)]==1);
            assert(frame.effectsGpuByFamilyMs[unsigned(Family::Other)]==1);
            assert(frame.effectsGpuByFamilyMs[unsigned(Family::Settings)]==1);
            assert(frame.details.find(Family::Fog,"Fog volume integration")->gpuMs==2);
            assert(frame.effectsGpuByFamilyMs[unsigned(Family::AoBloom)]==1);
            assert(frame.effectsGpuByFamilyMs[unsigned(Family::Hdr)]<0);
            double total=0;for(double ms:frame.effectsGpuByFamilyMs)if(ms>=0)total+=ms;
            assert(total==7); // no aggregate, tail or native game gap
            ns+=1000000000;frame={};monitor.finish();assert(!frame.familyGpuAvailable);
            {Recorder::Scope effects(&monitor,"EffectsFinish",&passes);
                for(unsigned i=0;i<100;++i){ns+=1000000;passes.mark("AO");}}
            monitor.finish();
            assert(frame.effectsGpuPartial&&frame.effectsCpuByFamilyMs[unsigned(Family::AoBloom)]==100);
            assert(frame.details.find(Family::AoBloom,"Ambient occlusion")->gpuMs>0);
        }
        assert(!device.live);
        device.failCreate=true;
        {Recorder monitor(&device,clock);
            {Recorder::Scope scope(&monitor,"HDRInterface");ns+=2000000;}
            monitor.finish();assert(monitor.sample.familyCpuAvailable&&!monitor.sample.familyGpuAvailable);
            assert(monitor.sample.effectsCpuByFamilyMs[unsigned(Family::Hdr)]==2);
        }
        assert(logs.empty()&&!device.live);
    }
    {
        IDirect3DDevice9 test;
        NorthlightGpuProfile p(&test);
        p.watchSlowFrames(true);
        assert(p.beginFrame(9078,false)&&p.timing()&&!p.recording()&&!p.sampledFrame());
        p.mark("GI");p.endFrame();p.poll();assert(!test.reads);
        p.resolveSlowFrame(9078,false);p.poll();assert(!test.reads&&logs.empty());
        assert(p.beginFrame(9079,false));p.mark("GI");p.mark("Tideglass");p.endFrame();
        p.resolveSlowFrame(9080,true);p.poll();assert(!test.reads);
        p.resolveSlowFrame(9079,true);p.poll();assert(test.reads==1&&logs.empty());
        test.ready=true;p.poll();findLog("GPU slow effects frame=9079");findLog("Tideglass=1.000ms");
        logs.clear();
        for(unsigned f=9080;f<9092;++f){assert(p.beginFrame(f,false));p.endFrame();}
        assert(p.beginFrame(9092,true)&&p.recording());p.endFrame();p.resolveSlowFrame(9092,false);
        p.poll();assert(logs.size()==1);findLog("GPU profile frame=9092");
        p.watchSlowFrames(false);assert(!p.beginFrame(9093,false));
        logs.clear();p.reset();assert(!test.live);
    }
    {
        IDirect3DDevice9 test;NorthlightGpuProfile p(&test);
        p.setDetailClock([]()->uint64_t{static uint64_t stamp=0;return stamp+=6000000;});
        p.watchSlowFrames(true);assert(p.beginFrame(13370,false));
        p.beginDetail("HDRBloom");p.detailStep("Horizontal");
        assert(test.reads==1);test.ready=true;p.endDetail("Vertical");assert(test.reads==2);
        p.mark("HDRBloom");p.endFrame();p.poll();assert(test.reads==2&&logs.empty());
        p.resolveSlowFrame(13370,true);test.ready=false;p.poll();assert(logs.empty());
        test.ready=true;p.poll();findLog("GPU detail frame=13370 pass=HDRBloom");
        findLog("Horizontal0=1.000/6.000/0");findLog("Vertical1=1.000/6.000/1");
        findLog("cpuSubmitMs=12.000");logs.clear();
        assert(p.beginFrame(13371,false));
        p.beginLocalDetail();p.localPart("Setup");p.localPart("Lamps16");p.localPart("Resolve",true);
        p.beginFar(0);p.farStep(0,"Static");p.farStep(0,"Union",true);
        p.beginFar(1);p.farStep(1,"Reuse",true);
        p.beginDetail("PointShadow");
        p.detailStep("Selection");
        for(unsigned i=0;i<128;++i)p.detailCube("Cube",i,100+i,i+1,5000,2,false,400,280,"age-limit",3072,6000000);
        p.detailStep("FinishCubes");
        p.endDetail("Tail");p.endFrame();p.resolveSlowFrame(13371,true);p.poll();
        findLog("pass=LocalLights");findLog("Lamps161=1.000");findLog("pass=SunFar");findLog("pass=MoonFar");findLog("Union1=1.000");findLog("pass=PointShadow");findLog("folded=0");findLog("Tail130=1.000");
        findLog("GPU cube frame=13371 part=128 kind=Cube slot=127 source=00000000000000e3");
        findLog("replayDraws=128 casterTriangles=5000 staticRebuiltFaces=2 held=0 boundsValid=280 boundsTotal=400 decision=age-limit priorReplays=3072 priorTriangles=6000000");logs.clear();
        assert(p.beginFrame(13373,false));p.beginDetail("PointShadow");
        for(unsigned i=0;i<140;++i)p.detailStep("Cube");
        p.endDetail("Tail");p.endFrame();p.resolveSlowFrame(13373,true);p.poll();findLog("folded=1");logs.clear();
        assert(p.beginFrame(13372,false));p.beginDetail("HDRBloom");p.endFrame();
        p.resolveSlowFrame(13372,false);p.poll();assert(logs.empty());p.reset();assert(!test.live);
    }
    IDirect3DDevice9 d;
    {NorthlightGpuProfile p(&d);assert(!p.beginFrame(1)&&d.creates==0);assert(p.sampledFrame()==0);assert(p.beginFrame(120));assert(p.sampledFrame()==120);char label[]="AO";p.mark(label);label[0]='X';p.mark("worldComposite");p.endFrame();assert(p.sampledFrame()==0);unsigned before=d.reads;p.poll();assert(d.reads-before==1&&logs.empty());d.ready=true;p.poll();findLog("AO=1.000ms");findLog("worldComposite=1.000ms");findLog("total=3.000ms");assert(!p.beginFrame(120));
     assert(p.beginFrame(240));for(unsigned i=0;i<58;++i)p.mark("stage");p.endFrame();p.poll();findLog("marks_truncated=1"); /* Exceed the 56-mark effects cap. */
     assert(p.beginFrame(360));d.disjoint=true;p.endFrame();p.poll();findLog("discarded: disjoint");d.disjoint=false;
     assert(p.beginFrame(480));d.frequency=0;p.endFrame();p.poll();findLog("zero timestamp frequency");d.frequency=1000000;
     p.reset();assert(d.live==0);d.ready=false;
     for(unsigned i=1;i<=6;++i){assert(p.beginFrame(i*120));p.mark("pass");p.endFrame();}
     assert(!p.beginFrame(840));before=d.reads;p.poll();assert(d.reads-before==6);assert(d.live==6*(56+2+2)); /* 6 slots x (MaxMarks+2 stamps + frequency + disjoint) */d.ready=true;p.poll();assert(p.beginFrame(960));p.mark("recovered");p.endFrame();p.poll();findLog("recovered=1.000ms");
     p.reset();assert(d.live==0);d.failCreate=true;assert(!p.beginFrame(1080));findLog("query creation");auto count=d.creates;assert(!p.beginFrame(1200)&&d.creates==count);p.mark("ignored");p.endFrame();p.poll();assert(d.live==0);
     d.failCreate=false;p.reset();assert(p.beginFrame(120));d.failRead=true;p.endFrame();p.poll();assert(d.live==0);findLog("disjoint read");
     d.failRead=false;p.reset();d.failIssue=true;assert(!p.beginFrame(120));assert(d.live==0);findLog("disjoint begin");d.failIssue=false;
    }
    logs.clear();{
        NorthlightGpuProfile p(&d);
        assert(p.beginFrame(120));
        for(unsigned i=0;i<19;++i)p.mark("stage");
        p.mark("WorldCompositeMain","WorldComposite",1);
        p.endFrame();p.poll();
        findLog("WorldCompositeMain=1.000ms WorldComposite=1.000ms");
        logs.clear();
        assert(p.beginFrame(240));
        p.mark("FogAtlasResolve","FogMarch",1);
        p.mark("WorldCompositeMain");
        p.mark("WorldCompositeUnlit");
        const unsigned before=d.issues;
        p.mark("WorldCompositeRooms","WorldComposite",3);
        assert(d.issues==before+1);
        p.mark("MaterialDetail");p.endFrame();p.poll();
        findLog("total=6.000ms FogAtlasResolve=1.000ms FogMarch=1.000ms WorldCompositeMain=1.000ms WorldCompositeUnlit=1.000ms "
                "WorldCompositeRooms=1.000ms WorldComposite=3.000ms MaterialDetail=1.000ms tail=1.000ms");
        for(unsigned frame=360;frame<=960;frame+=120){
            logs.clear();assert(p.beginFrame(frame));p.mark("stage");p.endFrame();p.poll();
            assert(logs.size()==1&&logs.front().find("WorldComposite")==std::string::npos);
        }
    }
    logs.clear();{NorthlightGpuProfile p(&d);assert(p.beginFrame(120));for(unsigned i=0;i<38;++i)p.mark("stage");p.mark("AO");p.mark("AOBlurSetup");p.mark("AOBlur");p.mark("FogBlur");p.endFrame();p.poll();findLog("AOBlurSetup=1.000ms");findLog("AOBlur=1.000ms");findLog("FogBlur=1.000ms");findLog("total=43.000ms");for(const auto& line:logs)assert(line.find("marks_truncated")==std::string::npos);}
    logs.clear();{
     const unsigned before=d.creates;NorthlightGpuProfile p(&d,"GPU frame",2);
     assert(p.beginFrame(120));assert(d.creates-before==6);
     p.mark("GameScene");p.mark("Effects");p.endFrame();p.poll();
     findLog("GPU frame frame=120 total=3.000ms");findLog("GameScene=1.000ms");findLog("Effects=1.000ms");
     p.reset();assert(d.live==0);
     d.ready=false;for(unsigned i=1;i<=6;++i){assert(p.beginFrame(120*i));p.mark("GameScene");p.endFrame();}
     assert(!p.beginFrame(840)&&d.live==6*6);const unsigned reads=d.reads;p.poll();assert(d.reads-reads==6);
     d.ready=true;p.poll();assert(p.beginFrame(960));p.endFrame();p.poll();
    }
    {NorthlightGpuProfile p(&d);d.ready=true;logs.clear();
     p.setSubmissionClock([]()->uint64_t{static uint64_t stamp=0;return stamp+=100;});
     assert(p.beginFrame(120));p.mark("AO");p.endFrame();p.poll();
     findLog("EFFECT_SUBMISSION frame=120 pass=AO startNs=100 endNs=200");
     findLog("EFFECT_SUBMISSION frame=120 pass=tail startNs=200 endNs=300");}
    assert(d.live==0);NorthlightGpuProfile null(nullptr);assert(!null.beginFrame(120));null.poll();null.reset();
    std::puts("PASS sample cadence, copied labels, interval timings, bounded pending polls, ring saturation/recovery, mark cap, invalid samples, failure isolation and query release");
}
