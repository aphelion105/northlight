#pragma once
#include "performance_hardware.h"
#include "performance_family_ui.h"
#include "settings_index_ui.h"
#include <memory>
#include <string>

namespace NorthlightPerformance {
// D3D9 times the whole effects interval. D3D11 and both Vulkan paths
// publish a sum of measured passes, which can overlap on the GPU.
enum class GpuTiming {Interval,PassSum};

struct MonitorPanel {
    Adapter adapter;
#ifdef _WIN32
    std::unique_ptr<HardwareSampler> hardwareSampler;
#endif
    Hardware hardware;
    Timing timing;
    FamilyPanel familyPanel;
    std::array<std::string,6> summary;
    std::string presentation;
    bool boardMemory=false,hud=false;
    uint64_t readAt=0;

    void resetSamples(){
        store().reset(adapter.owner);
        familyPanel.reset();
        timing={};
        readAt=0;
    }
    void attach(const Adapter& info){
        if(adapter.owner==info.owner&&adapter.luid==info.luid&&adapter.vendor==info.vendor&&
           adapter.device==info.device&&adapter.window==info.window){adapter=info;return;}
#ifdef _WIN32
        hardwareSampler.reset();
#endif
        adapter=info;
        hardware={};
        resetSamples();
    }
    void page(float scale,bool advanced,GpuTiming mode){
        const float width=ImGui::GetContentRegionAvail().x;
        constexpr auto label="Show compact HUD while settings are closed (this session)";
        const float desired=ImGui::CalcTextSize(label).x+ImGui::GetFrameHeight()+ImGui::GetStyle().ItemInnerSpacing.x;
        ImGui::Checkbox(width<desired?"Show compact HUD":label,&hud);
        NorthlightIndex::hint("Keep a compact performance overlay visible while the settings window is closed.");
        if(width>desired+ImGui::CalcTextSize("Reset samples").x+ImGui::GetFrameHeight())ImGui::SameLine();
        if(ImGui::Button("Reset samples"))resetSamples();
        NorthlightIndex::hint("Clear frame time history, FPS lows and per-family peak timings.");
        contents(false,scale,advanced,mode);
    }
    void frameGraph(bool compact,float scale){
        const auto& t=timing;const float font=ImGui::GetFontSize(),height=(compact?76.f:112.f)*scale;
        const auto start=ImGui::GetCursorScreenPos();const float width=ImGui::GetContentRegionAvail().x;
        ImGui::Dummy(ImVec2(width,height));auto* draw=ImGui::GetWindowDrawList();
        const ImVec2 lo(start.x+font*3.6f,start.y+font*.7f),hi(start.x+width-5*scale,start.y+height-font*1.4f);
        if(hi.x<=lo.x||hi.y<=lo.y)return;
        float peak=0;double span=0;
        for(unsigned i=0;i<t.graphCount;++i){peak=std::max(peak,t.graph[i]);span+=t.graph[i];}
        float ceiling=1000.f/60;
        while(ceiling<peak*1.08f)ceiling*=2;
        const auto rgba=[](ImVec4 c,float alpha){c.w*=alpha;return ImGui::GetColorU32(c);};
        draw->AddRectFilled(lo,hi,rgba(ImGui::GetStyleColorVec4(ImGuiCol_FrameBg),.3f),2*scale);
        for(unsigned i=0;i<=2;++i){const float y=hi.y-(hi.y-lo.y)*float(i)/2;char text[24];std::snprintf(text,sizeof text,"%.1f",ceiling*float(i)/2);
            draw->AddLine(ImVec2(lo.x,y),ImVec2(hi.x,y),rgba(NorthlightIndex::Muted,.18f));
            draw->AddText(ImVec2(start.x,y-font*.5f),rgba(NorthlightIndex::Muted,.9f),text);
        }
        std::array<ImVec2,NorthlightPerformance::Timing::GraphSize> points;
        const auto xy=[&](unsigned i){return ImVec2(hi.x-(hi.x-lo.x)*float(t.graphCount-1-i)/float(t.GraphSize-1),hi.y-(hi.y-lo.y)*t.graph[i]/ceiling);};
        for(unsigned i=0;i<t.graphCount;++i)points[i]=xy(i);
        if(t.graphCount>1)draw->AddPolyline(points.data(),int(t.graphCount),rgba(NorthlightIndex::Ice,1),ImDrawFlags_None,1.25f*scale);
        if(t.graphCount){draw->AddCircleFilled(points[t.graphCount-1],2*scale,rgba(NorthlightIndex::Ice,1));
            if(ImGui::IsItemHovered()){
                const float x=std::clamp(ImGui::GetIO().MousePos.x,lo.x,hi.x);
                const unsigned back=std::min(t.graphCount-1,unsigned(std::lround((hi.x-x)/(hi.x-lo.x)*float(t.GraphSize-1))));
                const auto p=points[t.graphCount-1-back];draw->AddLine(ImVec2(p.x,lo.y),ImVec2(p.x,hi.y),rgba(NorthlightIndex::Muted,.6f));
                ImGui::SetTooltip("%.3f ms | %u frame%s ago",t.graph[t.graphCount-1-back],back,back==1?"":"s");
            }
        }
        char label[80];std::snprintf(label,sizeof label,"ms  |  %u frames / %.2f s",t.graphCount,span*.001);
        draw->AddText(ImVec2(lo.x,hi.y+3*scale),rgba(NorthlightIndex::Muted,1),label);
        if(!t.graphCount)draw->AddText(ImVec2(lo.x+6*scale,lo.y+font),rgba(NorthlightIndex::Muted,1),"Waiting for frames...");
    }
    void contents(bool compact,float scale,bool advanced,GpuTiming mode){
        store().touch(adapter.owner);
        const bool interval=mode==GpuTiming::Interval;
        const auto now=nowMs();const bool refresh=!readAt||now-readAt>=250;
        if(refresh){
            store().read(adapter.owner,timing);
#ifdef _WIN32
            if(!hardwareSampler&&adapter.window)hardwareSampler=std::make_unique<HardwareSampler>(adapter);
            if(hardwareSampler)hardwareSampler->read(hardware);
#endif
            readAt=now;
        }
        store().graph(adapter.owner,timing);
        const bool fresh=hardware.at&&now>=hardware.at&&now-hardware.at<=3000;
        const bool frameFresh=timing.frame.at&&now>=timing.frame.at&&now-timing.frame.at<=2000;
        auto metric=[](double v,const char* suffix="",unsigned precision=0){char text[64];if(v<0||!std::isfinite(v))return std::string("--")+suffix;std::snprintf(text,sizeof text,"%.*f%s",int(precision),v,suffix);return std::string(text);};
        const auto gib=[&](uint64_t bytes){return metric(double(bytes)/1073741824.," GiB",1);};
        const auto row=[](const char* name,const ImVec4& color,const std::string& text){
            ImGui::TableNextRow();ImGui::TableSetColumnIndex(0);
            ImGui::PushStyleColor(ImGuiCol_Text,color);ImGui::TextWrapped("%s",name);ImGui::PopStyleColor();
            ImGui::TableSetColumnIndex(1);ImGui::TextWrapped("%s",text.c_str());
        };
        if(refresh){
            boardMemory=fresh&&hardware.boardMemory;
            summary[0]=metric(fresh?hardware.gpu:-1,"%")+"   "+metric(fresh?hardware.temperature:-1," C")+"   "+metric(fresh?hardware.powerW:-1," W");
            const auto vram=boardMemory?gib(hardware.vramUsed)+" / "+gib(hardware.vramTotal):fresh&&hardware.gameMemory?gib(hardware.gameVram)+" / "+gib(hardware.gameVramBudget):"--";
            summary[1]=vram+"   "+metric(fresh?hardware.clockMHz:-1," MHz");
            summary[2]=metric(fresh?hardware.cpu:-1,"%")+"    game "+metric(fresh?hardware.gameCpu:-1,"%");
            summary[3]=fresh?gib(hardware.ramUsed)+" / "+gib(hardware.ramTotal)+"   game "+(hardware.gameRamKnown?gib(hardware.gameRam):"--"):"--";
            summary[4]=metric(frameFresh&&timing.samples?timing.fps:-1)+"    1% "+metric(frameFresh?timing.low1:-1)+"    0.1% "+metric(frameFresh?timing.low01:-1);
            summary[5]=metric(frameFresh&&timing.samples?timing.meanMs:-1," ms",2)+"    max "+metric(frameFresh&&timing.samples?timing.maxMs:-1," ms",2);
        }
        const ImVec4 good{.48f,.84f,.54f,1.f};
        if(ImGui::BeginTable("monitor-main",2,ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("label",ImGuiTableColumnFlags_WidthFixed,ImGui::CalcTextSize("VRAM game").x+4);ImGui::TableSetupColumn("value",ImGuiTableColumnFlags_WidthStretch);
            row("GPU",good,summary[0]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Graphics load, temperature (C), power (W). -- means the driver does not expose this sensor.");
            row(boardMemory?"VRAM":"VRAM game",good,summary[1]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("%s",boardMemory?"Dedicated GPU memory used / total and current GPU clock (MHz).":"Local GPU memory used by this process / OS budget and current GPU clock (MHz).");
            row("CPU",NorthlightIndex::Ice,summary[2]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Total system CPU usage and this game process's CPU usage.");
            row("RAM",NorthlightIndex::Muted,summary[3]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("System memory used / total and this game process's memory usage.");
            row("FPS",NorthlightIndex::Text,summary[4]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Current frames per second over the last 250 ms, plus 1%% and 0.1%% slow-frame lows.");
            row("Frame",NorthlightIndex::Muted,summary[5]);
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Mean and maximum frame interval in milliseconds across eligible samples.");
            ImGui::EndTable();
        }
        frameGraph(compact,scale);
        if(ImGui::BeginTable("monitor-work",2,ImGuiTableFlags_SizingStretchProp)){
            ImGui::TableSetupColumn("label",ImGuiTableColumnFlags_WidthStretch,1.45f);ImGui::TableSetupColumn("value",ImGuiTableColumnFlags_WidthStretch);
            row("Effects CPU",NorthlightIndex::Text,metric(frameFresh?timing.frame.effectsCpuMs:-1," ms",2));
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Host CPU time spent preparing and submitting Northlight effects each frame.");
            auto gpu=metric(frameFresh?timing.frame.effectsGpuMs:-1," ms",2);
            if(frameFresh&&timing.frame.effectsGpuPartial)gpu+=" (Partial)";
            row(!interval?"GPU pass time (sum)":"Effects GPU interval",NorthlightIndex::Text,gpu);
            if(ImGui::IsItemHovered())
                ImGui::SetTooltip("%s",!interval?"Sum of measured Northlight GPU pass durations. Pass timings can overlap; partial samples omit some passes.":"GPU interval covering Northlight effects. Can include idle gaps between passes.");
            if(interval){
                row("EVENT GPU wait",NorthlightIndex::Text,metric(frameFresh?timing.frame.eventWaitMs:-1," ms",2));
                if(ImGui::IsItemHovered())ImGui::SetTooltip("Time spent waiting on GPU completion events.");
                row("Render queue idle",NorthlightIndex::Text,metric(frameFresh?timing.frame.queueIdleMs:-1," ms",2));
                if(ImGui::IsItemHovered())ImGui::SetTooltip("Time the render submission thread waited for new commands.");
            }
            row("Window",NorthlightIndex::Muted,fresh?std::to_string(hardware.windowWidth)+"x"+std::to_string(hardware.windowHeight):"--");
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Current game client window dimensions in pixels.");
            row("Scene target",NorthlightIndex::Muted,frameFresh&&timing.frame.sceneWidth?std::to_string(timing.frame.sceneWidth)+"x"+std::to_string(timing.frame.sceneHeight):"--");
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Internal world scene render target resolution.");
            const auto size=ImGui::GetIO().DisplaySize;row("Output",NorthlightIndex::Muted,std::to_string(unsigned(size.x))+"x"+std::to_string(unsigned(size.y)));
            if(ImGui::IsItemHovered())ImGui::SetTooltip("Final presented display resolution.");
            if(interval){
                row("D3D presentation",NorthlightIndex::Muted,presentation);
                if(ImGui::IsItemHovered())ImGui::SetTooltip("Active Direct3D swapchain presentation mode.");
            }
            ImGui::EndTable();
        }
        if(compact)familyPanel.observe(timing.frame,frameFresh);
        else{
            if(!frameFresh)ImGui::TextDisabled("Waiting for a measured frame...");
            drawFamilyPanel(familyPanel,timing.frame,frameFresh);
        }
        if(hardware.gpuName[0])ImGui::TextWrapped("%s",hardware.gpuName);
        if(hardware.cpuName[0])ImGui::TextWrapped("%s",hardware.cpuName);
        if(!compact){
            ImGui::TextDisabled("%u frame intervals | hardware 1 Hz",timing.samples);
            if(advanced){
                ImGui::TextWrapped("Current FPS uses the last 250 ms and updates four times a second.");
                ImGui::TextWrapped("The graph covers up to 240 frames. Lows use the mean of the slowest 1%% or 0.1%% of the last %u eligible intervals (up to 4096). They need at least 100 or 1000 samples. Unfocused frames, capture frames and gaps over 2 seconds are excluded.",timing.samples);
                ImGui::TextWrapped("Hardware is sampled once per second. -- means unavailable. Effects CPU measures host work.");
                ImGui::TextWrapped("%s",interval?"GPU interval covers Northlight effects and can include idle gaps.":"GPU pass time adds the measured Northlight pass durations. Pass timings can overlap.");
                ImGui::TextWrapped("VRAM shows dedicated memory use reported by the driver. VRAM game shows the local GPU memory in use by this process and its OS budget.");
                if(fresh&&hardware.gpuSource[0])ImGui::Text("GPU load source: %s",hardware.gpuSource);
            }
        }
    }
};
}
