#pragma once
// The Index belongs to one open settings session. No renderer, ImGui or file I/O.
#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <string>
#include <vector>

namespace NorthlightIndex {
enum class Page : unsigned {
    Overview, Pinned, Lighting, Shadows, ShadowRange, Materials, Spells,
    Atmosphere, Celestial, Water, Regional, Grading, Renderer, Performance, Diagnostics, Count
};
struct PageInfo {
    Page page;
    const char* title;
    const char* group;
    const char* quality;
    const char* aliases;
};
inline constexpr PageInfo Pages[]={
    {Page::Overview,"Overview","",nullptr,"presets quick toggles"},
    {Page::Pinned,"Pinned","",nullptr,"favourites favorites"},
    {Page::Lighting,"Lighting & AO","Effects","lighting","lighting shadows"},
    {Page::Shadows,"Shadows","Effects","shadows","lighting shadows"},
    {Page::ShadowRange,"Shadow range","Effects",nullptr,"lighting shadows"},
    {Page::Materials,"Materials","Effects","materials","materials parallax"},
    {Page::Spells,"Spells & names","Effects","spells",""},
    {Page::Atmosphere,"Weather","World","atmosphere","atmosphere weather"},
    {Page::Celestial,"Sun & moon","World",nullptr,"sky celestial"},
    {Page::Water,"Water","World",nullptr,"tideglass"},
    {Page::Regional,"Fog & haze","World","fog","atmosphere weather fog contrast regional appearance"},
    {Page::Grading,"Colour grading","World",nullptr,"color grading"},
    {Page::Renderer,"Renderer & HDR","System","rendering",""},
    {Page::Performance,"Performance","System",nullptr,"monitor"},
    {Page::Diagnostics,"Diagnostics","System","diagnostics",""}
};
using Mask=std::uint32_t;
inline constexpr Mask bit(Page page){return Mask{1}<<unsigned(page);}
inline constexpr Mask All=bit(Page::Count)-1;
inline constexpr const PageInfo& info(Page page){return Pages[unsigned(page)];}
static_assert(unsigned(Page::Count)<32 && std::size(Pages)==unsigned(Page::Count));
static_assert([]{
    for(unsigned i=0;i<std::size(Pages);++i)if(unsigned(Pages[i].page)!=i)return false;
    return true;
}(),"Page metadata must follow Index order exactly once");

struct Navigation {
    static constexpr Mask tools=bit(Page::Performance)|bit(Page::Diagnostics);
    Page page=Page::Overview;
    bool advanced=false;
    Mask supported=All,visible=All&~tools;
    std::vector<Page> back,forward;
    // IDs, never pointers into a replaceable settings snapshot.
    std::vector<std::string> pins;
    bool reveal=false;
    bool has(Page p)const{return (visible&bit(p))!=0;}
    void filter(Mask mask){
        supported=mask|bit(Page::Overview)|bit(Page::Pinned);
        visible=advanced?supported:supported&~tools;
        for(auto* stack:{&back,&forward})
            stack->erase(std::remove_if(stack->begin(),stack->end(),[&](Page p){return !has(p);}),stack->end());
        if(!has(page)){page=Page::Overview;reveal=true;}
    }
    void setAdvanced(bool value){
        advanced=value;
        filter(supported);
    }
    void visit(Page next){
        if(!has(next)||page==next)return;
        if(back.size()==32)back.erase(back.begin());
        back.push_back(page);forward.clear();page=next;reveal=true;
    }
    bool travel(bool previous){
        auto& from=previous?back:forward;
        auto& to=previous?forward:back;
        if(from.empty())return false;
        to.push_back(page);page=from.back();from.pop_back();reveal=true;return true;
    }
    bool pinned(const std::string& id)const{return std::find(pins.begin(),pins.end(),id)!=pins.end();}
    void togglePin(const std::string& id){
        auto it=std::find(pins.begin(),pins.end(),id);
        if(it==pins.end())pins.push_back(id);else pins.erase(it);
    }
};
}
