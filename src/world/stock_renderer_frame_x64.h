#pragma once

#include <algorithm>
#include <iterator>

#include "client_builds.h"
#include "world_context_x64_layout.h"

namespace NorthlightX64World {

template<class Reader>
bool stockCodeProofMatches(Reader& get, uintptr_t base, ImageRange text, const NorthlightClientBuilds::Proof& proof) {
    unsigned char bytes[80];
    if (!base || text.rva > UINTPTR_MAX - base || text.size > UINTPTR_MAX - base - text.rva ||
        proof.size > sizeof bytes || !text.contains(proof.rva, proof.size) ||
        !get(base + proof.rva, bytes, proof.size)) return false;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned i = 0; i < proof.size; ++i) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash == proof.hash;
}

template<class Reader, class Proofs>
bool verifyStockCode(Reader& get, uintptr_t base, ImageRange text, const Proofs& proofs) {
    return std::begin(proofs) != std::end(proofs) &&
        std::all_of(std::begin(proofs), std::end(proofs), [&](const auto& proof) {
            return stockCodeProofMatches(get, base, text, proof);
        });
}

template<class Reader>
size_t countStockCodeProofs(Reader& get, uintptr_t base, ImageRange text, const NorthlightClientBuilds::Proofs& proofs) {
    return std::count_if(proofs.begin(), proofs.end(), [&](const auto& proof) {
        return stockCodeProofMatches(get, base, text, proof);
    });
}

struct StockRendererFrame { uintptr_t base = 0, open = 0, serial = 0; };

template<class Reader>
StockRendererFrame verifyStockRendererFrame(Reader&& get, uintptr_t base, ImageRange text, ImageRange data,
                                            const NorthlightClientBuilds::Frame& build) {
    if (!build.open || !build.serial || base > UINTPTR_MAX - build.serial - sizeof(uint64_t) ||
        !data.contains(build.open, sizeof(uint8_t)) || !data.contains(build.serial, sizeof(uint64_t)) ||
        !verifyStockCode(get, base, text, build.proofs)) return {};
    return {base, build.open, build.serial};
}

template<class Reader>
bool readStockRendererFrame(Reader&& get, StockRendererFrame frame, uint64_t& serial) {
    uint8_t open = 0, afterOpen = 0;
    uint64_t first = 0, after = 0;
    if (!frame.base || !frame.open || !frame.serial || frame.base > UINTPTR_MAX - frame.serial - sizeof first ||
        !get(frame.base + frame.serial, &first, sizeof first) || first == 0 ||
        !get(frame.base + frame.open, &open, sizeof open) || open != 1 ||
        !get(frame.base + frame.open, &afterOpen, sizeof afterOpen) || afterOpen != 1 ||
        !get(frame.base + frame.serial, &after, sizeof after) || first != after) return false;
    serial = first;
    return true;
}

} // namespace NorthlightX64World
