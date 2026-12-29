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
    Overview, Lighting, Atmosphere, Water, Grading, Renderer, Performance, Diagnostics, Count
};
struct PageInfo {
    Page page;
    const char* title;
    const char* group;
    const char* quality;
    const char* aliases;
    const char* description;
};
inline constexpr PageInfo Pages[]={
    {Page::Overview,"Overview","",nullptr,"presets quick toggles pinned favourites favorites",
        "Quality and appearance presets, quick toggles and pinned settings."},
    {Page::Lighting,"Light & shadows","Scene","lighting","lighting shadows ambient occlusion",
        "Global illumination, ambient occlusion, directional and local light shadows."},
    {Page::Atmosphere,"Sky & weather","Scene","atmosphere","sky celestial weather atmosphere fog regional appearance",
        "Sky style, clouds, weather, fog, haze and regional atmosphere."},
    {Page::Water,"Surfaces & water","Scene","materials","materials water tideglass",
        "Tideglass water, reflections, puddles, heat shimmer and material detail."},
    {Page::Grading,"Colour & effects","Scene","spells","color grading spells names",
        "Tone curves, colour ranges, spell protection and unit name masking."},
    {Page::Renderer,"Display & engine","System","rendering","renderer HDR performance",
        "Graphics backend, HDR display output, draw distance and engine threading."},
    {Page::Performance,"Performance","System",nullptr,"monitor",
        "Live frame times, hardware telemetry and per-family effect cost."},
    {Page::Diagnostics,"Diagnostics","System","diagnostics","",
        "Diagnostic captures, logging and renderer debugging tools."}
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
    Mask supported=All,basic=All,visible=All&~tools;
    std::vector<Page> back,forward;
    // IDs, never pointers into a replaceable settings snapshot.
    std::vector<std::string> pins;
    bool reveal=false;
    bool has(Page p)const{return (visible&bit(p))!=0;}
    void filter(Mask mask,Mask basicMask=All){
        supported=mask|bit(Page::Overview);
        basic=basicMask|bit(Page::Overview);
        visible=advanced?supported:supported&basic&~tools;
        for(auto* stack:{&back,&forward})
            stack->erase(std::remove_if(stack->begin(),stack->end(),[&](Page p){return !has(p);}),stack->end());
        if(!has(page)){page=Page::Overview;reveal=true;}
    }
    void setAdvanced(bool value){
        advanced=value;
        filter(supported,basic);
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
