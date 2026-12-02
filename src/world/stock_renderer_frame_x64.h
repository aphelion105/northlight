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

inline constexpr uintptr_t StockFrameOpen = 0x11620cc, StockFrameSerial = 0x11620d8;
inline constexpr StockCodeProof StockRendererFrameProofs[] = {
    {0xa2ec50, 20, UINT64_C(0x17977efa5e4a586d)}, // frame::Serial returns serial+1 when closed.
    {0xa2eda0, 24, UINT64_C(0x4f936a09fbbc017c)}, // UsedThisFrame requires an open, matching serial.
    {0xa2cdfb, 20, UINT64_C(0x395d890c4a790133)}, // Increment, then tail-call the command-buffer setup.
    {0xa2c34a, 30, UINT64_C(0x265cd86a9a657675)}, // Two primary BeginCommandBuffer calls.
    {0xa2c4d4,  9, UINT64_C(0xbc3d0dc6b4a5a39d)}, // Publish open=1 after both calls succeed.
};

// Exact November 30 stock x64 layout. The closed-frame predicted serial cannot
// be attributed to an active command recording.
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
