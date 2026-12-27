#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>

namespace NorthlightUnlitReceiver {
// The client multiplies by a reciprocal and folds sunlight into the M2
// rows. A one-byte difference from the decoded sky can round up.
inline constexpr float ModelColorStep=1.f/255.f,ModelRoundoff=1e-6f;
inline float lightPeak(const float* rgb){return *std::max_element(rgb,rgb+3);}
inline bool scaledOutdoorTerm(const float* native,const float* scene){
    const float a=lightPeak(native),b=lightPeak(scene);
    if(!(a>.02f&&b>.02f))return false;
    const float scale=a/b;
    const float tolerance=ModelColorStep*(1.f+scale)+ModelRoundoff;
    return std::fabs(native[0]-scene[0]*scale)<=tolerance&&
           std::fabs(native[1]-scene[1]*scale)<=tolerance&&
           std::fabs(native[2]-scene[2]*scale)<=tolerance;
}
// A weather change can replace the outdoor palette before all M2 draws
// refresh their cached light. Only compare with an observed outdoor bank.
// Never carry per-object classifications or defer the actual sky update.
struct OutdoorLightHistory {
    struct Bank {float ambient[3]{},direct[3]{};unsigned seen=0;};
    Bank current{},previous{};
    char map[64]{};
    bool valid=false,recent=false;
    static constexpr unsigned HoldMs=100;
    void update(const char* scene,const float* ambient,const float* direct,unsigned now){
        if(!scene||!*scene||std::strlen(scene)>=sizeof map){valid=recent=false;return;}
        if(!valid||std::strcmp(scene,map)){
            std::copy_n(scene,std::strlen(scene)+1,map);
            valid=recent=false;
        }else if(now-current.seen>HoldMs)valid=recent=false;
        if(valid&&(!std::equal(ambient,ambient+3,current.ambient)||!std::equal(direct,direct+3,current.direct))){
            previous=current;recent=true;
        }
        std::copy_n(ambient,3,current.ambient);
        std::copy_n(direct,3,current.direct);
        current.seen=now;valid=true;
        recent=recent&&now-previous.seen<=HoldMs;
    }
    bool matchesModel(const float* native,const float* ambient,const float* direct)const{
        // The direct term may already be current while ambient still lags.
        // Require a byte-accurate ambient anchor even for unscaled models.
        if(!recent||lightPeak(previous.ambient)<=.02f||
           !std::equal(ambient,ambient+3,current.ambient)||!std::equal(direct,direct+3,current.direct))return false;
        for(unsigned i=0;i<3;++i)
            if(std::fabs(native[4+i]-previous.ambient[i])>ModelColorStep+ModelRoundoff)return false;
        return scaledOutdoorTerm(native,previous.direct)||scaledOutdoorTerm(native,current.direct);
    }
};
// A lit shader may receive a room/group override instead of world lighting.
// Those native colours are already in the framebuffer; outdoor subtraction
// cannot recover them. Compare only RGB, never the packed neighbouring W lane.
inline bool lightingOverride(const float* native,const float* ambient,const float* direct,bool model=false,
                             const OutdoorLightHistory* history=nullptr){
    // M2 uses c10=direct,c11=ambient; WMO uses the opposite order.
    const float* rows[]={native+4*unsigned(model),native+4*unsigned(!model)};
    const float* scene[]={ambient,direct};
    float differences[2]={};
    for(unsigned row=0;row<2;++row)for(unsigned i=0;i<3;++i){
        const float a=rows[row][i],b=scene[row][i];
        if(!std::isfinite(a)||!std::isfinite(b)||a<0||a>8||b<0||b>8)return false;
        differences[row]=std::max(differences[row],std::fabs(a-b));
    }
    if(std::max(differences[0],differences[1])<=.02f)return false;
    if(model){
        constexpr float playerAmbientBoost=1.6f;
        constexpr float playerAmbientStep=ModelColorStep*playerAmbientBoost+ModelRoundoff;
        // The player interpolates between half and full regional direct light.
        // On movement, the draw and the scene can use adjacent 8-bit colours.
        const float regionalDirect=lightPeak(direct);
        const float playerDirect=regionalDirect>0?std::clamp(lightPeak(rows[1])/regionalDirect,.5f,1.f):1.f;
        bool outdoorPlayer=true;
        for(unsigned i=0;i<3;++i)
            outdoorPlayer&=std::fabs(rows[0][i]-ambient[i]*playerAmbientBoost)<=playerAmbientStep&&
                           std::fabs(rows[1][i]-direct[i]*playerDirect)<=ModelColorStep*(1.f+playerDirect)+ModelRoundoff;
        if(outdoorPlayer)return false;
        // Outdoor M2s can scale one light term without replacing its RGB tint.
        // Require the other term to be present and unchanged at byte precision.
        const unsigned scaled=differences[0]>differences[1]?0:1;
        const unsigned anchor=1-scaled;
        if(differences[anchor]<=ModelColorStep+ModelRoundoff&&lightPeak(scene[anchor])>.02f&&
           scaledOutdoorTerm(rows[scaled],scene[scaled]))return false;
        if(history&&history->matchesModel(native,ambient,direct))return false;
    }
    return true;
}
constexpr unsigned long Bit=0x40;
constexpr unsigned long PrelitBit=0x20;
constexpr unsigned long AuthoredBit=0x10;
// Existing stencil bits encode the part of a room bank that probes may
// attenuate. Round down when the directional and ambient colours differ.
inline constexpr unsigned RoomAmbientQuarter=4;
inline constexpr unsigned RoomSharedTint=5;
inline constexpr unsigned long RoomRef[]={AuthoredBit,AuthoredBit|PrelitBit,AuthoredBit|Bit,PrelitBit,
                                         AuthoredBit|PrelitBit|Bit,PrelitBit|Bit};
// Preserve some of the baked room light when the probes measure no bounce.
// Vertex colors can include authored fixtures that the probes cannot replace.
inline constexpr float RoomAmbientShare[]={0.f,1.f/3.f,2.f/3.f,.8f,.25f,.8f};
inline constexpr unsigned RoomLevelCount=sizeof(RoomRef)/sizeof(RoomRef[0]);
// Only explicitly unprotected rigid props admit a mixed bank. A verified
// lightmap tint can instead follow the room's own retention (see below).
inline constexpr bool modelRoomProbeOcclusion(bool menuScene,unsigned family,bool skinned,bool preserveRigidRoomLight){
    return !menuScene&&family==3&&!skinned&&!preserveRigidRoomLight;
}
inline constexpr unsigned receiverMaskKind(bool prelit,bool authored,unsigned roomLevel){
    return prelit||(authored&&roomLevel==3)?4u:authored?5u+roomLevel:3u;
}
inline unsigned long roomStencilMask(unsigned levels,bool unlit=false){
    unsigned long mask=unlit?Bit:0;
    for(unsigned level=0;level<RoomLevelCount;++level)if(levels&(1u<<level))mask|=RoomRef[level];
    return mask;
}
// A WMO with its own light bank has no regional sun component to protect.
inline constexpr unsigned authoredLevel(bool roomWmo){return roomWmo?RoomSharedTint:0;}
inline constexpr float retainedFill(unsigned percent){return float(percent)*.01f;}
inline constexpr float removableFill(unsigned percent){return 1.f-retainedFill(percent);}
// WorldPrelitComposite c81 must use the same level as the stencil reference.
inline unsigned long roomComposite(unsigned level,bool daylight,float (&row)[4],unsigned retention=20){
    const float share=RoomAmbientShare[level];
    row[0]=daylight?1.f:0.f;
    row[1]=level==RoomSharedTint?retainedFill(retention):1.f-share;
    row[2]=share<.5f||level==RoomSharedTint?1.f:0.f;
    row[3]=level==RoomSharedTint?1.f:0.f;
    return RoomRef[level];
}
inline unsigned roomAmbientLevel(const float* bank){
    const float ambient=bank[4]+bank[5]+bank[6];
    if(ambient==0)return 0;
    const float direct=bank[0]+bank[1]+bank[2];
    if(direct>0){
        // The indoor M2 bank can split one authored room tint across its
        // directional and omnidirectional terms. Both belong to the baked
        // receiver. Keep a small share of the native tint so dark probes
        // cannot erase the material's shape in rooms with no measured bounce.
        const float scale=ambient/direct;
        constexpr float colorStep=1.f/255.f;
        if(std::fabs(bank[4]-scale*bank[0])<=colorStep&&
           std::fabs(bank[5]-scale*bank[1])<=colorStep&&
           std::fabs(bank[6]-scale*bank[2])<=colorStep)return RoomSharedTint;
    }
    unsigned level=3;
    bool quarter=true;
    for(unsigned c=0;c<3;++c){
        const float direct=bank[c],ambient=bank[4+c];
        if(direct>0){
            const unsigned channel=ambient>=2*direct?2u:2*ambient>=direct?1u:0u;
            level=std::min(level,channel);
            quarter&=3*ambient>=direct;
        }
    }
    return !level&&quarter?RoomAmbientQuarter:level;
}
// CMapStaticEntity::AdjustLightmap splits a room colour into directional
// and ambient rows. The directional floor is 112 for WMO props and 168 for
// sampled entities. Brighter tints cap ambient at 96. Require both the tint
// and that normalization, so interpolated actor colours keep their own fill.
inline unsigned modelRoomLevel(const float* bank,unsigned level,bool allowMixed){
    if(allowMixed)return level;
    if(level!=RoomSharedTint)return 0;
    const float direct=lightPeak(bank),ambient=lightPeak(bank+4);
    constexpr float step=ModelColorStep+ModelRoundoff;
    if(ambient>96*ModelColorStep+step||direct<112*ModelColorStep-step||direct>1.f+ModelRoundoff)return 0;
    return ambient>=96*ModelColorStep-step||std::fabs(direct-112*ModelColorStep)<=step||
           std::fabs(direct-168*ModelColorStep)<=step?RoomSharedTint:0;
}
// A moving entity can interpolate ambient independently of the regional sun.
// Prove the same sun in view space and a matching native direct colour before
// treating that draw as an outdoor receiver. c12 points away from the light.
inline bool modelUsesRegionalSun(const float* bank,const float* direction,const float* inverseView,
                                 const float* sun,const float* direct){
    const float peak=lightPeak(direct);
    if(!(peak>.02f))return false;
    const float scale=lightPeak(bank)/peak;
    if(!(scale>=.5f-ModelRoundoff&&scale<=1.f+ModelRoundoff))return false;
    const float length2=direction[0]*direction[0]+direction[1]*direction[1]+direction[2]*direction[2];
    if(!(std::fabs(length2-1.f)<=.001f))return false;
    for(unsigned i=0;i<3;++i){
        const float* row=inverseView+4*i;
        const float expected=row[0]*sun[0]+row[1]*sun[1]+row[2]*sun[2];
        if(!(std::fabs(expected+direction[i])<=.001f&&std::fabs(bank[i]-direct[i]*scale)<=ModelRoundoff))return false;
    }
    return true;
}
// M2 c10/c11 carry direct and ambient respectively. A negative result is an
// outdoor draw, zero preserves the native fill, and positive levels select
// the same room contribution across all rendering backends.
inline int modelRoomReceiver(const float* bank,const float* ambient,const float* direct,bool menu,bool skinned,
                             bool preserveRigidRoomLight,const OutdoorLightHistory* history=nullptr,
                             const float* direction=nullptr,const float* inverseView=nullptr,const float* sun=nullptr){
    if(!lightingOverride(bank,ambient,direct,true,menu?nullptr:history))return -1;
    if(menu)return 0;
    if(direction&&inverseView&&sun&&modelUsesRegionalSun(bank,direction,inverseView,sun,direct))return -1;
    const bool allowMixed=modelRoomProbeOcclusion(false,3,skinned,preserveRigidRoomLight);
    return int(modelRoomLevel(bank,roomAmbientLevel(bank),allowMixed));
}
}
