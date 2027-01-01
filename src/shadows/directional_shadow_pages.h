#pragma once
#include "shadow_bounds.h"
#include <cstddef>
#include <cstring>
#include <memory>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace NorthlightShadowBounds {
// A depth arena has no model or material batches. Keep the original triangle
// order and bound consecutive power-of-two pages on the loading thread.
// The final page can be short. Its exact length travels with the bounds.
struct DirectionalPages {
    uint32_t faces=0,shift=0;
    std::vector<CasterBounds> boxes;

    static std::shared_ptr<const DirectionalPages> build(const NorthlightGI::WorldScene& scene,uint32_t limit){
        const auto count=scene.triangles.size();
        const auto* triangles=scene.triangles.data();
        const auto* vertices=scene.vertices.data();
        constexpr unsigned minShift=7;
        if(!limit||count<(1u<<minShift)||count>UINT32_MAX/3||!triangles||!vertices||
           scene.vertices.spooled()||scene.triangles.spooled())return {};
        try {
            auto result=std::make_shared<DirectionalPages>();
            result->faces=uint32_t(count);
            unsigned shift=minShift;
            while((uint64_t(limit)<<shift)<count)++shift;
            result->shift=shift;
            const uint32_t length=1u<<shift;
            result->boxes.resize((count+length-1)>>shift);
            const auto numVertices=scene.vertices.size();
            for(uint32_t first=0;first<count;first+=length){
                auto& box=result->boxes[first>>shift];
                const auto end=std::min(first+length,result->faces);
                VertexBounds bounds;
                for(uint32_t i=first;i<end;++i){
                    const auto& t=triangles[i];
                    for(auto index:{t.v0,t.v1,t.v2}){
                        if(index>=numVertices)return {};
                        bounds.add(vertices[index]);
                    }
                }
                box=bounds.finish();
            }
            return result;
        }catch(const std::bad_alloc&){return {};} // Optional. The full draw is still valid.
    }
private:
    struct VertexBounds {
#if defined(__SSE2__) || defined(_M_X64)
        __m128 low=_mm_set1_ps(INFINITY),high=_mm_set1_ps(-INFINITY),invalid=_mm_setzero_ps();
        void add(const NorthlightGI::WorldVertex& vertex){
            // The fourth lane is part of the normal and never enters the box.
            static_assert(offsetof(NorthlightGI::WorldVertex,position)==0&&sizeof(NorthlightGI::Vec3)==12);
            __m128 point;
            std::memcpy(&point,&vertex,sizeof point);
            low=_mm_min_ps(low,point);high=_mm_max_ps(high,point);
            // MINPS and MAXPS can lose a NaN on a later finite vertex.
            invalid=_mm_or_ps(invalid,_mm_cmpunord_ps(point,point));
        }
        CasterBounds finish()const{
            float a[4],b[4];_mm_storeu_ps(a,low);_mm_storeu_ps(b,high);
            CasterBounds box;
            box.add({a[0],a[1],a[2]},{b[0],b[1],b[2]});
            box.bounded&=(_mm_movemask_ps(invalid)&7)==0;
            return box;
        }
#else
        CasterBounds box;
        void add(const NorthlightGI::WorldVertex& vertex){box.add(vertex.position,vertex.position);}
        CasterBounds finish()const{return box;}
#endif
    };
};
} // namespace NorthlightShadowBounds
