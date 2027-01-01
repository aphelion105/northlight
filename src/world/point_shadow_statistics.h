#pragma once
#include "shadow_counter_options.h"
#include "gpu_frame_timer.h"

// D3D9 exposes depth-passing samples and timestamps on hardware devices.
// VERTEXSTATS is for software vertex processing. Never label the CPU's
// submitted primitive count as hardware output.
class NorthlightPointStatistics {
    NorthlightGpuFrameTimer timer;
    IDirect3DQuery9* coverage=nullptr;
    unsigned long long serial=0,tick=0,triangles=0;
    bool pending=false,disabled=false;
    DWORD samples=0;
    bool haveSamples=false;
    bool start(IDirect3DDevice9* device){
        if(!NorthlightShadowCounters::enabled()||disabled)return false;
        if(pending){
            double unused=0;
            timer.poll(unused);
            if(!haveSamples){
                const auto hr=coverage->GetData(&samples,sizeof samples,0);
                if(FAILED(hr)){disabled=true;return false;}
                if(hr==S_FALSE)return false;
                haveSamples=true;
            }
            const auto time=timer.sample(serial);
            if(time.state==NorthlightGpuFrameTimer::SampleState::Pending)return false;
            logf("SHADOW_GPU backend=D3D9 pass=point tick=%llu samples=%lu submitted=%llu ms=%.5f timing=%s",
                 tick,samples,triangles,time.ms,NorthlightGpuFrameTimer::stateName(time.state));
            pending=haveSamples=false;
        }
        if((!coverage&&(FAILED(device->CreateQuery(D3DQUERYTYPE_OCCLUSION,&coverage))||!coverage))||
           FAILED(coverage->Issue(D3DISSUE_BEGIN))){
            disabled=true;
            logf("SHADOW_GPU backend=D3D9 coverage=unavailable");
            return false;
        }
        tick=GetTickCount64();
        timer.begin(++serial);
        return true;
    }
public:
    explicit NorthlightPointStatistics(IDirect3DDevice9* device):timer(device){}
    ~NorthlightPointStatistics(){reset();}
    void reset(){
        if(coverage){coverage->Release();coverage=nullptr;}
        timer.reset();pending=disabled=haveSamples=false;
    }
    struct Interval {
        NorthlightPointStatistics& owner;
        const uint64_t& submitted;
        const bool active;
        Interval(NorthlightPointStatistics& stats,IDirect3DDevice9* device,const uint64_t& count):
            owner(stats),submitted(count),active(owner.start(device)){}
        ~Interval(){
            if(!active)return;
            owner.timer.end();
            owner.pending=SUCCEEDED(owner.coverage->Issue(D3DISSUE_END));
            owner.triangles=submitted;
            owner.disabled=!owner.pending;
        }
    };
};
