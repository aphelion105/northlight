#pragma once
#include "d3d11_water_program.h"
#include "d3d11_predication.h"
#include "../water/tideglass_rain_packets.h"
#include "TideglassContact.h"
#include "TideglassLevel.h"
#include "WaterContactStep.h"
#include "WaterRingVertex.h"
#include "WaterRingPixel.h"
#include <cmath>
#include <vector>

namespace nl11 {
struct WaterSplashes {
    struct Packet {ComPtr<ID3D11Buffer> native,copy;UINT start,count;double seen;float age;};
    std::vector<Packet> packets;
    Texture rings;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11BlendState> add;
    bool init(ID3D11Device *dev) {
        const D3D11_INPUT_ELEMENT_DESC input[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
        D3D11_BLEND_DESC blend{};auto &rt=blend.RenderTarget[0];rt.BlendEnable=TRUE;rt.RenderTargetWriteMask=3;
        rt.SrcBlend=rt.DestBlend=rt.SrcBlendAlpha=rt.DestBlendAlpha=D3D11_BLEND_ONE;rt.BlendOp=rt.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        return SUCCEEDED(dev->CreateVertexShader(bytes_WaterRingVertex,sizeof bytes_WaterRingVertex,nullptr,&vertex)) &&
            SUCCEEDED(dev->CreateInputLayout(input,2,bytes_WaterRingVertex,sizeof bytes_WaterRingVertex,&layout)) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_WaterRingPixel,sizeof bytes_WaterRingPixel,nullptr,&pixel)) &&
            SUCCEEDED(dev->CreateBlendState(&blend,&add));
    }
    void expire(double now) {
        packets.erase(std::remove_if(packets.begin(),packets.end(),[now](const auto &p){return now-p.seen>1.65;}),packets.end());
    }
    // A source packet can be destroyed or its vertex allocation reused as soon
    // as the 0.25-second stock splash animation ends. Keep its own ordered GPU copy.
    bool capture(ID3D11Device *dev,ID3D11DeviceContext *ctx,UINT first,UINT count,float age,double now) {
        constexpr UINT stride=sizeof(NorthlightTideglass::RainVertex),maxVertices=3*kWaterMaxSplashes;
        if (!add || !count || count%3 || count>maxVertices || !std::isfinite(age) || age<0) return false;
        D3D11_PRIMITIVE_TOPOLOGY primitive;ctx->IAGetPrimitiveTopology(&primitive);
        ComPtr<ID3D11Buffer> source;UINT actual=0,offset=0;ctx->IAGetVertexBuffers(0,1,&source,&actual,&offset);
        if (primitive!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || !source || actual!=stride) return false;
        D3D11_BUFFER_DESC desc;source->GetDesc(&desc);
        const UINT64 begin=UINT64(offset)+UINT64(first)*stride,end=begin+count*stride;
        if (end>desc.ByteWidth || hasPredication(ctx)) return false;
        expire(now);
        UINT total=0;
        for (auto &p:packets) {
            total+=p.count;
            if (p.native==source && p.start==begin && p.count==count && std::abs(age-(p.age+(now-p.seen)*NorthlightTideglass::RainClockRate))<.05) {
                p.seen=now;p.age=age;return true;
            }
        }
        if (total+count>maxVertices || packets.size()>=64) return false;
        Packet packet{source,{},UINT(begin),count,now,age};
        D3D11_BUFFER_DESC copy{};copy.ByteWidth=count*stride;copy.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        if (FAILED(dev->CreateBuffer(&copy,nullptr,&packet.copy))) return false;
        D3D11_BOX range{UINT(begin),0,0,UINT(end),1,1};
        ctx->CopySubresourceRegion(packet.copy.Get(),0,0,0,0,source.Get(),0,&range);
        packets.push_back(std::move(packet));return true;
    }
    bool draw(ID3D11Device *dev,ID3D11DeviceContext *ctx,Contact &renderer,float (&c)[256][4],double now,float share,
              ID3D11ShaderResourceView *bed,ID3D11ShaderResourceView *level) {
        expire(now);
        if (packets.empty() || share<=0) return false;
        constexpr UINT side=1024;constexpr float width=50,cell=width/side;
        const auto fmt=DXGI_FORMAT_R16G16_FLOAT;
        if (!rings.rtv && !rings.create(dev,side,side,fmt,fmt,{1,0},true)) return false;
        float constants[256][4]{};
        for (int a=0;a<2;++a) constants[0][a]=std::floor((c[7][a]-width*.5f)/cell)*cell;
        constants[0][2]=1/width;constants[0][3]=width*.5f;constants[1][1]=share;
        std::copy_n(c[26],3,constants[2]);constants[2][3]=float(bed!=nullptr);
        std::copy_n(constants[0],4,c[44]);
        const float zero[4]{};ctx->ClearRenderTargetView(rings.rtv.Get(),zero);
        ctx->OMSetRenderTargets(1,rings.rtv.GetAddressOf(),nullptr);
        ctx->OMSetBlendState(add.Get(),nullptr,~0u);
        D3D11_VIEWPORT vp{0,0,float(side),float(side),0,1};ctx->RSSetViewports(1,&vp);
        ctx->IASetInputLayout(layout.Get());ctx->VSSetShader(vertex.Get(),nullptr,0);ctx->PSSetShader(pixel.Get(),nullptr,0);
        ctx->VSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());ctx->VSSetSamplers(0,1,renderer.linear.GetAddressOf());
        ID3D11ShaderResourceView *heights[]={bed,level};ctx->VSSetShaderResources(0,2,heights);
        const UINT stride=sizeof(NorthlightTideglass::RainVertex),offset=0;
        for (const auto &p:packets) {
            constants[1][0]=p.age+float((now-p.seen)*NorthlightTideglass::RainClockRate);
            ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,constants,0,0);
            ctx->IASetVertexBuffers(0,1,p.copy.GetAddressOf(),&stride,&offset);ctx->Draw(p.count,0);
        }
        ID3D11ShaderResourceView *none[2]{};ctx->VSSetShaderResources(0,2,none);
        ctx->IASetInputLayout(nullptr);ctx->VSSetShader(renderer.vs.Get(),nullptr,0);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);ctx->OMSetRenderTargets(0,nullptr,nullptr);return true;
    }
};

struct WaterContacts {
    static constexpr UINT side=512;
    static constexpr float width=153.6f,cell=width/side;
    struct Field {
        Texture state[2],levels[2];int read=0,level=-1;float origin[2]{};double tick=-1;
    };
    Field fields[3]; // water, slime, lava
    WaterProgram mark,measure;
    ComPtr<ID3D11PixelShader> advance;
    Texture marks;
    bool init(ID3D11Device *dev) {
        return mark.init(dev,bytes_TideglassContact) && measure.init(dev,bytes_TideglassLevel) &&
            SUCCEEDED(dev->CreatePixelShader(bytes_WaterContactStep,sizeof bytes_WaterContactStep,nullptr,&advance));
    }
    void reset() {for (auto &f:fields) f=Field{};marks={};}
    bool prepare(ID3D11Device *d,Field &f) {
        const auto fmt=DXGI_FORMAT_R16G16B16A16_FLOAT;
        if (!marks.rtv && !marks.create(d,side,side,DXGI_FORMAT_R16_FLOAT,DXGI_FORMAT_R16_FLOAT,{1,0},true)) return false;
        for (auto &state:f.state) if (!state.rtv && !state.create(d,side,side,fmt,fmt,{1,0},true)) return false;
        for (auto &h:f.levels) if (!h.rtv && !h.create(d,1,1,DXGI_FORMAT_R32G32_FLOAT,DXGI_FORMAT_R32G32_FLOAT,{1,0},true)) return false;
        return true;
    }
    bool update(ID3D11Device *dev,ID3D11DeviceContext *ctx,Contact &renderer,float (&c)[256][4],
                ID3D11ShaderResourceView **inputs,unsigned medium,double now,float response,float speed,float shore) {
        auto &f=fields[medium];
        if (!advance || !prepare(dev,f)) return false;
        float origin[2];
        for (int a=0;a<2;++a) origin[a]=inputs[7]?c[26][a]:std::floor((c[7][a]-.5f*width)/cell)*cell;
        int shift[2]={int(std::round((origin[0]-f.origin[0])/cell)),int(std::round((origin[1]-f.origin[1])/cell))};
        const bool reset=f.tick<0 || now-f.tick>1 || std::abs(shift[0])>=side || std::abs(shift[1])>=side;
        constexpr double period=1./30.;
        const int steps=reset?1:std::min(3,int((now-f.tick)/period));
        c[26][0]=origin[0];c[26][1]=origin[1];c[26][2]=1.f/width;c[26][3]=response;
        // Surface code derives the ground grid spacing from the upstream 0.15-yard ripple cell.
        c[27][0]=.5f/side;c[27][1]=cell*.5f;
        if (!steps && !shift[0] && !shift[1]) {inputs[4]=f.levels[f.level].srv.Get();inputs[6]=f.state[f.read].srv.Get();return true;}
        const float zero[4]{};
        if (reset) {for (auto &state:f.state) ctx->ClearRenderTargetView(state.rtv.Get(),zero);f.level=-1;shift[0]=shift[1]=0;}
        ctx->PSSetConstantBuffers(0,1,renderer.constants.GetAddressOf());
        ID3D11SamplerState *samplers[16];std::fill_n(samplers,16,renderer.point.Get());
        samplers[7]=renderer.linear.Get();ctx->PSSetSamplers(0,16,samplers);
        c[60][0]=float(!medium && inputs[7]!=nullptr);
        c[27][0]=1.f/side;c[27][1]=cell;
        ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,c,0,0);
        int next=f.level==0?1:0;
        D3D11_VIEWPORT view{0,0,1,1,0,1};ctx->RSSetViewports(1,&view);
        inputs[27]=f.level>=0?f.levels[f.level].srv.Get():nullptr;
        ctx->OMSetRenderTargets(1,f.levels[next].rtv.GetAddressOf(),nullptr);measure.bind(ctx,inputs);ctx->Draw(3,0);
        inputs[4]=f.levels[next].srv.Get();f.level=next;
        view.Width=view.Height=float(side);ctx->RSSetViewports(1,&view);
        ctx->OMSetRenderTargets(1,marks.rtv.GetAddressOf(),nullptr);mark.bind(ctx,inputs);ctx->Draw(3,0);
        ctx->PSSetShader(advance.Get(),nullptr,0);ctx->PSSetSamplers(0,1,renderer.linear.GetAddressOf());
        struct Params {int shift[2];UINT size,kind;float courant,dt,visc,shore,origin[2],cell,seconds;};
        float constants[256][4]{};
        for (int tick=0;tick<std::max(1,steps);++tick) {
            const float dt=steps?float(period):0.f;
            const Params p{{tick?0:shift[0],tick?0:shift[1]},side,medium,std::pow(speed*dt/cell,2.f),dt,
                           medium==1?.06f:0.f,.0008f*shore,{origin[0],origin[1]},cell,c[9][0]};
            std::memcpy(constants,&p,sizeof p);ctx->UpdateSubresource(renderer.constants.Get(),0,nullptr,constants,0,0);
            next=1-f.read;
            ID3D11ShaderResourceView *none[16]{};ctx->PSSetShaderResources(0,16,none);
            ctx->OMSetRenderTargets(1,f.state[next].rtv.GetAddressOf(),nullptr);
            ID3D11ShaderResourceView *src[]={marks.srv.Get(),f.state[f.read].srv.Get(),inputs[7]};
            ctx->PSSetShaderResources(0,3,src);ctx->Draw(3,0);f.read=next;
        }
        if (steps) f.tick=reset?now:now-std::fmod(now-f.tick,period);
        std::copy_n(origin,2,f.origin);c[27][0]=.5f/side;c[27][1]=cell*.5f;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        inputs[6]=f.state[f.read].srv.Get();return true;
    }
};
}
