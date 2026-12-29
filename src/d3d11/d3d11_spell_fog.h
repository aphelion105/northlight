#pragma once
#include "d3d11_contact.h"
#include "spell_fog.h"
#include "spell_fog_march.h"
#include "../sky/fog_clouds.h"
#include <fstream>
#include <unordered_map>
#include <unordered_set>

namespace nl11 {
struct SpellFog {
    struct Variant {
        std::vector<char> code;
        ComPtr<ID3D11PixelShader> shader;
    };
    struct Binding {
        ID3D11DeviceContext1 *context=nullptr;
        ComPtr<ID3D11PixelShader> shader;
        ComPtr<ID3D11Buffer> constants;
        UINT first=0,count=0;
        ~Binding() {
            if (!context) return;
            context->PSSetShader(shader.Get(),nullptr,0);
            context->PSSetConstantBuffers1(13,1,constants.GetAddressOf(),&first,&count);
        }
    };
    std::unordered_set<uint64_t> vertices;
    std::unordered_map<uint64_t,Variant> pixels;
    ComPtr<ID3D11Buffer> buffer;
    float data[6][4]{};
    unsigned classes=0;
    int uploaded=0;
    bool sampled=false,active=false,reported=false,hasOpacity=false,hasQuest=false,hasHdr=false;
    bool bankContribution=false,reportedBanks=false,reportedEarly=false;

    bool init(ID3D11Device *dev) {
        D3D11_BUFFER_DESC desc{}; desc.ByteWidth=sizeof data; desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(dev->CreateBuffer(&desc,nullptr,&buffer));
    }
    bool load(const std::filesystem::path &path) {
        std::ifstream file(path,std::ios::binary);
        auto read=[&](auto &value){return bool(file.read(reinterpret_cast<char*>(&value),sizeof value));};
        char magic[8]; uint32_t nv=0,np=0;
        if (!read(magic) || (std::memcmp(magic,"NLSPELL1",8) && std::memcmp(magic,"NLSPELL2",8) &&
            std::memcmp(magic,"NLSPELL3",8) && std::memcmp(magic,"NLSPELL4",8)) || !read(nv) || !read(np) ||
            !nv || nv>8192 || !np || np>8192) return false;
        for (uint32_t i=0;i<nv;++i) {
            uint64_t key=0; if (!read(key) || !key || !vertices.insert(key).second) return false;
        }
        size_t total=0;
        for (uint32_t i=0;i<np;++i) {
            uint64_t key=0; uint32_t size=0;
            if (!read(key) || !key || !read(size) || size<32 || size>(1u<<20) || (total+=size)>(128u<<20)) return false;
            Variant variant; variant.code.resize(size);
            if (!file.read(variant.code.data(),size) || std::memcmp(variant.code.data(),"DXBC",4) ||
                !pixels.emplace(key,std::move(variant)).second) return false;
        }
        hasHdr=!std::memcmp(magic,"NLSPELL4",8);
        hasQuest=hasHdr || !std::memcmp(magic,"NLSPELL3",8);
        hasOpacity=hasQuest || !std::memcmp(magic,"NLSPELL2",8);
        return file.peek()==std::char_traits<char>::eof() && !file.bad();
    }
    void frame() { sampled=active=bankContribution=false; uploaded=0; }
    void projection(const float (&world)[256][4]) {
        const float nearZ=world[0][2],farZ=world[0][3],minZ=world[1][3],invRange=world[2][0];
        data[2][3]=-invRange*(farZ-nearZ)/(nearZ*farZ);
        data[2][2]=1.f/nearZ-minZ*data[2][3];
    }
    void sample(const NorthlightRegionalFog::Field &field,const float (&world)[256][4],const float *pose,const float *ambient,
                const NorthlightFogClouds::Frame &banks,const uint8_t *noise,const NorthlightForever::Frame *authored=nullptr) {
        using namespace NorthlightSpellFog;
        sampled=true;
        projection(world);
        auto medium=worldMedium(world,world[59][3]);
        medium.nearStart=world[58][0]; medium.nearInv=world[58][1];
        const float heading=std::hypot(pose[3],pose[4]);
        const float x=heading>.05f?pose[3]/heading:1.f,y=heading>.05f?pose[4]/heading:0.f;
        float bankColor[4]{};
        NorthlightFogClouds::colour(world[26],world[25][3]>0,medium.night,bankColor);
        // In-scatter: the authored volume's ambient fill (world[116..153] holds its constants whenever authored is passed), else the neutral sky source.
        const bool fill=authored && NorthlightForever::ambientScatter(world+116,data[0]);
        for (unsigned c=0;c<3;++c) {
            if (!fill) data[0][c]=std::max(ambient[c],0.f)*.35f;
            data[5][c]=std::max(data[0][c],bankColor[c]);
        }
        float tauBase=0,tauBank=0;
        auto bankSigma=[&](float x,float y,float z,const FieldSample &cell) {
            const float altitude=z-cell.ground;
            if (!(cell.coverage>0 && altitude>=0 && altitude<banks.height*5.5f)) return 0.f;
            const float point[]={x,y,z};
            return NorthlightFogClouds::sigmaAt(noise,banks,pose,point,cell.ground,cell.height,cell.coverage);
        };
        auto clear=[](float,float,float,const FieldSample &){return 0.f;};
        for (unsigned i=0;i<kSamples;++i) {
            const float distance=kDistance[i];
            float end[]={pose[0]+x*distance,pose[1]+y*distance,pose[2]};
            const auto cell=fieldAt(field,end[0],end[1]);
            if (cell.coverage>0) {
                const float dz=std::clamp(cell.ground+2.5f-pose[2],-.9f*distance,.9f*distance);
                const float reach=std::sqrt(std::max(distance*distance-dz*dz,1.f));
                end[0]=pose[0]+x*reach; end[1]=pose[1]+y*reach; end[2]+=dz;
            }
            float base=0,total=0;
            if (authored)
                base=total=importedOpticalDepth(field,*authored,pose,end,distance);
            else if (banks.active && noise)
                opticalDepthPair(field,medium,pose,end,RegionalRaySteps,bankSigma,base,total);
            else
                base=total=opticalDepth(field,medium,pose,end,RegionalRaySteps,clear);
            tauBase=std::max(tauBase,base);
            tauBank=std::max(tauBank,total-base);
            data[1+i/4][i%4]=tauBase+tauBank;
            data[3+i/4][i%4]=tauBank;
        }
        active=tauBase+tauBank>.004f;
        bankContribution=tauBank>.004f;
    }
    unsigned mode(const D3D11_RENDER_TARGET_BLEND_DESC &rt,bool all=false) const {
        if (!rt.BlendEnable || rt.BlendOp!=D3D11_BLEND_OP_ADD || !(rt.RenderTargetWriteMask&7)) return 0;
        const auto src=rt.SrcBlend,dest=rt.DestBlend;
        if (dest==D3D11_BLEND_ONE && (src==D3D11_BLEND_ONE || src==D3D11_BLEND_SRC_ALPHA)) return (all||(classes&1))?1:0;
        if (dest==D3D11_BLEND_INV_SRC_ALPHA) {
            if (src==D3D11_BLEND_ONE) return (all||(classes&2))?1:0;
            if (src==D3D11_BLEND_SRC_ALPHA) return (all||(classes&2))?2:0;
        }
        if (all||(classes&4)) {
            if ((src==D3D11_BLEND_DEST_COLOR && dest==D3D11_BLEND_ZERO) ||
                (src==D3D11_BLEND_ZERO && dest==D3D11_BLEND_SRC_COLOR)) return 3;
            if (src==D3D11_BLEND_DEST_COLOR && dest==D3D11_BLEND_SRC_COLOR) return 4;
        }
        return 0;
    }
    unsigned admission(ID3D11DeviceContext1 *ctx,ID3D11RenderTargetView *world,ID3D11DepthStencilView *worldDepth,
                       const float *range,D3D11_RENDER_TARGET_BLEND_DESC *hdrBlend=nullptr) const {
        if (!world || !worldDepth) return 0;
        ComPtr<ID3D11BlendState> blend;
        ComPtr<ID3D11DepthStencilState> depth;
        ctx->OMGetBlendState(&blend,nullptr,nullptr); ctx->OMGetDepthStencilState(&depth,nullptr);
        if (!blend || !depth) return 0;
        D3D11_BLEND_DESC bs{}; blend->GetDesc(&bs);
        const auto transfer=mode(bs.RenderTarget[0]);
        if (!transfer && (!hdrBlend || !mode(bs.RenderTarget[0],true))) return 0;
        D3D11_DEPTH_STENCIL_DESC ds{}; depth->GetDesc(&ds);
        if (!ds.DepthEnable || ds.DepthWriteMask!=D3D11_DEPTH_WRITE_MASK_ZERO || ds.StencilEnable ||
            (ds.DepthFunc!=D3D11_COMPARISON_LESS && ds.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL)) return 0;
        ID3D11RenderTargetView *targets[2]{};
        ComPtr<ID3D11DepthStencilView> actualDepth;
        ctx->OMGetRenderTargets(2,targets,&actualDepth);
        ComPtr<ID3D11RenderTargetView> color,extra; color.Attach(targets[0]); extra.Attach(targets[1]);
        if (color.Get()!=world || actualDepth.Get()!=worldDepth || extra) return 0;
        D3D11_VIEWPORT viewport{}; UINT count=1;
        ctx->RSGetViewports(&count,&viewport);
        if (count!=1 || viewport.MinDepth!=range[0] || viewport.MaxDepth!=range[2]) return 0;
        if (hdrBlend) *hdrBlend=bs.RenderTarget[0];
        return transfer;
    }
    ID3D11PixelShader *pixel(ID3D11Device *dev,Variant &variant) {
        if (!variant.shader && (variant.code.empty() ||
            FAILED(dev->CreatePixelShader(variant.code.data(),variant.code.size(),nullptr,&variant.shader)))) return nullptr;
        return variant.shader.Get();
    }
    bool bind(ID3D11Device *dev,ID3D11DeviceContext1 *ctx,Variant &variant,int transfer,Binding &saved,unsigned hdr=0) {
        if ((hdr && !hasHdr) || (!hdr && !transfer) || (transfer<0 && !hasQuest) || !pixel(dev,variant)) return false;
        if (transfer>0 && !active) {
            if (!hdr) return false;
            transfer=0;
        }
        const int key=transfer+int(hdr)*8;
        if (uploaded!=key) {
            data[0][3]=float(transfer); data[5][3]=float(hdr); uploaded=key;
            ctx->UpdateSubresource(buffer.Get(),0,nullptr,data,0,0);
        }
        saved.context=ctx;
        ctx->PSGetShader(&saved.shader,nullptr,nullptr);
        ctx->PSGetConstantBuffers1(13,1,&saved.constants,&saved.first,&saved.count);
        ctx->PSSetShader(variant.shader.Get(),nullptr,0);
        ctx->PSSetConstantBuffers(13,1,buffer.GetAddressOf());
        return true;
    }
};
}
