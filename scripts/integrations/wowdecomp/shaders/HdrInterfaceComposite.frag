#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
layout(set = 0, binding = 0) uniform sampler2D gradedWorld;
layout(set = 0, binding = 1) uniform sampler2D beforeInterface;
layout(set = 0, binding = 2) uniform sampler2D afterInterface;
layout(set = 0, binding = 16, std140) uniform Constants {
    vec4 c[256];
} regs;

vec3 decodeSrgb(vec3 encoded)
{
    encoded = max(encoded, vec3(0.0));
    return mix(encoded / 12.92, pow((encoded + 0.055) / 1.055, vec3(2.4)),
               greaterThanEqual(encoded, vec3(0.04045)));
}

void main()
{
    vec3 world = texture(gradedWorld, uv).rgb;
    vec3 before = texture(beforeInterface, uv).rgb;
    vec4 after = texture(afterInterface, uv);
    float transmission = clamp(after.a, 0.0, 1.0);
    float coverage = 1.0 - transmission;
    // Straight sRGB colour of the accumulated source-over UI layer.
    vec3 source = clamp((after.rgb - before * transmission) / max(coverage, 1e-5), 0.0, 1.0);
    vec3 ordinary = source * coverage + before * transmission;
    vec3 linearUI = decodeSrgb(source) * coverage;
    // Destination-dependent and additive draws leave a residual in encoded scene colour.
    vec3 expected = decodeSrgb(ordinary);
    vec3 observed = decodeSrgb(after.rgb);
    vec3 attenuation = min(observed / max(expected, vec3(1e-5)), vec3(1.0));
    attenuation = mix(vec3(1.0), attenuation, lessThan(observed, expected));
    colour = vec4(world * transmission * attenuation +
                  (linearUI * attenuation + max(observed - expected, 0.0)) * regs.c[0].x, 1.0);
}
