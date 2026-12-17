#pragma once
#include "aurora_source.h"
#include "../lights/particle_lights.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace NorthlightAuroraAngular {

inline float halfToFloat(std::uint16_t h) {
    const std::uint32_t sign = (std::uint32_t(h) & 0x8000u) << 16;
    const std::uint32_t exp = (h >> 10) & 0x1fu;
    const std::uint32_t mant = h & 0x03ffu;
    if (exp == 0) {
        if (mant == 0) {
            float z = 0.f;
            if (sign) z = -0.f;
            return z;
        }
        const float v = std::ldexp(float(mant), -24);
        return sign ? -v : v;
    }
    if (exp == 31) {
        const std::uint32_t bits = sign | 0x7f800000u | (mant << 13);
        float out = 0.f;
        std::memcpy(&out, &bits, sizeof out);
        return out;
    }
    const std::uint32_t bits = sign | ((exp + 112u) << 23) | (mant << 13);
    float out = 0.f;
    std::memcpy(&out, &bits, sizeof out);
    return out;
}

inline std::array<float, 3> direction(unsigned face, float u, float v) {
    std::array<float, 3> d =
        face == 0 ? std::array<float, 3>{1.f, v, -u} :
        face == 1 ? std::array<float, 3>{-1.f, v, u} :
        face == 2 ? std::array<float, 3>{u, 1.f, -v} :
        face == 3 ? std::array<float, 3>{u, -1.f, v} :
        face == 4 ? std::array<float, 3>{u, v, 1.f} :
                    std::array<float, 3>{-u, v, -1.f};
    const float inv = 1.f / std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    for (auto& c : d) c *= inv;
    return d;
}

struct Accumulator {
    double sum[NorthlightAuroraSource::SectorCount][3]{};
    double weights[NorthlightAuroraSource::SectorCount]{};

    void addFace(unsigned face, const std::uint16_t* pixels, unsigned size, unsigned rowPitchBytes,
                 NorthlightParticleLights::Sample* flash = nullptr) {
        if (face >= 6 || !pixels || !size || rowPitchBytes < size * 8u) return;
        const auto* base = reinterpret_cast<const std::uint8_t*>(pixels);
        const float invN = 1.f / float(size);
        for (unsigned y = 0; y < size; ++y) {
            const auto* row = reinterpret_cast<const std::uint16_t*>(base + std::size_t(y) * rowPitchBytes);
            const float v = 1.f - 2.f * (float(y) + 0.5f) * invN;
            for (unsigned x = 0; x < size; ++x) {
                const float u = 2.f * (float(x) + 0.5f) * invN - 1.f;
                const auto d = direction(face, u, v);
                const int sector = NorthlightAuroraSource::sector(d[0], d[1], d[2]);
                if (sector < 0) continue;
                const auto* pixel = row + std::size_t(x) * 4u;
                float rgb[3];
                for (unsigned c = 0; c < 3; ++c) {
                    const float decoded = halfToFloat(pixel[c]);
                    rgb[c] = (std::isfinite(decoded) && decoded > 0.f) ? decoded : 0.f;
                }
                const double weight = std::pow(1.0 + double(u) * u + double(v) * v, -1.5);
                weights[sector] += weight;
                for (unsigned c = 0; c < 3; ++c) sum[sector][c] += double(rgb[c]) * weight;
                if (flash) {
                    const float peak = std::max({rgb[0], rgb[1], rgb[2]});
                    if (peak > flash->brightest) {
                        flash->brightest = std::min(16.f, peak);
                        std::copy(d.begin(), d.end(), flash->position);
                        for (unsigned c = 0; c < 3; ++c) flash->rgb[c] = std::min(16.f, rgb[c]);
                    }
                }
            }
        }
    }

    bool finalize(std::uint64_t selection, std::uint64_t revision, NorthlightAuroraSource::Snapshot& out) const {
        out = {};
        float peak = 0.f;
        for (unsigned i = 0; i < NorthlightAuroraSource::SectorCount; ++i) {
            if (weights[i] > 0.0) {
                for (unsigned c = 0; c < 3; ++c) {
                    const float value = float(sum[i][c] / weights[i]);
                    out.radiance[i][c] = value;
                    if (value > peak) peak = value;
                }
            }
        }
        if (peak <= 1e-9f) {
            out = {};
            return false;
        }
        out.selection = selection;
        out.revision = revision;
        out.complete = true;
        if (!NorthlightAuroraSource::valid(out)) {
            out = {};
            return false;
        }
        return true;
    }
};

inline bool integrateFaces(const std::uint16_t* const faces[6], unsigned size, unsigned rowPitchBytes,
                           std::uint64_t selection, std::uint64_t revision,
                           NorthlightAuroraSource::Snapshot& out) {
    out = {};
    if (!faces || !size || rowPitchBytes < size * 8u) return false;
    Accumulator acc;
    for (unsigned face = 0; face < 6; ++face) {
        if (!faces[face]) return false;
        acc.addFace(face, faces[face], size, rowPitchBytes);
    }
    return acc.finalize(selection, revision, out);
}

} // namespace NorthlightAuroraAngular
