#pragma once
#include <cmath>
#include <cstring>

// The screen camera rows of Northlight's fullscreen effects (shaders/effects.hlsl, and the GLSL that
// scripts/integrations/wowdecomp/build_vulkan_effects.py translates from it into `Regs { vec4 c[256]; }`).
// Every backend fills them the same way: the D3D9 proxy (setScreenCamera in src/world/world_frame_constants.inl),
// the source-linked Vulkan build (Projection and WorldCamera in the wowdecomp patch's VulkanEffects.cpp) and
// the Vulkan layer (src/vklayer). Pure math, no backend types.
namespace NorthlightEffectRegisters {

// AO settings are percentages and hundredths of a yard. The local
// bounce is only used when indirect lighting is unavailable.
constexpr float contactStrength(unsigned percent) { return .6f * percent / 100.f; }
constexpr float contactRadius(unsigned hundredths) { return .01f * hundredths; }
constexpr float ContactBounce = .12f;
constexpr float ContactBloom = .08f;

// Only the two AO inspection views consume the intermediate images directly.
// The depth, normals, mask and fog views derive their results from the scene.
enum class ContactInput { Neutral, Raw, Filtered };
constexpr ContactInput contactInput(bool enabled,unsigned view) {
    if (view==5) return ContactInput::Raw;
    if (view==4 || view==8) return ContactInput::Filtered;
    if (!enabled || view==2 || view==3 || view==6 || view==7) return ContactInput::Neutral;
    return ContactInput::Filtered;
}

// Contact passes (AO, its blur and composite, bloom):
constexpr unsigned ImageAndClip = 0;   // 1/width, 1/height, near, far
constexpr unsigned Lighting = 1;       // projection x and y scales, AO strength, indirect bounce
constexpr unsigned Options = 2;        // bloom, view-space AO radius, debug, FP16 scene
constexpr unsigned DepthRange = 3;     // viewport minZ, 1/(maxZ - minZ), maxZ, reserved
constexpr unsigned WaterInfo = 4;      // x: a liquid mask is bound
constexpr unsigned LegacyFog = 5;      // the game's fog ramp x, y, power, weight (see src/sky/legacy_fog.h)
constexpr unsigned LegacyFogColor = 6; // the colour the game's fog mixes in
// World passes (cameraRows) move the depth range into c1.w and c2.x and put the inverse view in c3..c6.
constexpr unsigned InverseView = 3;
constexpr unsigned TargetSize = 33;    // width, height, half width, half height
constexpr unsigned Rows = 256;

// The screen as the effects see it: the target size, the projection's x and y scales, the view-space
// clip planes and the viewport's depth range. wFromZ: the projection's w-from-view-z term (1 for the
// world camera).
struct Screen {
    unsigned width = 0, height = 0;
    float px = 0, py = 0, nearZ = 0, farZ = 0, minZ = 0, maxZ = 1, wFromZ = 1;
};

// From a D3D projection in row-vector form, clip z in [0, 1]: [px 0 0 0 | 0 py 0 0 | 0 0 A 1 | 0 0 B 0]
// with A = f/(f-n), B = -n f/(f-n). False for anything else (an off-centre or orthographic projection).
// wFromZ is taken as exactly 1.
inline bool screenFromProjection(const float p[16], unsigned width, unsigned height, float minZ, float maxZ, Screen& out) {
    if (!(p[0] > 0 && p[5] > 0 && p[10] > 1 && p[14] < 0 && maxZ > minZ) || std::fabs(p[11] - 1.0f) > 0.001f ||
        std::fabs(p[15]) > 0.001f || std::fabs(p[8]) > 0.001f || std::fabs(p[9]) > 0.001f || !width || !height)
        return false;
    out = {width, height, p[0], p[5], -p[14] / p[10], -p[14] / (p[10] - 1.0f), minZ, maxZ, 1.0f};
    return true;
}

// Only callers that feed encoded FP16 colours through Composite need this.
inline void contactOutput(float (*c)[4], bool fp16Scene) {
    c[Options][3] = fp16Scene ? 1.f : 0.f;
}

// The contact rows c0..c3. strength and radius are shader values (0.006 and 0.01 times the Quality
// percentages); indirect is the bounce used without world probes. Other rows are left as they are.
inline void contactRows(const Screen& s, float strength, float indirect, float radius, float (*c)[4]) {
    c[ImageAndClip][0] = 1.0f / s.width;
    c[ImageAndClip][1] = 1.0f / s.height;
    c[ImageAndClip][2] = s.nearZ;
    c[ImageAndClip][3] = s.farZ;
    c[Lighting][0] = s.px;
    c[Lighting][1] = s.py;
    c[Lighting][2] = strength;
    c[Lighting][3] = indirect;
    c[Options][1] = radius;
    c[DepthRange][0] = s.minZ;
    c[DepthRange][1] = 1.0f / (s.maxZ - s.minZ);
    c[DepthRange][2] = s.maxZ;
}

// The world camera rows: c0, c1 (x and y scales, wFromZ, minZ), c2.x (1/(maxZ - minZ)), the inverse view
// (row vectors, p_world = (p_view, 1) * inverseView) in c3..c6, and the target size in c33. c2.yzw and the
// other rows are left as they are.
inline void cameraRows(const Screen& s, const float inverseView[16], float (*c)[4]) {
    c[ImageAndClip][0] = 1.0f / s.width;
    c[ImageAndClip][1] = 1.0f / s.height;
    c[ImageAndClip][2] = s.nearZ;
    c[ImageAndClip][3] = s.farZ;
    c[Lighting][0] = s.px;
    c[Lighting][1] = s.py;
    c[Lighting][2] = s.wFromZ;
    c[Lighting][3] = s.minZ;
    c[Options][0] = 1.0f / (s.maxZ - s.minZ);
    std::memcpy(c[InverseView], inverseView, 16 * sizeof(float));
    c[TargetSize][0] = float(s.width);
    c[TargetSize][1] = float(s.height);
    c[TargetSize][2] = float(s.width > 1 ? s.width / 2 : 1);
    c[TargetSize][3] = float(s.height > 1 ? s.height / 2 : 1);
}

} // namespace NorthlightEffectRegisters
