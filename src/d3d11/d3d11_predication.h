#pragma once

namespace nl11 {
inline bool hasPredication(ID3D11DeviceContext *ctx) {
    ComPtr<ID3D11Predicate> condition;
    ctx->GetPredication(&condition,nullptr);
    return condition.Get()!=nullptr;
}

// Only use for private copies of already accepted, unconditional draws.
// The game's next draw may have installed a different predicate by now.
class UnpredicatedCopy {
    ID3D11DeviceContext *ctx;
    ComPtr<ID3D11Predicate> condition;
    BOOL value=FALSE;
public:
    explicit UnpredicatedCopy(ID3D11DeviceContext *context):ctx(context) {
        if (ctx) ctx->GetPredication(&condition,&value);
        if (condition.Get()) ctx->SetPredication(nullptr,FALSE);
    }
    ~UnpredicatedCopy() {
        if (condition.Get()) ctx->SetPredication(condition.Get(),value);
    }
    UnpredicatedCopy(const UnpredicatedCopy &)=delete;
    UnpredicatedCopy &operator=(const UnpredicatedCopy &)=delete;
};
}
