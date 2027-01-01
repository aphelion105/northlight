#include "d3d11_shader_warmup.h"
#include "shader_warmup_batch.h"
#include <cstdio>
#include <iterator>
#include <type_traits>
#include <utility>
#include <reshade.hpp>

namespace {
enum class Stage { vs, ps, gs, hs, ds, cs };
struct Entry { Stage stage; const BYTE* bytes; size_t size; const char* name; };
}
#include "startup_shader_catalog.inl"

namespace nl11 {
unsigned ShaderWarmup::total(){return unsigned(std::size(Shaders));}

bool ShaderWarmup::visible()const{
    return completed<total()||(finished&&GetTickCount64()-finished<650);
}

void ShaderWarmup::advance(ID3D11Device* device){
    if(completed==total())return;
    if(!started){started=true;return;} // Present the loading card first.
    NorthlightShaderWarmup::advance(completed,total(),[&](unsigned index){
        const auto& shader=Shaders[index];
        // D3D11 shader objects are device-specific. Recreate them from the
        // current build's DXBC, including all offline feature variants.
        const auto create=[&](auto function, auto* type){
            using Shader=std::remove_pointer_t<decltype(type)>;
            Microsoft::WRL::ComPtr<Shader> result;
            const HRESULT hr=(device->*function)(shader.bytes,shader.size,nullptr,result.GetAddressOf());
            if(SUCCEEDED(hr))shaders.emplace_back(std::move(result));
            return hr;
        };
        HRESULT hr=E_INVALIDARG;
        switch(shader.stage){
            case Stage::vs: hr=create(&ID3D11Device::CreateVertexShader,static_cast<ID3D11VertexShader*>(nullptr));break;
            case Stage::ps: hr=create(&ID3D11Device::CreatePixelShader,static_cast<ID3D11PixelShader*>(nullptr));break;
            case Stage::gs: hr=create(&ID3D11Device::CreateGeometryShader,static_cast<ID3D11GeometryShader*>(nullptr));break;
            case Stage::hs: hr=create(&ID3D11Device::CreateHullShader,static_cast<ID3D11HullShader*>(nullptr));break;
            case Stage::ds: hr=create(&ID3D11Device::CreateDomainShader,static_cast<ID3D11DomainShader*>(nullptr));break;
            case Stage::cs: hr=create(&ID3D11Device::CreateComputeShader,static_cast<ID3D11ComputeShader*>(nullptr));break;
        }
        if(FAILED(hr)){
            ++failed;
            char msg[168];std::snprintf(msg,sizeof msg,"Northlight D3D11 shader warm-up failed: %s (0x%08lx)",shader.name,(unsigned long)hr);
            reshade::log::message(reshade::log::level::warning,msg);
        }
        return true;
    });
    if(completed==total()){
        finished=GetTickCount64();
        char msg[128];std::snprintf(msg,sizeof msg,"Northlight D3D11 shader warm-up passed=%u total=%u failed=%u",completed-failed,completed,failed);
        reshade::log::message(reshade::log::level::info,msg);
    }
}
}
