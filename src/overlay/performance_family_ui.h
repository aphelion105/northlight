#pragma once
#include "performance_monitor.h"
#include "imgui.h"

namespace NorthlightPerformance {
// Shared by the settings panel and the D3D11 ReShade adapter.
inline void drawFamilyPanel(FamilyPanel& panel,const Frame& frame,bool fresh=true){
    if(!frame.effectFamilyTiming)return;
    panel.observe(frame,fresh);
    bool show=false;
    if(ImGui::BeginTable("monitor-family-header",2,ImGuiTableFlags_SizingStretchProp)){
        ImGui::TableSetupColumn("header",ImGuiTableColumnFlags_WidthStretch);
        const float width=ImGui::CalcTextSize("Reset").x+2*ImGui::GetStyle().FramePadding.x;
        ImGui::TableSetupColumn("reset",ImGuiTableColumnFlags_WidthFixed,width);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        show=ImGui::CollapsingHeader("Cost by family",ImGuiTreeNodeFlags_DefaultOpen);
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))ImGui::SetTooltip("Show or hide GPU and CPU timing breakdown grouped by effect family.");
        ImGui::TableSetColumnIndex(1);
        ImGui::BeginDisabled(!panel.hasMax);
        if(ImGui::Button("Reset##family-max"))panel.reset();
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered())ImGui::SetTooltip("Reset GPU and CPU maxima for all families and passes.");
        ImGui::EndTable();
    }
    if(!show)return;
    ImGui::TextDisabled("Expand a family to see its measured passes.");
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Repeated passes are summed. Fused effects share one measurement.\nGPU queries can complete several frames later. n/a means no measurement.");
    if(frame.details.partial||panel.peaks.partial||frame.effectsGpuPartial)
        ImGui::TextWrapped("Partial timing data. Some passes are missing.");
    const float valueWidth=ImGui::CalcTextSize("000.00 ms").x;
    const bool narrow=ImGui::GetContentRegionAvail().x<4*valueWidth+ImGui::GetFontSize()*19;
    constexpr auto tableFlags=ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_RowBg;
    if(narrow){
        if(!ImGui::BeginTable("monitor-families-compact",3,tableFlags))return;
    }else if(!ImGui::BeginTable("monitor-families",5,tableFlags))return;
    ImGui::TableSetupColumn("Family",ImGuiTableColumnFlags_WidthStretch);
    const auto column=[&](const char* name){ImGui::TableSetupColumn(name,ImGuiTableColumnFlags_WidthFixed,valueWidth);};
    if(narrow){column("GPU ms");column("CPU ms");}
    else{column("GPU");column("CPU");column("GPU MAX");column("CPU MAX");}
    ImGui::TableHeadersRow();
    const auto value=[&](double ms){
        if(!EffectDetails::valid(ms))ImGui::TextDisabled("n/a");
        else if(ms>0&&ms<.005)ImGui::TextUnformatted(narrow?"<0.01":"<0.01 ms");
        else ImGui::Text(narrow?"%.2f":"%.2f ms",ms);
    };
    const auto cell=[&](int index,double ms,double peak){
        ImGui::TableSetColumnIndex(index);value(ms);
        if(narrow){
            if(EffectDetails::valid(peak))ImGui::TextDisabled("Max %.2f",peak);
            else ImGui::TextDisabled("Max n/a");
        }else{
            ImGui::TableSetColumnIndex(index+2);value(peak);
        }
    };
    const bool cpu=fresh&&frame.familyCpuAvailable,gpu=fresh&&frame.familyGpuAvailable;
    for(unsigned i=0;i<FamilyCostCount;++i){
        const auto family=Family(i);
        bool children=false;
        for(unsigned j=0;j<panel.peaks.count;++j)if(panel.peaks.rows[j].family==family){children=true;break;}
        ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
        const auto flags=ImGuiTreeNodeFlags_NoTreePushOnOpen|ImGuiTreeNodeFlags_SpanAvailWidth|
                         (children?0:ImGuiTreeNodeFlags_Leaf);
        static constexpr const char* shortNames[]={"AO / bloom","Sky / colour","Atmosphere","Shadows",
            "Local lights","GI","Materials","Weather","Tideglass","HDR","Settings","Other"};
        static_assert(sizeof(shortNames)/sizeof(*shortNames)==FamilyCostCount);
        const bool open=ImGui::TreeNodeEx(narrow?shortNames[i]:familyName(family),flags);
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
            ImGui::SetTooltip("%s\n%s",familyName(family),children?"Click to expand or collapse measured passes.":"No measured passes recorded yet.");
        cell(1,gpu?frame.effectsGpuByFamilyMs[i]:-1,panel.gpuMax[i]>0?panel.gpuMax[i]:-1);
        cell(2,cpu?frame.effectsCpuByFamilyMs[i]:-1,panel.cpuMax[i]>0?panel.cpuMax[i]:-1);
        if(!children||!open)continue;
        // Keep the row order stable when a light leaves the camera or a
        // stage is skipped. Its last peak is still meaningful until reset.
        for(unsigned j=0;j<panel.peaks.count;++j){
            const auto& peak=panel.peaks.rows[j];
            if(peak.family!=family)continue;
            const auto* row=frame.details.find(family,peak.name);
            ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
            ImGui::Indent();ImGui::TextWrapped("%s",peak.name);ImGui::Unindent();
            cell(1,gpu&&row?row->gpuMs:-1,peak.gpuMs);
            cell(2,cpu&&row?row->cpuMs:-1,peak.cpuMs);
        }
    }
    ImGui::EndTable();
}
}
