#pragma once

#include <array>
#include <cstdint>

namespace NorthlightVulkanNativeReceivers {
constexpr unsigned MaxLights = 8;
constexpr unsigned FirstRegister = 119;
constexpr unsigned RegisterRows = 8;

// Model fog occupies grades 4–15. Actor AO uses grades 2–3; the
// remaining nonzero banks can wrap a receiver while preserving its type.
constexpr bool reserved(unsigned ref) {
    if (ref < 16 || ref > 0xf1 || (ref & 15) > 1) return false;
    switch (ref) {
        case 0x30: case 0x40: case 0x41: case 0x60: case 0x61: case 0x80: case 0xa0:
            return false;
        default:
            return true;
    }
}

struct Table {
    std::array<unsigned, RegisterRows * 4> entries{};
    unsigned admitted = 0;

    int mark(unsigned original, unsigned missing) {
        if (!missing || missing >= (1u << MaxLights) || original >= 256 || reserved(original))
            return int(original);
        const unsigned value = (missing << 8) | original;
        for (unsigned i = 2; i < entries.size(); ++i) {
            const unsigned ref = ((i / 2) << 4) | (i % 2);
            if (!reserved(ref)) continue;
            if (entries[i] == 0) entries[i] = value;
            if (entries[i] == value) return int(ref);
        }
        return int(original);
    }

    void record(unsigned reference) {
        admitted |= entries[(reference >> 4) * 2 + (reference & 1)] >> 8;
    }

    void copy(float (*rows)[4]) const {
        for (unsigned i = 0; i < entries.size(); ++i)
            rows[i / 4][i % 4] = float(entries[i]);
    }
};

template<class Light>
unsigned missing(const Light* const* candidates, unsigned candidateCount,
                 Light* const* bound, unsigned boundCount) {
    unsigned result = 0;
    for (unsigned i = 0; i < candidateCount; ++i) {
        bool present = false;
        for (unsigned j = 0; j < boundCount; ++j) present |= candidates[i] == bound[j];
        if (!present) result |= 1u << i;
    }
    return result;
}
}
