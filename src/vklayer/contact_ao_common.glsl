// Contact AO for the Vulkan layer: a GLSL port of the default ContactAO path in shaders/effects.hlsl
// (AOImpl without colour bounce, aoBlur, and Composite's bilateral upsample), with the water and
// effect-coverage masks the layer replays from the world pass's draws.
// Bindings: 0 = world depth (NEAREST), 1 = AO (NEAREST), 2 = the same AO (LINEAR), 3 = water mask
// (NEAREST, red: a liquid surface lies in front of the depth), 4 = effect mask (NEAREST, rgb: additive
// effect light in the frame, a: effect alpha coverage). All CLAMP, all but 1/2 full resolution.
layout(set = 0, binding = 0) uniform sampler2D Depth;
layout(set = 0, binding = 1) uniform sampler2D Ambient;
layout(set = 0, binding = 2) uniform sampler2D AmbientLinear;
layout(set = 0, binding = 3) uniform sampler2D WaterMask;
layout(set = 0, binding = 4) uniform sampler2D EffectMask;
// The effect host's Regs block (src/vklayer/effect_host.inl), in the rows of shaders/effects.hlsl that
// src/core/effect_registers.h fills (nlvk::aoRows in vklayer_logic.h).
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#define ImageAndClip regs.c[0]    // 1/width, 1/height (full resolution), near, far
#define Lighting regs.c[1]        // projection x/y scales, AO strength, unused
#define Options regs.c[2]         // unused, view-space radius, debug, unused
#define DepthRange regs.c[3]      // viewport minDepth, 1/(maxDepth-minDepth), maxDepth, unused
#define LegacyFog regs.c[5]       // the game's fog ramp x, y, power (visibility min(pow(max(z x + y, 0), power), 1)), on
#define LegacyFogColor regs.c[6]  // the colour the game's fog mixes in

const float SKY_DEPTH = 0.99999;

float ReadDepth(vec2 uv)
{
    // The world viewport ends at .94: undo its mapping before linearising.
    float raw = textureLod(Depth, uv, 0.0).r;
    return clamp((raw - DepthRange.x) * DepthRange.y, 0.0, 1.0);
}

float LinearDepth(float d)
{
    float n = ImageAndClip.z, f = ImageAndClip.w;
    return n * f / max(f - d * (f - n), 0.00001);
}

// IsWater in effects.hlsl: native water already shows the bed through it, so no bed AO is applied there.
bool IsWater(vec2 uv) { return textureLod(WaterMask, uv, 0.0).r > 0.5; }

vec3 Position(vec2 uv, float d)
{
    float z = LinearDepth(d);
    return vec3((uv.x * 2.0 - 1.0) * z / Lighting.x, (1.0 - uv.y * 2.0) * z / Lighting.y, z);
}

vec3 PositionInv(vec2 uv, float d, vec2 invFocal)
{
    float z = LinearDepth(d);
    return vec3((uv.x * 2.0 - 1.0) * z * invFocal.x, (1.0 - uv.y * 2.0) * z * invFocal.y, z);
}

vec3 SafeNormal(vec3 n)
{
    float len2 = dot(n, n);
    n = len2 > 1e-14 ? n * inversesqrt(max(len2, 1e-14)) : vec3(0, 0, -1);
    return n.z > 0.0 ? -n : n;
}

// Snap to the centre of one full-resolution depth texel (see DepthTexelUV in effects.hlsl).
vec2 DepthTexelUV(vec2 uv, vec2 size)
{
    uv = (0.75 - fract(uv * size + 0.25)) * ImageAndClip.xy + uv;
    return clamp(uv, 1.5 * ImageAndClip.xy, 1.0 - 1.5 * ImageAndClip.xy);
}

vec3 SurfaceNormal(vec2 uv, vec3 p)
{
    vec2 dx = vec2(ImageAndClip.x, 0), dy = vec2(0, ImageAndClip.y);
    vec3 l = Position(uv - dx, ReadDepth(uv - dx));
    vec3 r = Position(uv + dx, ReadDepth(uv + dx));
    vec3 u = Position(uv - dy, ReadDepth(uv - dy));
    vec3 b = Position(uv + dy, ReadDepth(uv + dy));
    vec3 tx = abs(r.z - p.z) < abs(p.z - l.z) ? r - p : p - l;
    vec3 ty = abs(b.z - p.z) < abs(p.z - u.z) ? b - p : p - u;
    return SafeNormal(cross(tx, ty));
}

vec3 NeighbourNormal(vec2 uv, vec3 p)
{
    vec2 rightUV = uv + vec2(ImageAndClip.x, 0), downUV = uv + vec2(0, ImageAndClip.y);
    vec3 right = Position(rightUV, ReadDepth(rightUV));
    vec3 down = Position(downUV, ReadDepth(downUV));
    return SafeNormal(cross(right - p, down - p));
}

// The half-resolution AO target size: max(1, floor(full / 2)).
vec2 AmbientSize() { return max(floor(0.5 / ImageAndClip.xy + 0.01), vec2(1.0)); }
