#pragma once

// D3D9 and Vulkan use different numeric blend factors. Both capture the same
// source-over and additive layers before replacing water or lighting the world.
namespace NorthlightForeground {
enum class Blend { Other, Straight, Premultiplied, Additive };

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
