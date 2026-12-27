#pragma once
// The client's round blob shadow decal (plan step 13): which draw action D3D9's filter would take, the content
// check on a 32x32 upload, and the fragment rewrite that fades it. Pure: no Vulkan, no D3D.
#include "actor_mask_spirv.h"
#include "../shadows/shadow_blob_model.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace nlvk::blob {
enum class Action {Draw,Skip,Faint};

// D3D9's effective strength: BlobShadows ? BlobShadowStrength : 0.
inline unsigned effectiveStrength(bool blobShadows,unsigned strength){return blobShadows?std::min(strength,100u):0u;}

// D3D9's blobFilterActive (src/proxy/renderer.cpp:2108): `!BlobShadows`, or Northlight's terrain shadow is
// active with ActorShadows on. False with Effects=0 or the Shadows family off, where the settings sit at their off-defaults.
inline bool filterActive(bool familyOn,bool blobShadows,bool terrainShadowActive,bool actorShadows){
    return familyOn&&(!blobShadows||(terrainShadowActive&&actorShadows));
}

// Strength 0, or a faint request on a pipeline that is not a modulate blend, hides the draw; 1..99 fades; 100 and an
// inactive filter leave it alone (shadow_blob_filter.h:130-133).
inline Action action(unsigned strength,bool blendIsModulate,bool active){
    if(!active||strength>=100)return Action::Draw;
    if(strength==0||!blendIsModulate)return Action::Skip;
    return Action::Faint;
}

// ADD with DST_COLOR*ZERO or ZERO*SRC_COLOR (Vulkan factor values: ZERO 0, SRC_COLOR 2, DST_COLOR 4; op ADD 0).
inline bool modulateBlend(bool enabled,unsigned op,unsigned source,unsigned destination){
    return enabled&&op==0&&((source==4&&destination==0)||(source==0&&destination==2));
}

// VkFormat values the decal can arrive in (decisions log, task 7.1): BC1 RGB/RGBA, BC2, BC3, B8G8R8A8, R8G8B8A8.
constexpr unsigned FormatR8G8B8A8=37,FormatB8G8R8A8=44,FormatBc1Rgb=131,FormatBc1Rgba=133,FormatBc2=135,FormatBc3=137;
inline bool isCandidateFormat(unsigned format){
    return format==FormatR8G8B8A8||format==FormatB8G8R8A8||(format>=FormatBc1Rgb&&format<=FormatBc3+1);
}
// Bytes of the full 32x32 level 0, 0 for a format not handled.
inline size_t levelBytes(unsigned format){
    if(format==FormatR8G8B8A8||format==FormatB8G8R8A8)return 32u*32u*4u;
    if(format>=FormatBc1Rgb&&format<=FormatBc1Rgba+1)return 8u*8u*8u;
    if(format==FormatBc2||format==FormatBc2+1||format==FormatBc3||format==FormatBc3+1)return 8u*8u*16u;
    return 0;
}

namespace detail {
inline void rgb565(unsigned v,uint8_t out[3]){
    const unsigned r=v>>11&31,g=v>>5&63,b=v&31;
    out[0]=uint8_t(r<<3|r>>2);out[1]=uint8_t(g<<2|g>>4);out[2]=uint8_t(b<<3|b>>2);
}
// One BC1 colour block into 16 RGBA texels. `punch` enables the 3-colour transparent mode (BC1 only).
inline void colourBlock(const uint8_t* b,bool punch,uint8_t out[16][4]){
    const unsigned c0=b[0]|b[1]<<8,c1=b[2]|b[3]<<8;
    uint8_t p[4][4]{};
    rgb565(c0,p[0]);rgb565(c1,p[1]);p[0][3]=p[1][3]=255;
    const bool four=!punch||c0>c1;
    for(int c=0;c<3;++c){
        if(four){p[2][c]=uint8_t((2*p[0][c]+p[1][c])/3);p[3][c]=uint8_t((p[0][c]+2*p[1][c])/3);}
        else{p[2][c]=uint8_t((p[0][c]+p[1][c])/2);p[3][c]=0;}
    }
    p[2][3]=255;p[3][3]=four?255:0;
    const uint32_t indices=b[4]|b[5]<<8|b[6]<<16|uint32_t(b[7])<<24;
    for(int i=0;i<16;++i)std::memcpy(out[i],p[indices>>(2*i)&3],4);
}
}

// Decodes a full 32x32 level 0 to R,G,B,A bytes. The block-compressed data carries no colour for a transparent texel
// (BC1 decodes it black), where the reference holds 255, so a texel of alpha 0 reads as colour 255 first.
inline bool decode(unsigned format,const uint8_t* data,size_t bytes,std::vector<uint8_t>& rgba){
    if(!levelBytes(format)||bytes<levelBytes(format))return false;
    rgba.assign(32u*32u*4u,0);
    if(format==FormatR8G8B8A8||format==FormatB8G8R8A8){
        std::memcpy(rgba.data(),data,rgba.size());
        if(format==FormatB8G8R8A8)for(size_t i=0;i<rgba.size();i+=4)std::swap(rgba[i],rgba[i+2]);
        return true;
    }
    const bool bc1=format<=FormatBc1Rgba+1;
    const size_t stride=bc1?8:16;
    for(unsigned by=0;by<8;++by)for(unsigned bx=0;bx<8;++bx){
        const uint8_t* block=data+(by*8+bx)*stride;
        uint8_t texel[16][4];
        detail::colourBlock(bc1?block:block+8,bc1,texel);
        if(!bc1&&(format==FormatBc2||format==FormatBc2+1)){
            for(int i=0;i<16;++i){const unsigned a=block[i/2]>>(i%2*4)&15;texel[i][3]=uint8_t(a*17);}
        }else if(!bc1){
            const unsigned a0=block[0],a1=block[1];
            uint8_t palette[8]{uint8_t(a0),uint8_t(a1)};
            if(a0>a1)for(int k=1;k<7;++k)palette[k+1]=uint8_t(((7-k)*a0+k*a1)/7);
            else{for(int k=1;k<5;++k)palette[k+1]=uint8_t(((5-k)*a0+k*a1)/5);palette[6]=0;palette[7]=255;}
            uint64_t bits=0;for(int i=0;i<6;++i)bits|=uint64_t(block[2+i])<<(8*i);
            for(int i=0;i<16;++i)texel[i][3]=palette[bits>>(3*i)&7];
        }
        for(unsigned i=0;i<16;++i){
            uint8_t* out=&rgba[((by*4+i/4)*32+bx*4+i%4)*4];
            std::memcpy(out,texel[i],4);
            if(!out[3])out[0]=out[1]=out[2]=255;
        }
    }
    return true;
}

// Is a 32x32 level-0 upload the blob decal.
inline bool isBlob(unsigned format,const uint8_t* data,size_t bytes){
    static const auto reference=NorthlightShadowBlobModel::referencePixels();
    std::vector<uint8_t> rgba;
    return decode(format,data,bytes,rgba)&&NorthlightShadowBlobModel::matches(rgba.data(),reference.data(),rgba.size());
}

// Why `fade` would refuse a module ("ok" when it would not): for the log.
inline const char* fadeWhy(const actor_spirv::Module& m){
    using namespace actor_spirv;
    constexpr uint32_t TypeFloat=22,TypeVector=23;
    if(!m.valid)return "invalid";
    if(!m.entry(4))return "not-fragment";
    const auto* output=m.find(Variable,4,[&](const auto* op){return op[3]==Output&&m.decorated(op[2],Location,0);});
    if(!output)return "no-output-0";
    const auto* pointer=m.definition(TypePointer,output[1],4);
    const auto* vec=pointer?m.definition(TypeVector,pointer[3],4):nullptr;
    const auto* scalar=vec?m.definition(TypeFloat,vec[2],3):nullptr;
    if(!vec||vec[3]!=4||!scalar||scalar[2]!=32)return "not-vec4-float";
    unsigned stores=0;
    for(const auto* op:m.instructions){
        const auto kind=opcode(op);
        if(kind==Store&&length(op)>=3&&op[1]==output[2])++stores;
        else if(kind==AccessChain&&length(op)>=4&&op[3]==output[2])return "access-chain";
    }
    if(!stores)return "no-store";
    return "ok";
}

// The fade: a fragment shader whose single colour output is c*s+(1-s) in rgb and unchanged in alpha. Under the decal's
// modulate blend that is D3D9's faint texture, grey' = 255 - strength*(255-grey)/100 (shadow_blob_model.h). Fails
// closed (empty) unless the module has one vec4 float output at location 0, stored at least once and never indexed;
// every store is rewritten (the client's decal shader stores on several paths).
inline std::vector<uint32_t> fade(const actor_spirv::Module& m,unsigned strength){
    using namespace actor_spirv;
    constexpr uint32_t TypeFloat=22,TypeVector=23,ConstantComposite=44,FAdd=129,FMul=133;
    if(!m.valid||!m.entry(4)||strength==0||strength>=100)return {};
    const auto* output=m.find(Variable,4,[&](const auto* op){return op[3]==Output&&m.decorated(op[2],Location,0);});
    if(!output)return {};
    const auto* pointer=m.definition(TypePointer,output[1],4);
    const auto* vec=pointer?m.definition(TypeVector,pointer[3],4):nullptr;
    const auto* scalar=vec?m.definition(TypeFloat,vec[2],3):nullptr;
    if(!vec||vec[3]!=4||!scalar||scalar[2]!=32)return {};
    const uint32_t variable=output[2],vector=vec[1],floating=scalar[1];
    std::vector<const uint32_t*> stores;
    for(const auto* op:m.instructions){
        const auto kind=opcode(op);
        if(kind==Store&&length(op)>=3&&op[1]==variable)stores.push_back(op);
        else if(kind==AccessChain&&length(op)>=4&&op[3]==variable)return {};
    }
    const auto* firstFunction=m.find(Function,5,[](const auto*){return true;});
    if(stores.empty()||!firstFunction||stores.front()<firstFunction)return {};

    const auto bits=[](float v){uint32_t b;std::memcpy(&b,&v,4);return b;};
    const float s=float(strength)/100.f;
    uint32_t next=m.code[3];
    const uint32_t cs=next++,c1=next++,c0=next++,cr=next++,k=next++,o=next++;
    std::vector<uint32_t> globals;
    const auto emit=[&](std::vector<uint32_t>& out,uint32_t op,std::initializer_list<uint32_t> args){
        out.push_back((uint32_t(args.size()+1)<<16)|op);out.insert(out.end(),args);
    };
    emit(globals,Constant,{floating,cs,bits(s)});
    emit(globals,Constant,{floating,c1,bits(1.f)});
    emit(globals,Constant,{floating,c0,bits(0.f)});
    emit(globals,Constant,{floating,cr,bits(1.f-s)});
    emit(globals,ConstantComposite,{vector,k,cs,cs,cs,c1});
    emit(globals,ConstantComposite,{vector,o,cr,cr,cr,c0});
    std::vector<uint32_t> code(m.code,m.code+m.words);
    for(size_t i=stores.size();i-->0;){   // last first, so the earlier offsets hold
        const uint32_t* store=stores[i];
        const uint32_t product=next++,sum=next++;
        std::vector<uint32_t> body;
        emit(body,FMul,{vector,product,store[2],k});
        emit(body,FAdd,{vector,sum,product,o});
        code[size_t(store-m.code)+2]=sum;
        code.insert(code.begin()+(store-m.code),body.begin(),body.end());
    }
    code.insert(code.begin()+(firstFunction-m.code),globals.begin(),globals.end());
    code[3]=next;
    return code;
}
}
