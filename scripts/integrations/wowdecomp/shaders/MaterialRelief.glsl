// Shared push range. The translated vertex shader reads its own register block.
layout(push_constant) uniform MaterialRelief {
    vec4 viewport;
    vec4 projection;
    vec4 bump;       // strength, normal range, POM amplitude, POM range
    vec4 occlusion;  // cavity strength, self-shadow strength, shared range, POM steps
    vec4 light;      // view-space direction and its direct-light share
    vec4 height;     // polarity, colour detail, balance, filter mode
    vec4 shadow;     // self-shadow steps, active diffuse layers, canopy crown, normal capture
    vec4 geometry;   // geometric amplitude, range, detail and projection depth scale
} nl;

#define NORTHLIGHT_GLSL
#include "world_effects_transfer.hlsl"
#include "auto_material_height.hlsl"

#ifdef NORTHLIGHT_CAPTURE_RELIEF_NORMAL
layout(location = 1) out vec4 nlMaterialNormal;
vec4 nlCapturedNormal = vec4(0.0);
#endif

float nlSat(float x) { return clamp(x, 0.0, 1.0); }

const vec3 nlLuma = vec3(0.299, 0.587, 0.114);

float nlHeight(sampler2D source, vec2 at, vec2 dx, vec2 dy, float mean) {
    vec3 colour = textureGrad(source, at, dx, dy).rgb;
    float slope = nl.height.x == 2.0 ? -0.7 : 0.7;
#ifdef NORTHLIGHT_MODEL_RELIEF
    // The scalar profile is the filter footprint for model textures.
    // Existing diffuse mips remove painted anatomy before the local slope.
    float footprintScale = max(1.0, mean / max(length(dx), max(length(dy), 0.000001)));
    vec3 low = textureGrad(source, at, dx * footprintScale, dy * footprintScale).rgb;
    return 0.5 + clamp(dot(colour - low, nlLuma) * slope, -0.12, 0.12);
#else
    float delta = dot(colour, nlLuma) - mean;
    float base = 0.5 + delta * slope;
    if (nl.height.x == 0.0 && nl.height.y > 0.0) {
        float chroma = max(colour.r,max(colour.g,colour.b)) - min(colour.r,min(colour.g,colour.b));
        base = 0.5 + nlWorldDetail(delta, chroma, nl.height.y);
        float edge = nlSat(abs(colour.r - colour.g) / max(max(colour.r, colour.g), 0.05) * 4.0 - 0.1);
        float accent = edge * nlSat((colour.g - colour.b) / max(colour.g, 0.05) * 4.0 - 0.1) * nl.height.y;
        base = max(base, mix(base, 0.5 + 0.35 * accent, accent));
    }
    return clamp(base + nl.height.z, 0.02, 0.98);
#endif
}

vec2 nlParallax(sampler2D source, vec2 at, vec2 dx, vec2 dy, vec2 ray, float mean) {
    float travel = max(abs(ray.x), abs(ray.y)) * 512.0;
    int steps = int(min(max(ceil(travel), 4.0), nl.occlusion.w));
    float stride = 1.0 / float(steps);
    vec2 bottom = at - 0.5 * ray;
    float level = 1.0;
    float gap = level - nlHeight(source, bottom + ray, dx, dy, mean);
    float above = gap;
    for (int step = 0; step < steps && gap > 0.0; ++step) {
        above = gap;
        level -= stride;
        gap = level - nlHeight(source, bottom + level * ray, dx, dy, mean);
    }
    float halfStride = 0.5 * stride;
    float middle = level + halfStride;
    float midGap = middle - nlHeight(source, bottom + middle * ray, dx, dy, mean);
    if (midGap <= 0.0) {
        level = middle;
        gap = midGap;
    } else {
        above = midGap;
    }
    return bottom + (level + halfStride * nlSat(-gap / max(above - gap, 0.000001))) * ray;
}

float nlShadow(sampler2D source, vec2 at, vec2 dx, vec2 dy, float surface, vec3 ray, float amplitude, float mean) {
    if (amplitude <= 0.0 || ray.z <= 0.04) return 1.0;
    float span = 1.0 - surface;
    vec2 extent = clamp(ray.xy / max(ray.z, 0.08), vec2(-6.0), vec2(6.0)) * amplitude * span;
    float blocked = 0.0;
    for (int i = 1; i < int(nl.shadow.x) && blocked < 1.0; ++i) {
        float part = float(i) / nl.shadow.x;
        float h = nlHeight(source, at + extent * part, dx, dy, mean);
        blocked = max(blocked, nlSat((h - surface - span * part - 0.012) * 16.0));
    }
    return 1.0 - blocked;
}

struct ReliefFragment {
    vec3 position;
    vec3 dx;
    vec3 dy;
    vec3 normal;
};

ReliefFragment nlPrepare() {
    float z = 1.0 / gl_FragCoord.w;
    vec2 ndc = (gl_FragCoord.xy - nl.viewport.xy) * nl.viewport.zw * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec3 p = vec3((ndc - nl.projection.zw) * nl.projection.xy, 1.0) * z;
    vec3 px = dFdxFine(p), py = dFdyFine(p);
    vec3 n = cross(px, py);
    n *= (dot(n, -p) < 0.0 ? -1.0 : 1.0) * inversesqrt(max(dot(n, n), 1e-20));
    return ReliefFragment(p, px, py, n);
}

vec4 nlSurface(sampler2D source, vec2 originalUv, int layer, ReliefFragment surface) {
    vec4 stock = texture(source, originalUv);
    if ((int(nl.shadow.y) & (1 << layer)) == 0) return stock;
    vec2 dx = dFdxFine(originalUv), dy = dFdyFine(originalUv);
    float z = surface.position.z;
    if (!(z > 0.0 && z < nl.bump.y && dot(surface.normal, surface.normal) > 0.5)) return stock;
    float footprint = sqrt(max(dot(dx, dx), dot(dy, dy)));
    float fade = nlSat((nl.bump.y - z) / max(nl.bump.y * 0.25, 1.0)) * nlSat(2.0 - footprint * 128.0);
    float orientation = dx.x * dy.y - dx.y * dy.x;
    if (!(fade > 0.0 && abs(orientation) > 1e-12)) return stock;
    vec3 tangent = surface.dx * dy.y - surface.dy * dx.y;
    vec3 bitangent = surface.dy * dx.x - surface.dx * dy.x;
    if (!(dot(tangent, tangent) > 1e-20 && dot(bitangent, bitangent) > 1e-20)) return stock;
    float handedness = orientation < 0.0 ? -1.0 : 1.0;
    tangent = normalize(tangent) * handedness;
    bitangent = normalize(bitangent) * handedness;
    mat3 frame = mat3(tangent, bitangent, surface.normal);
    float amplitude = nl.bump.z * nlSat((nl.bump.w - z) / max(nl.bump.w * 0.4, 1.0)) * nlSat(2.0 - footprint * 128.0);
#ifdef NORTHLIGHT_MODEL_RELIEF
    float mean = 1.0 / 16.0;
#else
    // The last visible mip approximates a texture-wide height pivot.
    int lastMip = textureQueryLevels(source) - 1;
    float mean = lastMip > 0 ? dot(textureLod(source, vec2(0.5), float(lastMip)).rgb, nlLuma) : 0.5;
#endif
    vec2 uv = originalUv;
    if (amplitude > 0.0) {
        vec3 eye = -surface.position * frame;
        vec2 ray = eye.xy * inversesqrt(max(eye.z * eye.z + 0.25 * dot(eye.xy, eye.xy), 1e-20)) * amplitude;
        uv = nlParallax(source, originalUv, dx, dy, ray, mean);
        vec4 moved = textureGrad(source, uv, dx, dy);
#ifdef NORTHLIGHT_LAYER_RELIEF
        // The stock combiner still tests its original alpha. Do not fetch
        // colour from a transparent neighbour across an alpha-tested edge.
        if (moved.a >= min(stock.a, 0.5)) stock.rgb = moved.rgb;
#else
        if (regs.misc.x <= 0.0 || moved.a >= min(stock.a, regs.misc.x)) stock.rgb = moved.rgb;
#endif
    }

    vec2 texel = max(1.0 / vec2(textureSize(source, 0)), vec2(1.0 / 512.0));
    float slopeProfile = mean;
#ifdef NORTHLIGHT_MODEL_RELIEF
    if (nl.height.w > 0.0) slopeProfile = max(texel.x, texel.y) * 4.0;
#endif
    vec2 gradient;
    float center;
    if (nl.height.w > 0.0) {
        vec2 halfTexel = 0.5 * texel;
        float se = nlHeight(source, uv + halfTexel, dx, dy, slopeProfile);
        float sw = nlHeight(source, uv + halfTexel * vec2(-1.0, 1.0), dx, dy, slopeProfile);
        float ne = nlHeight(source, uv + halfTexel * vec2(1.0, -1.0), dx, dy, slopeProfile);
        float nw = nlHeight(source, uv - halfTexel, dx, dy, slopeProfile);
        gradient = vec2((se - sw) + (ne - nw), (se - ne) + (sw - nw));
        center = (se + sw + ne + nw) * 0.25;
    } else {
        vec2 x = vec2(texel.x, 0.0), y = vec2(0.0, texel.y);
        gradient = vec2(nlHeight(source, uv + x, dx, dy, mean) - nlHeight(source, uv - x, dx, dy, mean),
                        nlHeight(source, uv + y, dx, dy, mean) - nlHeight(source, uv - y, dx, dy, mean));
        center = nlHeight(source, uv, dx, dy, mean);
    }
#ifdef NORTHLIGHT_MODEL_RELIEF
    if (amplitude > 0.0 || nl.occlusion.x > 0.0) center = nlHeight(source, uv, dx, dy, mean);
#endif
    vec3 incident = nl.light.xyz * frame;
    vec3 detailed = normalize(frame * vec3(-gradient * (3.0 * nl.bump.x * fade), 1.0));
#ifdef NORTHLIGHT_LAYER_RELIEF
    nlLayerNormal = detailed;
#endif
#ifdef NORTHLIGHT_CAPTURE_RELIEF_NORMAL
    if (nl.shadow.w > 0.5 && nlCapturedNormal.a == 0.0)
        nlCapturedNormal = vec4(detailed * 0.5 + 0.5, 1.0);
#endif
#ifdef NORTHLIGHT_CAPTURE_SKINNED_NORMAL
    if (nlCapturedNormal.a == 0.0 && dot(nlSkinnedNormal, nlSkinnedNormal) > 1e-10) {
        vec3 skinned = normalize(nlSkinnedNormal);
        vec3 tangentOnSkin = tangent - skinned * dot(tangent, skinned);
        if (dot(tangentOnSkin, tangentOnSkin) > 1e-10) {
            tangentOnSkin = normalize(tangentOnSkin);
            vec3 bitangentOnSkin = cross(skinned, tangentOnSkin);
            if (dot(bitangentOnSkin, bitangent) < 0.0) bitangentOnSkin = -bitangentOnSkin;
            vec2 slope = -gradient * (3.0 * nl.bump.x * fade);
            nlCapturedNormal = nlEncodeModelNormal(skinned + tangentOnSkin * slope.x + bitangentOnSkin * slope.y);
        }
    }
#endif
    float direct = nlSat(dot(detailed, nl.light.xyz));
    float flatLight = nlSat(incident.z);
    float shade = clamp(1.0 + nl.light.w * (direct - flatLight), 0.55, 1.35);
    if (z < nl.occlusion.z) {
        if (nl.occlusion.x > 0.0) {
#ifdef NORTHLIGHT_MODEL_RELIEF
            const float around = 0.5;
#else
            vec2 x = vec2(4.0 * texel.x, 0.0), y = vec2(0.0, 4.0 * texel.y);
            float around = (nlHeight(source, uv + x, dx, dy, mean) + nlHeight(source, uv - x, dx, dy, mean) +
                            nlHeight(source, uv + y, dx, dy, mean) + nlHeight(source, uv - y, dx, dy, mean)) * 0.25;
#endif
            shade *= 1.0 - fade * nl.occlusion.x * nlSat((around - center - 0.01) * 3.0);
        }
        if (nl.occlusion.y > 0.0 && nl.light.w > 0.0)
            shade *= mix(1.0, nlShadow(source, uv, dx, dy, center, incident, amplitude, mean), fade * nl.occlusion.y * nl.light.w);
    }
    // The original combiner still owns its lighting, fog and alpha test.
    // Apply the detail gain to linear reflectance and encode it for that combiner.
    if (shade == 1.0) return stock;
    stock.rgb = hdrEncode(hdrDecode(stock.rgb) * shade);
    return stock;
}
