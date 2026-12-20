#pragma once

#include "world_context_x64_layout.h"

namespace NorthlightX64World {

struct StockCodeProof { uintptr_t rva; unsigned size; uint64_t hash; };

template<class Reader, size_t N>
bool verifyStockCode(Reader& get, uintptr_t base, ImageRange text, const StockCodeProof (&proofs)[N]) {
    if (!base || text.rva > UINTPTR_MAX - base || text.size > UINTPTR_MAX - base - text.rva) return false;
    for (const auto& proof : proofs) {
        unsigned char bytes[64];
        if (proof.size > sizeof bytes || !text.contains(proof.rva, proof.size) ||
            !get(base + proof.rva, bytes, proof.size)) return false;
        uint64_t hash = UINT64_C(14695981039346656037);
        for (unsigned i = 0; i < proof.size; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
        if (hash != proof.hash) return false;
    }
    return true;
}

struct StockRendererFrame { uintptr_t base = 0; };

inline constexpr uintptr_t StockFrameOpen = 0x14378cc, StockFrameSerial = 0x14378e8;
inline constexpr StockCodeProof StockRendererFrameProofs[] = {
    {0xbe67e0, 20, UINT64_C(0xe2d314ab5afc2289)}, // frame::Serial returns serial+1 when closed.
    {0xbe6a80, 24, UINT64_C(0x6036512f3773ac40)}, // UsedThisFrame requires an open, matching serial.
    {0xbe41fb, 20, UINT64_C(0x483236d752e3c358)}, // Increment, then tail-call the command-buffer setup.
    {0xbe352a, 30, UINT64_C(0x8db8dbc1493e5ec3)}, // Two primary BeginCommandBuffer calls.
    {0xbe375b,  9, UINT64_C(0xd3382ddff6081046)}, // Publish open=1 after both calls succeed.
};

// Exact stock x64 layout of WowClient64.exe PE timestamp 0x6b268d51 (December 19; the November 30
// layout was open 0x11620cc, serial 0x11620d8). The closed-frame predicted serial cannot be
// attributed to an active command recording.
template<class Reader>
StockRendererFrame verifyStockRendererFrame(Reader&& get, uintptr_t base, ImageRange text, ImageRange data) {
    if (base > UINTPTR_MAX - StockFrameSerial - sizeof(uint64_t) ||
        !data.contains(StockFrameOpen, sizeof(uint8_t)) || !data.contains(StockFrameSerial, sizeof(uint64_t)) ||
        !verifyStockCode(get, base, text, StockRendererFrameProofs)) return {};
    return {base};
}

template<class Reader>
bool readStockRendererFrame(Reader&& get, StockRendererFrame frame, uint64_t& serial) {
    uint8_t open = 0, afterOpen = 0;
    uint64_t first = 0, after = 0;
    if (!frame.base || frame.base > UINTPTR_MAX - StockFrameSerial - sizeof first ||
        !get(frame.base + StockFrameSerial, &first, sizeof first) || first == 0 ||
        !get(frame.base + StockFrameOpen, &open, sizeof open) || open != 1 ||
        !get(frame.base + StockFrameOpen, &afterOpen, sizeof afterOpen) || afterOpen != 1 ||
        !get(frame.base + StockFrameSerial, &after, sizeof after) || first != after) return false;
    serial = first;
    return true;
}

} // namespace NorthlightX64World
