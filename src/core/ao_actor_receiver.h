#pragma once

#include <array>
#include <cstdint>

// The unmodified stencil values are also consumed by lighting and material passes.
// Reserve only unused references for skinned draws and retain their original values.
namespace NorthlightAOActorReceiver {
constexpr unsigned FirstRegister = 111;
constexpr unsigned RegisterRows = 8;
constexpr unsigned Count = 29;

constexpr int index(unsigned stencil) {
    const unsigned bank = stencil >> 4;
    if (!bank || bank > 15) return -1;
    if ((stencil & 15) == 3) return int(bank - 1);
    if ((stencil & 15) == 2 && bank != 10) return int(14 + bank - (bank > 10));
    return -1;
}

constexpr unsigned reference(unsigned slot) {
    if (slot < 15) return ((slot + 1) << 4) | 3;
    const unsigned bank = slot - 14;
    return ((bank + (bank >= 10)) << 4) | 2;
}

struct Table {
    std::array<uint8_t, 256> encoded{};
    std::array<uint8_t, Count> originals{};
    unsigned count = 0;
    bool complete = true;

    int mark(unsigned original) {
        if (original >= encoded.size() || index(original) >= 0) {
            complete = false;
            return int(original);
        }
        auto& stamp = encoded[original];
        if (!stamp) {
            if (count == Count) {
                complete = false;
                return int(original);
            }
            stamp = uint8_t(reference(count));
            originals[count++] = uint8_t(original);
        }
        return stamp;
    }

    void copy(float (*rows)[4]) const {
        for (unsigned i = 0; i < count; ++i) rows[i / 4][i % 4] = originals[i];
    }
};
}
