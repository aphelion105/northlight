#pragma once
#include "native_hdr_lighting.h"
#include <unordered_map>

namespace NorthlightHdr {
class SceneLighting {
    using Kind=NorthlightNativeHdrLighting::Surface;
    using Shader=IDirect3DVertexShader9;
    struct Entry {
        Shader* source=nullptr;
        Shader* variant=nullptr;
        ~Entry(){if(variant)variant->Release();if(source)source->Release();}
    };
    // Registration belongs to the logical game shader. The actual program can
    // also include a material, normal MRT or an expanded point-light bank.
    std::unordered_map<Shader*,Kind> families;
    std::unordered_map<Shader*,Entry> variants;
    // Bound misses separately. An unsupported normal/skin variant must not
    // permanently use a slot needed by a later zone's stock light shaders.
    std::array<Shader*,128> misses{};
    unsigned nextMiss=0;
    mutable Shader* lastRegistered=nullptr;
    mutable Kind lastKind=Kind::None;
    Shader* lastSource=nullptr;
    Shader* lastVariant=nullptr;
    Shader* variant(IDirect3DDevice9* d,Shader* source,Kind kind)try{
        if(source==lastSource)return lastVariant;
        auto it=variants.find(source);
        if(it!=variants.end()){
            if(it->second.variant){lastSource=source;lastVariant=it->second.variant;}
            return it->second.variant;
        }
        if(variants.size()>=4096)return nullptr;
        auto& entry=variants[source];
        source->AddRef();entry.source=source;
        const auto reject=[&]()->Shader*{
            auto& previous=misses[nextMiss++%misses.size()];
            if(previous)variants.erase(previous);
            previous=source;return nullptr;
        };
        UINT bytes=0;
        if(FAILED(source->GetFunction(nullptr,&bytes))||bytes<12||bytes%4||bytes>4096*4)return reject();
        std::vector<std::uint32_t> code(bytes/4),result;
        if(FAILED(source->GetFunction(code.data(),&bytes))||
           !NorthlightNativeHdrLighting::transform(code.data(),code.size(),kind==Kind::Terrain,result,kind==Kind::SelfLit))return reject();
        if(FAILED(d->CreateVertexShader(reinterpret_cast<const DWORD*>(result.data()),&entry.variant)))return reject();
        lastSource=source;lastVariant=entry.variant;
        return entry.variant;
    }catch(const std::bad_alloc&){return nullptr;}
public:
    void registerShader(Shader* shader,bool terrain,bool diffuse,bool selfLit){
        lastRegistered=nullptr;lastKind=Kind::None;
        if(!terrain&&!diffuse&&!selfLit)families.erase(shader);
        else families[shader]=terrain?Kind::Terrain:selfLit?Kind::SelfLit:Kind::Model;
    }
    void reset(){
        lastRegistered=lastSource=lastVariant=nullptr;lastKind=Kind::None;
        variants.clear();misses.fill(nullptr);nextMiss=0;
    }
    Kind kind(Shader* shader)const{
        if(shader==lastRegistered)return lastKind;
        auto it=families.find(shader);
        lastRegistered=shader;
        lastKind=it==families.end()?Kind::None:it->second;
        return lastKind;
    }
    Shader* normal(IDirect3DDevice9* d,Shader* original,Shader* program){
        if(!program||kind(original)!=Kind::Model)return program;
        auto* lifted=variant(d,program,Kind::Model);
        return lifted?lifted:program;
    }
    template<class Device,class Draw> HRESULT draw(Device* d,Kind kind,Draw submit){
        if(kind==Kind::None)return submit();
        Shader* actual=nullptr;
        const bool borrowed=d->peekVertexShader(actual);
        if(!borrowed&&FAILED(d->GetVertexShader(&actual)))return submit();
        struct Held {Shader* p;~Held(){if(p)p->Release();}} held{borrowed?nullptr:actual};
        // A combined MRT variant was selected during material preparation.
        // Never derive another program from that same physical binding.
        if(actual==lastVariant)return submit();
        auto* replacement=actual?variant(d,actual,kind):nullptr;
        if(!replacement)return submit();
        // Keep the game shader and its hash visible outside this physical draw.
        struct Restore {
            Device* device;Shader* shader;
            ~Restore(){if(shader)device->SetVertexShader(shader);}
        } restore{d,actual};
        if(FAILED(d->SetVertexShader(replacement))){
            if(FAILED(d->SetVertexShader(actual)))return E_FAIL;
            restore.shader=nullptr;return submit();
        }
        const HRESULT result=submit();
        if(FAILED(d->SetVertexShader(actual)))return E_FAIL;
        restore.shader=nullptr;
        return result;
    }
};
}
