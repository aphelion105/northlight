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
