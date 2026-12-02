#pragma once
#include "static_shadow_scene.h"
#include "world_math.h"
#include "ProjectCaster.h"
#include "point_light_shadow.h"
#include "PointProject.h"
#include "PointCutout.h"
#include "StaticCasterPS.h"
#include "StaticCasterOpaquePS.h"

namespace nl11 {
class StaticShadows {
    struct Material {
        ComPtr<ID3D11ShaderResourceView> alpha;
        ComPtr<ID3D11SamplerState> sampler;
        float cutoff=0;
    };
    struct Mesh {
        ComPtr<ID3D11Buffer> vertices,indices;
        std::vector<Material> materials;
        uint64_t revision=0;
    };
    struct Cascade {
        ComPtr<ID3D11DepthStencilView> depth;
        ComPtr<ID3D11ShaderResourceView> view;
        float matrix[16]{};
        uint64_t revision=0;
    };
    StaticShadow::Streamer streamer;
    std::shared_ptr<const StaticShadow::Snapshot> lastScene;
    std::map<std::string,Mesh> meshes;
    Cascade cascades[2];
    std::string map;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> cutout,opaque;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> transform,material;

    static bool buffer(ID3D11Device *d,UINT bind,size_t size,const void *data,ComPtr<ID3D11Buffer> &result) {
        if (!size || size>UINT_MAX) return false;
        D3D11_BUFFER_DESC desc{};
        desc.BindFlags=bind; desc.ByteWidth=UINT(size);
        desc.Usage=data?D3D11_USAGE_IMMUTABLE:D3D11_USAGE_DEFAULT;
        D3D11_SUBRESOURCE_DATA src{data,0,0};
        return SUCCEEDED(d->CreateBuffer(&desc,data?&src:nullptr,&result));
    }

    static bool upload(ID3D11Device *d,const StaticShadow::Model &model,Mesh &mesh) {
        Mesh next;
        if (!buffer(d,D3D11_BIND_VERTEX_BUFFER,model.vertices.size()*sizeof(StaticShadow::Vertex),model.vertices.data(),next.vertices)) return false;
        if (model.index16) {
            if (!buffer(d,D3D11_BIND_INDEX_BUFFER,model.uploadIndices16.size()*2,model.uploadIndices16.data(),next.indices)) return false;
        } else if (!buffer(d,D3D11_BIND_INDEX_BUFFER,model.indices.size()*4,model.indices.data(),next.indices)) return false;
        for (size_t i=0;i<model.materials.size();++i) {
            const auto &m=model.materials[i];
            auto &out=next.materials.emplace_back();
            out.cutoff=m.alphaCutoff;
            if (m.alphaCutoff<=0 || !m.width || !m.height) continue;
            if (i>=model.uploadAlpha.size() || !model.uploadAlpha[i] ||
                model.uploadAlpha[i]->size()!=size_t(m.width)*m.height) return false;
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width=m.width; desc.Height=m.height; desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
            desc.Format=DXGI_FORMAT_A8_UNORM; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE; desc.Usage=D3D11_USAGE_IMMUTABLE;
            D3D11_SUBRESOURCE_DATA data{model.uploadAlpha[i]->data(),m.width,0};
            ComPtr<ID3D11Texture2D> texture;
            D3D11_SAMPLER_DESC samp{};
            samp.AddressU=m.addressU==1?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
            samp.AddressV=m.addressV==1?D3D11_TEXTURE_ADDRESS_WRAP:D3D11_TEXTURE_ADDRESS_CLAMP;
            samp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP; samp.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
            samp.ComparisonFunc=D3D11_COMPARISON_NEVER;
            if (FAILED(d->CreateTexture2D(&desc,&data,&texture)) ||
                FAILED(d->CreateShaderResourceView(texture.Get(),nullptr,&out.alpha)) ||
                FAILED(d->CreateSamplerState(&samp,&out.sampler))) return false;
        }
        next.revision=model.contentRevision;
        mesh=std::move(next);
        return true;
    }

    static constexpr unsigned CubeSize=256;
    struct PointSlot {
        bool valid=false;
        uint64_t revision=0;
        NorthlightLocalLights::Light light{};
        ComPtr<ID3D11DepthStencilView> faces[6];
    };
    std::vector<PointSlot> slots;
    ComPtr<ID3D11ShaderResourceView> cubeView;
    ComPtr<ID3D11VertexShader> pointVS;
    ComPtr<ID3D11PixelShader> pointAlpha;
    ComPtr<ID3D11SamplerState> compare;

    bool ensureCubes(ID3D11Device *d,unsigned count) {
        if (count<=slots.size()) return true;
        unsigned capacity=1;
        while (capacity<count) capacity*=2;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=desc.Height=CubeSize; desc.MipLevels=desc.SampleDesc.Count=1;
        desc.ArraySize=6*capacity; desc.Format=DXGI_FORMAT_R16_TYPELESS;
        desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format=DXGI_FORMAT_R16_UNORM; srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
        srv.TextureCubeArray.MipLevels=1; srv.TextureCubeArray.NumCubes=capacity;
        if (FAILED(d->CreateTexture2D(&desc,nullptr,&texture)) || FAILED(d->CreateShaderResourceView(texture.Get(),&srv,&view))) return false;
        D3D11_DEPTH_STENCIL_VIEW_DESC dv{};
        dv.Format=DXGI_FORMAT_D16_UNORM; dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2DARRAY; dv.Texture2DArray.ArraySize=1;
        std::vector<PointSlot> next(capacity);
        for (auto &slot:next) for (auto &face:slot.faces) {
            if (FAILED(d->CreateDepthStencilView(texture.Get(),&dv,&face))) return false;
            ++dv.Texture2DArray.FirstArraySlice;
        }
        slots.swap(next); cubeView=std::move(view);
        return true;
    }

    void drawMeshes(ID3D11DeviceContext *ctx,const StaticShadow::Snapshot &snapshot,float (&values)[7][4],
                    ID3D11PixelShader *alphaShader,ID3D11PixelShader *solidShader,const float *faceMatrix=nullptr) {
        UINT stride=sizeof(StaticShadow::Vertex),offset=0;
        for (const auto &group:snapshot.placementGroups) {
            const auto &model=*snapshot.models.at(group.first);
            const auto &mesh=meshes.at(group.first);
            ctx->IASetVertexBuffers(0,1,mesh.vertices.GetAddressOf(),&stride,&offset);
            ctx->IASetIndexBuffer(mesh.indices.Get(),model.index16?DXGI_FORMAT_R16_UINT:DXGI_FORMAT_R32_UINT,0);
            for (auto index:group.second) {
                const auto &placement=snapshot.placements[index];
                if (faceMatrix && NorthlightPointShadow::clipReject(&placement.low.x,&placement.high.x,faceMatrix)) continue;
                for (int j=0;j<3;++j) std::memcpy(values[4+j],placement.matrix+3*j,12);
                values[4][3]=placement.translation.x; values[5][3]=placement.translation.y; values[6][3]=placement.translation.z;
                ctx->UpdateSubresource(transform.Get(),0,nullptr,values,0,0);
                for (const auto &batch:model.batches) {
                    const auto &m=mesh.materials[batch.material];
                    if (!m.alpha && m.cutoff>1) continue;
                    if (m.alpha) {
                        float params[4]={0,0,0,m.cutoff}; ctx->UpdateSubresource(material.Get(),0,nullptr,params,0,0);
                        ctx->PSSetSamplers(0,1,m.sampler.GetAddressOf());
                        ctx->PSSetShaderResources(0,1,m.alpha.GetAddressOf());
                    }
                    ctx->PSSetShader(m.alpha?alphaShader:solidShader,nullptr,0);
                    ctx->DrawIndexed(batch.indexCount,batch.firstIndex,0);
                }
            }
        }
    }

public:
    explicit StaticShadows(std::string root):streamer(std::move(root)) {}
    bool init(ID3D11Device *d) {
        D3D11_INPUT_ELEMENT_DESC attributes[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode=D3D11_FILL_SOLID; rs.CullMode=D3D11_CULL_NONE; rs.DepthClipEnable=TRUE;
        if (FAILED(d->CreateVertexShader(bytes_ProjectCaster,sizeof bytes_ProjectCaster,nullptr,&vs)) ||
            FAILED(d->CreateInputLayout(attributes,2,bytes_ProjectCaster,sizeof bytes_ProjectCaster,&layout)) ||
            FAILED(d->CreatePixelShader(bytes_StaticCasterPS,sizeof bytes_StaticCasterPS,nullptr,&cutout)) ||
            FAILED(d->CreatePixelShader(bytes_StaticCasterOpaquePS,sizeof bytes_StaticCasterOpaquePS,nullptr,&opaque)) ||
            FAILED(d->CreateRasterizerState(&rs,&raster)) || !buffer(d,D3D11_BIND_CONSTANT_BUFFER,7*16,nullptr,transform) ||
            !buffer(d,D3D11_BIND_CONSTANT_BUFFER,16,nullptr,material)) return false;
        for (auto &cascade:cascades) {
            D3D11_TEXTURE2D_DESC desc{}; desc.Width=desc.Height=1024;
            desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R32_TYPELESS;
            desc.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
            D3D11_DEPTH_STENCIL_VIEW_DESC dv{}; dv.Format=DXGI_FORMAT_D32_FLOAT; dv.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
            D3D11_SHADER_RESOURCE_VIEW_DESC sv{}; sv.Format=DXGI_FORMAT_R32_FLOAT;
            sv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels=1;
            ComPtr<ID3D11Texture2D> texture;
            if (FAILED(d->CreateTexture2D(&desc,nullptr,&texture)) || FAILED(d->CreateDepthStencilView(texture.Get(),&dv,&cascade.depth)) ||
                FAILED(d->CreateShaderResourceView(texture.Get(),&sv,&cascade.view))) return false;
        }
        return true;
    }
    bool initPoints(ID3D11Device *d) {
        D3D11_SAMPLER_DESC samp{};
        samp.Filter=D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
        samp.AddressU=samp.AddressV=samp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        samp.ComparisonFunc=D3D11_COMPARISON_LESS_EQUAL;
        return SUCCEEDED(d->CreateSamplerState(&samp,&compare)) &&
            SUCCEEDED(d->CreateVertexShader(bytes_PointProject,sizeof bytes_PointProject,nullptr,&pointVS)) &&
            SUCCEEDED(d->CreatePixelShader(bytes_PointCutout,sizeof bytes_PointCutout,nullptr,&pointAlpha));
    }
    ID3D11ShaderResourceView *points() const { return cubeView.Get(); }
    ID3D11SamplerState *pointSampler() const { return compare.Get(); }

    unsigned renderPoints(ID3D11Device *d,ID3D11DeviceContext *ctx,const NorthlightLocalLights::Light *lights,
                          const NorthlightPointShadow::Picks &picks,int (&binding)[128]) {
        if (!picks.count || !lastScene || !ensureCubes(d,picks.count)) return 0;
        const auto &snapshot=*lastScene;
        D3D11_VIEWPORT vp{0,0,float(CubeSize),float(CubeSize),0,1};
        ctx->RSSetState(raster.Get()); ctx->RSSetViewports(1,&vp);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->IASetInputLayout(layout.Get()); ctx->VSSetShader(pointVS.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,transform.GetAddressOf()); ctx->PSSetConstantBuffers(0,1,material.GetAddressOf());
        unsigned ready=0,updates=0;
        for (unsigned i=0;i<picks.count;++i) {
            const unsigned index=picks.index[i];
            const auto &light=lights[index];
            auto &slot=slots[i];
            if (!slot.valid || slot.revision!=snapshot.geometryRevision || !NorthlightPointShadow::sameCube(slot.light,light)) {
                if (updates>=2) continue;
                float values[7][4]{};
                slot.valid=false;
                for (unsigned face=0;face<6;++face) {
                    if (!NorthlightPointShadow::faceMatrix(light.position,.1f,light.attenuationEnd,face,values[0],CubeSize)) break;
                    // Undo the shared D3D9 raster-centre correction for D3D11 cube sampling.
                    for (int r=0;r<4;++r) { values[r][0]+=values[r][3]/CubeSize; values[r][1]-=values[r][3]/CubeSize; }
                    ctx->OMSetRenderTargets(0,nullptr,slot.faces[face].Get());
                    ctx->ClearDepthStencilView(slot.faces[face].Get(),D3D11_CLEAR_DEPTH,1,0);
                    drawMeshes(ctx,snapshot,values,pointAlpha.Get(),nullptr,values[0]);
                    if (face==5) { slot.valid=true; slot.light=light; slot.revision=snapshot.geometryRevision; }
                }
                ++updates;
            }
            if (slot.valid) { binding[index]=i+1; ++ready; }
        }
        return ready;
    }
    ID3D11ShaderResourceView *view(unsigned i) const {return cascades[i].view.Get();}

    bool render(ID3D11Device *d,ID3D11DeviceContext *ctx,const StaticShadow::Request &request,float (*rows)[4]) {
        streamer.request(request);
        auto snapshot=streamer.snapshot();
        if (!snapshot || snapshot->map!=request.map || snapshot->placements.empty()) return false;
        if (map!=request.map) {
            meshes.clear(); map=request.map;
            for (auto &slot:slots) slot.valid=false;
            for (auto &c:cascades) c.revision=0;
        }
        for (auto it=meshes.begin();it!=meshes.end();) {
            if (!snapshot->models.count(it->first)) it=meshes.erase(it); else ++it;
        }
        for (auto &entry:snapshot->models) {
            auto &mesh=meshes[entry.first];
            if ((!mesh.vertices || mesh.revision!=entry.second->contentRevision) && !upload(d,*entry.second,mesh)) return false;
        }
        D3D11_VIEWPORT viewport{0,0,1024,1024,0,1};
        for (unsigned i=0;i<2;++i) {
            float values[7][4]{};
            auto &cascade=cascades[i];
            const float radius=i?request.farRadius:NorthlightShadowCascades::NearRadius;
            NorthlightWorldMath::shadowMatrix(request.center,request.directions[0],radius,values[0]);
            std::memcpy(rows[7+4*i],values,64);
            if (cascade.revision==snapshot->geometryRevision && !std::memcmp(cascade.matrix,values,64)) continue;
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->IASetInputLayout(layout.Get()); ctx->VSSetShader(vs.Get(),nullptr,0);
            ctx->VSSetConstantBuffers(0,1,transform.GetAddressOf()); ctx->PSSetConstantBuffers(0,1,material.GetAddressOf());
            ctx->RSSetState(raster.Get()); ctx->RSSetViewports(1,&viewport);
            ctx->OMSetRenderTargets(0,nullptr,cascade.depth.Get());
            ctx->ClearDepthStencilView(cascade.depth.Get(),D3D11_CLEAR_DEPTH,1,0);
            drawMeshes(ctx,*snapshot,values,cutout.Get(),opaque.Get());
            std::memcpy(cascade.matrix,values,64); cascade.revision=snapshot->geometryRevision;
        }
        lastScene=std::move(snapshot);
        return true;
    }
};
}
