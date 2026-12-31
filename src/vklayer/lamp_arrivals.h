#pragma once
// Lamps that turn into view. The lamp selection holds a limited number and prefers those in view, so a lamp behind the
// camera is often left out and would light up over FadeSeconds once a fast turn has brought it on screen.
// It may also get its slot only later in the turn, when the lamps that left the screen give theirs up.
#include "../lights/local_light_scissor.h"
#include "../lights/point_light_shadow.h"
#include <algorithm>
#include <cstdint>
#include <vector>

namespace nlvk {
struct LampArrivals {
    static constexpr float HoldSeconds=2.f;
    std::vector<std::uint64_t> ids;   // lamps that came on screen in the last HoldSeconds, for the selection's `raised`
    void begin(const NorthlightLocalLightScissor::View& view,float seconds){
        previous_=current_;hadView_=hasView_;
        current_=view;hasView_=view.valid;
        std::size_t kept=0;
        for(std::size_t i=0;i<ids.size();++i)if((ages_[i]+=seconds)<HoldSeconds){ids[kept]=ids[i];ages_[kept++]=ages_[i];}
        ids.resize(kept);ages_.resize(kept);
    }
    void add(const NorthlightLocalLights::Light* lights,std::size_t count,
             const std::vector<std::uint64_t>& wasHidden={},const std::vector<std::uint64_t>& hidden={}){
        if(!hadView_||!hasView_)return;
        for(std::size_t i=0;i<count;++i){
            const auto& lamp=lights[i];
            if(!NorthlightPointShadow::visible(lamp,&current_))continue;
            // The radius can stay on screen while a doorway reveals the lit surface.
            if(!NorthlightPointShadow::visible(lamp,&previous_)||
               (std::binary_search(wasHidden.begin(),wasHidden.end(),lamp.sourceId)&&
                !std::binary_search(hidden.begin(),hidden.end(),lamp.sourceId)))arrive(lamp.sourceId);
        }
    }
    void reset(){hasView_=hadView_=false;ids.clear();ages_.clear();}
private:
    void arrive(std::uint64_t id){
        const auto at=std::size_t(std::find(ids.begin(),ids.end(),id)-ids.begin());
        if(at<ids.size()){ages_[at]=0;return;}
        ages_.reserve(ids.size()+1);
        ids.push_back(id);ages_.push_back(0);
    }
    std::vector<float> ages_;
    NorthlightLocalLightScissor::View current_{},previous_{};
    bool hasView_=false,hadView_=false;
};
}
