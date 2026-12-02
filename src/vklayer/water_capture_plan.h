#pragma once

#include <cstddef>
#include "vklayer_logic.h"

namespace nlvk {

enum class LiquidOrder : uint8_t { Empty, NonLiquid, LiquidFirst, LiquidAfterDraw, Unclassified };

inline void noteLiquidOrder(LiquidOrder& order, DrawClass draw) {
    if (order != LiquidOrder::Empty && order != LiquidOrder::NonLiquid) return;
    switch (draw) {
    case DrawClass::Liquid:
        order = order == LiquidOrder::Empty ? LiquidOrder::LiquidFirst : LiquidOrder::LiquidAfterDraw;
        break;
    case DrawClass::Unknown:
    case DrawClass::Ripples:
        order = LiquidOrder::Unclassified;
        break;
    default:
        order = LiquidOrder::NonLiquid;
        break;
    }
}

enum class WaterCaptureStatus : uint8_t { Ready, NoLiquid, NoPrefix, MixedSecondary, Unclassified };

struct WaterCapturePlan {
    WaterCaptureStatus status;
    size_t before;
};

// The prefix may include already blended draws. Only a separate, first-in-secondary liquid draw
// makes the whole prefix usable for the capture before water.
template<class Order> WaterCapturePlan planWaterCapture(size_t count, Order order) {
    bool hasPrefix = false;
    for (size_t i = 0; i < count; ++i) {
        switch (order(i)) {
        case LiquidOrder::Empty: break;
        case LiquidOrder::NonLiquid: hasPrefix = true; break;
        case LiquidOrder::LiquidFirst: return {hasPrefix ? WaterCaptureStatus::Ready : WaterCaptureStatus::NoPrefix, i};
        case LiquidOrder::LiquidAfterDraw: return {WaterCaptureStatus::MixedSecondary, i};
        case LiquidOrder::Unclassified: return {WaterCaptureStatus::Unclassified, i};
        }
    }
    return {WaterCaptureStatus::NoLiquid, count};
}

inline const char* waterCaptureStatus(WaterCaptureStatus status) {
    switch (status) {
    case WaterCaptureStatus::Ready: return "ready";
    case WaterCaptureStatus::NoLiquid: return "no-liquid";
    case WaterCaptureStatus::NoPrefix: return "no-prefix";
    case WaterCaptureStatus::MixedSecondary: return "mixed-secondary";
    case WaterCaptureStatus::Unclassified: return "unclassified";
    }
    return "invalid";
}

} // namespace nlvk
