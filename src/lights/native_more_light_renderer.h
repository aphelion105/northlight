#pragma once
#include "native_more_light_shader.h"
#include "native_local_pom.h"
#include "water_shader_patch.h"
#include <d3d9.h>
#include <unordered_map>
#include <memory>

// Private shader variants and scoped constants. Public shader identity stays
// original for material, geometry, normal capture and native-light ownership.
class NorthlightNativeMoreLightRenderer {
    using Kind=NorthlightNativeMoreLightShader::Kind;
    struct Entry {
        IDirect3DVertexShader9* source=nullptr;IDirect3DVertexShader9* expanded=nullptr;Kind kind=Kind::None;
        IDirect3DVertexShader9* material=nullptr;bool materialChecked=false;
        ~Entry(){if(material)material->Release();if(expanded)expanded->Release();if(source)source->Release();}
    };
    IDirect3DDevice9* device;
    std::unordered_map<IDirect3DVertexShader9*,Kind> kinds;
    mutable IDirect3DVertexShader9* lastShader=nullptr;
    mutable Kind lastKind=Kind::None;
    std::unordered_map<IDirect3DVertexShader9*,std::unique_ptr<Entry>> sources,derived;
    static unsigned rgbOffset(bool terrain,unsigned slot){return terrain?12*slot+4:4*slot;}
    static bool extraRgb(bool terrain,const float* bank,unsigned allowed){
        for(unsigned slot=0;slot<allowed;++slot){
            const float* rgb=bank+rgbOffset(terrain,slot);
            if(rgb[0]!=0.f||rgb[1]!=0.f||rgb[2]!=0.f)return true;
        }
        return false;
    }
    template<class Mirror> static const float* mirroredBank(const Mirror* mirror,unsigned rows){
        if(!mirror||!mirror->heldByThisThread()||!mirror->active())return nullptr;
        for(unsigned i=236;i<236+rows;++i)if(!mirror->vsFloatKnown[i])return nullptr;
        return mirror->vsFloat[236];
    }
    template<class Handoff> static void prepareBank(bool terrain,float* bank,unsigned allowed,unsigned count,
                                                     Handoff& handoff,bool handoffActive){
        for(unsigned slot=allowed;slot<count;++slot)std::fill_n(bank+rgbOffset(terrain,slot),3,0.f);
        if(handoffActive)handoff(terrain,bank);
    }
    Entry* prepare(IDirect3DVertexShader9* source,bool terrain,const DWORD* words=nullptr,size_t count=0,bool registration=false){
        auto old=sources.find(source);if(old!=sources.end())return old->second.get();
        if(!registration){auto found=derived.find(source);if(found!=derived.end())return found->second.get();}
        auto entry=std::make_unique<Entry>();entry->source=source;source->AddRef();
        std::vector<DWORD> saved;
        if(!words){UINT bytes=0;if(FAILED(source->GetFunction(nullptr,&bytes))||bytes<8||bytes>16384||bytes%4)return nullptr;
            saved.resize(bytes/4);if(FAILED(source->GetFunction(saved.data(),&bytes)))return nullptr;words=saved.data();count=saved.size();}
        std::vector<std::uint32_t> output;Kind kind=Kind::None;bool already=false;
        if(NorthlightNativeMoreLightShader::transform(reinterpret_cast<const std::uint32_t*>(words),count,terrain,output,kind,already)){
            if(already||SUCCEEDED(device->CreateVertexShader(reinterpret_cast<const DWORD*>(output.data()),&entry->expanded)))entry->kind=kind;
        }
        // Lightweight capabilities outlive bounded COM/program caches. Unknown
        // original registrations cannot evict a ready source variant.
        const bool original=registration||kinds.count(source)!=0;
        if(original&&entry->kind==Kind::None)return nullptr;
        auto& entries=original?sources:derived;if(entries.size()>=512)entries.clear();
        auto* result=entry.get();entries.emplace(source,std::move(entry));return result;
    }
public:
    unsigned modelLimit=8,terrainLimit=8;bool restoreFailed=false;
    explicit NorthlightNativeMoreLightRenderer(IDirect3DDevice9* d):device(d){}
    void registerShader(IDirect3DVertexShader9* shader,const DWORD* words,size_t count,bool terrain){
        lastShader=nullptr;lastKind=Kind::None;
        kinds.erase(shader);sources.erase(shader);derived.erase(shader);if(!shader)return;
        if(auto* entry=prepare(shader,terrain,words,count,true))kinds[shader]=entry->kind;
    }
    Kind kind(IDirect3DVertexShader9* shader)const{
        if(shader==lastShader)return lastKind;
        const auto i=kinds.find(shader);lastShader=shader;
        return lastKind=i==kinds.end()?Kind::None:i->second;
    }
    Kind kind(IDirect3DVertexShader9* vertex,IDirect3DPixelShader9* pixel,const NorthlightNativePOM* pom)const{
        // POM forwards clip position through a temporary. Its private vertex
        // program is absent from the game's shader registry. Only the material
        // factory's live pair can inherit the original light layout.
        return kind(pom&&pom->matches(vertex,pixel)?pom->originalVS:vertex);
    }
    void limits(unsigned models,unsigned terrain){modelLimit=std::clamp(models,4u,8u);terrainLimit=std::clamp(terrain,3u,8u);}
    void deviceReset(){restoreFailed=false;}
    // A native four-light program must be expanded before lifting its final
    // colour clamp. Its eight-light variant already has the complete bank.
    bool needsExpansion(IDirect3DVertexShader9* source)const{
        const auto i=sources.find(source);
        return i!=sources.end()&&i->second->expanded;
    }
    bool alreadyExpandedModel(IDirect3DVertexShader9* original,IDirect3DVertexShader9* variant)const{
        if(restoreFailed||modelLimit!=8||kind(original)!=Kind::Model)return false;
        const auto i=derived.find(variant);
        return i!=derived.end()&&i->second->kind==Kind::Model&&!i->second->expanded;
    }
    IDirect3DVertexShader9* expandedMaterialVertex(IDirect3DVertexShader9* source,IDirect3DVertexShader9* bound){
        const auto it=sources.find(source);
        if(it==sources.end()||it->second->kind!=Kind::Model||it->second->expanded!=bound)return nullptr;
        auto& entry=*it->second;
        if(entry.materialChecked)return entry.material;
        entry.materialChecked=true;
        // The lighting patch preserves vertex outputs. Forward the position
        // from its proven variant with the same TEXCOORD7 used by M2 capture.
        try{
            UINT bytes=0;
            if(FAILED(bound->GetFunction(nullptr,&bytes))||bytes<8||bytes>16384||bytes%4)return nullptr;
            std::vector<DWORD> code(bytes/4);
            std::vector<std::uint32_t> patched;
            if(SUCCEEDED(bound->GetFunction(code.data(),&bytes))&&bytes==code.size()*sizeof(DWORD)&&
               !NorthlightWaterShaderPatch::patch(reinterpret_cast<const std::uint32_t*>(code.data()),code.size(),patched))
                device->CreateVertexShader(reinterpret_cast<const DWORD*>(patched.data()),&entry.material);
            return entry.material;
        }catch(const std::bad_alloc&){return nullptr;}
    }
    // A four-light model uses its source program when the effective extra RGB
    // is zero. An admitted particle pair can then keep the original bindings.
    template<class Mirror,class Handoff> bool keepsModelState(IDirect3DVertexShader9* shader,const Mirror* mirror,Handoff handoff,bool handoffActive){
        if(restoreFailed)return false;
        const auto it=sources.find(shader);
        if(it==sources.end()||it->second->kind!=Kind::Model)return false;
        const bool expanded=it->second->expanded!=nullptr;
        const unsigned allowed=modelLimit-4;
        if(expanded&&!allowed)return true;
        if(!expanded&&allowed==4&&!handoffActive)return true;
        float before[44],after[44];
        const float* bank=mirroredBank(mirror,11);
        if(!bank){
            if(FAILED(device->GetVertexShaderConstantF(236,before,11)))return false;
            bank=before;
        }
        std::copy_n(bank,44,after);
        prepareBank(false,after,allowed,4,handoff,handoffActive);
        return expanded?!extraRgb(false,after,allowed):std::memcmp(bank,after,sizeof after)==0;
    }
    template<class Mirror,class Handoff,class Draw> HRESULT draw(Kind expected,const Mirror* mirror,Handoff handoff,Draw submit,bool handoffActive=true,
                                                                const NorthlightNativePOM* pom=nullptr){
        if(restoreFailed)return E_FAIL;
        if(expected==Kind::None)return submit();
        // The current binding is stable under the mirror gate. Borrow only
        // until a shader swap, which needs its own reference for restoration.
        const bool known=mirror&&mirror->heldByThisThread()&&mirror->active()&&mirror->vertexShaderKnown;
        IDirect3DVertexShader9* current=known?mirror->vertexShader:nullptr;
        if(!known&&FAILED(device->GetVertexShader(&current)))return submit();
        if(!current)return submit();
        struct Hold {IDirect3DVertexShader9* value;~Hold(){if(value)value->Release();}} held{known?nullptr:current};
        Entry* entry=nullptr;
        try{
            if(pom&&pom->vs==current){
                // A draw wrapper may replace one program after classification.
                // Check the effective pair again at the actual submission.
                const bool cached=known&&mirror->pixelShaderKnown;
                IDirect3DPixelShader9* pixel=cached?mirror->pixelShader:nullptr;
                if(!cached&&FAILED(device->GetPixelShader(&pixel)))return submit();
                const bool matched=pom->matches(current,pixel);
                if(!cached&&pixel)pixel->Release();
                if(!matched)return submit();
                // A pre-expanded client shader still reads c236+ under POM.
                // Apply the same ownership and slot limit to that bank without
                // swapping out the material shader or losing its varyings.
                entry=prepare(pom->originalVS,expected==Kind::Terrain);
                if(entry&&entry->expanded)return submit();
            }else entry=prepare(current,expected==Kind::Terrain);
        }catch(const std::bad_alloc&){return submit();}
        if(!entry||entry->kind!=expected)return submit();
        const unsigned registers=expected==Kind::Terrain?15:11,count=expected==Kind::Terrain?5:4;
        const unsigned allowed=expected==Kind::Terrain?terrainLimit-3:modelLimit-4;
        if(entry->expanded&&!allowed)return submit(); // The source already computes exactly the native base.
        const bool unchanged=allowed==count&&!handoffActive;
        if(!entry->expanded&&unchanged)return submit(); // Already eight: no constants or private binding needed.
        float before[60],after[60];unsigned first=0,last=0;
        const unsigned readCount=unchanged&&expected==Kind::Model?4:registers;
        const float* cached=mirroredBank(mirror,readCount);
        const float* bank=cached?cached:before;
        if(!cached&&FAILED(device->GetVertexShaderConstantF(236,before,readCount)))return submit();
        if(!unchanged){
            std::copy_n(bank,4*registers,after);
            prepareBank(expected==Kind::Terrain,after,allowed,count,handoff,handoffActive);
            if(entry->expanded&&!extraRgb(expected==Kind::Terrain,after,allowed))return submit();
            if(std::memcmp(bank,after,registers*4*sizeof(float))){
                last=registers;
                while(first<last&&!std::memcmp(bank+4*first,after+4*first,4*sizeof(float)))++first;
                while(last>first&&!std::memcmp(bank+4*(last-1),after+4*(last-1),4*sizeof(float)))--last;
                if(cached)std::copy(bank+4*first,bank+4*last,before+4*first);
            }
        }else if(entry->expanded&&!extraRgb(expected==Kind::Terrain,bank,allowed))return submit();
        if(known&&entry->expanded){current->AddRef();held.value=current;}
        bool constantsSet=false;
        const auto retry=[](auto action){return SUCCEEDED(action())||SUCCEEDED(action());};
        const auto restore=[&]{bool ok=true;if(constantsSet)ok=retry([&]{return device->SetVertexShaderConstantF(236+first,before+4*first,last-first);});
            if(entry->expanded)ok=retry([&]{return device->SetVertexShader(current);})&&ok;if(!ok)restoreFailed=true;return ok;};
        if(entry->expanded&&FAILED(device->SetVertexShader(entry->expanded)))return restore()?submit():E_FAIL;
        if(last>first){constantsSet=true;if(FAILED(device->SetVertexShaderConstantF(236+first,after+4*first,last-first)))return restore()?submit():E_FAIL;}
        struct Restore {decltype(restore)& action;bool done=false;~Restore(){if(!done)action();}} saved{restore};
        const HRESULT result=submit();const bool ok=restore();saved.done=true;return ok?result:E_FAIL;
    }
};
