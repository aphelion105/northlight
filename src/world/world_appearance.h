#pragma once
#include "grade_lut_binding.h"
#include "hdr_compiled_shaders.h"
#include "world_composite.h"

class NorthlightWorldAppearance {
    NorthlightGradeLut::Worker worker;
    NorthlightGradeLut::Requests requests;
    NorthlightTone::BakeKeys uploaded{};
    uint64_t attempted=0;
    std::array<IDirect3DVolumeTexture9*,NorthlightTone::StopCount> tables{};
    IDirect3DPixelShader9* shader=nullptr;
    IDirect3DTexture9* colour=nullptr;
    IDirect3DSurface9* surface=nullptr;
    D3DSURFACE_DESC layout{};

    template<class T> static void release(T*& pointer){
        if(pointer)pointer->Release();
        pointer=nullptr;
    }

    static IDirect3DVolumeTexture9* upload(IDirect3DDevice9* d,const NorthlightGradeLut::Volume& volume){
        constexpr UINT n=NorthlightTone::CubeSize;
        constexpr UINT rowBytes=n*4*sizeof(uint16_t);
        IDirect3DVolumeTexture9 *texture=nullptr,*staging=nullptr;
        if(FAILED(d->CreateVolumeTexture(n,n,n,1,0,D3DFMT_A16B16G16R16,D3DPOOL_SYSTEMMEM,&staging,nullptr)))
            return nullptr;
        D3DLOCKED_BOX box{};
        bool ready=false;
        if(SUCCEEDED(staging->LockBox(0,&box,nullptr,0))){
            ready=box.pBits&&box.RowPitch>=INT(rowBytes)&&box.SlicePitch>=box.RowPitch*INT(n);
            if(ready){
                const auto* source=reinterpret_cast<const uint8_t*>(volume.rgba.data());
                auto* destination=static_cast<uint8_t*>(box.pBits);
                for(UINT slice=0;slice<n;++slice)for(UINT y=0;y<n;++y)
                    std::memcpy(destination+slice*box.SlicePitch+y*box.RowPitch,source+(slice*n+y)*rowBytes,rowBytes);
            }
            ready=SUCCEEDED(staging->UnlockBox(0))&&ready;
        }
        if(ready&&SUCCEEDED(d->CreateVolumeTexture(n,n,n,1,0,D3DFMT_A16B16G16R16,D3DPOOL_DEFAULT,&texture,nullptr)))
            if(FAILED(d->UpdateTexture(staging,texture)))release(texture);
        staging->Release();
        return texture;
    }

public:
    ~NorthlightWorldAppearance(){reset();}
    void reset(){
        for(auto& table:tables)release(table);
        release(shader);release(surface);release(colour);
        attempted=0;layout={};
    }

    // Retain the composition target until the last fallback. A failed
    // allocation in another world pass can release all screen resources
    // even if the dimensions have not changed. The frame owns the shader.
    struct Stage {
        IDirect3DSurface9* source=nullptr;
        IDirect3DPixelShader9* copy=nullptr;

#if defined(_WIN32) && !defined(_WIN64)
        Stage()=default;
        Stage(IDirect3DSurface9* target,IDirect3DPixelShader9* shader):source(target),copy(shader){
            if(source)source->AddRef();
        }
        Stage(const Stage& other):Stage(other.source,other.copy){}
        Stage& operator=(Stage other){
            std::swap(source,other.source);copy=other.copy;
            return *this;
        }
        ~Stage(){release(source);}
#endif
        HRESULT restore(IDirect3DDevice9* d,IDirect3DSurface9* target)const{
            HRESULT hr=d->SetTexture(0,nullptr);
            if(SUCCEEDED(hr))hr=d->SetRenderTarget(0,target);
            return SUCCEEDED(hr)?d->StretchRect(source,nullptr,target,nullptr,D3DTEXF_NONE):hr;
        }
    };
#if defined(_WIN32) && !defined(_WIN64)
    Stage stage(IDirect3DSurface9* target,IDirect3DPixelShader9* copy,
                const NorthlightTone::BakeKeys& keys,const NorthlightTone::TimeWeights& time)const{
        // Warm frames only. Keep the existing worker publication and upload boundary.
        if(!target||!copy||!surface||target==surface||!shader||layout.Format!=D3DFMT_A16B16G16R16F||
           !((tables[0]&&time.day>0)||(tables[1]&&time.dusk>0)||(tables[2]&&time.night>0)))return {};
        if(!requests.ready(keys))return {};
        D3DSURFACE_DESC desc{};
        if(FAILED(target->GetDesc(&desc))||desc.MultiSampleType!=D3DMULTISAMPLE_NONE||
           desc.Format!=layout.Format||desc.Width!=layout.Width||desc.Height!=layout.Height)return {};
        return {surface,copy};
    }
#endif

    template<class State,class Quad>
    bool draw(IDirect3DDevice9* d,IDirect3DSurface9* target,IDirect3DSurface9* nameDepth,
              const NorthlightTone::BakeKeys& keys,const NorthlightTone::TimeWeights& time,bool hdr,State state,Quad quad,const Stage& staged){
        const auto& result=requests.resolve(worker,keys);
        if(!result)return false;
        if(result->serial!=attempted){
            attempted=result->serial;
            for(unsigned i=0;i<tables.size();++i){
                if(!result->volumes[i]){release(tables[i]);continue;}
                const auto binding=NorthlightGradeLut::binding(*result,i,uploaded,tables[i]!=nullptr);
                if(!binding.upload&&binding.source==i)continue;
                release(tables[i]);
                if(binding.source!=i&&tables[binding.source]){
                    tables[i]=tables[binding.source];
                    tables[i]->AddRef();
                }else tables[i]=upload(d,*result->volumes[i]);
            }
            uploaded=keys;
        }
        float weights[4]={tables[0]?time.day:0.f,tables[1]?time.dusk:0.f,tables[2]?time.night:0.f,hdr?1.f:0.f};
        if(weights[0]+weights[1]+weights[2]<=0.f)return false;
        if(!shader&&FAILED(d->CreatePixelShader(reinterpret_cast<const DWORD*>(kRegionalAppearance),&shader)))return false;
        D3DSURFACE_DESC desc{};
        if(!target||FAILED(target->GetDesc(&desc)))return false;
        if(staged.source&&(surface!=staged.source||desc.Width!=layout.Width||desc.Height!=layout.Height||
                           desc.Format!=layout.Format))return false;
        if(desc.Width!=layout.Width||desc.Height!=layout.Height||desc.Format!=layout.Format){
            release(surface);release(colour);layout=desc;
        }
        const auto check=[](HRESULT hr,const char*){return SUCCEEDED(hr);};
        if(!NorthlightWorldRenderTarget::ensure(d,desc.Width,desc.Height,desc.Format,colour,surface,check,
                                                "appearance scene copy","appearance scene surface"))return false;
        state(); // The enclosing frame state owns restoration.
        if((!staged.source&&FAILED(d->StretchRect(target,nullptr,surface,nullptr,D3DTEXF_NONE)))||
           FAILED(d->SetRenderTarget(0,target))||FAILED(d->SetTexture(0,colour))||
           FAILED(d->SetPixelShader(shader))||FAILED(d->SetPixelShaderConstantF(1,weights,1)))return false;
        for(unsigned i=0;i<tables.size();++i){
            const auto slot=i+1;
            if(FAILED(d->SetTexture(slot,tables[i]))||FAILED(d->SetSamplerState(slot,D3DSAMP_ADDRESSW,D3DTADDRESS_CLAMP))||
               FAILED(d->SetSamplerState(slot,D3DSAMP_MINFILTER,D3DTEXF_LINEAR))||
               FAILED(d->SetSamplerState(slot,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR)))return false;
        }
        NameMaskCompositeBind mask(d,nameDepth);
#if defined(_WIN32) && !defined(_WIN64)
        if(staged.source){
            if(!mask.bound)return false;
            // Preserve the actual post-world names, including resolved alpha.
            // POINT copies one FP16 texel. Keep the original LINEAR LUT input.
            if(FAILED(d->SetRenderState(D3DRS_STENCILREF,NorthlightNameStencil::kBit))||
               FAILED(d->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT))||
               FAILED(d->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT))||
               FAILED(d->SetPixelShader(staged.copy))||FAILED(quad())||
               FAILED(d->SetRenderState(D3DRS_STENCILREF,0))||
               FAILED(d->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR))||
               FAILED(d->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR))||
               FAILED(d->SetPixelShader(shader)))return false;
        }
#endif
        return SUCCEEDED(quad());
    }
};
