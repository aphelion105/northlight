#pragma once

// D3D9 and Vulkan use different numeric blend factors. Both capture the same
// source-over and additive layers before replacing water or lighting the world.
namespace NorthlightForeground {
enum class Blend { Other, Straight, Premultiplied, Additive };

// Ghosts and stealth can still write Z. Preserve their native source-over
// colour and alpha when compositing the surface behind them.
constexpr bool fadedModel(bool depthWrite, unsigned colorWrite, Blend blend) {
    return depthWrite && (colorWrite & 7) == 7 &&
           (blend == Blend::Straight || blend == Blend::Premultiplied);
}

// The client also switches opaque scenery to source-over as it leaves
// the visible set. Beyond the local fog volume both the model and the
// surface behind it receive the full column of atmospheric scattering.
// Keep nearby ghosts, invalid transforms and emissive layers protected.
constexpr bool distantReceiver(bool lit, float x, float y, float z) {
    const float d2 = x*x + y*y + z*z;
    return lit && d2 > 128.f*128.f && d2 < 4096.f*4096.f;
}

struct Factors {
    unsigned one, sourceAlpha, inverseSourceAlpha;

    constexpr Blend classify(bool enabled, bool add, unsigned source, unsigned destination) const {
        if (!enabled || !add || (source != sourceAlpha && source != one)) return Blend::Other;
        if (destination == one) return Blend::Additive;
        if (destination != inverseSourceAlpha) return Blend::Other;
        return source == one ? Blend::Premultiplied : Blend::Straight;
    }
};
}
