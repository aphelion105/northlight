#pragma once

#include "x64_code_view.h"

namespace NorthlightX64World {

struct StockRendererFrame { uintptr_t base = 0, open = 0, serial = 0; };

template<class Reader>
bool readStockRendererFrame(Reader&& get, StockRendererFrame frame, uint64_t& serial) {
    uint8_t open = 0, afterOpen = 0;
    uint64_t first = 0, after = 0;
    if (!frame.base || !frame.open || !frame.serial || frame.open > UINTPTR_MAX - frame.base ||
        frame.serial > UINTPTR_MAX - frame.base || sizeof first - 1 > UINTPTR_MAX - (frame.base + frame.serial) ||
        !get(frame.base + frame.serial, &first, sizeof first) || first == 0 ||
        !get(frame.base + frame.open, &open, sizeof open) || open != 1 ||
        !get(frame.base + frame.open, &afterOpen, sizeof afterOpen) || afterOpen != 1 ||
        !get(frame.base + frame.serial, &after, sizeof after) || first != after) return false;
    serial = first;
    return true;
}

} // namespace NorthlightX64World
