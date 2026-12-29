#pragma once
#include "../core/material_relief_parameters.h"
#include "d3d11_actor.h"
#include "d3d11_material_cache.h"
#include "d3d11_displacement.h"
#include "d3d11_canopy.h"
#include "../world/sky_lighting_decode.h"
#include <unordered_map>
#include <string_view>
#include "AutoNormal.h"
#include "AutoNormalLegacy.h"
#include "AutoNormalModel.h"
#include "AutoNormalModelLegacy.h"
#include "AutoNormalProfile.h"

namespace nl11 {
struct Materials {
    struct Variant {
        unsigned kind=0;
        MaterialLayout layout;
        std::vector<char> code,receiverCode,earlyCode;
        NeutralTerrainCode neutral;
        ComPtr<ID3D11PixelShader> shader,neutralShader,neutralStockShader,receiverShader,earlyShader;
    };
    struct ReceiverVertex {
        std::vector<char> code;
        ComPtr<ID3D11VertexShader> shader;
    };
    // The normal-only derivative preserves the input layout and consumes
    // the same transform/light banks. Different FXC optimizations can change
    // the instruction stream. Reuse a derivative only for a unique contract.
    std::unordered_map<std::string,uint64_t> normalInputs;
    static std::string normalInput(const void *code,size_t size) {
        ComPtr<ID3DBlob> signature,assembly;
        if (FAILED(D3DGetInputSignatureBlob(code,size,&signature)) ||
            FAILED(D3DDisassemble(code,size,0,nullptr,&assembly))) return {};
        std::string key(static_cast<const char *>(signature->GetBufferPointer()),signature->GetBufferSize());
        const std::string_view text(static_cast<const char *>(assembly->GetBufferPointer()),assembly->GetBufferSize());
        std::array<unsigned char,128> rows{};
        bool indexed=false;
        for (size_t pos=0;(pos=text.find("cb0[",pos))!=text.npos;) {
            pos+=4;
            if (pos<text.size() && text[pos]=='r') {indexed=true;continue;}
            unsigned row=0;
            while (pos<text.size() && text[pos]>='0' && text[pos]<='9') {
                row=row*10+unsigned(text[pos++]-'0');
                if (row>=rows.size()*8) return {};
            }
            if (pos>=text.size() || text[pos]!=']') return {};
            rows[row/8]|=static_cast<unsigned char>(1u<<(row%8));
        }
        key.append(reinterpret_cast<const char *>(rows.data()),rows.size());
        key.push_back(indexed?'I':'D');
        // Permutations can share every input and constant but swap the UV
        // outputs. Match the operations writing the original interpolators.
        // Ignore compiler scheduling, temporary registers and the extra
        // normal / clip-distance outputs introduced by the derivative.
        std::vector<std::string_view> writes;
        for (size_t pos=0;pos<text.size();) {
            const size_t end=text.find('\n',pos);
            const auto line=text.substr(pos,end-pos);
            const size_t arg=line.find(' ');
            if (arg!=line.npos && arg+3<line.size() && line[arg+1]=='o' &&
                line[arg+2]>='0' && line[arg+2]<='9' && line[arg+3]=='.' &&
                line.substr(0,4)!="dcl_" && line.substr(0,2)!="//") {
                const size_t comma=line.find(',',arg);
                if (comma==line.npos) return {};
                writes.push_back(line.substr(0,comma));
            }
            if (end==text.npos) break;
            pos=end+1;
        }
        if (writes.empty()) return {};
        std::sort(writes.begin(),writes.end());
        for (const auto write:writes) {key.append(write);key.push_back('\0');}
        return key;
    }
    uint64_t normalDerivative(uint64_t hash,const void *code,size_t size) const {
        if (receiverVertices.count(hash)) return hash;
        const auto candidate=normalInputs.find(normalInput(code,size));
        return candidate==normalInputs.end()?0:candidate->second;
    }
    struct Map {
        ComPtr<ID3D11ShaderResourceView> source,normal;
        uint64_t version=0,last=0;
        bool model=false;
    };
    std::unordered_map<uint64_t,Variant> variants;
    std::unordered_map<uint64_t,ReceiverVertex> receiverVertices,hdrVertices,hdrNormalVertices,emissiveVertices;
    std::vector<Map> maps;
    Pass generate[2],generateModel[2];
    ComPtr<ID3D11ComputeShader> profileShader;
    ComPtr<ID3D11ShaderResourceView> statistics;
    ComPtr<ID3D11UnorderedAccessView> statisticsOutput;
    Displacement displacement;
    ComPtr<ID3D11Buffer> constants;
    ComPtr<ID3D11SamplerState> wrap;
    int modes[4]={2,2,1,1};
    float strength=.75f,distance=48,pom=.018f,reach=16,steps=16,shadow=.7f,shadowSteps=8,cavity=.35f,occlusionDistance=8;
    unsigned heightPolarity=0,heightDetails=75,heightBalance=50;
    bool normalFilter=true;
    unsigned generated=0;
    enum Feature : unsigned {Layered=1,Grass=2,Tessellated=4,Canopy=8};
    unsigned seen=0;
    bool hasCanopy=false,deviceDepth=false,treeCanopy=false,treeCrown=false;
    bool reportedTerrainShadow=false,reportedHeightProfile=false;
    uint64_t clock=0;
    bool load(ID3D11Device *d,const std::filesystem::path &file) {
        if (!readMaterialCache(file,[&](uint64_t key,unsigned kind,MaterialLayout layout,std::vector<char> code,NeutralTerrainCode neutral,std::vector<char> normal,std::vector<char> early){
            variants.emplace(key,Variant{kind,layout,std::move(code),std::move(normal),std::move(early),std::move(neutral),{},{},{},{},{}});
            return true;
        },[&](MaterialVertexKind kind,uint64_t key,std::vector<char> code) {
            if (kind!=MaterialVertexKind::Normal) {
                auto &target=kind==MaterialVertexKind::Hdr?hdrVertices:
                    kind==MaterialVertexKind::Emissive?emissiveVertices:hdrNormalVertices;
                target.emplace(key,ReceiverVertex{std::move(code),{}});
                return true;
            }
            auto input=normalInput(code.data(),code.size());
            if (!input.empty()) {
                auto [it,unique]=normalInputs.emplace(std::move(input),key);
                if (!unique) it->second=0;
            }
            receiverVertices.emplace(key,ReceiverVertex{std::move(code),{}});
            return true;
        },&hasCanopy,&deviceDepth)) return false;
        displacement.init(d);
        D3D11_BUFFER_DESC cb{}; cb.ByteWidth=13*16; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(d->CreateBuffer(&cb,nullptr,&constants)) && initNormals(d);
    }
    bool initNormals(ID3D11Device *d) {
        D3D11_SAMPLER_DESC samp{}; samp.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR; samp.MaxLOD=D3D11_FLOAT32_MAX;
        samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_WRAP; samp.ComparisonFunc=D3D11_COMPARISON_NEVER;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        ComPtr<ID3D11Texture2D> profile;
        return generate[0].create(d,bytes_AutoNormalLegacy) && generate[1].create(d,bytes_AutoNormal) &&
            generateModel[0].create(d,bytes_AutoNormalModelLegacy) && generateModel[1].create(d,bytes_AutoNormalModel) &&
            SUCCEEDED(d->CreateComputeShader(bytes_AutoNormalProfile,sizeof bytes_AutoNormalProfile,nullptr,&profileShader)) &&
            SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&profile)) &&
            SUCCEEDED(d->CreateShaderResourceView(profile.Get(),nullptr,&statistics)) &&
            SUCCEEDED(d->CreateUnorderedAccessView(profile.Get(),nullptr,&statisticsOutput)) &&
            SUCCEEDED(d->CreateSamplerState(&samp,&wrap));
    }
    ID3D11ShaderResourceView *normal(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,ID3D11ShaderResourceView *diffuse,bool model) {
        ComPtr<ID3D11Resource> res; diffuse->GetResource(&res);
        uint64_t version=0; UINT size=sizeof version;
        const bool tracked=SUCCEEDED(res->GetPrivateData(materialVersion,&size,&version));
        auto entry=std::find_if(maps.begin(),maps.end(),[&](const Map &m){return m.source.Get()==diffuse && m.model==model;});
        if (entry!=maps.end() && entry->version==version && tracked) {entry->last=++clock;return entry->normal.Get();}
        if (generated>=2) return nullptr;
        ComPtr<ID3D11Texture2D> texture;
        if (FAILED(res.As(&texture))) return nullptr;
        D3D11_TEXTURE2D_DESC desc{}; texture->GetDesc(&desc);
        D3D11_SHADER_RESOURCE_VIEW_DESC view{}; diffuse->GetDesc(&view);
        if (view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || desc.ArraySize!=1 || desc.SampleDesc.Count!=1 ||
            (desc.BindFlags&(D3D11_BIND_RENDER_TARGET|D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_DEPTH_STENCIL)) ||
            desc.Width<8 || desc.Height<8) return nullptr;
        UINT srcW=std::max(1u,desc.Width>>view.Texture2D.MostDetailedMip),srcH=std::max(1u,desc.Height>>view.Texture2D.MostDetailedMip);
        UINT w=srcW,h=srcH;
        while (std::max(w,h)>512) {w=std::max(1u,w/2); h=std::max(1u,h/2);}
        desc={}; desc.Width=w;desc.Height=h;desc.ArraySize=desc.SampleDesc.Count=1;desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET; desc.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> dest; ComPtr<ID3D11RenderTargetView> target; ComPtr<ID3D11ShaderResourceView> normal;
        if (FAILED(dev->CreateTexture2D(&desc,nullptr,&dest)) || FAILED(dev->CreateRenderTargetView(dest.Get(),nullptr,&target)) ||
            FAILED(dev->CreateShaderResourceView(dest.Get(),nullptr,&normal))) return nullptr;
        ++generated;
        float c[256][4]{}; c[0][0]=1.f/srcW; c[0][1]=1.f/srcH; c[0][2]=4;
        c[1][1]=heightPolarity?0.f:.01f*heightDetails;
        c[1][2]=heightPolarity==2?-1.f:1.f;
        c[1][3]=NorthlightMaterialRelief::heightOffset(heightBalance);
        ComPtr<ID3DDeviceContextState> previous; ctx->SwapDeviceContextState(renderer.state.Get(),&previous); ctx->ClearState();
        if (!model) {
            ctx->CSSetShader(profileShader.Get(),nullptr,0);
            ctx->CSSetShaderResources(0,1,&diffuse);
            ctx->CSSetUnorderedAccessViews(0,1,statisticsOutput.GetAddressOf(),nullptr);
            ctx->Dispatch(1,1,1);
            ID3D11UnorderedAccessView *unbound=nullptr;
            ctx->CSSetUnorderedAccessViews(0,1,&unbound,nullptr);
        }
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ctx->PSSetSamplers(0,1,wrap.GetAddressOf());
        (model?generateModel[normalFilter]:generate[normalFilter]).draw(ctx,target.Get(),w,h,diffuse,nullptr,statistics.Get());
        ctx->OMSetRenderTargets(0,nullptr,nullptr); ctx->GenerateMips(normal.Get());
        ctx->ClearState();ctx->SwapDeviceContextState(previous.Get(),nullptr);
        if (!tracked) res->SetPrivateData(materialVersion,sizeof version,&version);
        if (entry==maps.end()) {
            if (maps.size()<128) {maps.emplace_back();entry=maps.end()-1;}
            else entry=std::min_element(maps.begin(),maps.end(),[](auto &a,auto &b){return a.last<b.last;});
        }
        *entry={diffuse,std::move(normal),version,++clock,model};return entry->normal.Get();
    }
    bool draw(ID3D11Device1 *dev,ID3D11DeviceContext1 *ctx,Contact &renderer,Variant &variant,
              const DrawCall &draw,const float (*world)[4],const NorthlightWmoContext::Lighting &sky,
              const float (&tree)[3][4],bool suppressTerrain=false,bool lighting=true) {
        const int group=variant.kind<=2?0:variant.kind==4?2:variant.kind==7?3:1;
        const int mode=modes[group];
        bool canopy=false;
        if (lighting && hasCanopy && group==3 && (tree[0][0]>0 || tree[1][3]>0 || tree[2][3]>0)) {
            ComPtr<ID3D11ShaderResourceView> source; ctx->PSGetShaderResources(0,1,&source);
            if (canopyTexture(source.Get())) {
                ComPtr<ID3D11DepthStencilState> state; ctx->OMGetDepthStencilState(&state,nullptr);
                D3D11_DEPTH_STENCIL_DESC depth{}; if (state) state->GetDesc(&depth);
                canopy=!state || (depth.DepthEnable && depth.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL);
            }
        }
        const bool relief=lighting && mode && strength>0 && distance>0;
        if (!relief && !canopy && !suppressTerrain) return false;
        if (group==3) {
            // Keep the native shader for both passes of a faded model. Solid
            // colour passes using a pre-existing depth buffer still qualify.
            const auto rt=actorBlend(ctx);
            if (!NorthlightActorDraw::opaqueColor(rt.BlendEnable,rt.RenderTargetWriteMask)) return false;
        }
        const auto loadShader=[&](const std::vector<char> &code,ComPtr<ID3D11PixelShader> &shader) {
            return shader || (!code.empty() && SUCCEEDED(dev->CreatePixelShader(code.data(),code.size(),nullptr,&shader)));
        };
        auto &shader=suppressTerrain?variant.neutralShader:variant.shader;
        if (relief || canopy) {
            if (!loadShader(suppressTerrain?variant.neutral.material:variant.code,shader)) return false;
        }
        const auto &layout=variant.layout;
        ComPtr<ID3D11ShaderResourceView> held[4];
        ID3D11ShaderResourceView *mapsForDraw[5]{};
        float c[13][4]{};
        unsigned available=0;
        for (unsigned i=0;i<layout.layers;++i) {
            if (!relief || !(layout.active&(1u<<i))) continue;
            ComPtr<ID3D11ShaderResourceView> diffuse;ctx->PSGetShaderResources(i,1,&diffuse);
            if (!diffuse) continue;
            held[i]=normal(dev,ctx,renderer,diffuse.Get(),group==3);
            if (!held[i]) continue;
            mapsForDraw[i]=held[i].Get(); c[6][i]=1; available|=1u<<i;
        }
        if (!available && !canopy) {
            if (!suppressTerrain || !loadShader(variant.neutral.stock,variant.neutralStockShader)) return false;
            ComPtr<ID3D11PixelShader> original;ctx->PSGetShader(&original,nullptr,nullptr);
            ctx->PSSetShader(variant.neutralStockShader.Get(),nullptr,0);
            DrawCall neutralDraw=draw;neutralDraw.normalDraw=nullptr;neutralDraw.submit(ctx);
            ctx->PSSetShader(original.Get(),nullptr,0);
            return true;
        }
        std::copy_n(world[1],3,c[0]); c[1][0]=mode>=2?pom:0;c[1][1]=reach;c[1][2]=steps;
        c[1][3]=std::min(distance,occlusionDistance);
        if (canopy) {
            c[0][3]=tree[0][0];
            std::copy_n(tree[1],4,c[10]); std::copy_n(tree[2],4,c[11]);
        }
        c[2][0]=world[0][0];c[2][1]=world[0][1];c[2][2]=distance;c[2][3]=strength;
        for (int i=0;i<3;++i) for(int j=0;j<3;++j) c[3][i]+=world[3+i][j]*sky.lightDirection[j];
        c[3][3]=shadow; std::copy_n(sky.ambient,3,c[4]);c[4][3]=cavity;std::copy_n(sky.direct,3,c[5]);c[5][3]=shadowSteps;
        std::copy_n(displacement.settings[group==3],3,c[7]);
        const bool geometryCandidate=mode==3 && c[7][0]>0 && available==layout.active && variant.kind!=2;
        c[7][3]=group==1?1.f:0.f;
        // A displaced wall already moves the sample positions. Only pay
        // for the parallax walk when native geometry has to be retained.
        if (group==1 && geometryCandidate) c[1][0]=0;
        if (group==2) c[7][2]=std::min(3.f,c[7][2]);
        for (unsigned i=0;i<layout.layers;++i) c[8][i]=layout.uv[i];
        c[9][0]=float(layout.layers); c[9][1]=float(layout.blend); c[9][2]=float(layout.uv[layout.layers]);
        c[9][3]=world[0][3]/(world[0][3]-world[0][2]);
        c[12][0]=group==0?1.f:group==1?2.f:0.f;
        c[12][1]=group==0?world[202][3]:0.f;
        // Reciprocal eye distance is affine in device depth, including the
        // client's restricted world viewport. Pack its intercept and slope.
        const float nearZ=world[0][2],farZ=world[0][3];
        if (nearZ>0 && farZ>nearZ && world[2][0]>0) {
            c[12][3]=(1.f/farZ-1.f/nearZ)*world[2][0];
            c[12][2]=1.f/nearZ-world[1][3]*c[12][3];
        }
        ComPtr<ID3D11PixelShader> ps;ComPtr<ID3D11Buffer> oldCB;ComPtr<ID3D11SamplerState> oldSampler;
        ID3D11ShaderResourceView *oldViews[4]{};ctx->PSGetShader(&ps,nullptr,nullptr);
        UINT first,count;
        ctx->PSGetShaderResources(120,layout.layers,oldViews);ctx->PSGetConstantBuffers1(2,1,&oldCB,&first,&count);
        if (layout.blend==5) {ctx->PSGetSamplers(14,1,&oldSampler);ctx->PSSetSamplers(14,1,wrap.GetAddressOf());}
        ctx->UpdateSubresource(constants.Get(),0,nullptr,c,0,0);ctx->PSSetConstantBuffers(2,1,constants.GetAddressOf());
        auto *pixel=shader.Get();
        if (group==3 && !variant.earlyCode.empty() && NorthlightActorDraw::cameraCulling()) {
            ComPtr<ID3D11DepthStencilState> state;
            ctx->OMGetDepthStencilState(&state,nullptr);
            if (state) {
                D3D11_DEPTH_STENCIL_DESC ds;
                state->GetDesc(&ds);
                const NorthlightActorDraw::CameraDepth depth{
                    ds.DepthEnable && ds.DepthFunc!=D3D11_COMPARISON_ALWAYS,
                    ds.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO,
                    ds.StencilEnable && ds.StencilWriteMask!=0,false};
                if (depth.early(true) && loadShader(variant.earlyCode,variant.earlyShader))
                    pixel=variant.earlyShader.Get();
            }
        }
        ctx->PSSetShaderResources(120,layout.layers,mapsForDraw);ctx->PSSetShader(pixel, nullptr,0);
        DrawCall materialDraw=draw;
        materialDraw.materialNormal=available && !variant.receiverCode.empty() && (layout.layers==1 || (layout.blend>=1 && layout.blend<=3));
        if (!materialDraw.materialNormal) materialDraw.normalDraw=nullptr;
        const bool tessellated=geometryCandidate &&
            displacement.draw(ctx,materialDraw,constants.Get(),mapsForDraw,layout);
        if (!tessellated) {
            if (group==1 && geometryCandidate && pom>0) {
                c[1][0]=pom;
                ctx->UpdateSubresource(constants.Get(),0,nullptr,c,0,0);
            }
            materialDraw.submit(ctx);
        }
        if (available&(available-1)) seen|=Layered;
        if (group==2) seen|=Grass;
        if (tessellated) seen|=Tessellated;
        if (canopy) seen|=Canopy;
        ctx->PSSetShader(ps.Get(),nullptr,0); ctx->PSSetShaderResources(120,layout.layers,oldViews);
        if (layout.blend==5) ctx->PSSetSamplers(14,1,oldSampler.GetAddressOf());
        ctx->PSSetConstantBuffers1(2,1,oldCB.GetAddressOf(),&first,&count);
        for (auto *view:oldViews) if (view) view->Release();
        return true;
    }
};
}
