#version 450
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
#ifdef NORTHLIGHT_VKLAYER_MASKS
layout(set = 0, binding = 3) uniform sampler2D waterMask;
layout(set = 0, binding = 4) uniform sampler2D effectMask;
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 outputColour;

vec3 decodeSrgb(vec3 colour) {
    return mix(colour / 12.92, pow((colour + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), colour));
}

vec3 encodeSrgb(vec3 colour) {
    return mix(colour * 12.92, 1.055 * pow(colour, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), colour));
}

void main() {
    vec4 clip = regs.c[0];
    vec4 projection = regs.c[1];
    vec3 shape = regs.c[57].yzw;
    vec4 haze = regs.c[34];
    float z = clamp((texture(depth, uv).r - projection.w) * regs.c[2].x, 0.0, 1.0);
    float distanceToSurface = clip.z * clip.w / max(clip.w - z * (clip.w - clip.z), 0.00001);
    float range = z >= 0.99999 ? 1.0 : clamp((distanceToSurface - shape.x) * shape.y, 0.0, 1.0);
    if (range <= 0.0) discard;

    // The standalone native pass uses Vulkan pixel centres. The D3D9 world composite uses integer VPOS.
#ifdef NORTHLIGHT_VKLAYER_MASKS
    // The stock world pass has already composited liquids, particles and world text.
    // Their unblended source colours are unavailable, so preserve every covered pixel.
    if (texture(waterMask, uv).r > 0.0 || any(greaterThan(texture(effectMask, uv), vec4(0.0)))) discard;
#endif
    vec3 ray = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / projection.xy, 1.0);
    vec3 world = ray.x * regs.c[3].xyz + ray.y * regs.c[4].xyz + ray.z * regs.c[5].xyz;
    float band = exp2(-max(world.z * inversesqrt(dot(ray, ray)) - regs.c[64].w, 0.0) * shape.z);
    float amount = range * range * (3.0 - 2.0 * range) * (1.0 - exp2(-haze.w * band));
    if (amount <= 0.0) discard;
    vec2 sun = regs.c[67].zw;
    float lobe = length(sun);
    float lift = 0.0;
    if (lobe > 0.0) {
        float azimuth = dot(world.xy, sun) * inversesqrt(max(dot(world.xy, world.xy), 1e-12)) / max(lobe, 1e-6);
        lift = min(lobe * 0.64 * pow(1.36 - 1.2 * clamp(azimuth, -1.0, 1.0), -1.5), 0.25);
    }
    vec4 colour = texture(scene, uv);
    vec3 scattered = decodeSrgb(haze.rgb) * (1.0 + lift * regs.c[35].yzw);
    outputColour = vec4(encodeSrgb(mix(decodeSrgb(colour.rgb), scattered, amount)), colour.a);
}
