#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include "hdr_presentation.h"
#include "hdr_compiled_shaders.h"
#include "hdr_quad.h"
#include "saved_state.h"
#include "memory_admission_probe.h"

namespace NorthlightHdr {
namespace Pipeline=NorthlightHdrPipeline;
// Scene values use a relative linear white of 1. Display nits enter only in
// the last pass. The legacy scene and owned HDR radiance remain distinct until
// composition, so expansion cannot boost Northlight's sources or the UI.
class Frame {
    template<class T> static void release(T*& value){if(value){value->Release();value=nullptr;}}
    struct Target {
        IDirect3DTexture9* texture=nullptr;IDirect3DSurface9* surface=nullptr;
        void reset(){release(surface);release(texture);}
        HRESULT create(IDirect3DDevice9* device,unsigned width,unsigned height){
            if(texture)return S_OK;
            HRESULT hr=device->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,D3DFMT_A16B16G16R16F,D3DPOOL_DEFAULT,&texture,nullptr);
            if(SUCCEEDED(hr))hr=texture->GetSurfaceLevel(0,&surface);
            if(FAILED(hr))reset();return hr;
        }
    } linear,ui,meter64,meter8,legacyStatistics,worldStatistics,history[2],bloomTargets[2],wideTargets[3],wideCompanion;
    IDirect3DPixelShader9 *uiGrade=nullptr,*uiGradeOnly=nullptr,*uiOutput=nullptr;
    float uiWhite=0;
    bool uiUnavailable=false,uiResolved=false;
    IDirect3DPixelShader9 *wideHorizontal=nullptr,*wideVertical=nullptr,*wideResolve=nullptr;
    bool wideFailed=false,widePaired=false;
    NorthlightMemoryAdmission::Probe wideAdmission;
    IDirect3DPixelShader9 *decode=nullptr,*meter=nullptr,*reduce=nullptr,*adapt=nullptr,*bloom=nullptr,*bloomVertical=nullptr,*output=nullptr,*constant=nullptr,*copy=nullptr,*legacyComposite=nullptr,*outputOnly=nullptr,*legacyEncode=nullptr;
    unsigned width=0,height=0,historyIndex=0;bool historyReady=false,worldWasValid=false;
    float restoredExposure=0;bool restoredReady=false;
    bool skyResidual=false,skyResolved=false;

    bool prepareNativeUi(IDirect3DDevice9* device,bool legacy,float white){
        if(uiUnavailable||!(white>0))return false;
        auto& grade=legacy?uiGrade:uiGradeOnly;
        const auto* code=legacy?kHdrWorldForNativeUi:kHdrWorldForNativeUiOnly;
        if((!grade&&FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(code),&grade)))||
           (!uiOutput&&FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdrNativeUiOutput),&uiOutput)))||
           FAILED(ui.create(device,width,height))){
            uiUnavailable=true;return false; // Retain the linear UI path under memory pressure.
        }
        float row[4];Pipeline::uiRow(row,white);
        if(FAILED(device->SetPixelShaderConstantF(7,row,1)))return false;
        uiWhite=white;return true;
    }

    void resetWide(){
        for(auto& target:wideTargets)target.reset();wideCompanion.reset();release(wideHorizontal);release(wideVertical);release(wideResolve);
        wideFailed=widePaired=false;wideAdmission.invalidate();
    }
    bool ensureWide(IDirect3DDevice9* device){
        if(wideFailed)return false;
        if(wideTargets[2].texture)return true;
        D3DCAPS9 caps{};
        widePaired=SUCCEEDED(device->GetDeviceCaps(&caps))&&caps.NumSimultaneousRTs>=2&&(caps.PrimitiveMiscCaps&D3DPMISCCAPS_INDEPENDENTWRITEMASKS);
        const auto budget=NorthlightGeometryMemory::defaultTargetBudget();
        const auto sample=wideAdmission.sample(budget,
            [](std::uint64_t& available){MEMORYSTATUSEX info{};info.dwLength=sizeof info;
                if(!GlobalMemoryStatusEx(&info))return false;available=NorthlightGeometryMemory::corrected(info.ullAvailVirtual);return true;},
            [](std::uint64_t address,NorthlightMemoryAdmission::Region& out){MEMORY_BASIC_INFORMATION region{};
                if(VirtualQuery(reinterpret_cast<const void*>(std::uintptr_t(address)),&region,sizeof region)!=sizeof region)return false;
                out={std::uint64_t(reinterpret_cast<std::uintptr_t>(region.BaseAddress)),std::uint64_t(region.RegionSize),region.State==MEM_FREE};return true;});
        const auto [bw,bh]=NorthlightBloom::Layout::reduced(width,height);
        const unsigned hw=widePaired?(bw+1)/2:bw;
        if(!NorthlightGeometryMemory::admits(sample.memory,budget)||
           FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(widePaired?kHdrBloomWidePairHorizontal:kHdrBloomWideHorizontal),&wideHorizontal))||
           FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(widePaired?kHdrBloomWidePairVertical:kHdrBloomWideVertical),&wideVertical))||
           FAILED(device->CreatePixelShader(reinterpret_cast<const DWORD*>(kHdrBloomWideResolve),&wideResolve))||
           FAILED(wideTargets[0].create(device,hw,height))||(widePaired&&FAILED(wideCompanion.create(device,hw,height)))||FAILED(wideTargets[1].create(device,bw,bh))||FAILED(wideTargets[2].create(device,bw,bh))){
            resetWide();wideFailed=true;return false; // Retry after toggle, resize or device reset.
        }
        return true;
    }

    static HRESULT pass(IDirect3DDevice9* device,IDirect3DSurface9* target,IDirect3DPixelShader9* shader,
                        unsigned width,unsigned height,IDirect3DTexture9* first,IDirect3DTexture9* second=nullptr,IDirect3DTexture9* third=nullptr,const float* parameters=nullptr,bool prepared=false,IDirect3DSurface9* companion=nullptr,bool linearFilter=false){
        HRESULT hr=prepared?quadTarget(device,target,width,height,3):quadState(device,target,width,height,3);if(FAILED(hr))return hr;
        if(linearFilter){
            hr=device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
            if(SUCCEEDED(hr))hr=device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
            if(FAILED(hr))return hr;
        }
        if(companion){hr=device->SetRenderTarget(1,companion);if(SUCCEEDED(hr))hr=device->SetRenderState(D3DRS_COLORWRITEENABLE1,15);}
        if(SUCCEEDED(hr))hr=device->SetPixelShader(shader);
        if(SUCCEEDED(hr))hr=device->SetTexture(0,first);
        if(SUCCEEDED(hr))hr=device->SetTexture(1,second);
        if(SUCCEEDED(hr))hr=device->SetTexture(2,third);
        if(SUCCEEDED(hr)&&parameters)hr=device->SetPixelShaderConstantF(2,parameters,1);
        if(SUCCEEDED(hr))hr=drawQuad(device,width,height);
        if(companion){const auto detached=device->SetRenderTarget(1,nullptr);if(FAILED(detached)){device->SetRenderTarget(1,nullptr);hr=detached;}}
        return hr;
    }
    HRESULT measure(IDirect3DDevice9* device,IDirect3DTexture9* source,bool encoded,Target& result){
        float parameters[4];
        Target* targets[]={&meter64,&meter8,&result};
        HRESULT hr=S_OK;
        Pipeline::meterScene(parameters,encoded,[&](unsigned stage,unsigned side){
            hr=pass(device,targets[stage]->surface,stage?reduce:meter,side,side,
                    source,nullptr,nullptr,parameters,stage!=0,nullptr,stage==0);
            source=targets[stage]->texture;
            return SUCCEEDED(hr);
        });
        device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
        return hr;
    }
public:
    Frame()=default;Frame(const Frame&)=delete;Frame& operator=(const Frame&)=delete;
    ~Frame(){reset();}
    void reset(){
        resetWide();
        ui.reset();release(uiGrade);release(uiGradeOnly);release(uiOutput);uiWhite=0;uiUnavailable=uiResolved=false;
        linear.reset();meter64.reset();meter8.reset();legacyStatistics.reset();worldStatistics.reset();for(auto& target:history)target.reset();for(auto& target:bloomTargets)target.reset();
        release(decode);release(meter);release(reduce);release(adapt);release(bloom);release(bloomVertical);release(output);release(constant);release(copy);release(legacyComposite);release(outputOnly);release(legacyEncode);
        width=height=historyIndex=0;historyReady=worldWasValid=false;skyResidual=skyResolved=false;
    }
    void invalidateExposure(){historyReady=false;worldWasValid=false;restoredReady=false;}
    IDirect3DTexture9* texture()const{return linear.texture;}
    IDirect3DSurface9* surface()const{return linear.surface;}
#if defined(_WIN32) && !defined(_WIN64)
    IDirect3DPixelShader9* copyShader()const{return copy;}
#endif
    void beginSkyResidual(){skyResidual=true;skyResolved=false;}
    IDirect3DSurface9* exposureSurface()const{return history[historyIndex].surface;}
    bool hasExposure()const{return historyReady&&worldWasValid;}
    bool nativeUiActive()const{return uiWhite>0;}
    // Sample the encoded MSAA resolve or single-sample copy once, after all
    // native blends. A capture uses a separate destination and leaves the UI
    // target intact so subsequent draws still see encoded artwork.
    HRESULT resolveNativeUi(IDirect3DDevice9* device,IDirect3DSurface9* source,IDirect3DSurface9* destination,
                            NorthlightStateBlockPool* pool=nullptr,bool screenshot=false){
        if(!nativeUiActive())return S_FALSE;
        SavedState saved(device,pool);if(!saved.ok)return E_FAIL;
        HRESULT hr=device->StretchRect(source,nullptr,ui.surface,nullptr,D3DTEXF_NONE);
        // An SDR screenshot already has the desired transfer in this
        // buffer. Preserve the native UI domain for all subsequent draws.
        if(screenshot)return FAILED(hr)?hr:pass(device,destination,copy,width,height,ui.texture);
        float row[4];Pipeline::uiRow(row,uiWhite);
        if(SUCCEEDED(hr))hr=device->SetPixelShaderConstantF(7,row,1);
        if(SUCCEEDED(hr))hr=pass(device,destination,uiOutput,width,height,ui.texture);
        if(SUCCEEDED(hr)&&source==destination){uiWhite=0;uiResolved=true;}
        return hr;
    }
    std::uint64_t payloadBytes()const{
        std::uint64_t bytes=linear.texture?std::uint64_t(width)*height*8:0;
        if(ui.texture)bytes+=std::uint64_t(width)*height*8;
        for(const auto* target:{&meter64,&meter8,&legacyStatistics,&worldStatistics,&history[0],&history[1]})if(target->texture){const unsigned size=target==&meter64?Pipeline::MeterSide:target==&meter8?Pipeline::ReduceSide:1;bytes+=size*size*8;}
        const auto compact=NorthlightBloom::Layout::compact(width,height);
        for(const auto& target:bloomTargets)if(target.texture)bytes+=std::uint64_t(compact.width)*compact.height*8;
        const auto [bw,bh]=NorthlightBloom::Layout::reduced(width,height);
        const unsigned hw=widePaired?(bw+1)/2:bw;
        for(unsigned i=0;i<3;++i)if(wideTargets[i].texture)bytes+=std::uint64_t(i?bw:hw)*(i?bh:height)*8;
        if(wideCompanion.texture)bytes+=std::uint64_t(hw)*height*8;return bytes;
    }
    HRESULT ensure(IDirect3DDevice9* device,unsigned w,unsigned h){
        if(!w||!h)return D3DERR_INVALIDCALL;
        if(w!=width||h!=height){historyReady=worldWasValid=false;linear.reset();ui.reset();uiWhite=0;uiUnavailable=uiResolved=false;for(auto& target:bloomTargets)target.reset();resetWide();width=w;height=h;}
        struct Shader{const std::uint32_t* code;IDirect3DPixelShader9** shader;};
        const Shader shaders[]={{kHdrDecodeWorld,&decode},{kHdrMeter,&meter},{kHdrReduceLinear,&reduce},{kHdrAdapt,&adapt},{kHdrBloomHorizontal,&bloom},{kHdrBloomVertical,&bloomVertical},{kHdrWorldLinear,&output},{kHdrWorldLinearOnly,&outputOnly},{kHdrLegacyEncode,&legacyEncode},{kHdrCalibration,&constant},{kHdrCopy,&copy},{kHdrLegacyComposite,&legacyComposite}};
        for(const auto& shader:shaders)if(!*shader.shader){HRESULT hr=device->CreatePixelShader(reinterpret_cast<const DWORD*>(shader.code),shader.shader);if(FAILED(hr))return hr;}
        HRESULT hr=linear.create(device,w,h);if(FAILED(hr))return hr;
        for(auto* target:{&meter64,&meter8,&legacyStatistics,&worldStatistics,&history[0],&history[1]}){
            const unsigned size=target==&meter64?Pipeline::MeterSide:target==&meter8?Pipeline::ReduceSide:1;
            const bool fresh=!target->texture;hr=target->create(device,size,size);if(FAILED(hr))return hr;
            if(fresh&&size==1){
                hr=quadState(device,target->surface,1,1,3);if(FAILED(hr))return hr;
                float value[]={restoredExposure,0,0,1};device->SetPixelShaderConstantF(0,value,1);device->SetPixelShader(constant);
                hr=drawQuad(device,1,1);if(FAILED(hr))return hr;
            }
        }
        if(restoredReady){historyReady=worldWasValid=true;restoredReady=false;}
        return S_OK;
    }
    // Called before a real game Reset; never in the normal exposure feedback
    // loop. Only one texel is read to preserve adaptation across resource loss.
    void saveAndReset(IDirect3DDevice9* device){
        if(hasExposure()&&exposureSurface()){
            IDirect3DSurface9* staging=nullptr;
            if(SUCCEEDED(device->CreateOffscreenPlainSurface(1,1,D3DFMT_A16B16G16R16F,D3DPOOL_SYSTEMMEM,&staging,nullptr))){
                if(SUCCEEDED(device->GetRenderTargetData(exposureSurface(),staging))){D3DLOCKED_RECT lock{};
                    if(SUCCEEDED(staging->LockRect(&lock,nullptr,D3DLOCK_READONLY))){
                        std::uint16_t bits;std::memcpy(&bits,lock.pBits,2);unsigned exponent=(bits>>10)&31,mantissa=bits&1023;
                        float value=exponent==0?std::ldexp(float(mantissa),-24):exponent<31?std::ldexp(float(1024+mantissa),int(exponent)-25):0;
                        restoredExposure=bits&32768?-value:value;restoredReady=true;staging->UnlockRect();
                    }
                }
                staging->Release();
            }
        }
        reset();
    }
    HRESULT prepareLegacy(IDirect3DDevice9* device,IDirect3DTexture9* source,IDirect3DTexture9* depth,
                          IDirect3DSurface9* capturedSky,unsigned w,unsigned h,float minDepth,float maxDepth,
                          const Settings& settings,NorthlightStateBlockPool* pool=nullptr,bool materialize=true,
                          void (*audit)(void*,HRESULT,IDirect3DSurface9*)=nullptr,void* auditContext=nullptr){
#if defined(_WIN32) && !defined(_WIN64)
        // The inline compositor reads the original scene. Once the targets
        // exist, no state changes or copies are needed without captured sky.
        if(!materialize&&!capturedSky&&device&&linear.surface&&w==width&&h==height&&
           history[1].surface&&!restoredReady)return S_OK;
#endif
        SavedState saved(device,pool);if(!saved.ok)return E_FAIL;
        HRESULT hr=ensure(device,w,h);if(FAILED(hr))return hr;
        const bool preserveSky=capturedSky&&depth&&maxDepth>minDepth;
        // A failed inline world pass decodes over the already resolved sky;
        // its output target may have been partially overwritten by then.
        if(preserveSky&&capturedSky!=linear.surface&&!(skyResidual&&skyResolved)){for(unsigned i=0;i<3;++i)device->SetTexture(i,nullptr);hr=device->StretchRect(capturedSky,nullptr,linear.surface,nullptr,D3DTEXF_NONE);if(FAILED(hr))return hr;}
        if(preserveSky&&skyResidual&&!skyResolved){
            // Decode the complete authored sky once, after all native layers.
            // This preserves its additive colour/brightness and adds only the
            // separately accumulated linear headroom. No extra image is needed.
            hr=quadState(device,linear.surface,w,h,3);if(FAILED(hr))return hr;
            const float parameters[]={minDepth,1/(maxDepth-minDepth),-1,0};
            device->SetPixelShader(decode);device->SetPixelShaderConstantF(2,parameters,1);
            device->SetTexture(0,source);device->SetTexture(1,depth);device->SetTexture(2,nullptr);
            device->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);device->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);
            device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);device->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);device->SetRenderState(D3DRS_COLORWRITEENABLE,7);
            hr=drawQuad(device,w,h);
            if(audit)audit(auditContext,hr,capturedSky);
            if(FAILED(hr))return hr;skyResolved=true;
        }
        // Inline composition still needs the resolved owned sky, but decodes
        // covered native pixels in the compositor without a full-screen pass.
        if(!materialize)return hr;
        if(settings.legacyExpansion>0){hr=measure(device,source,true,legacyStatistics);if(FAILED(hr))return hr;}
        float parameters[4],texel[4];
        Pipeline::decodeRows(parameters,texel,settings.legacyExpansion,w,h,minDepth,maxDepth>minDepth?1/(maxDepth-minDepth):1,preserveSky);
        if(preserveSky&&settings.legacyExpansion>0){
            hr=device->SetPixelShaderConstantF(7,texel,1);if(FAILED(hr))return hr;
        }
        return pass(device,linear.surface,decode,w,h,source,depth,legacyStatistics.texture,parameters,settings.legacyExpansion>0);
    }
    HRESULT copyBase(IDirect3DDevice9* device,IDirect3DSurface9* target,NorthlightStateBlockPool* pool=nullptr,
                     IDirect3DSurface9* markedDepth=nullptr){
        SavedState saved(device,pool);if(!saved.ok||!linear.texture)return E_FAIL;
#if defined(_WIN32) && !defined(_WIN64)
        // Both folded paths replace every pixel with stencil zero. Seed
        // every other pixel, including rooms and unlit receivers. If the
        // mask cannot be used, the normal pass disables it and copies all.
        if(markedDepth&&SUCCEEDED(quadState(device,target,width,height,3))&&
           SUCCEEDED(device->SetDepthStencilSurface(markedDepth))&&
           SUCCEEDED(device->SetRenderState(D3DRS_TWOSIDEDSTENCILMODE,FALSE))&&
           SUCCEEDED(device->SetRenderState(D3DRS_STENCILMASK,0xff))&&
           SUCCEEDED(device->SetRenderState(D3DRS_STENCILREF,0))&&
           SUCCEEDED(device->SetRenderState(D3DRS_STENCILWRITEMASK,0))&&
           SUCCEEDED(device->SetRenderState(D3DRS_STENCILFUNC,D3DCMP_NOTEQUAL))&&
           SUCCEEDED(device->SetRenderState(D3DRS_STENCILENABLE,TRUE))&&
           SUCCEEDED(device->SetPixelShader(copy))&&SUCCEEDED(device->SetTexture(0,linear.texture))&&
           SUCCEEDED(drawQuad(device,width,height)))return S_OK;
#endif
        return pass(device,target,copy,width,height,linear.texture);
    }
    // The caller binds stencil/name masks after the ordinary effect state.
    HRESULT bindLegacyComposite(IDirect3DDevice9* device,IDirect3DTexture9* encoded,IDirect3DTexture9* depth,IDirect3DTexture9* ao,
                                float minDepth,float maxDepth,float nearZ,float farZ){
        if(!legacyComposite||!linear.texture)return E_FAIL;
        const float parameters[]={minDepth,1/std::max(maxDepth-minDepth,.000001f),nearZ,farZ};
        device->SetTexture(0,linear.texture);device->SetTexture(1,depth);device->SetTexture(2,ao);device->SetTexture(3,encoded);
        device->SetSamplerState(3,D3DSAMP_MINFILTER,D3DTEXF_POINT);device->SetSamplerState(3,D3DSAMP_MAGFILTER,D3DTEXF_POINT);device->SetSamplerState(3,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
        device->SetSamplerState(3,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);device->SetSamplerState(3,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);device->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,FALSE);
        HRESULT hr=device->SetPixelShaderConstantF(2,parameters,1);return SUCCEEDED(hr)?device->SetPixelShader(legacyComposite):hr;
    }
    HRESULT mirrorLegacy(IDirect3DDevice9* device,IDirect3DSurface9* target,NorthlightStateBlockPool* pool=nullptr,bool presenting=false){
        SavedState saved(device,pool);if(!saved.ok||!linear.texture||!legacyEncode)return E_FAIL;
        // The last UI resolve retained an encoded copy of the complete
        // image. Reuse it for SDR presentation only, never for game reads.
        if(presenting&&uiResolved&&ui.texture&&copy)return pass(device,target,copy,width,height,ui.texture);
        return pass(device,target,legacyEncode,width,height,linear.texture);
    }
    HRESULT finish(IDirect3DDevice9* device,IDirect3DSurface9* composed,IDirect3DSurface9* destination,const Settings& settings,
                   float dt,bool validWorld,bool sceneCut,float reference=Pipeline::ReferenceGrey,NorthlightStateBlockPool* pool=nullptr,
                   IDirect3DTexture9* firstBloom=nullptr,IDirect3DSurface9* firstBloomSurface=nullptr,
                   IDirect3DTexture9* secondBloom=nullptr,IDirect3DSurface9* secondBloomSurface=nullptr,IDirect3DSurface9* legacyDestination=nullptr,
                   void (*mark)(void*,const char*)=nullptr,void* profile=nullptr,void (*part)(void*,const char*)=nullptr,
                   bool nativeUi=false){
        // Optional asynchronous stage boundaries. The owner supplies a callback only on sampled frames.
        SavedState saved(device,pool);if(!saved.ok||!linear.texture)return E_FAIL;
        HRESULT hr=S_OK;bool prepared=false;
        if(composed){for(unsigned i=0;i<3;++i)device->SetTexture(i,nullptr);hr=device->StretchRect(composed,nullptr,linear.surface,nullptr,D3DTEXF_NONE);if(FAILED(hr))return hr;}
        if(mark)mark(profile,"HDRResolve");
        const bool useExposure=settings.meterWorld(validWorld);
        if(useExposure){
            hr=measure(device,linear.texture,false,worldStatistics);if(FAILED(hr))return hr;
            float timing[4],limits[4];
            const bool ready=Pipeline::adaptation(settings,dt,reference,hasExposure(),sceneCut,timing,limits);
            device->SetPixelShaderConstantF(3,timing,1);device->SetPixelShaderConstantF(4,limits,1);
            const unsigned next=1-historyIndex;
            hr=pass(device,history[next].surface,adapt,1,1,worldStatistics.texture,ready?history[historyIndex].texture:worldStatistics.texture,nullptr,nullptr,true);if(FAILED(hr))return hr;
            prepared=true;
            historyIndex=next;historyReady=true;
        }
        if(mark)mark(profile,"HDRExposure");
        if(part)part(profile,"begin");
        worldWasValid=useExposure;
        IDirect3DTexture9* bloomTexture=nullptr;
        NorthlightBloom::Layout halo;
        if(!NorthlightBloom::useWide(settings.bloom,settings.wideBloom))resetWide();
        else if(ensureWide(device)){
            if(part)part(profile,"WideSetup");
            const auto layout=NorthlightBloom::Layout::reduced(width,height);
            const auto [bw,bh]=layout;
            const unsigned hw=widePaired?(bw+1)/2:bw;
            float parameters[4];layout.reduction(parameters,width,height);
            hr=pass(device,wideTargets[0].surface,wideHorizontal,hw,height,linear.texture,nullptr,nullptr,parameters,prepared,wideCompanion.surface);
            if(part)part(profile,"WideHorizontal");
            const float vertical[]={parameters[0],parameters[1],widePaired?float(hw):parameters[2],parameters[3]};
            if(SUCCEEDED(hr)&&widePaired)hr=device->SetSamplerState(1,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);
            if(SUCCEEDED(hr)&&widePaired)hr=device->SetSamplerState(1,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
            if(SUCCEEDED(hr))hr=pass(device,wideTargets[1].surface,wideVertical,bw,bh,wideTargets[0].texture,wideCompanion.texture,nullptr,vertical,true,nullptr,true);
            if(widePaired){
                device->SetSamplerState(1,D3DSAMP_MINFILTER,D3DTEXF_POINT);
                device->SetSamplerState(1,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
            }
            if(part)part(profile,"WideVertical");
            layout.resolve(parameters);
            if(SUCCEEDED(hr))hr=pass(device,wideTargets[2].surface,wideResolve,bw,bh,wideTargets[1].texture,nullptr,nullptr,parameters,true);
            device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
            if(part)part(profile,"WideResolve");
            if(SUCCEEDED(hr)){
                bloomTexture=wideTargets[2].texture;prepared=true;
                halo=layout;
            }
            else{for(unsigned i=0;i<3;++i)device->SetTexture(i,nullptr);resetWide();wideFailed=true;prepared=false;}
        }
        if(settings.bloom>0&&!bloomTexture){
            const auto compact=NorthlightBloom::Layout::compact(width,height);
            const auto [bw,bh]=compact;
            if(!firstBloom||!firstBloomSurface||!secondBloom||!secondBloomSurface){
                for(auto& target:bloomTargets){hr=target.create(device,bw,bh);if(FAILED(hr))return hr;}
                firstBloom=bloomTargets[0].texture;firstBloomSurface=bloomTargets[0].surface;
                secondBloom=bloomTargets[1].texture;secondBloomSurface=bloomTargets[1].surface;
            }
            if(part)part(profile,"BloomSetup");
            float parameters[4];compact.horizontal(parameters,width,settings.deband);
            hr=pass(device,firstBloomSurface,bloom,bw,bh,linear.texture,nullptr,nullptr,parameters,prepared,nullptr,true);if(FAILED(hr))return hr;
            if(part)part(profile,"Horizontal");
            compact.vertical(parameters,settings.deband);
            hr=pass(device,secondBloomSurface,bloomVertical,bw,bh,firstBloom,nullptr,nullptr,parameters,true);if(FAILED(hr))return hr;
            device->SetSamplerState(0,D3DSAMP_MINFILTER,D3DTEXF_POINT);device->SetSamplerState(0,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
            if(part)part(profile,"Vertical");
            prepared=true;
            bloomTexture=secondBloom;
        }
        if(part)part(profile,"end");
        if(mark)mark(profile,"HDRBloom");
        hr=prepared?quadTarget(device,destination,width,height,3):quadState(device,destination,width,height,3);if(FAILED(hr))return hr;
        if(legacyDestination){hr=device->SetRenderTarget(1,legacyDestination);if(FAILED(hr))return hr;device->SetRenderState(D3DRS_COLORWRITEENABLE1,15);}
        float rows[4][4];
        Pipeline::presentation(settings,{settings.maxNits,settings.paperWhite,settings.uiWhite,false},
                               useExposure,bloomTexture!=nullptr,halo,width,height,rows);
        device->SetPixelShaderConstantF(0,rows[0],4);
        uiWhite=0;uiResolved=false;
        const bool encoded=nativeUi&&prepareNativeUi(device,legacyDestination!=nullptr,Pipeline::scRgb(settings.uiWhite));
        auto* grade=encoded?(legacyDestination?uiGrade:uiGradeOnly):(legacyDestination?output:outputOnly);
        hr=device->SetPixelShader(grade);if(FAILED(hr))return hr;
        device->SetTexture(0,linear.texture);device->SetTexture(1,history[historyIndex].texture);device->SetTexture(2,bloomTexture);
        device->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);device->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
        hr=drawQuad(device,width,height);
        if(SUCCEEDED(hr)&&mark)mark(profile,"HDROutput");
        return hr;
    }
};
}
