#pragma once
// Public ImGui API only. The D3D11 host provides these calls through ReShade.
// Keep all style changes scoped, including when a window is collapsed or clipped.
#include "settings_index.h"
#include <imgui.h>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>

namespace NorthlightIndex {
inline const ImVec4 Ice{.55f,.85f,.93f,1},Ink{.059f,.09f,.114f,1},Panel{.075f,.11f,.137f,1},
    Text{.93f,.96f,.97f,1},Muted{.63f,.71f,.76f,1},Amber{1,.75f,.46f,1},
    Line{.16f,.22f,.26f,1},Tray{.126f,.176f,.212f,1},Hover{.16f,.235f,.28f,1},Selected{.14f,.21f,.245f,1};
struct Theme {
    int colors=0;
    explicit Theme(float scale){
        auto color=[&](ImGuiCol id,const ImVec4& value){ImGui::PushStyleColor(id,value);++colors;};
        color(ImGuiCol_WindowBg,Panel);color(ImGuiCol_ChildBg,Panel);color(ImGuiCol_PopupBg,Panel);
        color(ImGuiCol_TitleBg,Ink);color(ImGuiCol_TitleBgActive,Ink);
        color(ImGuiCol_Text,Text);color(ImGuiCol_TextDisabled,Muted);
        color(ImGuiCol_Border,Line);color(ImGuiCol_Separator,Line);
        color(ImGuiCol_TableBorderLight,ImVec4(.115f,.16f,.19f,1));
        color(ImGuiCol_FrameBg,Tray);color(ImGuiCol_FrameBgHovered,Hover);color(ImGuiCol_FrameBgActive,Selected);
        color(ImGuiCol_Button,Tray);color(ImGuiCol_ButtonHovered,Hover);color(ImGuiCol_ButtonActive,Selected);
        color(ImGuiCol_Header,Selected);color(ImGuiCol_HeaderHovered,Hover);color(ImGuiCol_HeaderActive,Selected);
        color(ImGuiCol_CheckMark,Ice);color(ImGuiCol_SliderGrab,Ice);color(ImGuiCol_SliderGrabActive,Text);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,10*scale);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding,6*scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding,5*scale);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,ImVec2(8*scale,5*scale));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(8*scale,6*scale));
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,ImVec2(4*scale,4*scale));
    }
    ~Theme(){ImGui::PopStyleVar(6);ImGui::PopStyleColor(colors);}
    Theme(const Theme&)=delete;
    Theme& operator=(const Theme&)=delete;
};

inline void hint(const char* label){
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip|ImGuiHoveredFlags_AllowWhenDisabled))ImGui::SetTooltip("%s",label);
}

// Draw at font size so the panel needs no additional font atlas or texture.
inline void glyph(Page page,ImVec2 c,float r,ImU32 color){
    auto* d=ImGui::GetWindowDrawList();
    const float w=std::max(1.f,.18f*r);
    auto p=[&](float x,float y){return ImVec2(c.x+r*x,c.y+r*y);};
    auto line=[&](float a,float b,float x,float y){d->AddLine(p(a,b),p(x,y),color,w);};
    auto ring=[&](float x,float y,float a){d->AddCircle(p(x,y),a*r,color,16,w);};
    auto box=[&](float x,float y,float a,float b){d->AddRect(p(x,y),p(a,b),color,w,0,w);};
    switch(page){
    case Page::Overview:for(float x:{-1.f,.15f})for(float y:{-1.f,.15f})box(x,y,x+.83f,y+.83f);break;
    case Page::Count: // Pin glyph, outside the navigation list.
        line(-.64f,-.89f,.64f,-.89f);line(-.86f,.36f,.86f,.36f);line(0,.36f,0,1.05f);
        for(float x:{-1.f,1.f}){line(x*.46f,-.89f,x*.46f,-.1f);line(x*.46f,-.1f,x*.86f,.36f);}break;
    case Page::Lighting:
        ring(0,0,.49f);
        for(int i=0;i<8;i++){const float a=i*.785398f,x=std::cos(a),y=std::sin(a);line(.74f*x,.74f*y,x,y);}break;
    case Page::Atmosphere:
        ring(-.4f,-.3f,.5f);ring(.34f,-.39f,.61f);
        for(float x:{-.6f,0.f,.6f})line(x,.42f,x-.16f,1);break;
    case Page::Water:
        for(float y:{-.6f,0.f,.6f}){line(-1,y,-.46f,y-.22f);line(-.46f,y-.22f,.46f,y+.22f);line(.46f,y+.22f,1,y);}break;
    case Page::Grading:ring(0,0,1);for(float x:{-.45f,.45f})ring(x,-.25f,.14f);ring(0,.39f,.14f);break;
    case Page::Renderer:box(-1,-.84f,1,.46f);line(0,.46f,0,1);line(-.55f,1,.55f,1);break;
    case Page::Performance:line(-1,0,-.53f,0);line(-.53f,0,-.22f,-.94f);line(-.22f,-.94f,.22f,.94f);line(.22f,.94f,.53f,0);line(.53f,0,1,0);break;
    case Page::Diagnostics:ring(-.2f,-.2f,.74f);line(.32f,.32f,1,1);line(-.2f,-.58f,-.2f,-.1f);line(-.2f,.1f,-.2f,.24f);break;
    default:break;
    }
}

inline void pinButton(Navigation& index,const std::string& id){
    const bool pinned=index.pinned(id);
    const float h=ImGui::GetFrameHeight();
    if(ImGui::InvisibleButton("##pin",ImVec2(h,h),ImGuiButtonFlags_EnableNav))index.togglePin(id);
    const ImVec2 a=ImGui::GetItemRectMin();
    const auto color=ImGui::GetColorU32(pinned?Ice:Muted);
    glyph(Page::Count,{a.x+h*.5f,a.y+h*.5f},h*.25f,
        pinned||ImGui::IsItemHovered()?color:ImGui::GetColorU32(ImGuiCol_TextDisabled,.54f));
    hint(pinned?"Remove from Pinned":"Pin for this session");
}
inline bool toggle(const char* id,bool& on){
    const float h=ImGui::GetFrameHeight(),w=h*1.48f;
    const bool clicked=ImGui::InvisibleButton(id,ImVec2(w,h),ImGuiButtonFlags_EnableNav);
    if(clicked)on=!on;
    const auto a=ImGui::GetItemRectMin();
    auto* draw=ImGui::GetWindowDrawList();
    const auto track=on?(ImGui::IsItemHovered()?Text:Ice):(ImGui::IsItemHovered()?Muted:ImVec4(.29f,.36f,.41f,1));
    draw->AddRectFilled({a.x,a.y+h*.12f},{a.x+w,a.y+h*.88f},ImGui::GetColorU32(track),h*.4f);
    draw->AddCircleFilled({a.x+(on?w-h*.38f:h*.38f),a.y+h*.5f},h*.26f,ImGui::GetColorU32(on?Ink:Text),16);
    return clicked;
}

inline bool choiceButton(const char* label,bool selected,float width){
    if(selected){
        ImGui::PushStyleColor(ImGuiCol_Button,Ice);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,Ice);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,Ice);
        ImGui::PushStyleColor(ImGuiCol_Text,Ink);
    }
    const bool clicked=ImGui::Button(label,{width,0});
    if(selected)ImGui::PopStyleColor(4);
    return clicked&&!selected;
}

// Both choices stay visible, even in a narrow ReShade panel.
inline bool skyStyle(bool& forever){
    const float gap=ImGui::GetStyle().ItemInnerSpacing.x;
    const float available=ImGui::GetContentRegionAvail().x;
    const float minimum=std::max(ImGui::CalcTextSize("Default").x,ImGui::CalcTextSize("Forever").x)
                        +2*ImGui::GetStyle().FramePadding.x;
    const bool stacked=available<2*minimum+gap;
    const float width=stacked?available:std::floor((available-gap)*.5f);
    bool next=forever;
    ImGui::BeginGroup();
    for(bool choice:{false,true}){
        if(choice&&!stacked)ImGui::SameLine(0,gap);
        if(choiceButton(choice?"Forever":"Default",choice==forever,width))next=choice;
    }
    ImGui::EndGroup();
    if(next==forever)return false;
    forever=next;
    return true;
}

// Keep ImGui's slider ID, precision, keyboard navigation and Ctrl+click editor.
// WantTextInput belongs to the whole context. Only the active control from the
// preceding frame can be the editor. ReShade exposes no imgui_internal API.
struct Sliders {
    ImGuiID active=0;
    int activeFrame=-1;

    template<class T>
    bool draw(T& value,T low,T high,const char* format,bool numericInput=true,int multiplier=1){
        const auto id=ImGui::GetID("##value");
        const int frame=ImGui::GetFrameCount();
        const bool editing=numericInput&&active==id&&activeFrame==frame-1&&ImGui::GetIO().WantTextInput;
        const float h=ImGui::GetFrameHeight(),width=ImGui::GetContentRegionAvail().x;
        const float bar=std::max(1.f,width-std::min(h*2.1f,width*.48f));
        ImGui::SetNextItemWidth(bar);
        if(!editing){
            for(const auto col:{ImGuiCol_FrameBg,ImGuiCol_FrameBgActive,ImGuiCol_FrameBgHovered,ImGuiCol_SliderGrab,ImGuiCol_SliderGrabActive,ImGuiCol_Text})
                ImGui::PushStyleColor(col,ImVec4(0,0,0,0));
        }
        const auto flags=numericInput?ImGuiSliderFlags_AlwaysClamp:ImGuiSliderFlags_NoInput;
        bool changed;
        if constexpr(std::is_same_v<T,int>)changed=ImGui::SliderInt("##value",&value,low,high,format,flags);
        else changed=ImGui::SliderFloat("##value",&value,low,high,format,flags);
        if(!editing)ImGui::PopStyleColor(6);
        const bool held=ImGui::IsItemActive();
        if(held){active=id;activeFrame=frame;}
        if(editing||!ImGui::IsItemVisible())return changed;

        char label[48];
        if constexpr(std::is_same_v<T,int>){
            if(multiplier!=1&&value==0)std::snprintf(label,sizeof label,"Default");
            else std::snprintf(label,sizeof label,format,value*multiplier);
        }else std::snprintf(label,sizeof label,format,double(value));
        const auto size=ImGui::CalcTextSize(label);
        auto* draw=ImGui::GetWindowDrawList();
        const auto a=ImGui::GetItemRectMin();
        const float y=a.y+h*.5f,r=h*.25f;
        const float x=a.x+r,end=std::max(x,a.x+std::min(bar,width-size.x-h*.35f)-r);
        const float fraction=high>low?float(value-low)/float(high-low):0.f;
        const float dot=x+(end-x)*std::clamp(fraction,0.f,1.f);
        draw->AddLine({x,y},{end,y},ImGui::GetColorU32(ImGuiCol_TextDisabled,.36f),h*.15f);
        draw->AddLine({x,y},{dot,y},ImGui::GetColorU32(Ice),h*.15f);
        if(held)draw->AddCircle({dot,y},r*1.35f,ImGui::GetColorU32(Ice),16,1.5f);
        draw->AddCircleFilled({dot,y},r,ImGui::GetColorU32(Text),16);
        draw->AddText({a.x+width-size.x,y-size.y*.5f},ImGui::GetColorU32(held?Ice:Text),label);
        return changed;
    }
};

inline bool beginRows(const char* id){
    if(!ImGui::BeginTable(id,3,ImGuiTableFlags_SizingStretchProp|ImGuiTableFlags_BordersInnerH))return false;
    ImGui::TableSetupColumn("Setting",ImGuiTableColumnFlags_WidthStretch,1.15f);
    ImGui::TableSetupColumn("Value",ImGuiTableColumnFlags_WidthStretch,1.f);
    ImGui::TableSetupColumn("Pin",ImGuiTableColumnFlags_WidthFixed,ImGui::GetFrameHeight());
    return true;
}

inline bool compareButton(bool enabled){
    ImGui::BeginDisabled(!enabled);
    ImGui::Button("Compare");
    const bool held=ImGui::IsItemActive();
    ImGui::EndDisabled();
    hint("Hold to see saved settings. Release to restore the live preview.");
    return enabled&&held;
}

inline bool saveButton(const char* label,bool enabled,std::size_t hidden){
    ImGui::BeginDisabled(!enabled);
    if(enabled){
        ImGui::PushStyleColor(ImGuiCol_Button,Ice);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,Text);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,Muted);
        ImGui::PushStyleColor(ImGuiCol_Text,Ink);
    }
    const bool clicked=ImGui::Button(label);
    if(enabled)ImGui::PopStyleColor(4);
    ImGui::EndDisabled();
    if(clicked&&hidden)ImGui::OpenPopup("Save hidden changes?");
    bool apply=clicked&&!hidden;
    if(ImGui::BeginPopupModal("Save hidden changes?",nullptr,ImGuiWindowFlags_AlwaysAutoResize)){
        ImGui::PushTextWrapPos(ImGui::GetFontSize()*23);
        ImGui::TextWrapped("%zu hidden change%s will also be saved. Enable Advanced to review the full draft.",
            hidden,hidden==1?"":"s");
        ImGui::PopTextWrapPos();
        ImGui::BeginDisabled(!enabled);
        if(ImGui::Button("Save all")){apply=true;ImGui::CloseCurrentPopup();}
        ImGui::EndDisabled();
        hint("Save all visible and hidden changes to the INI files.");
        ImGui::SameLine();
        if(ImGui::Button("Cancel")||ImGui::IsKeyPressed(ImGuiKey_Escape))ImGui::CloseCurrentPopup();
        hint("Close without saving.");
        ImGui::EndPopup();
    }
    return apply;
}

// Changes belong to the host. Undo after iteration so erasing an edit cannot
// invalidate the container used to populate this popup.
template<class List>
inline void review(std::size_t count,std::size_t hidden,List list){
    ImGui::BeginDisabled(!count);
    if(ImGui::Button("Changes"))ImGui::OpenPopup("##changes");
    ImGui::EndDisabled();
    hint("Review unsaved settings and undo individual edits.");
    const float h=ImGui::GetFontSize();
    const auto screen=ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSizeConstraints({std::min(h*27,screen.x*.9f),0},{std::min(h*34,screen.x*.95f),screen.y*.62f});
    if(ImGui::BeginPopup("##changes")){
        if(!count)ImGui::CloseCurrentPopup();
        ImGui::TextColored(Ice,"%zu unsaved change%s",count,count==1?"":"s");
        if(hidden)ImGui::TextDisabled("%zu hidden. Enable Advanced to review.",hidden);
        list();
        ImGui::EndPopup();
    }
}

inline bool undoRow(const char* id,const char* name,const std::string& context,const std::string& before,const std::string& after){
    ImGui::PushID(id);
    ImGui::Separator();
    const bool undo=ImGui::SmallButton("Undo");
    hint("Discard this unsaved change.");
    ImGui::SameLine();
    ImGui::TextWrapped("%s",name);
    ImGui::TextDisabled("%s",context.c_str());
    ImGui::TextWrapped("%s  ->  %s",before.c_str(),after.c_str());
    ImGui::PopID();
    return undo;
}

inline void directory(Navigation& index,Mask edits,Mask restarts,std::size_t visiblePins){
    const float font=ImGui::GetFontSize();
    const float room=ImGui::GetContentRegionAvail().y;
    const float h=std::clamp((room-5.7f*font)/float(std::size(Pages)),font*1.54f,font*2.12f);
    const auto previous=index.page;
    const char* group="";
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(0,0));
    for(const auto& item:Pages){
        if(!index.has(item.page))continue;
        if(std::strcmp(group,item.group)){
            group=item.group;
            ImGui::Dummy({0,font*.66f});
            ImGui::Indent(.45f*font);ImGui::TextColored(Muted,"%s",group);ImGui::Unindent(.45f*font);
            ImGui::Dummy({0,font*.22f});
        }
        const bool active=item.page==previous;
        const auto a=ImGui::GetCursorScreenPos();
        const float width=ImGui::GetContentRegionAvail().x;
        if(ImGui::InvisibleButton(item.title,{width,h},ImGuiButtonFlags_EnableNav))index.visit(item.page);
        if(active&&index.reveal){if(!ImGui::IsItemVisible())ImGui::SetScrollHereY(.5f);index.reveal=false;}
        auto* draw=ImGui::GetWindowDrawList();
        const bool hovered=ImGui::IsItemHovered();
        if(active||hovered)draw->AddRectFilled(a,{a.x+width,a.y+h},ImGui::GetColorU32(active?Selected:Hover),font*.35f);
        const float y=a.y+.5f*h;
        glyph(item.page,{a.x+font,y},font*.44f,ImGui::GetColorU32(active?Ice:Muted));
        float right=a.x+width-font*.55f;
        const float top=y-font*.5f;
        if(edits&bit(item.page)){draw->AddCircleFilled({right,y},font*.19f,ImGui::GetColorU32(Amber));right-=font*.72f;}
        if(restarts&bit(item.page)){right-=font*.7f;draw->AddText({right,top},ImGui::GetColorU32(Amber),"R");}
        if(item.page==Page::Overview&&visiblePins){
            right-=font*.4f;
            const auto count=std::to_string(visiblePins);right-=ImGui::CalcTextSize(count.c_str()).x;
            draw->AddText({right,top},ImGui::GetColorU32(Muted),count.c_str());
        }
        draw->PushClipRect(a,{right,a.y+h},true);
        draw->AddText({a.x+font*2,top},ImGui::GetColorU32(active?Ice:Text),item.title);
        draw->PopClipRect();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)){
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(font*22);
            ImGui::TextUnformatted(item.title);
            if(item.description&&*item.description){
                ImGui::Spacing();
                ImGui::TextColored(Muted,"%s",item.description);
            }
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }
    ImGui::PopStyleVar();
}

// Fold state belongs to a page. Detail level belongs to the entire panel.
struct Groups {
    bool canFold=false;
    bool anyClosed=false,expand=false,collapse=false;

    // Only headings actually drawn on this host may appear in the jump list.
    // These are static catalog labels. Discard them on layout changes.
    bool lastAdvanced=false;
    std::vector<const char*> destinations;
    const char* jump=nullptr;
    void header(float titleWidth,bool advanced){
        if(lastAdvanced!=advanced){destinations.clear();lastAdvanced=advanced;}
        jump=nullptr;
        expand=collapse=false;
        const auto& style=ImGui::GetStyle();
        const auto* label=anyClosed?"Expand all":"Collapse all";
        const float width=ImGui::CalcTextSize(label).x+2*style.FramePadding.x;
        const float avail=ImGui::GetContentRegionAvail().x;
        const float gap=style.ItemSpacing.x,jumpWidth=ImGui::GetFontSize()*7;
        if(canFold&&destinations.size()>2&&avail>titleWidth+width+jumpWidth+2*gap){
            const float x=ImGui::GetCursorPosX()+avail-width-gap-jumpWidth;
            ImGui::SameLine();ImGui::SetCursorPosX(x);ImGui::SetNextItemWidth(jumpWidth);
            if(ImGui::BeginCombo("##jump","Jump to")){
                for(const char* item:destinations){
                    if(ImGui::Selectable(item))jump=item;
                    hint("Scroll to this section.");
                }
                ImGui::EndCombo();
            }
            hint("Scroll to a section on this page.");
        }
        destinations.clear();
        if(canFold&&avail>titleWidth+width+style.ItemSpacing.x){
            const float start=ImGui::GetCursorPosX()+avail-width;
            ImGui::SameLine();ImGui::SetCursorPosX(start);
            if(ImGui::Button(label)){expand=anyClosed;collapse=!anyClosed;}
            hint(anyClosed?"Expand all sections on this page.":"Collapse all sections on this page.");
        }
        anyClosed=false;
    }
    void destination(const char* title){
        destinations.push_back(title);
        if(jump==title)ImGui::SetScrollHereY(0);
    }
    bool heading(const char* title,bool reveal){
        if(reveal||expand||collapse||jump==title)ImGui::SetNextItemOpen(reveal||expand||jump==title);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text,Ice);
        const bool open=ImGui::TreeNodeEx("##group",ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_NoTreePushOnOpen,"%s",title);
        ImGui::PopStyleColor();
        hint("Click to expand or collapse this section.");
        destination(title);
        anyClosed|=!open;
        return open;
    }
};

// All hosts share selection and navigation. The renderer previews changes
// in memory until the player accepts the selection or leaves setup.
struct IntroductionUI {
    enum class Step { Quality, Sky, Shortcut };
    enum class Action { None, Preview, Save, Skip };
    struct Choice { const char* key; const char* text; };
    static constexpr Choice presets[]={
        {"Performance","SSAO and simpler shadows\nwith original materials."},
        {"Balanced","HBAO+ and parallax\nfor surface depth."},
        {"Quality","VBAO, contact shadows\nand displacement."}
    };
    static constexpr Choice styles[]={
        {"Default","Original sky colours and lighting\nwith the game's sun and moon paths."},
        {"Forever","Regional sky and daylight colours\nwith custom sun and moon paths."}
    };
    struct Options {
        const char* preset;
        const char* sky; // null when this host does not expose Sky style
        bool canSkip;
        bool skyEnabled;
        const char* palette=nullptr;
        bool vibrant=false,atmospheric=false;
        bool effectsEnabled=true;
        bool hasPalettes()const{return palette&&(vibrant||atmospheric||std::strcmp(palette,"Default")!=0);}
    };
    struct Selection {
        const char* preset=nullptr;
        const char* sky=nullptr;
        const char* palette=nullptr;
        bool empty()const{return !preset&&!sky&&!palette;}
    };
    Selection selection; // only string literals, never pointers into a host snapshot
    Step step=Step::Quality;
    bool hasSkyStep=true;
    bool showingShortcut()const{return step==Step::Shortcut;}
    void finish(){selection={};step=Step::Shortcut;}
    void cancel(){selection={};if(!showingShortcut())step=Step::Quality;}
    bool restartAfterSave=false;
    ImFont* headingFont=nullptr; // optional, owned by the host font atlas

    // Each preview replaces the previous one, so send all choices together.
    // On upgrades keep untouched overrides (including numeric style values) intact.
    Selection changes(const Options& saved,Action action)const{
        if(action==Action::Skip||action==Action::None)return {};
        const bool firstSave=action==Action::Save&&!saved.canSkip;
        auto value=[&](const char* chosen,const char* original,bool writeDefault)->const char*{
            if(!original)return nullptr;
            if(chosen&&std::strcmp(chosen,original)!=0)return chosen;
            return writeDefault?original:nullptr;
        };
        // A missing Palette already means Default. Leave the regional file
        // untouched unless the player actually changes the look.
        return {value(selection.preset,saved.preset,firstSave),value(selection.sky,saved.sky,firstSave),
                value(selection.palette,saved.palette,false)};
    }
    static void center(float width){
        const float gap=ImGui::GetContentRegionAvail().x-width;
        if(gap>0)ImGui::SetCursorPosX(ImGui::GetCursorPosX()+gap*.5f);
    }
    static void centeredText(const char* line,const ImVec4& colour){
        center(ImGui::CalcTextSize(line).x);
        ImGui::PushStyleColor(ImGuiCol_Text,colour);
        ImGui::TextWrapped("%s",line);
        ImGui::PopStyleColor();
    }
    static void gap(float em){ImGui::Dummy({0,ImGui::GetFontSize()*em});}
    void progress()const{
        const int count=hasSkyStep?3:2;
        const int active=showingShortcut()?count-1:step==Step::Sky?1:0;
        const float em=ImGui::GetFontSize(),bar=1.8f*em,space=.3f*em;
        const float width=count*bar+(count-1)*space;
        center(width);
        auto pos=ImGui::GetCursorScreenPos();
        ImGui::Dummy({width,.2f*em});
        for(int i=0;i<count;++i){
            ImGui::GetWindowDrawList()->AddRectFilled(pos,{pos.x+bar,pos.y+.2f*em},
                ImGui::GetColorU32(i<=active?Ice:Line),em*.1f);
            pos.x+=bar+space;
        }
    }
    void title(const char* label)const{
        progress();
        if(headingFont)ImGui::PushFont(headingFont);
        centeredText(label,Text);
        if(headingFont)ImGui::PopFont();
    }
    template<std::size_t N>
    static bool cards(const Choice (&choices)[N],const char* saved,const char*& picked){
        const float em=ImGui::GetFontSize();
        const float width=std::max(1.f,ImGui::GetContentRegionAvail().x);
        const float spacing=ImGui::GetStyle().ItemSpacing.x;
        float labelWidth=0;
        for(const auto& item:choices)
            labelWidth=std::max(labelWidth,ImGui::CalcTextSize(item.text).x);
        const bool stacked=width<N*(labelWidth+1.6f*em)+(N-1)*spacing;
        const float buttonWidth=stacked?width:std::floor((width-(N-1)*spacing)/N);
        bool changed=false;
        const float wrap=std::max(1.f,buttonWidth-1.6f*em);
        float descriptionHeight=0;
        for(const auto& item:choices)
            descriptionHeight=std::max(descriptionHeight,ImGui::CalcTextSize(item.text,nullptr,false,wrap).y);
        const float height=descriptionHeight+(stacked?2.6f:3.7f)*em;
        const char* highlight=picked?picked:saved;
        for(unsigned i=0;i<N;++i){
            const auto& item=choices[i];
            const bool selected=!std::strcmp(highlight,item.key);
            if(i&&!stacked)ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button,selected?Selected:Tray);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(.19f,.36f,.42f,1));
            const float top=(height-descriptionHeight-1.5f*em)*.5f;
            ImGui::PushStyleColor(ImGuiCol_Text,selected?Ice:Text);
            ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign,{.5f,std::max(0.f,top-ImGui::GetStyle().FramePadding.y)/
                std::max(1.f,height-em-2*ImGui::GetStyle().FramePadding.y)});
            const bool clicked=ImGui::Button(item.key,{buttonWidth,height});
            ImGui::PopStyleVar();
            ImGui::PopStyleColor(3);
            hint(item.text);
            if(clicked&&!selected){
                picked=item.key;
                changed=true;
            }
            const auto a=ImGui::GetItemRectMin(),b=ImGui::GetItemRectMax();
            auto* draw=ImGui::GetWindowDrawList();
            const auto accent=ImGui::GetColorU32(Ice);
            if(selected)draw->AddRect(a,b,accent,ImGui::GetStyle().FrameRounding,0,1.5f);
            // The ring makes the alternatives read as a single choice.
            if(buttonWidth>ImGui::CalcTextSize(item.key).x+3.8f*em){
                const ImVec2 mark{a.x+1.06f*em,a.y+top+.5f*em};
                draw->AddCircle(mark,.41f*em,selected?accent:ImGui::GetColorU32(Muted),20,1.35f);
                if(selected)draw->AddCircleFilled(mark,.22f*em,accent,16);
            }
            float y=a.y+top+1.5f*em;
            for(const char* line=item.text;line;){
                const char* end=std::strchr(line,'\n');
                const auto size=ImGui::CalcTextSize(line,end,false,wrap);
                draw->AddText(ImGui::GetFont(),em,{a.x+(buttonWidth-size.x)*.5f,y},
                              ImGui::GetColorU32(selected?Text:Muted),line,end,wrap);
                y+=size.y;
                line=end?end+1:nullptr;
            }
        }
        return changed;
    }
    bool colourCorrection(const Options& saved){
        centeredText("Colour correction",Text);
        const bool custom=std::strcmp(saved.palette,"Default")&&std::strcmp(saved.palette,"Vibrant")&&
                          std::strcmp(saved.palette,"Atmospheric");
        const int count=1+saved.vibrant+saved.atmospheric+custom;
        const float gap=ImGui::GetStyle().ItemSpacing.x;
        const float width=std::max(1.f,ImGui::GetContentRegionAvail().x);
        const float minimum=ImGui::CalcTextSize(saved.atmospheric?"Atmospheric":"Vibrant").x+2*ImGui::GetStyle().FramePadding.x;
        const bool stacked=width<count*minimum+(count-1)*gap;
        const float button=stacked?width:std::floor((width-(count-1)*gap)/count);
        const char* current=selection.palette?selection.palette:saved.palette;
        bool changed=false;
        // Keep the sky and palette Default buttons distinct. A custom
        // profile can be restored without storing a pointer to the snapshot.
        bool first=true;
        auto option=[&](const char* label,const char* name,const char* tip){
            if(!first&&!stacked)ImGui::SameLine();
            first=false;
            if(choiceButton(label,!std::strcmp(current,name?name:saved.palette),button)){
                selection.palette=name;
                changed=true;
            }
            hint(tip);
        };
        option("Default##palette","Default","Use Northlight's default colour balance.");
        if(saved.vibrant)option("Vibrant##palette","Vibrant","Preview richer, more saturated world colours.");
        if(saved.atmospheric)option("Atmospheric##palette","Atmospheric","Preview softer, more atmospheric world colours.");
        if(custom)option("Saved##palette",nullptr,"Keep your currently saved colour profile.");
        return changed;
    }
    Action choose(const Options& saved,bool busy,const char* error){
        hasSkyStep=saved.sky!=nullptr;
        if(!hasSkyStep&&step==Step::Sky)step=Step::Quality;
        const bool sky=step==Step::Sky;
        const bool colours=sky&&saved.hasPalettes();
        const bool next=!sky&&hasSkyStep;
        const bool skip=!sky&&saved.canSkip;
        const float em=ImGui::GetFontSize();
        const float width=std::max(1.f,ImGui::GetContentRegionAvail().x);
        const float spacing=ImGui::GetStyle().ItemSpacing.x;
        title(sky?"Sky & lighting":"Welcome to Northlight");
        if(!sky)centeredText("Select a quality preset to preview it in the scene.",Muted);
        else if(!saved.effectsEnabled)centeredText("Effects are off. Your choices will apply when enabled.",Amber);
        else if(saved.skyEnabled)centeredText(colours?"Preview a sky style and a colour profile together.":
                                                     "Select a style to preview how daylight changes the scene.",Muted);
        else centeredText("Sky effects are off. Your style will apply when enabled.",Amber);
        if(!colours)gap(.48f);
        ImGui::BeginDisabled(busy);
        bool changed=sky?cards(styles,saved.sky,selection.sky):cards(presets,saved.preset,selection.preset);
        if(colours&&colourCorrection(saved))changed=true;
        ImGui::EndDisabled();
        Action action=changed?Action::Preview:Action::None;
        if(!colours)gap(.28f);
        if(error&&*error)centeredText(error,Amber);
        else{
            const char* preset=selection.preset?selection.preset:saved.preset;
            char summary[112];
            if(busy)std::snprintf(summary,sizeof summary,"Saving settings...");
            else if(next)std::snprintf(summary,sizeof summary,"%s",saved.hasPalettes()?
                "Next, choose a sky style and colour profile.":"Next, choose a sky and lighting style.");
            else if(colours)std::snprintf(summary,sizeof summary,"%s preset, %s sky, %s colours.",preset,
                                         selection.sky?selection.sky:saved.sky,selection.palette?selection.palette:saved.palette);
            else if(sky)std::snprintf(summary,sizeof summary,"Save %s with the %s style.",preset,selection.sky?selection.sky:saved.sky);
            else std::snprintf(summary,sizeof summary,"Continue saves %s.",preset);
            centeredText(summary,Muted);
        }
        gap(.1f);
        const bool pair=sky||skip;
        const float button=std::max(1.f,std::min((sky?9.f:8.f)*em,pair?(width-spacing)*.5f:width));
        center(pair?button*2+spacing:button);
        ImGui::BeginDisabled(busy);
        if(sky){
            if(ImGui::Button("Back",{button,em*2.15f}))step=Step::Quality;
            hint("Return to quality preset selection.");
            ImGui::SameLine();
        }
        ImGui::PushStyleColor(ImGuiCol_Button,Ice);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,Text);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,Muted);
        ImGui::PushStyleColor(ImGuiCol_Text,Ink);
        if(ImGui::Button(busy?"Saving...":sky?"Save and continue":"Continue",{button,em*2.15f})){
            if(next)step=Step::Sky;
            else action=Action::Save;
        }
        ImGui::PopStyleColor(4);
        hint(next?"Continue to sky and lighting selection.":"Save your selections and open settings.");
        if(skip){
            ImGui::SameLine();
            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0,0,0,0));
            ImGui::PushStyleColor(ImGuiCol_Text,Muted);
            if(ImGui::Button("Skip",{button,em*2.15f}))action=Action::Skip;
            ImGui::PopStyleColor(2);
            hint("Keep your original settings.");
        }
        ImGui::EndDisabled();
        return action;
    }
    static void shortcutKeys(const char* key){
        if(!key||!*key)return;
        // Parse the host's actual binding. Do not assume a particular function
        // key, modifier order or keyboard layout.
        struct Key {const char* start;const char* end;float width;};
        Key keys[4]{};
        unsigned count=0;
        const float em=ImGui::GetFontSize();
        const float join=ImGui::CalcTextSize("+").x+em;
        float width=0;
        for(const char* p=key;p;){
            const auto* stop=std::strchr(p,'+');
            if(count==std::size(keys)||p==stop||!*p){centeredText(key,Ice);return;}
            const float size=ImGui::CalcTextSize(p,stop).x+1.5f*em;
            width+=size+(count?join:0);
            keys[count++]={p,stop,size};
            p=stop?stop+1:nullptr;
        }
        if(width>ImGui::GetContentRegionAvail().x){centeredText(key,Ice);return;}
        center(width);
        auto pos=ImGui::GetCursorScreenPos();
        ImGui::Dummy({width,2.1f*em});
        auto* draw=ImGui::GetWindowDrawList();
        const float baseline=pos.y+.55f*em;
        for(unsigned i=0;i<count;++i){
            if(i){
                draw->AddText({pos.x+.5f*em,baseline},ImGui::GetColorU32(Muted),"+");
                pos.x+=join;
            }
            const auto& part=keys[i];
            const ImVec2 end{pos.x+part.width,pos.y+2.1f*em};
            draw->AddRectFilled(pos,end,ImGui::GetColorU32(Selected),em*.33f);
            draw->AddText({pos.x+.75f*em,baseline},ImGui::GetColorU32(Ice),part.start,part.end);
            pos.x=end.x;
        }
    }
    void shortcutNotice(const char* key,bool reshade){
        title("Open settings anytime");
        centeredText(reshade?"Use this shortcut, then select Northlight in ReShade.":"Press these keys together in game.",Muted);
        gap(.2f);
        shortcutKeys(key);
        if(restartAfterSave){
            gap(.15f);
            centeredText("Restart the game to apply all saved settings.",Amber);
        }
        gap(.45f);
        const float width=std::max(1.f,std::min(ImGui::GetContentRegionAvail().x,ImGui::GetFontSize()*6));
        center(width);
        if(ImGui::Button("OK",{width,ImGui::GetFontSize()*1.95f}))step=Step::Quality;
        hint("Close this notice and open settings.");
    }
};

struct PanelUI {
    IntroductionUI introduction;
    Navigation navigation;
    Sliders sliders;
    std::array<Groups,std::size(Pages)> pageGroups{};
    Groups& groups(){return pageGroups[unsigned(navigation.page)];}
    std::array<char,128> searchText{};
    bool searchUp=false,searchDown=false,searchEnter=false;
    bool toolbar(Navigation& index){
        auto& io=ImGui::GetIO();
        const bool shortcuts=!ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup);
        const bool focus=shortcuts&&io.KeyCtrl&&!io.KeyAlt&&!io.KeyShift&&ImGui::IsKeyPressed(ImGuiKey_K,false);
        for(bool previous:{true,false}){
            const bool enabled=!(previous?index.back:index.forward).empty();
            ImGui::BeginDisabled(!enabled);
            const bool click=ImGui::ArrowButton(previous?"##back":"##forward",previous?ImGuiDir_Left:ImGuiDir_Right);
            ImGui::EndDisabled();
            hint(previous?"Back (Alt + Left)":"Forward (Alt + Right)");
            if(enabled&&(click||(shortcuts&&io.KeyAlt&&!io.KeyCtrl&&!io.KeyShift&&ImGui::IsKeyPressed(previous?ImGuiKey_LeftArrow:ImGuiKey_RightArrow,false)))){
                index.travel(previous);searchText[0]='\0';
            }
            ImGui::SameLine();
        }
        searchUp=searchDown=false;
        if(focus)ImGui::SetKeyboardFocusHere();
        const float width=ImGui::CalcTextSize("Clear").x+ImGui::GetStyle().FramePadding.x*2;
        const float gap=ImGui::GetStyle().ItemSpacing.x;
        const float toggle=ImGui::GetFrameHeight()+ImGui::GetStyle().ItemInnerSpacing.x+ImGui::CalcTextSize("Advanced").x;
        const float room=ImGui::GetContentRegionAvail().x-width-gap;
        const bool sameLine=room>=toggle+gap+ImGui::GetFontSize()*6;
        ImGui::SetNextItemWidth(std::max(50.f,room-(sameLine?toggle+gap:0)));
        const auto callback=[](ImGuiInputTextCallbackData* data){
            auto& self=*static_cast<PanelUI*>(data->UserData);
            self.searchUp=data->EventKey==ImGuiKey_UpArrow;self.searchDown=data->EventKey==ImGuiKey_DownArrow;return 0;
        };
        searchEnter=ImGui::InputTextWithHint("##settings-search","Find a setting or INI key   (Ctrl + K)",searchText.data(),searchText.size(),
            ImGuiInputTextFlags_EscapeClearsAll|ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_CallbackHistory,callback,this);
        hint("Filter settings by name, page, or INI key. Press Enter to jump to the selected match.");
        ImGui::SameLine();ImGui::BeginDisabled(!searchText[0]);
        if(ImGui::Button("Clear"))searchText[0]='\0';
        ImGui::EndDisabled();
        hint("Clear the search filter.");
        if(sameLine)ImGui::SameLine();
        bool advanced=index.advanced;
        const bool changed=ImGui::Checkbox("Advanced",&advanced);
        hint("Show detailed controls across all pages for this session. Hiding them keeps your changes.");
        if(changed)index.setAdvanced(advanced);
        return changed;
    }
};

// A separate child ID per page retains scroll and expanded groups across switches.
template<class Header,class Draw>
inline void body(PanelUI& ui,float footer,Mask edits,Mask restarts,std::size_t visiblePins,Header header,Draw draw){
    auto& index=ui.navigation;
    const float font=ImGui::GetFontSize();
    const bool narrow=ImGui::GetContentRegionAvail().x<font*33;
    if(narrow){
        if(ImGui::BeginCombo("##sections",info(index.page).title)){
            for(const auto& item:Pages)if(index.has(item.page)){
                if(ImGui::Selectable(item.title,index.page==item.page))index.visit(item.page);
                if(item.description&&*item.description)hint(item.description);
            }
            ImGui::EndCombo();
        }
        hint("Switch to another settings page.");
    }else{
        ImGui::PushStyleColor(ImGuiCol_ChildBg,Ink);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(font*.45f,font*.5f));
        if(ImGui::BeginChild("nav",{font*13.4f,-footer},ImGuiChildFlags_AlwaysUseWindowPadding))directory(index,edits,restarts,visiblePins);
        ImGui::EndChild();
        ImGui::PopStyleVar();ImGui::PopStyleColor();
        ImGui::SameLine();
    }
    ImGui::BeginGroup();
    const auto title=ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(),font*1.22f,{title.x,title.y+font*.12f},
        ImGui::GetColorU32(Text),info(index.page).title);
    ImGui::Dummy({0,ImGui::GetFrameHeight()});
    ImGui::PushID(int(index.page));
    ui.groups().header(1.22f*ImGui::CalcTextSize(info(index.page).title).x,index.advanced);
    ImGui::PopID();
    header(index.page);
    ImGui::Separator();
    ImGui::PushID(int(index.page));
    if(ImGui::BeginChild("page",{0,-footer}))draw();
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::EndGroup();
}
}
