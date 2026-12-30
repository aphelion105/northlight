#pragma once
#include "../water/water_mirror_ships.h"
#include "tideglass_x64_objects.h"

namespace nl11 {
struct WaterMirrorScene {
    using BVH=NorthlightGI::BVH;
    using Data=NorthlightWaterMirror::Packed;
    std::shared_ptr<const BVH> submitted;
    std::future<Data> pending;
    ComPtr<ID3D11ShaderResourceView> view;
    unsigned nodes=0;
    bool submittedDetails=false;
    ULONGLONG retryAt=0;

    void reset() {
        submitted.reset(); nodes=0; retryAt=0; view.Reset();
    }

    static Data pack(std::shared_ptr<const BVH> tree,const NorthlightWaterMirror::Selection *select=nullptr) {
        SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
        return NorthlightWaterMirror::pack(*tree,true,4ull<<D3D11_REQ_BUFFER_RESOURCE_TEXEL_COUNT_2_TO_EXP,select);
    }

    static bool upload(ID3D11Device *d,const Data &data,ComPtr<ID3D11ShaderResourceView> &result) {
        if (data.words.empty() || data.words.size()>UINT_MAX/4) return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=UINT(data.words.size()*4);
        b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        b.Usage=D3D11_USAGE_IMMUTABLE; b.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{data.words.data(),0,0};
        D3D11_SHADER_RESOURCE_VIEW_DESC raw{};
        raw.Format=DXGI_FORMAT_R32_TYPELESS; raw.ViewDimension=D3D11_SRV_DIMENSION_BUFFEREX;
        raw.BufferEx.NumElements=UINT(data.words.size()); raw.BufferEx.Flags=D3D11_BUFFEREX_SRV_FLAG_RAW;
        ComPtr<ID3D11Buffer> buffer;
        return SUCCEEDED(d->CreateBuffer(&b,&init,&buffer)) && SUCCEEDED(d->CreateShaderResourceView(buffer.Get(),&raw,&result));
    }
    bool acquire(ID3D11Device *d,const std::shared_ptr<const BVH> &scene,const float *eye=nullptr,bool details=false) {
        const bool current=scene==submitted && details==submittedDetails;
        if (pending.valid() && pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {
                auto data=pending.get();
                if (current && scene) {
                    if (upload(d,data,view)) nodes=data.nodes;
                }
            } catch (const std::exception &) {}
            if (!nodes) retryAt=GetTickCount64()+5000;
        }
        if (!current || (!nodes && GetTickCount64()>=retryAt)) {
            nodes=0;
            if (!pending.valid()) {
                view.Reset();
                submitted=scene; submittedDetails=details;
                if (scene) {
                    try {
                        NorthlightWaterMirror::Selection selection{};
                        if (eye) selection={{eye[0],eye[1],eye[2]},details};
                        pending=std::async(std::launch::async,[scene,selection,filter=eye!=nullptr]{
                            return pack(scene,filter?&selection:nullptr);
                        });
                    }
                    catch (const std::system_error &) { retryAt=GetTickCount64()+5000; }
                }
            }
        }
        return nodes && scene==submitted;
    }
};

// The addon attaches on the client thread. Later render calls can run on a worker.
inline uintptr_t waterClientThread=0;
struct WaterShips {
    using Data=NorthlightWaterMirror::Packed;
    struct GpuModels { ComPtr<ID3D11ShaderResourceView> view; };
    NorthlightWaterShips::ModelCache<Data,GpuModels> models;
    std::filesystem::path cache;
    NorthlightTideglassX64::Transports routes;
    NorthlightTideglassX64::KnownTransports known;
    ReflectionObject objects[kMaxReflectionObjects]{};
    unsigned count=0;

    void reset() {
        routes.reset(); known={}; count=0; models.release();
    }

    void observe(uintptr_t base,const NorthlightTideglassX64::WaterLayout &layout,
                 NorthlightTideglassX64::Inputs &input,const float *eye) {
        if (layout.objects && waterClientThread)
            readKnown(base,layout,waterClientThread,known,[&](float (&xy)[2]){std::copy_n(eye,2,xy);return true;},input);
        count=routes.select(input,GetTickCount(),eye,objects);
        NorthlightWaterShips::nearestFirst(objects,count,eye);
    }

    ID3D11ShaderResourceView *bind(ID3D11Device *device,const float *eye,float (*rows)[4]) {
        using namespace NorthlightWaterShips;
        const auto start=[&](const DisplaySlots &slots,std::shared_ptr<std::atomic<bool>> cancel){
            return std::async(std::launch::async,[root=cache,slots,cancel]{
                SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_BELOW_NORMAL);
                return build<Data>(root,slots,ModelBudget,2*ModelBudget,*cancel,[](uint32_t,const char *){});
            });
        };
        models.update(objects,count,eye,GetTickCount64(),start,[&](const Data &data){
            auto gpu=std::make_shared<GpuModels>();
            if (!WaterMirrorScene::upload(device,data,gpu->view)) gpu.reset();
            return gpu;
        });
        return models.pose(objects,count,rows)?models.active->view.Get():nullptr;
    }
};
}
