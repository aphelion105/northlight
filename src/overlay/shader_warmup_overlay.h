#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "imgui.h"

namespace NorthlightOverlay {
struct ShaderWarmupProgress { unsigned completed,total,failed=0; };

inline void drawShaderWarmup(const ShaderWarmupProgress& progress,float unit){
    const auto display=ImGui::GetIO().DisplaySize;
    const float width=std::min(display.x-24*unit,320*unit);
    if(width<190*unit)return;
    const float x=(display.x-width)*.5f,y=24*unit;
    auto* draw=ImGui::GetForegroundDrawList();
    const auto color=[](ImGuiCol style){return ImGui::GetColorU32(style);};
    const ImU32 accent=color(ImGuiCol_CheckMark);
    const float rounding=ImGui::GetStyle().FrameRounding;
    const ImVec2 min(x,y),max(x+width,y+68*unit);
    draw->AddRectFilled(min,max,color(ImGuiCol_PopupBg),rounding);
    draw->AddRect(min,max,color(ImGuiCol_Border),rounding);
    const bool ready=progress.completed==progress.total;
    const ImVec2 center(x+22*unit,y+24*unit);
    if(ready&&!progress.failed){
        // Use AddLine instead of AddPolyline/PathStroke: ReShade's ImGui 1.93+ table omits _AddPolyline.
        const ImVec2 check[]={{center.x-4*unit,center.y},{center.x-1*unit,center.y+3*unit},{center.x+5*unit,center.y-4*unit}};
        draw->AddLine(check[0],check[1],accent,2*unit);
        draw->AddLine(check[1],check[2],accent,2*unit);
    }else if(!ready){
        const float angle=float(std::fmod(ImGui::GetTime()*6.,6.28318530718));
        const float radius=7*unit;
        draw->AddCircle(center,radius,color(ImGuiCol_FrameBg),24,2*unit);
        constexpr int segments=18;
        ImVec2 prev(center.x+std::cos(angle)*radius,center.y+std::sin(angle)*radius);
        for(int i=1;i<=segments;++i){
            const float a=angle+4.4f*(float(i)/float(segments));
            const ImVec2 next(center.x+std::cos(a)*radius,center.y+std::sin(a)*radius);
            draw->AddLine(prev,next,accent,2*unit);
            prev=next;
        }
    }
    const float textY=center.y-ImGui::GetTextLineHeight()*.5f;
    draw->AddText(ImVec2(x+40*unit,textY),color(ImGuiCol_Text),ready?(progress.failed?"Shader warm-up incomplete":"Shaders ready"):"Preparing shaders");
    char count[32];
    std::snprintf(count,sizeof count,"%u / %u",progress.completed,progress.total);
    draw->AddText(ImVec2(max.x-16*unit-ImGui::CalcTextSize(count).x,textY),color(ImGuiCol_TextDisabled),count);
    const ImVec2 start(x+16*unit,y+44*unit),end(max.x-16*unit,y+51*unit);
    draw->AddRectFilled(start,end,color(ImGuiCol_FrameBg),3*unit);
    if(progress.completed){
        const float fraction=float(progress.completed)/float(progress.total);
        draw->AddRectFilled(start,ImVec2(start.x+(end.x-start.x)*fraction,end.y),accent,3*unit);
    }
}

} // namespace NorthlightOverlay
