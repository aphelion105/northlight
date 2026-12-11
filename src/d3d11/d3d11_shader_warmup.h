#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>

namespace nl11 {
class ShaderWarmup {
    std::vector<Microsoft::WRL::ComPtr<ID3D11DeviceChild>> shaders;
    ULONGLONG finished=0;
    unsigned completed=0,failed=0;
    bool started=false;
public:
    static unsigned total();
    void advance(ID3D11Device* device);
    bool visible()const;
    unsigned completedCount()const{return completed;}
    unsigned failedCount()const{return failed;}
};
}
