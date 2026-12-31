// Count attempted allocations and retained views without using driver memory.
#include "resource_retry.h"
#include <cassert>
#include <cstdio>
#include <memory>
#include <vector>

using U=unsigned;
enum : U {DXGI_FORMAT_R16_TYPELESS=1,DXGI_FORMAT_R16_UNORM,DXGI_FORMAT_D16_UNORM,
    D3D11_BIND_DEPTH_STENCIL,D3D11_BIND_SHADER_RESOURCE,D3D11_BIND_CONSTANT_BUFFER,
    D3D11_RESOURCE_MISC_TEXTURECUBE,D3D11_SRV_DIMENSION_TEXTURECUBEARRAY,D3D11_DSV_DIMENSION_TEXTURE2DARRAY};
struct D3D11_TEXTURE2D_DESC {
    U Width,Height,MipLevels,ArraySize,Format,BindFlags,MiscFlags;
    struct {U Count;} SampleDesc;
};
struct D3D11_SHADER_RESOURCE_VIEW_DESC {
    U Format,ViewDimension;
    struct {U MipLevels,NumCubes;} TextureCubeArray;
};
struct D3D11_DEPTH_STENCIL_VIEW_DESC {
    U Format,ViewDimension;
    struct {U ArraySize,FirstArraySlice;} Texture2DArray;
};
struct D3D11_BUFFER_DESC {U BindFlags,ByteWidth;};
struct Object {
    static inline U live=0;
    Object(){++live;}
    ~Object(){--live;}
};
using ID3D11Texture2D=Object;
using ID3D11ShaderResourceView=Object;
template<class T> struct ComPtr : std::shared_ptr<T> {
    T* Get()const{return this->get();}
};
bool FAILED(int status){return status<0;}
uint64_t clockMs=100;
uint64_t GetTickCount64(){return clockMs;}
struct ID3D11Device {
    U calls=0,textures=0,layers=0;
    bool reject=false,throwOnView=false,wideOnly=false,throwWide=false;
    unsigned stall=0;
    int make(ComPtr<Object>* out,bool fail=false){
        ++calls;
        if(fail)return -1;
        out->reset(new Object);
        return 0;
    }
    int CreateTexture2D(const D3D11_TEXTURE2D_DESC* desc,void*,ComPtr<Object>* out){
        layers=desc->ArraySize;++textures;
        return make(out);
    }
    int CreateShaderResourceView(Object*,const D3D11_SHADER_RESOURCE_VIEW_DESC*,ComPtr<Object>* out){
        if(throwOnView)throw std::bad_alloc();
        return make(out);
    }
    int CreateDepthStencilView(Object*,const D3D11_DEPTH_STENCIL_VIEW_DESC* desc,ComPtr<Object>* out){
        const auto& d=desc->Texture2DArray;
        if(throwWide&&d.ArraySize>48)throw std::bad_alloc();
        if(reject&&d.FirstArraySlice+d.ArraySize==layers)clockMs+=stall;
        return make(out,(reject&&d.FirstArraySlice+d.ArraySize==layers)||(wideOnly&&d.ArraySize>48));
    }
    int CreateBuffer(const D3D11_BUFFER_DESC*,void*,ComPtr<Object>* out){return make(out);}
};
struct ID3D11DeviceContext {
    ComPtr<ID3D11Device> device;
    void GetDevice(ComPtr<ID3D11Device>* out){*out=device;}
};
struct Static {
    static constexpr U CubeSize=256;
    struct PointSlot {ComPtr<Object> faces[6];};
    std::vector<PointSlot> slots;
    ComPtr<Object> cubeView;
#include "shadow_growth_shadows.inc"
};
struct Actors {
    static constexpr U CubeSize=256,GroupSize=8,AlphaGroupSize=32;
    struct CubeLight {float data[16];};
    struct CubeGroup {ComPtr<Object> depth,constants;};
    std::vector<CubeGroup> groups,alphaGroups;
    bool alphaPoint=true;
    ComPtr<Object> cubes;
#include "shadow_growth_actor.inc"
};

template<class Ensure> bool exercise(const char* label,ID3D11Device& device,Ensure ensure){
    clockMs=100;
    assert(ensure(8));
    const auto held=Object::live;
    device.reject=true;
    const auto initial=device.calls;
    for(U i=0;i<8;++i){
        clockMs=100+i*16;
        assert(!ensure(64)&&Object::live==held);
        assert(ensure(8)&&Object::live==held);
    }
    std::fprintf(stderr,"%s attempts=%u calls=%u held=%u\n",label,device.textures-1,device.calls-initial,held);
    if(device.textures!=2)return false;
    clockMs=1099;
    assert(!ensure(64)&&device.textures==2);
    clockMs=1100;
    assert(!ensure(64)&&device.textures==3&&Object::live==held);
    clockMs=3099;
    assert(!ensure(64)&&device.textures==3);
    device.reject=false;
    assert(ensure(16)&&device.textures==4);
    device.throwOnView=true;
    const auto smaller=Object::live;
    assert(!ensure(64)&&Object::live==smaller&&device.textures==5);
    device.throwOnView=false;
    clockMs=4098;
    assert(!ensure(64)&&device.textures==5);
    clockMs=4099;
    assert(ensure(64)&&device.textures==6);
    return true;
}
int main(){
    bool ok;
    {
        ID3D11Device device;
        Static pool;
        ok=exercise("STATIC",device,[&](U count){return pool.ensureCubes(&device,count);});
    }
    assert(!Object::live);
    {
        ID3D11DeviceContext ctx;
        ctx.device.reset(new ID3D11Device);
        Actors pool;
        ok&=exercise("ACTORS",*ctx.device,[&](U count){return pool.ensureGroups(&ctx,count);});
    }
    assert(!Object::live);
    {
        ID3D11DeviceContext ctx;
        ctx.device.reset(new ID3D11Device);
        ctx.device->wideOnly=true;
        Actors pool;
        assert(pool.ensureGroups(&ctx,64)&&pool.alphaGroups.empty()&&pool.groups.size()==8);
        assert(pool.ensureGroups(&ctx,64)&&ctx.device->textures==1);
    }
    {
        ID3D11Device device;
        Static pool;
        device.reject=true;device.stall=1500;clockMs=1;
        assert(!pool.ensureCubes(&device,64)&&clockMs==1501);
        device.reject=false;clockMs=2500;
        const auto early=pool.ensureCubes(&device,64);
        std::fprintf(stderr,"LATE textures=%u early=%d\n",device.textures,int(early));
        ok&=!early&&device.textures==1;
        clockMs=2501;
        assert(pool.ensureCubes(&device,64)&&device.textures==2);
    }
    {
        ID3D11DeviceContext ctx;
        ctx.device.reset(new ID3D11Device);
        ctx.device->throwWide=true;
        Actors pool;
        const bool ready=pool.ensureGroups(&ctx,64);
        std::fprintf(stderr,"WIDE ready=%d groups=%zu\n",int(ready),pool.groups.size());
        ok&=ready&&pool.alphaGroups.empty()&&pool.groups.size()==8;
    }
    assert(!Object::live&&ok);
}
