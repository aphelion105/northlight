#pragma once
#include <cstdint>

// One indexed submission owns these observations. The device gate serializes
// access. Each loan checks the state that established its proof.
namespace NorthlightM2Receiver {
struct Counters {
    unsigned warmMaterials=0;
    unsigned direct=0,eligible=0,started=0,continued=0,checked=0,avoided=0,longest=0;
    unsigned materials=0,shadows=0,lightChecks=0,lightLoans=0,candidates=0,ready=0,draws=0,parked=0,claimed=0,verified=0,failures=0;
};
struct Output {
    IDirect3DVertexShader9* vertex=nullptr;
    IDirect3DPixelShader9* pixel=nullptr;
    IDirect3DSurface9* target=nullptr;
};
struct Input {
    IDirect3DVertexShader9* original;
    IDirect3DVertexShader9* material;
    IDirect3DPixelShader9* pixel;
    IDirect3DSurface9* color;
    IDirect3DSurface9* depth;
    const D3DVIEWPORT9& viewport;
    DWORD zfunc;
};
struct Plan {
    Counters* stats=nullptr;
    IDirect3DVertexShader9* shader=nullptr;
    std::uint64_t rasterSerial=0,cameraReset=0,cameraVersion=0;
    bool warmInputs=false;
    DWORD color=0;
    const float* lightCamera=nullptr;
    float projection[3];
    void* owner=nullptr;
    bool (*select)(void*,const Input&,Output&)=nullptr;
    bool submitted=false,audit=false,verify=false,direct=false,batch=false,resident=false;
    Output expected;
    IDirect3DSurface9* materialTarget=nullptr;
    ~Plan(){if(materialTarget)++stats->failures;}
    // In audit mode the original submission still binds both stages.
    // Observe the actual device only at the physical draw boundary.
    void check(IDirect3DDevice9* real){
        if(!materialTarget)return;
        IDirect3DVertexShader9* vs=nullptr;IDirect3DPixelShader9* ps=nullptr;
        IDirect3DSurface9 *a=nullptr,*b=nullptr;
        const bool same=SUCCEEDED(real->GetVertexShader(&vs))&&vs==expected.vertex&&
            SUCCEEDED(real->GetPixelShader(&ps))&&ps==expected.pixel&&
            SUCCEEDED(real->GetRenderTarget(1,&a))&&a==expected.target&&
            SUCCEEDED(real->GetRenderTarget(3,&b))&&b==materialTarget;
        if(vs)vs->Release();if(ps)ps->Release();if(a)a->Release();if(b)b->Release();
        if(same)++stats->verified;else ++stats->failures;
        materialTarget=nullptr;
    }

    template<class Mirror> void material(const Mirror& m,IDirect3DVertexShader9* vs,DWORD rgb,DWORD write){
        if(!write||(rgb&7)!=7||!m.active()||!m.heldByThisThread()||!m.vertexShaderKnown||m.vertexShader!=vs||
           !m.renderStateKnown[D3DRS_ALPHABLENDENABLE]||m.renderStates[D3DRS_ALPHABLENDENABLE]||
           !m.renderStateKnown[D3DRS_ALPHATESTENABLE]||m.renderStates[D3DRS_ALPHATESTENABLE])return;
        shader=vs;color=rgb;rasterSerial=m.mutations;
        ++stats->materials;
    }
    template<class Mirror> bool shadow(const Mirror& m,IDirect3DVertexShader9* vs,DWORD* values)const{
        if(!shader||shader!=vs||rasterSerial!=m.mutations||!m.heldByThisThread()||!m.active()||
           !m.vertexShaderKnown||m.vertexShader!=vs)return false;
        values[0]=color;values[1]=values[2]=FALSE;
        ++stats->shadows;
        return true;
    }
    // Both light consumers use the same finite-checked projection and device
    // bank. Native shadow admission has different NaN semantics and stays separate.
    template<class Mirror> void camera(const Mirror& m,const float* rows,const float* scene){
        if(!m.active()||!m.heldByThisThread())return;
        // Stencil ownership can change between the two light consumers.
        // Projection c2..c5 lives wholly in float block zero. Keep the
        // earlier proof across unrelated writes, never across bank resets.
        static_assert(NorthlightConstantEpoch::BlockRegisters>=6);
        if(warmInputs){
            if(rows!=m.vsFloat[2]||m.constantEpoch.overflow()){lightCamera=nullptr;return;}
            cameraReset=m.constantEpoch.live().reset;
            cameraVersion=m.constantEpoch.live().floatBlock[0];
        }else cameraVersion=m.mutations;
        lightCamera=rows;
        for(unsigned i=0;i<3;++i)projection[i]=scene[i];
        ++stats->lightChecks;
    }
    template<class Mirror> bool sameCamera(const Mirror& m,const float* rows,const float* scene)const{
        if(!lightCamera||lightCamera!=rows||!m.active()||!m.heldByThisThread())return false;
        if(warmInputs){
            if(rows!=m.vsFloat[2]||m.constantEpoch.overflow()||cameraReset!=m.constantEpoch.live().reset||
               cameraVersion!=m.constantEpoch.live().floatBlock[0])return false;
        }else if(cameraVersion!=m.mutations)return false;
        for(unsigned i=0;i<3;++i)if(projection[i]!=scene[i])return false;
        ++stats->lightLoans;
        return true;
    }
};
struct Scope {
    Plan*& slot;
    Plan* previous;
    Scope(Plan*& binding,Plan* current):slot(binding),previous(binding){slot=current;}
    ~Scope(){slot=previous;}
    Scope(const Scope&)=delete;
};
} // namespace NorthlightM2Receiver
