#pragma once
// Pure sky-band texture classification, 1-frame billboard warm-up suppression,
// and backend-neutral native sky visibility smoothing (plan slice 5, step 6).
// Kept free of Vulkan and Windows so tests/vklayer_logic.cpp can test it directly.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include "../core/texture_identity.h"
#include "../generated/sky_material_catalog.h"
#include "../lights/emission_catalog.h"
#include "../sky/celestial_context.h"
#include "../sky/celestial_disc_texture_match.h"
#include "../sky/sky_composition.h"
#include "../sky/weather_effects.h"
#include "weather_textures.h"

namespace nlvk::skytex {

enum class Tag : std::uint8_t {
    None,
    SunBillboard,
    MoonBillboard,
    ClockGlare,
    SkyBackground,
    SkyForeground,
    SkyNative,
    SkyLightning
};

struct Classification {
    Tag tag = Tag::None;
    int billboardIndex = -1;
    NorthlightSkyComposition::Role role = NorthlightSkyComposition::Role::Unknown;
};

// Uploads of the two mips can finish in either order. Keep only the
// independent results. A replacement revokes the old proof even on a
// partial write, and a late read must not undo a later replacement.
struct UploadTags {
    std::uint64_t skySerial=0, emissionSerial=0;
    Tag skyTag=Tag::None, emissionTag=Tag::None;
    int billboardIdx=-1;

    void beginSky(std::uint64_t serial) {
        skySerial=serial;
        skyTag=Tag::None;
        billboardIdx=-1;
    }
    void beginEmission(std::uint64_t serial) {
        emissionSerial=serial;
        emissionTag=Tag::None;
    }
    bool finishSky(std::uint64_t serial, const Classification& result) {
        if (serial!=skySerial) return false;
        skyTag=result.tag;
        billboardIdx=result.billboardIndex;
        return true;
    }
    bool finishEmission(std::uint64_t serial, Tag result) {
        if (serial!=emissionSerial) return false;
        emissionTag=result;
        return true;
    }
    Tag tag() const { return skyTag!=Tag::None ? skyTag : emissionTag; }
};

// First mip with max(w, h) <= 128, or the last mip (matches D3D9 src/proxy/renderer.cpp:3154-3160).
inline int pickSkyMip(std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels) {
    if (!width || !height || !mipLevels) return -1;
    for (std::uint32_t mip = 0; mip < mipLevels; ++mip) {
        const std::uint32_t w = std::max(1u, width >> mip);
        const std::uint32_t h = std::max(1u, height >> mip);
        if (std::max(w, h) <= 128u || mip + 1u == mipLevels) return int(mip);
    }
    return -1;
}

// Emission-catalog mip (<= 32x32, matching NorthlightEmission::Catalog).
inline int pickEmissionMip(std::uint32_t width, std::uint32_t height, std::uint32_t mipLevels) {
    return NorthlightTextureIdentity::pickMip(width, height, mipLevels, 0);
}

// Zul'Drak's 3 DXT1 animated sky lightning hashes (D3D9 src/proxy/renderer.cpp:3166-3168).
inline bool isZulDrakSkyLightning(std::uint64_t hash, unsigned formatCode, unsigned width, unsigned height) {
    if (formatCode != NorthlightTextureIdentity::DXT1 || width != height) return false;
    return (width == 128u && hash == 0xf4227e1c77fc5837ull) ||
           (width == 64u && hash == 0x85274eb1582f9328ull) ||
           (width == 32u && hash == 0xa32ce8387f6b0f1eull);
}

inline Tag tagFromRole(NorthlightSkyComposition::Role role) {
    using Role = NorthlightSkyComposition::Role;
    switch (role) {
    case Role::Background: return Tag::SkyBackground;
    case Role::Foreground: return Tag::SkyForeground;
    case Role::Native: return Tag::SkyNative;
    case Role::Celestial: return Tag::ClockGlare;
    default: return Tag::None;
    }
}

inline Classification classifyUpload(
    std::uint64_t hash, unsigned formatCode, unsigned width, unsigned height,
    const std::uint8_t* rawBytes = nullptr, std::size_t rawSize = 0,
    const std::vector<NorthlightCelestialDisc::MatchMip>* sunMatch = nullptr,
    const std::vector<NorthlightCelestialDisc::MatchMip>* moonMatch = nullptr,
    const NorthlightEmission::Catalog* emissionCatalog = nullptr,
    std::uint64_t emissionHash = 0, unsigned emissionFormat = 0,
    unsigned emissionWidth = 0, unsigned emissionHeight = 0,
    unsigned primitives = 0) {
    Classification out;
    if (hash && formatCode && width && height) {
        const int idx = NorthlightSkyComposition::billboardIndex(hash, formatCode, width, height);
        if (idx >= 0) {
            out.billboardIndex = idx;
            out.role = NorthlightSkyComposition::Role::Celestial;
            out.tag = idx == 0 ? Tag::SunBillboard : (idx == 1 ? Tag::MoonBillboard : Tag::ClockGlare);
            return out;
        }
        if (rawBytes && rawSize > 0 && ((sunMatch && !sunMatch->empty()) || (moonMatch && !moonMatch->empty()))) {
            const NorthlightCelestialDisc::MatchView candidate{width,height,formatCode,rawBytes,rawSize};
            if (sunMatch && !sunMatch->empty() && NorthlightCelestialDisc::matches(candidate, *sunMatch)) {
                out.billboardIndex = 0;
                out.role = NorthlightSkyComposition::Role::Celestial;
                out.tag = Tag::SunBillboard;
                return out;
            }
            if (moonMatch && !moonMatch->empty() && NorthlightCelestialDisc::matches(candidate, *moonMatch)) {
                out.billboardIndex = 1;
                out.role = NorthlightSkyComposition::Role::Celestial;
                out.tag = Tag::MoonBillboard;
                return out;
            }
        }
        if (isZulDrakSkyLightning(hash, formatCode, width, height)) {
            out.tag = Tag::SkyLightning;
            return out;
        }
#ifdef NORTHLIGHT_VKLAYER_GPU_FIXTURE
        if (const char* knob = std::getenv("NORTHLIGHT_TEST_SUN_HASH"); knob && *knob && hash == std::strtoull(knob, nullptr, 16)) {
            out.billboardIndex = 0;
            out.role = NorthlightSkyComposition::Role::Celestial;
            out.tag = Tag::SunBillboard;
            return out;
        }
        if (const char* knob = std::getenv("NORTHLIGHT_TEST_MOON_HASH"); knob && *knob && hash == std::strtoull(knob, nullptr, 16)) {
            out.billboardIndex = 1;
            out.role = NorthlightSkyComposition::Role::Celestial;
            out.tag = Tag::MoonBillboard;
            return out;
        }
        if (const char* knob = std::getenv("NORTHLIGHT_TEST_GLARE_HASH"); knob && *knob && hash == std::strtoull(knob, nullptr, 16)) {
            out.billboardIndex = 2;
            out.role = NorthlightSkyComposition::Role::Celestial;
            out.tag = Tag::ClockGlare;
            return out;
        }
        if (const char* knob = std::getenv("NORTHLIGHT_TEST_SKY_FLASH_HASH"); knob && *knob && hash == std::strtoull(knob, nullptr, 16)) {
            out.tag = Tag::SkyLightning;
            return out;
        }
#endif
        if (primitives > 0) {
            const auto role = NorthlightSkyComposition::materialRole(hash, formatCode, width, height, primitives);
            if (role != NorthlightSkyComposition::Role::Unknown) {
                out.role = role;
                out.tag = tagFromRole(role);
                return out;
            }
        }
    }
    if (emissionCatalog && emissionHash && emissionWidth && emissionHeight) {
        if (emissionCatalog->identify(emissionHash, emissionWidth, emissionHeight, emissionFormat) &
            NorthlightEmission::SkyLightning) {
            out.tag = Tag::SkyLightning;
            return out;
        }
    }
    return out;
}

// A sky draw sees every tracked image in its bound sets (including sets left bound by earlier draws) and in its
// per-draw record. The first tagged image classifies the draw, but a stock sun/moon billboard outranks every other
// image, so a stale star or cloud texture cannot hide the moon the draw samples.
struct SkyImagePick {
    int rank = 0;
    // Offers one image; true when it becomes the draw's image.
    bool offer(bool billboardImage, bool tagged) {
        const int r = billboardImage ? 2 : tagged ? 1 : 0;
        if (r <= rank) return false;
        rank = r;
        return true;
    }
    bool billboard() const { return rank == 2; }
};

// Native celestial draws must survive even if this frame never reaches world effects.
inline bool nativeCelestial(int billboardIndex, NorthlightSkyComposition::Role role) {
    return billboardIndex >= 0 || role == NorthlightSkyComposition::Role::Celestial;
}

// 1-frame warm-up gate: suppress stock billboards only after a verified celestial pass completed on the previous frame.
inline bool canSuppressBillboard(std::uint64_t lastCelestialFrame, std::uint64_t currentFrame, bool celestialEffects) {
    return celestialEffects && lastCelestialFrame > 0 && lastCelestialFrame + 1 == currentFrame;
}

// Stock sky dome: 300-index VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP (4), single instance.
inline bool isSkyDomeDraw(bool indexed, std::uint32_t count, std::uint32_t instanceCount, std::uint32_t topology) {
    return indexed && count == 300u && instanceCount == 1u && topology == 4u;
}

inline unsigned triangleCount(std::uint32_t count, std::uint32_t topology) {
    if (topology == 3u) return count / 3u;                  // VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST
    if (topology == 4u || topology == 5u) return count >= 3u ? count - 2u : 0u; // TRIANGLE_STRIP / TRIANGLE_FAN
    return 0u;
}

// Backend-neutral smoothing & 1.5s hold helper mirroring NorthlightNativeSkyVisibility (src/sky/native_moon_visibility.h).
struct NativeSkyVisibilitySmoother {
    bool measured = false;
    double measuredAt = 0.0;
    double lastTick = 0.0;
    float sample = 1.f;
    float visible = 1.f;
    NorthlightWeatherEffects::StormTransmission cloud;
    bool sampled = false;

    void reset() {
        measured = false;
        measuredAt = 0.0;
        lastTick = 0.0;
        sample = 1.f;
        visible = 1.f;
        cloud = {};
        sampled = false;
    }

    float gain() const { return visible; }
    bool valid() const { return measured; }

    void observeSample(float value, double nowSec) {
        if (std::isfinite(value)) {
            sample = std::clamp(value, 0.f, 1.f);
            measuredAt = nowSec;
            measured = sampled = true;
        }
    }

    float advance(double nowSec, float storm = 0.f) {
        measured = measured && (nowSec - measuredAt) < 1.5;
        const float goal = cloud.target(sample, measured, sampled, storm);
        sampled = false;
        const float step = lastTick > 0.0 ? std::clamp(float(nowSec - lastTick), 0.f, 0.1f) : 0.1f;
        lastTick = nowSec;
        visible += (goal - visible) * (1.f - std::exp(-step / (goal < visible ? 0.060f : 0.140f)));
        if (std::abs(visible - goal) < 0.002f) visible = goal;
        return visible;
    }
};

} // namespace nlvk::skytex
