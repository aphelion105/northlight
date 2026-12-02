#pragma once
#include "d3d11_water_program.h"
#include "TideglassLattice.h"
#include "TideglassMomentsDetail.h"
#include "TideglassMoments.h"
#include "TideglassMomentsFine.h"

namespace nl11 {
struct WaterWaves {
    WaterProgram moments,detail,fine,lattice;
    Texture noise,foamPoints;
    bool attempted=false,supported=false;

    // Both 289x289 lookup tables cover one period of the original Tideglass hash.
    bool prepare(ID3D11Device *dev,ID3D11DeviceContext *ctx) {
        if (!attempted) {
            attempted=true;
            supported=moments.init(dev,bytes_TideglassMoments) && detail.init(dev,bytes_TideglassMomentsDetail) &&
                      lattice.init(dev,bytes_TideglassLattice);
            if (supported) fine.init(dev,bytes_TideglassMomentsFine);
        }
        if (!supported || noise.srv) return supported;
        constexpr UINT period=289;
        constexpr auto format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        Texture values,points;
        if (!values.create(dev,period,period,format,format,{1,0},true) ||
            !points.create(dev,period,period,format,format,{1,0},true)) return false;
        ID3D11RenderTargetView *outputs[]={values.rtv.Get(),points.rtv.Get()};
        ctx->OMSetRenderTargets(2,outputs,nullptr);
        const D3D11_VIEWPORT viewport{0,0,float(period),float(period),0,1};
        ctx->RSSetViewports(1,&viewport);ctx->PSSetShader(lattice.shader.Get(),nullptr,0);ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        noise=std::move(values);foamPoints=std::move(points);return true;
    }

    void drawDetail(ID3D11DeviceContext *ctx,ID3D11RenderTargetView *normals,ID3D11RenderTargetView *slopes,
                    ID3D11ShaderResourceView **inputs,const WaterProgram &ordinary,bool filtered) const {
        ID3D11RenderTargetView *targets[]={normals,slopes};
        const float clear[4]{};
        for (auto *target:targets) ctx->ClearRenderTargetView(target,clear);
        ctx->OMSetRenderTargets(2,targets,nullptr);
        if (filtered) {
            inputs[14]=noise.srv.Get();inputs[15]=foamPoints.srv.Get();
            detail.bind(ctx,inputs);
            inputs[14]=inputs[15]=nullptr;
        } else ordinary.bind(ctx,inputs);
        ctx->Draw(3,0);
    }
};
}
