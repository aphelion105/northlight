#pragma once
#include "../gi/world_gi.h"
#include <future>
#include <unordered_map>

namespace nl11 {
struct WaterMirrorScene {
    using BVH=NorthlightGI::BVH;
    struct Material {
        NorthlightGI::Vec3 albedo;
        float cutoff;
        unsigned offset,width,height,address;
        NorthlightGI::Vec3 room;
    };
    struct Data {
        std::vector<BVH::RayNode> nodes;
        std::vector<NorthlightGI::WorldTriangle> triangles;
        std::vector<NorthlightGI::WorldVertex> vertices;
        std::vector<Material> materials;
        std::vector<uint32_t> texels{0xffffffff};
    };
    std::shared_ptr<const BVH> submitted;
    std::future<Data> pending;
    ComPtr<ID3D11ShaderResourceView> buffers[5];
    unsigned nodes=0;
    ULONGLONG retryAt=0;

    void reset() {
        submitted.reset(); nodes=0; retryAt=0;
        for (auto &view:buffers) view.Reset();
    }

    static Data pack(std::shared_ptr<const BVH> tree) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        Data data;
        const auto &scene=tree->scene();
        std::vector<uint32_t> order;
        tree->exportRayTree(data.nodes,order);
        data.triangles.reserve(order.size());
        for (auto i:order) data.triangles.push_back(scene.triangles[i]);
        data.vertices.assign(scene.vertices.begin(),scene.vertices.end());
        std::unordered_map<const uint8_t*,unsigned> offsets;
        for (size_t i=0;i<scene.materials.size();++i) {
            const auto &m=tree->material(i);
            Material mat{m.albedo,m.alphaCutoff,0,1,1,m.addressU|(m.addressV<<4),m.roomDiffuse};
            const auto bytes=m.texels();
            if (m.width && m.height && bytes.size()==uint64_t(m.width)*m.height*4) {
                mat.width=m.width; mat.height=m.height;
                auto result=offsets.emplace(bytes.data(),unsigned(data.texels.size()));
                mat.offset=result.first->second;
                if (result.second) {
                    data.texels.resize(data.texels.size()+bytes.size()/4);
                    std::memcpy(data.texels.data()+mat.offset,bytes.data(),bytes.size());
                }
            }
            data.materials.push_back(mat);
        }
        return data;
    }

    template<class T> static bool upload(ID3D11Device *d,const std::vector<T> &values,ComPtr<ID3D11ShaderResourceView> &result) {
        if (values.empty() || values.size()>UINT_MAX/sizeof(T)) return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=UINT(values.size()*sizeof(T)); b.StructureByteStride=sizeof(T);
        b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED; b.Usage=D3D11_USAGE_IMMUTABLE; b.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{values.data(),0,0};
        ComPtr<ID3D11Buffer> buffer;
        return SUCCEEDED(d->CreateBuffer(&b,&init,&buffer)) && SUCCEEDED(d->CreateShaderResourceView(buffer.Get(),nullptr,&result));
    }
    bool acquire(ID3D11Device *d,const std::shared_ptr<const BVH> &scene) {
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto data=pending.get();
                if (scene==submitted && scene) {
                    ComPtr<ID3D11ShaderResourceView> next[5];
                    if (upload(d,data.nodes,next[0]) && upload(d,data.triangles,next[1]) && upload(d,data.vertices,next[2]) &&
                        upload(d,data.materials,next[3]) && upload(d,data.texels,next[4])) {
                        std::move(std::begin(next),std::end(next),buffers);
                        nodes=UINT(data.nodes.size());
                    }
                }
            } catch (const std::exception &) {}
            if (!nodes) retryAt=GetTickCount64()+5000;
        }
        if (scene!=submitted || (!nodes && GetTickCount64()>=retryAt)) {
            nodes=0;
            if (!pending.valid()) {
                for (auto &view:buffers) view.Reset();
                submitted=scene;
                if (scene) {
                    try { pending=std::async(std::launch::async,pack,scene); }
                    catch (const std::system_error &) { retryAt=GetTickCount64()+5000; }
                }
            }
        }
        return nodes && scene==submitted;
    }
};
}
