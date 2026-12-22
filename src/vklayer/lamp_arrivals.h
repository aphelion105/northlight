#pragma once
// Lamps that turn into view. The lamp selection holds a limited number and prefers those in view, so a lamp behind the
// camera is often left out and would light up over FadeSeconds once a fast turn has brought it on screen.
#include "../lights/local_light_scissor.h"
#include "../lights/point_light_shadow.h"
#include <cstdint>
#include <vector>

namespace nlvk {
struct LampArrivals {
    std::vector<std::uint64_t> ids;   // lamps on screen now that were not in the last frame, for the selection's `immediate`
    void begin(const NorthlightLocalLightScissor::View& view){
        previous_=current_;hadView_=hasView_;
        current_=view;hasView_=view.valid;
        ids.clear();
    }
    void add(const NorthlightLocalLights::Light* lights,std::size_t count){
        if(!hadView_||!hasView_)return;
        for(std::size_t i=0;i<count;++i)
            if(NorthlightPointShadow::visible(lights[i],&current_)&&!NorthlightPointShadow::visible(lights[i],&previous_))ids.push_back(lights[i].sourceId);
    }
    void reset(){hasView_=hadView_=false;ids.clear();}
private:
    NorthlightLocalLightScissor::View current_{},previous_{};
    bool hasView_=false,hadView_=false;
};
}
