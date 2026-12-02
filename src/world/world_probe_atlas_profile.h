#pragma once
#include <d3d9.h>
#include "probe_cascade.h"
#include <cstdlib>

// Optional device-thread diagnostic. Compare the packed texels that lighting can
// sample, including activation and blend timestamps. Ignore the driver's row padding.
class NorthlightProbeAtlasProfile {
public:
    static bool requested(){
        static const bool enabled=[]{
            const char* value=std::getenv("NORTHLIGHT_PROFILE_GI_CHANNELS");
            return value&&std::strcmp(value,"1")==0;
        }();
        return enabled;
    }

    void reset(){for(auto& channel:history_)std::vector<unsigned char>().swap(channel);}
    void accountMemory(NorthlightMemoryFootprint::Counter& cpu)const{
        for(const auto& channel:history_)cpu.vector(NorthlightMemoryFootprint::Probes,channel);
    }

    template<class Log> void record(unsigned channel,IDirect3DTexture9* texture,unsigned n,uint64_t written,
                                    const Log& log){
        const char* names[]={"sh-r","sh-g","sh-b","moments","keys","previous-sh","local-visibility"};
        auto& history=history_[channel];
        auto unavailable=[&]{history.clear();log(names[channel],false,false,written,0,0);};
        if(!texture){unavailable();return;}
        const bool local=channel==6;
        const auto visibility=NorthlightGI::LocalProbeVisibility::atlas(n,NorthlightGI::ProbeCascadeCount);
        const unsigned width=local?visibility.width:n*n*(channel==5?3:1);
        const unsigned halfHeight=n*(channel==3?6:1);
        const unsigned height=local?visibility.height:halfHeight*NorthlightGI::ProbeCascadeCount;
        const unsigned texel=local?8:16;
        const size_t rowBytes=size_t(width)*texel,size=rowBytes*height;
        const bool baseline=history.size()==size;
        try{history.resize(size);}catch(const std::bad_alloc&){unavailable();return;}
        D3DLOCKED_RECT lock{};
        if(FAILED(texture->LockRect(0,&lock,nullptr,D3DLOCK_READONLY))){unavailable();return;}
        uint64_t changed[2]{};
        for(unsigned y=0;y<height;++y){
            const auto* row=static_cast<const unsigned char*>(lock.pBits)+size_t(y)*lock.Pitch;
            auto* old=history.data()+size_t(y)*rowBytes;
            if(baseline){
                if(!std::memcmp(row,old,rowBytes))continue;
                for(unsigned x=0;x<width;++x){
                    const size_t offset=size_t(x)*texel;
                    if(std::memcmp(row+offset,old+offset,texel)){
                        const unsigned slot=(y/9)*visibility.columns+x/9;
                        const unsigned level=local?unsigned(slot>=n*n*n):unsigned(y>=halfHeight);
                        changed[level]+=texel;
                    }
                }
            }
            std::memcpy(old,row,rowBytes);
        }
        if(FAILED(texture->UnlockRect(0))){unavailable();return;}
        log(names[channel],true,baseline,written,changed[0],changed[1]);
    }
private:
    std::array<std::vector<unsigned char>,7> history_;
};
