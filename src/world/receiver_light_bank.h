#pragma once
#include <algorithm>
#include <cmath>

namespace NorthlightUnlitReceiver {
// A lit shader may receive a room/group override instead of world lighting.
// Those native colours are already in the framebuffer; outdoor subtraction
// cannot recover them. Compare only RGB, never the packed neighbouring W lane.
inline bool lightingOverride(const float* native,const float* ambient,const float* direct,bool model=false){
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
        constexpr float colorStep=1.f/255.f;
        constexpr float playerAmbientBoost=1.6f;
        constexpr float playerAmbientStep=colorStep*playerAmbientBoost+1e-6f;
        const auto peak=[](const float* rgb){return *std::max_element(rgb,rgb+3);};
        // The player interpolates between half and full regional direct light.
        // On movement, the draw and the scene can use adjacent 8-bit colours.
        const float regionalDirect=peak(direct);
        const float playerDirect=regionalDirect>0?std::clamp(peak(rows[1])/regionalDirect,.5f,1.f):1.f;
        bool outdoorPlayer=true;
        for(unsigned i=0;i<3;++i)
            outdoorPlayer&=std::fabs(rows[0][i]-ambient[i]*playerAmbientBoost)<=playerAmbientStep&&
                           std::fabs(rows[1][i]-direct[i]*playerDirect)<=colorStep*(1.f+playerDirect);
        if(outdoorPlayer)return false;
        // Outdoor M2s can scale one light term without replacing its RGB tint.
        // Require the other term to be present and unchanged at byte precision.
        const unsigned scaled=differences[0]>differences[1]?0:1;
        const unsigned anchor=1-scaled;
        if(differences[anchor]<=colorStep&&peak(scene[anchor])>.02f&&
           peak(scene[scaled])>.02f&&peak(rows[scaled])>.02f){
            const float scale=peak(rows[scaled])/peak(scene[scaled]);
            const float tolerance=colorStep*(1.f+scale);
            if(std::fabs(rows[scaled][0]-scene[scaled][0]*scale)<=tolerance&&
               std::fabs(rows[scaled][1]-scene[scaled][1]*scale)<=tolerance&&
               std::fabs(rows[scaled][2]-scene[scaled][2]*scale)<=tolerance)return false;
        }
    }
    return true;
}
}
