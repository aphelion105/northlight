#pragma once
#include "probe_atlas_delta.h"
#include "probe_atlas_layout.h"
#include "probe_texture_upload.h"

namespace NorthlightProbeUpload {
inline unsigned planes(unsigned channel){
    return channel==3?6:channel==NorthlightGI::ProbeAtlasChannels?3:1;
}

// Select the same texels for managed locks, D3D11 boxes and Vulkan staging.
// The host proves the publication serial and owns the resources and fences.
struct Layer {
    const NorthlightGI::ProbeAtlasDelta::Atlas& entries;
    NorthlightProbeBlend::Mirror& blend;
    NorthlightProbeActivation& activation;

    unsigned publish(unsigned level,float now,const NorthlightGI::ProbeAtlasDelta* patch)const{
        if(patch&&patch->slots[level].empty())return 0;
        return blend.publish(entries,now,patch?&patch->slots[level]:nullptr);
    }
    void complete()const{blend.currentUploaded();blend.previousUploaded();}
    void pack(unsigned channel,void* bits,size_t pitch,unsigned n,float now,bool hasPrevious=true)const{
        if(channel==NorthlightGI::ProbeAtlasChannels)previous(bits,pitch,n,blend);
        else write(channel,bits,pitch,n,entries,blend,activation,now,hasPrevious,true);
    }
    // Coordinates include the layer offset. A sink consumes the four floats
    // immediately. No graphics API or readback is needed to compute them.
    template<class Put>
    void patch(unsigned channel,unsigned level,unsigned n,float now,
               const NorthlightGI::ProbeAtlasDelta& delta,Put put)const{
        const unsigned plane=n*n;
        for(unsigned i:delta.slots[level]){
            const unsigned x=i%n+(i/plane)*n,y=(i/n)%n;
            const auto& e=entries[i];
            if(channel<3){
                using NorthlightProbeTexels::coefficients;
                const auto sh=channel==0?coefficients<0>(e.probe):channel==1?coefficients<1>(e.probe):coefficients<2>(e.probe);
                put(x,y+level*n,sh.data());
            }else if(channel==3){
                const float start=blend.startKnownValid(i);
                for(unsigned axis=0;axis<6;++axis)
                    put(x,y+(level*6+axis)*n,moment(e,axis,start).data());
            }else if(channel==4){
                put(x,y+level*n,key(e,activation.updateKnownValid(i,e,now)).data());
            }else{
                const auto* prev=blend.previousKnownValid(i);
                for(unsigned c=0;c<3;++c)put(x+c*plane,y+level*n,prev+c*4);
            }
        }
    }
};

inline bool needsPatch(unsigned channel,const NorthlightGI::ProbeAtlasDelta& delta,bool current,bool previous){
    if(delta.empty())return false;
    if(channel<3)return current;
    if(channel==4)return delta.keys;
    if(channel==NorthlightGI::ProbeAtlasChannels)return previous;
    return true;
}
}
