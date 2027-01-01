#pragma once
#define NOMINMAX
#include <d3d11.h>
#include "celestial_disc_texture_match.h"
#include "liquid_texture_identity.h"

namespace sky_identity {
// The resource generation and the view cache are independent D3D11 private-data stores.
constexpr GUID materialVersion{1,0,0,{}};
struct PrivateData {
    std::vector<uint8_t> version,cache;
    bool rejectVersion=false,rejectCacheWrite=false;
    HRESULT SetPrivateData(const GUID &key,UINT size,const void *data) {
        if (key.Data1==materialVersion.Data1 && rejectVersion) return E_FAIL;
        if (key.Data1!=materialVersion.Data1 && size && rejectCacheWrite) return E_FAIL;
        auto &target=key.Data1==materialVersion.Data1?version:cache;
        target.resize(size); if (size) std::memcpy(target.data(),data,size); return S_OK;
    }
    HRESULT GetPrivateData(const GUID &key,UINT *size,void *data) {
        const auto &source=key.Data1==materialVersion.Data1?version:cache;
        if (source.empty() || *size<source.size()) return E_FAIL;
        *size=UINT(source.size()); std::memcpy(data,source.data(),*size); return S_OK;
    }
};
template<class T> struct ComPtr {
    T *ptr=nullptr;
    T **operator&(){return &ptr;}
    T *operator->() const {return ptr;}
    T *Get() const {return ptr;}
    explicit operator bool() const {return ptr!=nullptr;}
    void Reset(){ptr=nullptr;}
    HRESULT As(T **out) const {*out=ptr;return S_OK;}
};
struct ID3D11Texture2D : PrivateData {
    uint8_t bytes[9]={0,1,2,3,4,5,6,7,8};
    void GetDesc(D3D11_TEXTURE2D_DESC *d) const {
        *d={};
        d->Width=d->Height=256; d->MipLevels=9; d->ArraySize=d->SampleDesc.Count=1;
        d->Format=DXGI_FORMAT_R8G8B8A8_TYPELESS; d->BindFlags=D3D11_BIND_SHADER_RESOURCE;
    }
};
using ID3D11Resource=ID3D11Texture2D;
struct ID3D11ShaderResourceView : PrivateData {
    ID3D11Resource *resource;
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    ID3D11ShaderResourceView(ID3D11Resource &r,unsigned first):resource(&r) {
        desc.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Texture2D={first,9-first};
    }
    void GetResource(ID3D11Resource **out) const {*out=resource;}
    void GetDesc(D3D11_SHADER_RESOURCE_VIEW_DESC *out) const {*out=desc;}
};
struct ID3D11Device {
    ID3D11Texture2D staging;
    HRESULT CreateTexture2D(const D3D11_TEXTURE2D_DESC *,const void *,ID3D11Texture2D **out) {
        *out=&staging;return S_OK;
    }
};
struct ID3D11Predicate {};
struct ID3D11DeviceContext {
    unsigned copies=0,pitch=0;
    unsigned predicateChecks=0;
    ID3D11Predicate *predicate=nullptr;
    ID3D11ShaderResourceView *bound=nullptr;
    std::vector<uint8_t> pixels;
    void GetPredication(ID3D11Predicate **out,BOOL *) {
        ++predicateChecks;
        *out=predicate;
    }
    void SetPredication(ID3D11Predicate *,BOOL) {assert(false);}
    void PSGetShaderResources(UINT first,UINT count,ID3D11ShaderResourceView **out) {
        assert(!first && count==1); *out=bound;
    }
    void CopySubresourceRegion(ID3D11Texture2D *,UINT,UINT,UINT,UINT,ID3D11Texture2D *source,UINT mip,const void *) {
        assert(mip<9); ++copies;
        if (predicate) return;
        pitch=4*(256>>mip); pixels.assign(pitch*(256>>mip),source->bytes[mip]);
    }
    HRESULT Map(ID3D11Texture2D *,UINT,D3D11_MAP,UINT,D3D11_MAPPED_SUBRESOURCE *mapped) {
        mapped->pData=pixels.data(); mapped->RowPitch=pitch; return S_OK;
    }
    void Unmap(ID3D11Texture2D *,UINT){}
};
#include "d3d11_predication.h"
using nl11::hasPredication;
using NorthlightLiquidTexture::LiquidSurface;
using NorthlightLiquidTexture::identifyLiquidMip;
#include "surface_identity_fixture.inl"

inline void checkPredicatedReads() {
    ID3D11Device dev;
    ID3D11Predicate condition;
    for (bool liquid:{true,false}) {
        ID3D11DeviceContext ctx;
        ID3D11Resource old,fresh;
        ID3D11ShaderResourceView first(old,0),second(fresh,0);
        fresh.bytes[2]=fresh.bytes[4]=42;
        if (liquid) {
            LiquidTextures textures;
            const auto identify=[&](auto &view){ctx.bound=&view;return textures.identify(&dev,&ctx);};
            assert(identify(first)==LiquidSurface::Unknown && ctx.copies==1);
            // A previously submitted copy can finish. A skipped second copy
            // must never publish the first texture's bytes for the second.
            ctx.predicate=&condition;
            assert(identify(second)==LiquidSurface::Unknown && !textures.source && fresh.cache.empty() && ctx.copies==1);
            const auto checks=ctx.predicateChecks;
            assert(identify(first)==LiquidSurface::Water && ctx.predicateChecks==checks);
            ctx.predicate=nullptr;
            assert(identify(second)==LiquidSurface::Unknown && ctx.copies==2);
            assert(identify(second)==LiquidSurface::Slime && ctx.copies==2);
            ID3D11Resource unwatched;
            ID3D11ShaderResourceView third(unwatched,0);
            unwatched.rejectVersion=true;
            assert(identify(third)==LiquidSurface::Unknown && !textures.source && ctx.copies==2);
            unwatched.rejectVersion=false;
            assert(identify(third)==LiquidSurface::Unknown && ctx.copies==3);
            unwatched.bytes[4]=42;
            const uint64_t next=1;
            unwatched.SetPrivateData(materialVersion,sizeof next,&next);
            assert(identify(third)==LiquidSurface::Unknown && unwatched.cache.empty() && ctx.copies==4);
            assert(identify(third)==LiquidSurface::Slime && ctx.copies==4);
        } else {
            Planets planets;
            const auto identify=[&](auto &view){return planets.identify(&dev,&ctx,&view);};
            for (unsigned i=0;i<2;++i) {
                planets.bodies[i].art.ptr=i?&second:&first;
                planets.bodies[i].original.push_back({64,64,21,std::vector<uint8_t>(64*64*4,i?42:2),{}});
            }
            assert(identify(first)==0 && ctx.copies==1);
            ctx.predicate=&condition;
            assert(identify(second)==-1 && fresh.cache.empty() && ctx.copies==1);
            const auto checks=ctx.predicateChecks;
            assert(identify(first)==0 && ctx.predicateChecks==checks);
            ctx.predicate=nullptr;
            assert(identify(second)==1 && ctx.copies==2);
            ID3D11Resource unwatched;
            ID3D11ShaderResourceView third(unwatched,0);
            unwatched.rejectVersion=true;
            assert(identify(third)==0 && unwatched.cache.empty());
            unwatched.bytes[2]=42;
            assert(identify(third)==1 && unwatched.cache.empty());
            const auto copies=ctx.copies;
            for (auto& body:planets.bodies) body.original.front().width=32;
            assert(identify(third)==-1 && ctx.copies==copies);
        }
    }
}
struct SkyEmission {
    struct Catalog {
        unsigned kind=1;
        unsigned identify(uint64_t,unsigned,unsigned,unsigned) const {return kind;}
    } catalog;
#include "sky_identity_fixture.inl"
};
inline void checkViews() {
    ID3D11Device dev;
    ID3D11DeviceContext ctx;
    SkyEmission sky;
    const auto lookup=[&](auto &view){return sky.identify(&dev,&ctx,&view);};
    const auto cold=[&](unsigned first){
        ID3D11Resource fresh;
        ID3D11ShaderResourceView view(fresh,first);
        return lookup(view);
    };
    const auto large=cold(0),small=cold(4);
    assert(large.w==32 && small.w==16 && large.hash!=small.hash);
    {
        ID3D11Resource texture;
        ID3D11ShaderResourceView view(texture,4);
        ID3D11Predicate condition;
        const unsigned before=ctx.copies;
        ctx.predicate=&condition;
        const auto deferred=lookup(view);
        assert(!deferred.kind && !deferred.hash && view.cache.empty() && ctx.copies==before);
        ctx.predicate=nullptr;
        assert(lookup(view).hash==small.hash && ctx.copies==before+1);
        const unsigned checks=ctx.predicateChecks;
        ctx.predicate=&condition;
        assert(lookup(view).hash==small.hash && ctx.copies==before+1 && ctx.predicateChecks==checks);
        const uint64_t changed=1;
        texture.bytes[4]=17;
        assert(SUCCEEDED(texture.SetPrivateData(materialVersion,sizeof changed,&changed)));
        assert(!lookup(view).hash && ctx.copies==before+1);
        ctx.predicate=nullptr;
        const auto retry=lookup(view);
        assert(retry.hash && retry.hash!=small.hash && ctx.copies==before+2);
    }
    for (bool reverse:{false,true}) {
        sky.catalog.kind=1;
        ID3D11Resource texture;
        ID3D11ShaderResourceView full(texture,0),tail(texture,4);
        auto &first=reverse?tail:full;
        auto &second=reverse?full:tail;
        const auto a=lookup(first),b=lookup(second);
        assert(a.hash==(reverse?small:large).hash && b.hash==(reverse?large:small).hash);
        const auto before=ctx.copies;
        sky.catalog.kind=2;
        assert(lookup(full).kind==2 && lookup(tail).kind==2 && ctx.copies==before);

        ID3D11ShaderResourceView array(texture,0),integer(texture,0);
        array.desc.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
        array.desc.Texture2DArray={0,9,0,1};
        integer.desc.Format=DXGI_FORMAT_R8G8B8A8_UINT;
        assert(!lookup(array).hash && !lookup(integer).hash && ctx.copies==before);
        ID3D11ShaderResourceView srgb(texture,4);
        srgb.desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        srgb.desc.Texture2D.MipLevels=~0u;
        assert(lookup(srgb).hash==small.hash && ctx.copies==before+1);
        ID3D11ShaderResourceView shortChain(texture,0);
        shortChain.desc.Texture2D.MipLevels=2;
        assert(lookup(shortChain).w==128);

        texture.bytes[3]=11; texture.bytes[4]=12;
        const uint64_t generation=1;
        assert(SUCCEEDED(texture.SetPrivateData(materialVersion,sizeof generation,&generation)));
        assert(lookup(full).hash!=large.hash && lookup(tail).hash!=small.hash);
    }
    ID3D11Resource untracked;
    untracked.rejectVersion=true;
    ID3D11ShaderResourceView dynamic(untracked,0);
    const auto original=lookup(dynamic);
    untracked.bytes[3]=13;
    assert(lookup(dynamic).hash!=original.hash);
}
}
