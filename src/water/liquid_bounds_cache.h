#pragma once
#include "capture_buffer_metadata.h"
#include <cstdint>
#include <cstring>

// The liquid box includes only vertices referenced by this draw. Keep the
// exact result of the normal reader. A stamp over just the VB, or a box
// enclosing the entire declared range, cannot certify a liquid draw.
namespace NorthlightLiquidBounds {
class Cache {
    struct Key {
        uint64_t vb,ib,vertexRevision,indexRevision;
        UINT offset,stride,minimum,vertices,start,count;
        bool operator==(const Key& k)const{
            return vb==k.vb&&ib==k.ib&&vertexRevision==k.vertexRevision&&indexRevision==k.indexRevision&&
                offset==k.offset&&stride==k.stride&&minimum==k.minimum&&vertices==k.vertices&&start==k.start&&count==k.count;
        }
    };
    struct Entry {Key key;float bounds[6];};
    // Tile offsets and index starts advance together. Direct mapping can
    // evict the same pair on every frame even well below the 256-draw cap.
    Entry entries[64][4]{};
    uint8_t next[64]{};
public:
    template<class Mirror,class Draw,class Read>
    bool bounds(const Mirror& mirror,const Draw& draw,NorthlightCaptureMetadata::Read metadata,float* output,Read read){
        if(!metadata||!output||draw.data||draw.indices||!draw.count||draw.count>65536||
           !draw.indexCount||draw.indexCount>3*65536||!mirror.active()||!mirror.heldByThisThread())return read();
        const auto stream=mirror.streams[0];
        if(!stream.known||!stream.buffer||stream.stride<12||stream.stride>4096||
           !mirror.indicesKnown||!mirror.indices)return read();
        const auto first=int64_t(draw.base)+draw.first;
        if(first<0)return read();
        const auto begin=uint64_t(stream.offset)+uint64_t(first)*stream.stride;
        const auto size=uint64_t(draw.count-1)*stream.stride+12;
        if(begin+size>UINT(-1))return read();
        NorthlightCaptureMetadata::Request ranges[2]={{stream.buffer,false,begin,size},
            {mirror.indices,true,draw.indexFirst,draw.indexCount,true}};
        const auto stamp=[&]{
            NorthlightCaptureMetadata::Info current[2]{};
            metadata(ranges,current,2);
            return Key{current[0].identity,current[1].identity,current[0].revision,current[1].revision,
                UINT(begin),stream.stride,draw.first,draw.count,draw.indexFirst,draw.indexCount};
        };
        const auto key=stamp();
        if(!key.vb||!key.ib||!key.vertexRevision||!key.indexRevision)return read();
        const uint32_t h=uint32_t(key.vb*31+key.ib)+key.offset+key.start*17u;
        const unsigned set=(h*2654435761u)>>26;
        for(const auto& slot:entries[set]){
            if(slot.key==key){std::memcpy(output,slot.bounds,sizeof slot.bounds);return true;}
        }
        const auto before=mirror.mutations;
        if(!read())return false;
        if(mirror.active()&&mirror.mutations==before&&stamp()==key){
            auto& slot=entries[set][next[set]++&3];
            slot.key=key;
            std::memcpy(slot.bounds,output,sizeof slot.bounds);
        }
        return true;
    }
};
}
