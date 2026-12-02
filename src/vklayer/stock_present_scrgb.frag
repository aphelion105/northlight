#version 450

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform Gamma {
    vec4 lut[256];
    vec4 params;
} gamma;

void main() {
    vec3 encoded = clamp(texture(scene, uv).rgb, 0.0, 1.0);
    if (gamma.params.x > 0.5) {
        ivec3 index = ivec3(encoded * 255.0 + 0.5);
        encoded = clamp(vec3(gamma.lut[index.r].r, gamma.lut[index.g].g, gamma.lut[index.b].b), 0.0, 1.0);
    }
    vec3 linear = mix(encoded / 12.92, pow((encoded + 0.055) / 1.055, vec3(2.4)),
                      greaterThanEqual(encoded, vec3(0.04045)));
    // Transport the existing SDR composition at reference white until separate inputs are available.
    colour = vec4(linear, 1.0);
}
