#pragma once
#include "shadow_counter_options.h"
#include <vector>
#include <cstdio>

namespace nl11 {
// Game draws and other shadow passes are interleaved with actor captures.
// A single query across the frame would include all of them. Record only
// the cube batches of one sampled frame, then drain without a flush.
struct ShadowStatistics {
    std::vector<ComPtr<ID3D11Query>> queries;
    D3D11_QUERY_DATA_PIPELINE_STATISTICS totals{};
    unsigned used=0,read=0,frames=0;
    bool collecting=false,failed=false;
    unsigned long long tick=0;

    void startFrame(){
        if (!NorthlightShadowCounters::enabled()) return;
        collecting=!failed && !used && (frames++%16==0);
        if (collecting) tick=GetTickCount64();
    }
    ID3D11Query *begin(ID3D11DeviceContext *ctx) {
        if (!collecting) return nullptr;
        if (used==queries.size()) {
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11Query> query;
            ctx->GetDevice(&device);
            const D3D11_QUERY_DESC info{D3D11_QUERY_PIPELINE_STATISTICS,0};
            if (used>=8192 || FAILED(device->CreateQuery(&info,&query))) {
                failed=true;collecting=false;
                return nullptr;
            }
            queries.push_back(std::move(query));
        }
        auto *query=queries[used++].Get();
        ctx->Begin(query);
        return query;
    }
    template<class Log> void finish(ID3D11DeviceContext *ctx,const char *pass,Log log) {
        collecting=false;
        if (!used || failed) return;
        while (read<used) {
            D3D11_QUERY_DATA_PIPELINE_STATISTICS s{};
            const auto result=ctx->GetData(queries[read].Get(),&s,sizeof s,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if (result==S_FALSE) return;
            if (result!=S_OK) { failed=true;return; }
            ++read;
            totals.IAPrimitives+=s.IAPrimitives;
            totals.VSInvocations+=s.VSInvocations;
            totals.GSInvocations+=s.GSInvocations;
            totals.GSPrimitives+=s.GSPrimitives;
            totals.CInvocations+=s.CInvocations;
            totals.CPrimitives+=s.CPrimitives;
            totals.PSInvocations+=s.PSInvocations;
        }
        char line[384]{};
        std::snprintf(line,sizeof line,"SHADOW_GPU backend=D3D11 pass=%s tick=%llu intervals=%u ia=%llu vs=%llu gs=%llu emitted=%llu clipIn=%llu clipOut=%llu ps=%llu",
            pass,tick,used,totals.IAPrimitives,totals.VSInvocations,totals.GSInvocations,totals.GSPrimitives,
            totals.CInvocations,totals.CPrimitives,totals.PSInvocations);
        log(line);
        totals={};read=used=0;
    }
};
}
