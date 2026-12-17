#pragma once
#include "../lights/particle_lights.h"
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

// Pure peak-lobe centroid and view-space ray extraction from an 80x45 sky-flash
// target, shared by D3D9 (NorthlightNativeSkyFlash) and the Vulkan layer.
namespace NorthlightNativeSkyFlashSample {

inline constexpr unsigned Width = 80, Height = 45;

inline bool extract(const std::uint8_t* pixels, unsigned width, unsigned height,
                    unsigned pitchBytes, bool bgra, const float* projection,
                    NorthlightParticleLights::Sample& out) {
    if (!pixels || !width || !height || pitchBytes < width * 4u || !projection) return false;
    for (unsigned i = 0; i < 3; ++i)
        if (!std::isfinite(projection[i]) || std::fabs(projection[i]) < 1e-6f) return false;

    unsigned bestX = 0, bestY = 0, best = 0;
    for (unsigned y = 0; y < height; ++y) {
        const auto* row = pixels + std::size_t(y) * pitchBytes;
        for (unsigned x = 0; x < width; ++x) {
            const auto* p = row + std::size_t(x) * 4u;
            const unsigned value = std::max({unsigned(p[0]), unsigned(p[1]), unsigned(p[2])});
            if (value > best) { best = value; bestX = x; bestY = y; }
        }
    }
    if (best < 3u) return false;

    unsigned sum = 0;
    float xsum = 0.f, ysum = 0.f;
    // Follow the brightest lobe if several bolts overlap in the frame.
    const unsigned y0 = bestY > 3u ? bestY - 3u : 0u;
    const unsigned y1 = std::min(height, bestY + 4u);
    const unsigned x0 = bestX > 3u ? bestX - 3u : 0u;
    const unsigned x1 = std::min(width, bestX + 4u);
    for (unsigned y = y0; y < y1; ++y) {
        const auto* row = pixels + std::size_t(y) * pitchBytes;
        for (unsigned x = x0; x < x1; ++x) {
            const auto* p = row + std::size_t(x) * 4u;
            const unsigned weight = std::max({unsigned(p[0]), unsigned(p[1]), unsigned(p[2])});
            if (weight * 2u < best) continue;
            sum += weight;
            xsum += (float(x) + 0.5f) * float(weight);
            ysum += (float(y) + 0.5f) * float(weight);
        }
    }
    if (!sum) return false;

    const auto* bestPx = pixels + std::size_t(bestY) * pitchBytes + std::size_t(bestX) * 4u;
    const std::uint8_t rgbBytes[3] = {
        bgra ? bestPx[2] : bestPx[0],
        bestPx[1],
        bgra ? bestPx[0] : bestPx[2],
    };
    out = {};
    out.position[0] = (2.f * xsum / (float(sum) * float(width)) - 1.f) / projection[0];
    out.position[1] = (1.f - 2.f * ysum / (float(sum) * float(height))) / projection[1];
    out.position[2] = 1.f / projection[2];
    for (unsigned c = 0; c < 3; ++c) {
        const float encoded = float(rgbBytes[c]) / 255.f;
        out.rgb[c] = 0.22f * encoded * encoded;
    }
    return true;
}

} // namespace NorthlightNativeSkyFlashSample
