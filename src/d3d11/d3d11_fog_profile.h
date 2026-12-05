#pragma once

namespace nl11 {
struct FogGpuProfile {
    enum Stamp { MarchBegin,MarchEnd,LampBegin,LampEnd,Count };
    struct Sample {
        ComPtr<ID3D11Query> disjoint,stamp[Count];
        LARGE_INTEGER qpc{};
        unsigned mask=0,sources=0,tiledSources=0;
        const char *mode=nullptr;
        bool pending=false;

        void mark(ID3D11DeviceContext *ctx,Stamp index) {
            ctx->End(stamp[index].Get());
            mask|=1u<<index;
        }
    };
    Sample samples[8];
    LARGE_INTEGER frequency{};
    unsigned frame=0;

    bool init(ID3D11Device *dev) {
        const D3D11_QUERY_DESC span{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        const D3D11_QUERY_DESC time{D3D11_QUERY_TIMESTAMP,0};
        if (!QueryPerformanceFrequency(&frequency)) return false;
        for (auto &sample:samples) {
            if (FAILED(dev->CreateQuery(&span,&sample.disjoint))) return false;
            for (auto &stamp:sample.stamp)
                if (FAILED(dev->CreateQuery(&time,&stamp))) return false;
        }
        return true;
    }

    template<class Report> Sample *begin(ID3D11DeviceContext *ctx,Report report) {
        Sample *slot=nullptr;
        constexpr unsigned marchMask=(1<<MarchBegin)|(1<<MarchEnd);
        constexpr unsigned lampMask=(1<<LampBegin)|(1<<LampEnd);
        for (auto &sample:samples) {
            if (sample.pending) {
                constexpr auto flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
                D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clocks{};
                if (ctx->GetData(sample.disjoint.Get(),&clocks,sizeof clocks,flags)!=S_OK) continue;
                UINT64 stamp[Count]{};
                bool ready=true;
                for (unsigned i=0;i<Count;++i)
                    if ((sample.mask&(1u<<i)) &&
                        ctx->GetData(sample.stamp[i].Get(),&stamp[i],sizeof stamp[i],flags)!=S_OK) ready=false;
                if (!ready) continue;
                sample.pending=false;
                if ((sample.mask&marchMask)==marchMask && !clocks.Disjoint && clocks.Frequency &&
                    stamp[MarchEnd]>stamp[MarchBegin]) {
                    const double marchMs=1000.0*(stamp[MarchEnd]-stamp[MarchBegin])/clocks.Frequency;
                    const double lampMs=(sample.mask&lampMask)==lampMask && stamp[LampEnd]>stamp[LampBegin]?
                        1000.0*(stamp[LampEnd]-stamp[LampBegin])/clocks.Frequency:-1.0;
                    report(sample,marchMs,lampMs,frequency.QuadPart);
                }
            }
            if (!slot) slot=&sample;
        }
        if (!slot || frame++%4) return nullptr;
        slot->mask=slot->tiledSources=0;
        if (!QueryPerformanceCounter(&slot->qpc)) return nullptr;
        ctx->Begin(slot->disjoint.Get());
        return slot;
    }

    static void end(ID3D11DeviceContext *ctx,Sample &sample) {
        ctx->End(sample.disjoint.Get());
        sample.pending=true;
    }
};
}
