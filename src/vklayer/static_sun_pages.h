#pragma once
#include "../core/effect_registers.h"
#include "../shadows/directional_shadow_pages.h"
#include <cstring>

namespace nlvk {
// The first four vertex rows hold the light transform. Map compact page
// indices to their original faces in the same upload, without an extra
// buffer, a second pass or a separate draw for every visible run.
struct SunPageDraw {
    static constexpr unsigned Rows=NorthlightEffectRegisters::Rows,Limit=(Rows-4)*8;
    static_assert(Limit<=4096); // two 12-bit page skips per exactly representable float
    float rows[Rows][4];
    uint32_t rowCount=4,faces=0;

    SunPageDraw(const float (&source)[4][4],uint32_t count,const NorthlightShadowBounds::DirectionalPages* pages)
        :faces(count){
        using namespace NorthlightShadowBounds;
        std::memcpy(rows,source,sizeof source);
        rows[3][3]=0; // zero shift selects the original stream
        if(!pages||pages->faces!=count||!count||pages->boxes.size()>Limit||
           !pages->shift||pages->shift>=31||pages->boxes.size()!=1+((count-1)>>pages->shift))return;
        // The shader subtracts the anchor before multiplying. Transpose the
        // three rows and reverse Z for the shared directional clip test.
        const NorthlightGI::Vec3 anchor{source[3][0],source[3][1],source[3][2]};
        const float matrix[]={
            source[0][0],source[1][0],-source[2][0],0,
            source[0][1],source[1][1],-source[2][1],0,
            source[0][2],source[1][2],-source[2][2],0,
            source[0][3],source[1][3],1.f-source[2][3],1};
        if(!affineLightMatrix(matrix))return;
        const unsigned length=1u<<pages->shift;
        unsigned kept=0,submitted=0,lastSkip=0;
        for(unsigned i=0;i<pages->boxes.size();++i){
            const auto& box=pages->boxes[i];
            if(box.bounded&&directionalClipRejectAffine(box.low-anchor,box.high-anchor,matrix))continue;
            auto& row=rows[4+kept/8];
            if(kept%8==0)std::fill_n(row,4,0.f);
            lastSkip=i-kept;
            row[(kept/2)%4]+=float(lastSkip<<((kept%2)*12));
            submitted+=std::min(length,count-(i<<pages->shift));
            ++kept;
        }
        faces=submitted;
        if(!lastSkip)return; // Empty, unchanged, or a single prefix.
        rowCount=4+(kept+7)/8;
        rows[3][3]=float(pages->shift);
    }
};
} // namespace nlvk
