#pragma once
#include <windows.h>
#include <wrl/client.h>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace NorthlightShaderWarmup {
// One owner per device and shader stage. Register only immutable bytecode
// from the loaded asset bundle before exposing the device. Dynamic shader
// buffers can be reused for different programs at the same address.
template<class Shader>
class Objects {
    std::unordered_map<const void*,Microsoft::WRL::ComPtr<Shader>> slots_;
    std::mutex lock_;
public:
    void track(const void* code){slots_.try_emplace(code);}

    // A real draw can request a shader before its turn in the warm-up.
    // The first successful creator supplies both callers.
    template<class Create>
    HRESULT request(const void* code,Shader** out,Create&& create){
        auto it=slots_.find(code);
        if(it==slots_.end()||!out)return create(out);
        std::lock_guard<std::mutex> guard(lock_);
        auto& slot=it->second;
        if(slot)return slot.CopyTo(out);
        const HRESULT hr=create(out);
        if(SUCCEEDED(hr)&&*out)slot=*out;
        return hr;
    }

    template<class Create>
    HRESULT warm(const void* code,Create&& create){
        auto it=slots_.find(code);
        if(it==slots_.end())return E_INVALIDARG;
        std::lock_guard<std::mutex> guard(lock_);
        auto& slot=it->second;
        if(slot)return S_OK;
        Microsoft::WRL::ComPtr<Shader> result;
        const HRESULT hr=create(result.GetAddressOf());
        if(SUCCEEDED(hr))slot=std::move(result);
        return hr;
    }
};
} // namespace NorthlightShaderWarmup
