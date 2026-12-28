#pragma once
#include "equipment_lights.h"
#include "native_direct_ownership.h"
#include <d3dcompiler.h>
#include <string_view>

namespace nl11 {
struct NativeLighting {
    NorthlightEquipmentLights::Tracker tracker;
    std::string map;
    ComPtr<ID3D11Buffer> replacement,patch;
    UINT bytes=0;
    bool partial=false;
    void init(ID3D11Device *d) {
        D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
        partial=SUCCEEDED(d->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options)) && options.ConstantBufferPartialUpdate;
    }
    struct ReceiverInputs {bool modelSun=false,wmoSun=false,emissive=false;};
    static ReceiverInputs receiverInputs(std::string_view source,const void *code,size_t size) {
        const auto reads=[&](const char *operand){return source.find(operand)!=source.npos;};
        const bool c10=reads("cb0[10]"),c11=reads("cb0[11]"),direction=reads("cb0[12]");
        ReceiverInputs inputs;
        inputs.modelSun=c10 && c11 && direction;
        if (!reads("cb0[28]") || !reads("cb0[29]")) return inputs;
        if (inputs.modelSun) {
            // The WMO normal uses the opposite light direction to M2. Its
            // multiply-add scales c11 (direct) and adds c10 (ambient).
            const auto operation=[&](std::string_view op,std::string_view a,std::string_view b={}) {
                for (auto pos=source.find(op);pos!=source.npos;pos=source.find(op,pos+op.size())) {
                    const auto line=source.substr(pos,source.find('\n',pos)-pos);
                    const auto first=line.find(a);
                    if (first!=line.npos && (b.empty() || line.find(b,first+a.size())!=line.npos)) return true;
                }
                return false;
            };
            inputs.wmoSun=operation("dp3_sat ","-cb0[12].xyz") && operation("mad_sat ",", cb0[11].xyz",", cb0[10].xyz");
        } else if (!c10 && !c11 && !direction && !reads("cb0[17]") && reads("add_sat o")) {
            // Only a constant material sum written to COLOR0 proves
            // self illumination. A secondary colour or a temporary does not.
            ComPtr<ID3D11ShaderReflection> reflection;
            D3D11_SHADER_DESC desc{};
            if (FAILED(D3DReflect(code,size,IID_PPV_ARGS(&reflection))) || FAILED(reflection->GetDesc(&desc))) return inputs;
            for (UINT i=0;i<desc.OutputParameters;++i) {
                D3D11_SIGNATURE_PARAMETER_DESC output{};
                if (FAILED(reflection->GetOutputParameterDesc(i,&output)) || output.SemanticIndex ||
                    _stricmp(output.SemanticName,"COLOR")) continue;
                const auto sum="add_sat o"+std::to_string(output.Register)+".xyzw, cb0[28].xyzw, cb0[29].xyzw";
                inputs.emissive=source.find(sum)!=source.npos;
                break;
            }
        }
        return inputs;
    }
    // These are the engine's LocalLights registers. Only shaders in the known
    // model family that consume both the positions and denominator are admitted.
    static unsigned slots(const void *code,size_t size,ReceiverInputs *receiver=nullptr) {
        ComPtr<ID3DBlob> assembly;
        if (FAILED(D3DDisassemble(code,size,0,nullptr,&assembly))) return 0;
        std::string_view source(static_cast<const char *>(assembly->GetBufferPointer()),assembly->GetBufferSize());
        if (receiver) *receiver=receiverInputs(source,code,size);
        for (unsigned row:{25u,26u,27u})
            if (source.find("cb0["+std::to_string(row)+"]")==source.npos) return 0;
        unsigned count=0;
        for (;count<4;++count)
            if (source.find("cb0["+std::to_string(17+count)+"]")==source.npos ||
                source.find("cb0["+std::to_string(21+count)+"]")==source.npos) break;
        return count;
    }
    void begin(const char *world) {
        if (map!=world) { map=world; tracker.reset(); }
        tracker.nextFrame();
    }
    template<class Rows> void observe(const Rows &rows,unsigned count,const float (*world)[4],const std::vector<NorthlightLocalLights::Light> &fixed) {
        if (!partial || !tracker.admit(rows.c[17],count)) return;
        NorthlightEquipmentLights::Native values[4]; bool valid[4];
        NorthlightEquipmentLights::decodeBank(rows.c[17],count,world[3],world[6],values,valid);
        const auto now=GetTickCount();
        for (unsigned i=0;i<count;++i) if (valid[i])
            tracker.observe(values[i],now,fixed,world[6],0,NorthlightLocalLights::CastShadow);
    }
    enum class Source { Tracked, MenuBank };
    template<class Rows> ComPtr<ID3D11Buffer> bind(ID3D11Device1 *d,ID3D11DeviceContext1 *ctx,ID3D11Buffer *native,
            const Rows &rows,unsigned count,const float (*world)[4],const NorthlightLocalLights::Light *lights,unsigned lightCount,
            UINT constantCount=4096,Source source=Source::Tracked,UINT nativeFirst=0) {
        if (!partial || !native || !count || count>4 || constantCount>4096 ||
            constantCount<NorthlightEquipmentLights::BankEnd) return {};
        float rgb[4][4]; std::memcpy(rgb,rows.c[17],sizeof rgb);
        bool changed=false;
        const auto now=GetTickCount();
        for (unsigned slot=0;slot<count;++slot) {
            NorthlightEquipmentLights::Native value;
            if (!NorthlightEquipmentLights::decode(rows.c[17],slot,world[3],world[6],value)) continue;
            // The menu resolves the same draw's RGB bank without a world tracker.
            const auto* entry=source==Source::Tracked?NorthlightNativeDirect::observedSlot(tracker,value):nullptr;
            if (source==Source::Tracked && !entry) continue;
            for (unsigned i=0;i<lightCount;++i) {
                if ((lights[i].sourceId>>52)!=0xfec) continue;
                const float gain=entry?NorthlightNativeDirect::observedOwnershipGain(lights[i],*entry,now):
                                       NorthlightNativeDirect::ownershipGain(lights[i],value);
                if (gain>0) {
                    for (unsigned k=0;k<3;++k) rgb[slot][k]*=1-gain;
                    changed=true; break;
                }
            }
        }
        if (!changed) return {};
        if (!patch) {
            D3D11_BUFFER_DESC upload{}; upload.ByteWidth=sizeof rgb; upload.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            if (FAILED(d->CreateBuffer(&upload,nullptr,&patch))) return {};
        }
        D3D11_BUFFER_DESC desc; native->GetDesc(&desc);
        if (nativeFirst>desc.ByteWidth/16) return {};
        const UINT range=std::min(constantCount,desc.ByteWidth/16-nativeFirst)*16;
        if (range<NorthlightEquipmentLights::BankEnd*16) return {};
        if (range!=bytes) {
            desc.ByteWidth=range;
            desc.Usage=D3D11_USAGE_DEFAULT; desc.CPUAccessFlags=desc.MiscFlags=desc.StructureByteStride=0;
            desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            ComPtr<ID3D11Buffer> next;
            if (FAILED(d->CreateBuffer(&desc,nullptr,&next))) return {};
            replacement=std::move(next); bytes=desc.ByteWidth;
        }
        ctx->UpdateSubresource(patch.Get(),0,nullptr,rgb,0,0);
        // Queue both copies on the GPU. A NO_OVERWRITE CPU update can race
        // the preceding copy of skinning and projection constants.
        const D3D11_BOX sourceBox{nativeFirst*16,0,0,nativeFirst*16+range,1,1};
        ctx->CopySubresourceRegion1(replacement.Get(),0,0,0,0,native,0,&sourceBox,0);
        const D3D11_BOX box{0,0,0,sizeof rgb,1,1};
        ctx->CopySubresourceRegion1(replacement.Get(),0,17*16,0,0,patch.Get(),0,&box,0);
        const UINT first=0;
        ctx->VSSetConstantBuffers1(0,1,replacement.GetAddressOf(),&first,&constantCount);
        return ComPtr<ID3D11Buffer>(native);
    }
};
}
