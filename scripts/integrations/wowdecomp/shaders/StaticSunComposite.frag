#version 450
#extension GL_GOOGLE_include_directive : require
#ifdef NORTHLIGHT_VKLAYER_MASKS
layout(set = 0, binding = 2) uniform sampler2D waterMask;
layout(set = 0, binding = 3) uniform sampler2D effectMask;
#endif
layout(location = 0) in vec2 uv;
#ifdef AUTHORED_RECEIVERS
layout(set = 0, binding = 2) uniform usampler2D receiverStencil;
#endif
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
#ifdef COMBINE_PROBES
layout(set = 0, binding = 4) uniform sampler2D indirectLight;
#endif
layout(set = 0, binding = 5) uniform sampler2D staticMap;
layout(set = 0, binding = 6) uniform sampler2D m2Map;
layout(set = 0, binding = 7) uniform sampler2D farMap;
layout(set = 0, binding = 8) uniform sampler2D regionalSun;
layout(set = 0, binding = 9) uniform sampler2D alternateNear;
layout(set = 0, binding = 10) uniform sampler2D alternateFar;
layout(set = 0, binding = 11) uniform sampler2D alternateRegional;
layout(set = 0, binding = 12) uniform sampler2D alternateM2;
layout(set = 0, binding = 14) uniform sampler2D normals;
#if !defined(RESOLVE_VISIBILITY) && !defined(WATER_SURFACE_VISIBILITY) && !defined(INSPECT_SHADOWS)
layout(set = 0, binding = 15) uniform sampler2D resolvedShadows;
#endif
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
#ifdef PROJECTED_CLOUDS
layout(set = 0, binding = 13) uniform sampler2D projectedCloudAtlas;
float projectedCloudUnit(float x) { return clamp(x, 0.0, 1.0); }
#include "world_effects_geometry.hlsl"
float projectedTransmission(vec3 relative, bool moon) {
    vec3 position = relative + regs.c[128].xyz;
    vec3 direction = moon ? regs.c[130].xyz : regs.c[129].xyz;
    if (regs.c[127].x <= 0.0 || position.z >= regs.c[127].y || direction.z <= 0.0) return 1.0;
    return moonCloudTransmission(position, direction, projectedCloudAtlas);
}
#endif
layout(location = 0) out vec4 colour;

#include "DirectionalCascade.glsl"
#define NORTHLIGHT_DIRECTIONAL_GLSL
#include "world_effects_shadow_kernel.hlsl"
#undef NORTHLIGHT_DIRECTIONAL_GLSL

#ifdef AUTHORED_RECEIVERS
#include "MaterialNormals.glsl"
bool posedReceiver = false;
#endif
#include "OpaqueSurface.glsl"
#ifdef AUTHORED_RECEIVERS
#include "SurfaceWeather.glsl"
#endif
#ifdef COMBINE_PROBES
#include "OpaqueProbeLighting.glsl"
#endif

const vec2 penumbraTaps[8] = vec2[8](
    vec2(-0.78, -0.54), vec2(0.32, -0.90), vec2(0.88, -0.27), vec2(0.69, 0.59),
    vec2(-0.22, 0.93), vec2(-0.94, 0.29), vec2(-0.35, -0.22), vec2(0.22, 0.36));

float blockerGap(sampler2D map, ivec2 tap, vec2 pixel, vec2 slope, float receiver, bool reversed) {
    float stored = texelFetch(map, tap, 0).r;
    float expected = receiver + dot(slope, vec2(tap) - pixel);
    return reversed ? stored - expected : expected - stored;
}

// The linked client can change the actor projection with the admission
// radius. Keep the two-texel contact footprint and scale PCSS by the actual
// projection. Texture coordinates here already use Vulkan pixel centres.
float actorVisibility(sampler2D map, vec2 pixel, vec2 slope, float expected,
                      float texelWorld, float depthPerYard, float softness, ivec2 extent) {
    const float maxReach = 0.10 * (1024.0 / 24.0);
    float reach = 2.0;
    float contact = 1.0;
    if (softness > 0.0) {
        float gaps = 0.0;
        float count = 0.0;
        for (int grid = 0; grid < 2; ++grid)
        for (int y = 0; y < 5 - grid; ++y)
        for (int x = 0; x < 5 - grid; ++x) {
            vec2 tap = actorBlockerTap(pixel, vec2(x,y), grid == 0, maxReach * (2.0 / 3.0));
            float gap = blockerGap(map, clamp(ivec2(tap), ivec2(0), extent - 1), pixel, slope, expected, false);
            if (gap > 0.0) { gaps += gap; count += 1.0; }
        }
        if (count < 1.0) return 1.0;
        reach = actorShadowReach(softness, gaps / count, depthPerYard, texelWorld,
                                 2.0 * texelWorld, maxReach * texelWorld, contact);
    }
    ivec2 first = ivec2(floor(pixel - reach)) + 1;
    int span = int(ceil(2.0 * reach));
    float visibility = 0.0, total = 0.0, core = 0.0;
    vec2 moment = vec2(0.0);
    for (int y = 0; y < span; ++y)
    for (int x = 0; x < span; ++x) {
        ivec2 tap = first + ivec2(x,y);
        float gap = blockerGap(map, clamp(tap, ivec2(0), extent - 1), pixel, slope, expected, false);
        actorShadowSample(vec2(tap) - pixel, reach, float(gap <= 0.0), visibility, total, moment, core);
    }
    return actorShadowResult(visibility, total, moment, core, contact);
}

float visibility(sampler2D map, vec3 p, vec3 normal, int firstRow, float bias, bool reversed, bool soft, bool localCascade) {
    if (p.z <= 0.0 || p.z >= 1.0) return 1.0;
    ivec2 extent = textureSize(map, 0);
    vec2 coord = p.xy * 0.5 + 0.5;
    vec2 edgeTexels = min(coord, 1.0 - coord) * vec2(extent);
    float edge = min(edgeTexels.x, edgeTexels.y);
    if (edge <= 2.0) return 1.0;
    vec2 pixel = coord * vec2(extent) - 0.5;
    vec3 xRow = regs.c[firstRow].xyz;
    vec3 yRow = regs.c[firstRow + 1].xyz;
    vec3 zRow = regs.c[firstRow + 2].xyz;
    vec2 texelWorld = 2.0 / (vec2(length(xRow), length(yRow)) * vec2(extent));
    float depthPerTexel = length(zRow) * texelWorld.x;
    float facing = dot(normal, normalize(zRow));
    facing = (facing < 0.0 ? -1.0 : 1.0) * max(abs(facing), localCascade ? 0.15 : 0.05);
    vec2 slope = -vec2(dot(normal, normalize(xRow)), dot(normal, normalize(yRow))) * (length(zRow) / facing) * texelWorld;
    if (localCascade) slope = clamp(slope, -57.3 * length(zRow), 57.3 * length(zRow));
#ifdef AUTHORED_RECEIVERS
    // Native caster maps store colour depth. Offset only the actor receiver
    // in the merged near cascade or the separate forward-depth caster map.
    if (posedReceiver) {
        bool nearMap = firstRow == 7 || firstRow == 85;
        bool separate = firstRow == 7 ? regs.c[14].y > 0.5 : regs.c[102].z > 0.5;
        if (!reversed || (nearMap && !separate)) {
            float scale = !reversed && soft ? regs.c[109].z : regs.c[109].y;
            bias += scale * max(abs(slope.x), abs(slope.y));
        }
    }
#endif
    float expected = p.z + (reversed ? bias : -bias);
    // Only the separate detailed caster map has forward depth and a
    // filterable actor projection. Merged casters use their world cascade.
    if (!reversed && soft) {
        float actor = actorVisibility(map, pixel, slope, expected, texelWorld.x, length(zRow), regs.c[21].y, extent);
        return mix(1.0, actor, smoothstep(2.0, 12.0, edge));
    }
    float reach = min(regs.c[21].z, edge - 0.5);
    ivec2 first = ivec2(floor(pixel - reach)) + 1;
    ivec2 end = ivec2(ceil(pixel + reach));
    float lit = 0.0;
    float weight = 0.0;
    float gaps = 0.0;
    float blocked = 0.0;
    float limit = min(4.25, edge - 0.5);
    bool search = soft && regs.c[21].y > 0.0 && limit > reach;
    for (int y = first.y; y < end.y; ++y) {
        for (int x = first.x; x < end.x; ++x) {
            ivec2 tap = ivec2(x, y);
            vec2 w = max(vec2(reach) - abs(vec2(tap) - pixel), 0.0);
            float gap = blockerGap(map, tap, pixel, slope, expected, reversed);
            lit += w.x * w.y * float(gap <= 0.0);
            weight += w.x * w.y;
            if (search && localCascade) {
                gaps += max(gap, 0.0);
                blocked += float(gap > 0.0);
            }
        }
    }
    if (weight > 0.0) lit /= weight;
    else lit = float(blockerGap(map, ivec2(round(pixel)), pixel, slope, expected, reversed) <= 0.0);

    if (search) {
#ifdef RESOLVE_VISIBILITY
        if (localCascade) {
            // On the half-resolution atlas, match the proxy's near-map blocker search and weighted filter.
            for (int y = 0; y < 4; ++y) {
                for (int x = 0; x < 4; ++x) {
                    vec2 offset = (vec2(x, y) - 1.5) * (limit / 1.5);
                    ivec2 tap = ivec2(floor(pixel + offset + 0.5));
                    float gap = blockerGap(map, tap, pixel, slope, expected, reversed);
                    gaps += max(gap, 0.0);
                    blocked += float(gap > 0.0);
                }
            }
            float radius = clamp(0.04 * regs.c[21].y * gaps /
                (max(blocked, 1.0) * max(depthPerTexel, 1e-8)), reach, limit);
            if (radius > reach + 0.001) {
                ivec2 wideFirst = ivec2(floor(pixel - radius)) + 1;
                ivec2 wideEnd = ivec2(ceil(pixel + radius));
                float wide = 0.0;
                float wideWeight = 0.0;
                for (int y = wideFirst.y; y < wideEnd.y; ++y) {
                    for (int x = wideFirst.x; x < wideEnd.x; ++x) {
                        ivec2 tap = ivec2(x, y);
                        vec2 w = max(vec2(radius) - abs(vec2(tap) - pixel), 0.0);
                        float gap = blockerGap(map, tap, pixel, slope, expected, reversed);
                        wide += w.x * w.y * float(gap <= 0.0);
                        wideWeight += w.x * w.y;
                    }
                }
                lit = wide / max(wideWeight, 1e-4);
            }
            return mix(1.0, lit, smoothstep(2.0, 12.0, edge));
        }
#endif
        for (int i = 0; i < 8; ++i) {
            float gap = blockerGap(map, ivec2(round(pixel + penumbraTaps[i] * limit)), pixel, slope, expected, reversed);
            gaps += max(gap, 0.0);
            blocked += float(gap > 0.0);
        }
        float radius = 0.04 * regs.c[21].y * gaps / (max(blocked, 1.0) * max(depthPerTexel, 1e-8));
        float blend = smoothstep(reach, limit, radius);
        if (blend > 0.0) {
            float wide = 0.0;
            for (int i = 0; i < 8; ++i) {
                ivec2 tap = ivec2(round(pixel + penumbraTaps[i] * min(radius, limit)));
                wide += float(blockerGap(map, tap, pixel, slope, expected, reversed) <= 0.0);
            }
            lit = mix(lit, wide * 0.125, blend);
        }
    }
    return mix(1.0, lit, smoothstep(2.0, 12.0, edge));
}

vec3 localCascadeReceiver(sampler2D map, vec3 position, vec3 normal, int row) {
    // Match the proxy's receiver-plane lift using this map's actual texel size.
    vec3 depthAxis = normalize(regs.c[row + 2].xyz);
    float texelWorld = 2.0 / (length(regs.c[row].xyz) * float(textureSize(map, 0).x));
    float lift = 0.08 + texelWorld * (1.0 - clamp(abs(dot(normal, depthAxis)), 0.0, 1.0));
    return shadowProject(vec4(position + normal * lift, 1.0), row);
}

struct SunVisibility {
    float outdoorOcclusion;
    float authoredLight;
};

SunVisibility resolveDirectional(vec3 relative, vec3 normal, bool authored,
    sampler2D nearDepth, sampler2D farDepth, sampler2D regionalDepth, sampler2D casterDepth,
    int nearRow, int farRow, int regionalRow, int casterRow,
    vec3 nearOffset, vec3 farOffset, vec4 regionalOffset, vec3 casterOffset,
    vec4 fade, vec2 regionalFade, vec4 available) {
    float lit = 1.0;
    float known = 0.0;
    float coveredLit = 0.0;
    vec3 nearLocal = relative + nearOffset;
    vec3 nearProjected = localCascadeReceiver(nearDepth, nearLocal, normal, nearRow);
    float nearWeight = cascadeCoverage(nearLocal, nearProjected, fade.xy, true);
    if (nearWeight < 1.0 && available.x > 0.5) {
        vec3 farLocal = relative + farOffset;
        vec3 farProjected = localCascadeReceiver(farDepth, farLocal, normal, farRow);
        float farWeight = cascadeCoverage(farLocal, farProjected, fade.zw, false);
        if (farWeight > 0.0) {
            float bias = 0.10 * length(regs.c[farRow + 2].xyz);
            float farLit = visibility(farDepth, farProjected, normal, farRow, bias, true, false, true);
            lit = mix(1.0, farLit, farWeight);
            known = farWeight;
            coveredLit = farWeight * farLit;
        }
    }
    if (nearWeight > 0.0) {
        float bias = 0.05 * length(regs.c[nearRow + 2].xyz);
        float nearLit = visibility(nearDepth, nearProjected, normal, nearRow, bias, true, true, true);
        lit = mix(lit, nearLit, nearWeight);
        known = mix(known, 1.0, nearWeight);
        coveredLit = mix(coveredLit, nearLit, nearWeight);
    }
    if (authored && known == 0.0) return SunVisibility(0.0, 0.0);
    if (available.y > 0.5) {
        vec3 local = relative + regionalOffset.xyz;
        vec3 projected = shadowProject(vec4(local + normal * 0.24, 1.0), regionalRow);
        float weight = cascadeCoverage(local, projected, regionalFade, false);
        if (weight > 0.0) {
            float regionalLit = mix(1.0, visibility(regionalDepth, projected, normal, regionalRow, regionalOffset.w, true, false, false), weight);
            lit = min(lit, regionalLit);
            // A near or far map must establish coverage for authored receivers.
            coveredLit = min(coveredLit, known * regionalLit);
        }
    }
    if (available.z > 0.5 && (authored ? coveredLit : lit) > 0.001) {
        vec3 projected = shadowProject(vec4(relative + casterOffset + normal * 0.15, 1.0), casterRow);
        float actorLit = visibility(casterDepth, projected, normal, casterRow, 0.12 / 4000.0, false, available.w > 0.5, false);
        lit = min(lit, actorLit);
        coveredLit = min(coveredLit, known * actorLit);
    }
    float strength = regs.c[21].x;
    return SunVisibility(clamp((1.0 - lit) * strength, 0.0, 1.0),
                         clamp(known - (known - coveredLit) * strength, 0.0, known));
}

SunVisibility resolveSun(vec3 relative, vec3 normal, bool authored) {
    return resolveDirectional(relative, normal, authored, staticMap, farMap, regionalSun, m2Map, 7, 34, 80, 10,
        regs.c[6].xyz, regs.c[37].xyz, regs.c[83], regs.c[13].xyz,
        regs.c[38], regs.c[84].yz, vec4(regs.c[39].x, regs.c[84].x, regs.c[14].yw));
}

SunVisibility resolveAlternate(vec3 relative, vec3 normal, bool authored) {
    return resolveDirectional(relative, normal, authored, alternateNear, alternateFar, alternateRegional, alternateM2,
        85, 88, 91, 94, regs.c[97].xyz, regs.c[98].xyz, regs.c[99], regs.c[100].xyz, regs.c[101], regs.c[103].xy, regs.c[102]);
}

float outdoorOcclusion(SunVisibility visibility, bool moon) {
    return visibility.outdoorOcclusion * (moon ? 1.0 : regs.c[76].x) * regs.c[76].y;
}

vec3 receiverPosition(vec2 at, float z) {
    vec3 view = vec3((at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0) * z;
    return view.x * regs.c[3].xyz + view.y * regs.c[4].xyz + view.z * regs.c[5].xyz;
}

#if !defined(RESOLVE_VISIBILITY) && !defined(WATER_SURFACE_VISIBILITY)
vec2 nlContactPixel(vec3 v) {
    return (0.5 + vec2(0.5, -0.5) * v.xy * regs.c[1].xy / v.z) * regs.c[33].xy;
}
float nlContactDistance(vec2 pixel) {
    ivec2 tap = ivec2(pixel);
#ifdef NORTHLIGHT_VKLAYER_MASKS
    if (texelFetch(waterMask, tap, 0).r > 0.0) return 0.0;
#endif
    float d = clamp((texelFetch(depth, tap, 0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    if (d >= 0.99999) return 0.0;
    vec2 clip = regs.c[0].zw;
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}
#define NL_CONTACT_GLSL
#include "contact_shadows.hlsli"
#undef NL_CONTACT_GLSL

float contactVisibility(vec3 light, vec3 normal, float z, float coverage) {
    float len2 = dot(light, light);
    if (!(len2 > 0.001 && len2 < 4.0 && z > 0.0 && coverage > 0.0)) return 1.0;
    light *= inversesqrt(len2);
    vec3 dir = vec3(dot(light, regs.c[3].xyz), dot(light, regs.c[4].xyz), dot(light, regs.c[5].xyz));
    vec3 start = vec3((uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy, 1.0) * z;
    vec2 size = regs.c[33].xy;
    float footprint = z * 2.0 / (size.y * abs(regs.c[1].y));
    return nlContactTrace(start, dir, uv * size, size, 1.0, footprint, dot(normal, regs.c[5].xyz), coverage);
}

#ifdef EXTERNAL_DIRECTIONAL_VISIBILITY
// Match the compiled receiver's blend and edge fade, including absent far maps.
float contactEdge(vec3 q) {
    if (q.z <= 0.0 || q.z >= 1.0) return 0.0;
    return clamp((1.0 - max(abs(q.x), abs(q.y))) / 0.12, 0.0, 1.0);
}
float contactCoverage(vec3 relative) {
    vec3 q = shadowProject(vec4(relative + regs.c[6].xyz, 1.0), 7);
    float blend = q.z <= 0.0 || q.z >= 1.0 ? 1.0 : clamp((max(abs(q.x), abs(q.y)) - 0.72) / 0.18, 0.0, 1.0);
    float farEdge = regs.c[39].x > 0.5 ? contactEdge(shadowProject(vec4(relative + regs.c[37].xyz, 1.0), 34)) : 0.0;
    return mix(contactEdge(q), farEdge, blend);
}
// Visibility resolved by D3D9's compiled receiver (binding 15, 1 = lit, r sun, g moon). Only these lines are
// shadow math taken into GLSL, because D3D9 applies them inline in lighting (world_effects_lighting.hlsl:186-187):
// the strength curve and the GridInfo lerp. c115.x = ShadowStrength/100, c20.z = GridInfo.z.
SunVisibility externalVisibility(bool moon, vec3 relative, vec3 normal, float confidence, float z) {
    vec2 vis = textureLod(resolvedShadows, uv, 0.0).rg;
    float v = moon ? vis.g : vis.r;
    if (regs.c[14].y > 0.5 && v > 0.001) {
        vec3 projected = shadowProject(vec4(relative + regs.c[13].xyz + normal * 0.15, 1.0), 10);
        v = min(v, visibility(m2Map, projected, normal, 10, 0.12 / 4000.0, false, regs.c[14].w > 0.5, false));
    }
    if (regs.c[76].w > 0.5 && confidence > 0.25 && v > 0.0 && moon == (regs.c[76].z > 0.5))
        v = min(v, contactVisibility(regs.c[16].xyz, normal, z, contactCoverage(relative)));
    float lit = 1.0 - clamp((1.0 - v) * regs.c[115].x, 0.0, 1.0);
    lit = mix(1.0, lit, regs.c[20].z);
    return SunVisibility(1.0 - lit, lit);
}
#else
// The linked client shades opaque surfaces before rendering water. Resolve
// contacts at full resolution even if the cascade visibility is half size.
float contactCoverage(vec3 relative, vec3 normal, bool alternate) {
    vec3 p = relative + (alternate ? regs.c[97].xyz : regs.c[6].xyz);
    vec4 fade = alternate ? regs.c[101] : regs.c[38];
    vec3 q = alternate ? localCascadeReceiver(alternateNear, p, normal, 85)
                       : localCascadeReceiver(staticMap, p, normal, 7);
    float nearWeight = cascadeCoverage(p, q, fade.xy, true);
    if (nearWeight >= 1.0 || (alternate ? regs.c[102].x : regs.c[39].x) <= 0.5) return nearWeight;
    p = relative + (alternate ? regs.c[98].xyz : regs.c[37].xyz);
    q = alternate ? localCascadeReceiver(alternateFar, p, normal, 88)
                  : localCascadeReceiver(farMap, p, normal, 34);
    return mix(cascadeCoverage(p, q, fade.zw, false), 1.0, nearWeight);
}

void applyContact(inout SunVisibility shadow, vec3 relative, vec3 normal, float z, vec3 light, bool alternate) {
    float coverage = contactCoverage(relative, normal, alternate);
    float v = contactVisibility(light, normal, z, coverage);
    if (v >= 1.0) return;
    // The map values already include strength. Taking the darker of two
    // equally scaled results avoids applying either shadow twice.
    float occlusion = clamp((1.0 - v) * regs.c[21].x, 0.0, 1.0);
    shadow.outdoorOcclusion = max(shadow.outdoorOcclusion, occlusion);
    shadow.authoredLight = min(shadow.authoredLight, coverage * (1.0 - occlusion));
}
#endif
#endif

#if !defined(RESOLVE_VISIBILITY) && !defined(WATER_SURFACE_VISIBILITY) && !defined(INSPECT_SHADOWS)
bool readShadowVisibility(float z, vec3 encoded, out vec4 resolved) {
    vec2 halfPixel = uv * regs.c[33].zw - 0.5;
    ivec2 origin = ivec2(floor(halfPixel));
    WorldTent tent = worldTent(vec2(origin), regs.c[33].zw, fract(halfPixel));
    const vec3 luma = vec3(0.299, 0.587, 0.114);
    float centerLuma = dot(max(encoded, vec3(0.0)), luma);
    float depthBits = 1.4427 / max(0.15, z * 0.01);
    float total = 0.0, closest = 1e20;
    vec4 sum = vec4(0.0);
    ivec2 fallback = origin;
    for (int k = 0; k < 4; ++k) {
        float tentWeight;
        ivec2 cell = ivec2(nextWorldTap(tent, tentWeight));
        ivec2 tap = 2 * cell + 1;
        float tapZ = viewDepth((vec2(tap) + 0.5) * regs.c[0].xy);
        if (tapZ >= regs.c[0].w * 0.99) continue;
        float tapLuma = dot(max(texelFetch(scene, tap, 0).rgb, vec3(0.0)), luma);
        float score;
        float weight = opaqueLightingWeight(tentWeight, abs(z - tapZ) * depthBits, centerLuma, tapLuma, score);
        if (score < closest) {
            closest = score;
            fallback = cell;
        }
        sum += weight * texelFetch(resolvedShadows, cell, 0);
        total += weight;
    }
    if (total >= 0.02) resolved = sum / total;
    else if (closest < 1e20) resolved = texelFetch(resolvedShadows, fallback, 0);
    else return false;
    return true;
}
#endif

#ifdef WATER_SURFACE_VISIBILITY
float waterDepthUnit(float raw) {
    return clamp((raw - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
}

vec3 waterPosition(float d) {
    vec2 clip = regs.c[0].zw;
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
    return receiverPosition(uv, z);
}

vec3 waterNormal(vec3 p) {
    vec3 n = cross(dFdx(p), dFdy(p));
    n *= inversesqrt(max(dot(n, n), 1e-12));
    if (n.z < 0.0) n = -n;
    return n.z <= 0.5 ? vec3(0.0, 0.0, 1.0) : n;
}

vec2 waterVisibility(vec3 p, vec3 normal, bool bed) {
    bool moon = regs.c[76].z > 0.5;
    SunVisibility primary = resolveSun(p, normal, false);
    float a = bed ? primary.outdoorOcclusion : outdoorOcclusion(primary, moon);
    float b = 0.0;
    if (regs.c[100].w > 0.5) {
        SunVisibility other = resolveAlternate(p, normal, false);
        b = bed ? other.outdoorOcclusion : outdoorOcclusion(other, !moon);
    }
    vec2 occlusion = moon ? vec2(b, a) : vec2(a, b);
    return 1.0 - occlusion * (bed ? regs.c[109].zw : vec2(1.0));
}
#endif

void main() {
#ifdef NORTHLIGHT_VKLAYER_MASKS
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    if (texelFetch(waterMask, pixel, 0).r > 0.0 || any(greaterThan(texelFetch(effectMask, pixel, 0), vec4(0.0)))) discard;
#endif
#if defined(RESOLVE_VISIBILITY)
    ivec2 cell = ivec2(gl_FragCoord.xy);
    vec2 at = (vec2(2 * cell + 1) + 0.5) * regs.c[0].xy;
    float z = viewDepth(at);
    vec3 worldNormal = texelFetch(normals, cell, 0).xyz;
    float lengthSquared = dot(worldNormal, worldNormal);
    colour = vec4(0.0);
    if (z >= regs.c[0].w * 0.99 || lengthSquared < 1e-6) return;
    vec3 normal = worldNormal * inversesqrt(lengthSquared);
    vec3 relative = receiverPosition(at, z);
    SunVisibility primary = resolveSun(relative, normal, false);
    colour.rg = vec2(primary.outdoorOcclusion, primary.authoredLight);
    if (regs.c[100].w > 0.5) {
        SunVisibility alternate = resolveAlternate(relative, normal, false);
        colour.ba = vec2(alternate.outdoorOcclusion, alternate.authoredLight);
    }
#elif defined(WATER_SURFACE_VISIBILITY)
    // Surface RG uses the liquid mask. BA follows the receiver captured
    // before water, including actor depth. A swimmer needs only the latter.
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    bool swimming = regs.c[109].x > 0.5;
    vec2 liquid = texelFetch(depth, pixel, 0).rg;
    float surfaceDepth = waterDepthUnit(liquid.x);
    float bedDepth = waterDepthUnit(texelFetch(scene, pixel, 0).r);
    vec3 surface = waterPosition(surfaceDepth);
    vec3 bottom = waterPosition(bedDepth);
    // Evaluate derivatives across the quad before testing coverage.
    vec3 surfaceNormal = waterNormal(surface);
    vec3 bottomNormal = waterNormal(bottom);
    colour = vec4(1.0);
    if (swimming) {
        if (bedDepth < 0.99999)
            colour.r = 1.0 - resolveSun(bottom, bottomNormal, false).outdoorOcclusion * regs.c[109].z;
        return;
    }
    float material = floor(liquid.y);
    if (material >= 1.0 && material <= 2.0 && surfaceDepth < 0.99999) {
        colour.rg = waterVisibility(surface, surfaceNormal, false);
        if (regs.c[109].y > 0.5 && bedDepth > surfaceDepth && bedDepth < 0.99999)
            colour.ba = waterVisibility(bottom, bottomNormal, true);
    }
#else
    uint material = 0u;
#ifdef AUTHORED_RECEIVERS
    uint receiver = originalReceiver(texelFetch(receiverStencil, ivec2(gl_FragCoord.xy), 0).r);
    material = receiverMaterial(receiver);
    if (material == 10u) discard;
#endif
    bool authored = material != 0u;
    float d = clamp((textureLod(depth, uv, 0.0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
    if (d >= 0.99999) discard;
    vec4 native = textureLod(scene, uv, 0.0);
    vec2 clip = regs.c[0].zw;
    float z = clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);

    // Legacy shader-bank values are illumination coefficients, not scene texels.
    vec3 ambient = regs.c[18].rgb;
    vec3 sun = regs.c[17].rgb;
    bool night = !authored && any(greaterThan(regs.c[19].rgb, vec3(0.0)));
    bool mapsEnabled = regs.c[14].x > 0.5 && (authored || regs.c[14].z > 0.5);
    bool lunarRelight = !authored && regs.c[106].w > 0.5;
#ifdef PROJECTED_CLOUDS
    lunarRelight = lunarRelight || (!authored && regs.c[127].x > 0.0);
#endif
    SunVisibility shadow = SunVisibility(0.0, 0.0);
    vec3 incidentSun = vec3(0.0);
    vec3 visibleDirect = vec3(0.0), authoredDirect = vec3(0.0);
    bool resolvedSources = false;
    bool primaryMoon = regs.c[76].z > 0.5;
    if (mapsEnabled || lunarRelight || night) {
        vec4 normal = textureLod(normals, uv, 0.0);
#ifdef AUTHORED_RECEIVERS
        vec3 posed;
        posedReceiver = regs.c[109].w > 0.5 && hasSkinnedNormal(receiver) && readMaterialNormal(uv, posed);
        if (posedReceiver) normal = vec4(posed, 1.0);
#endif
        float lengthSquared = dot(normal.xyz, normal.xyz);
        vec3 facing = normal.xyz * inversesqrt(max(lengthSquared, 1e-6));
        float authoredNdotL = max(dot(facing, regs.c[16].xyz), 0.0);
        if (lengthSquared >= 1e-6) incidentSun = sun * authoredNdotL;
        resolvedSources = (mapsEnabled || lunarRelight) && regs.c[108].w > 0.5 && lengthSquared >= 1e-6;
        if (resolvedSources || (mapsEnabled && any(greaterThan(incidentSun, vec3(0.0))))) {
            vec3 relative = receiverPosition(uv, z);
            float confidence = clamp(normal.w, 0.0, 1.0);
            float moonNdotL = max(dot(facing, regs.c[106].xyz), 0.0);
            float sunNdotL = max(dot(facing, regs.c[107].xyz), 0.0);
            float primaryNdotL = resolvedSources ? (primaryMoon ? moonNdotL : sunNdotL) : authoredNdotL;
            bool cached = false;
            vec4 filtered = vec4(0.0);
#ifdef EXTERNAL_DIRECTIONAL_VISIBILITY
            if (mapsEnabled && primaryNdotL > 0.0) shadow = externalVisibility(primaryMoon, relative, facing, confidence, z);
#else
#ifndef INSPECT_SHADOWS
            bool useCache = mapsEnabled && regs.c[109].x > 0.5;
#ifdef AUTHORED_RECEIVERS
            // The half-resolution visibility pass sees only geometric normals.
            useCache = useCache && !posedReceiver;
#endif
            if (useCache)
                cached = readShadowVisibility(z, native.rgb, filtered);
#endif
            bool contacts = regs.c[76].w > 0.5 && confidence > 0.25;
            if (mapsEnabled && primaryNdotL > 0.0) {
                shadow = cached ? SunVisibility(filtered.r, filtered.g) : resolveSun(relative, facing, authored);
                if (contacts) {
                    vec3 primaryLight = resolvedSources ? (primaryMoon ? regs.c[106].xyz : regs.c[107].xyz) : regs.c[16].xyz;
                    applyContact(shadow, relative, facing, z, primaryLight, false);
                }
            }
#endif
            shadow.authoredLight *= confidence;
            if (resolvedSources) {
                vec3 primary = regs.c[105].rgb * primaryNdotL;
                vec3 alternate = regs.c[104].rgb * (primaryMoon ? sunNdotL : moonNdotL);
                SunVisibility second = SunVisibility(0.0, 0.0);
#ifdef EXTERNAL_DIRECTIONAL_VISIBILITY
                if (mapsEnabled && any(greaterThan(alternate, vec3(0.0))))
                    second = externalVisibility(!primaryMoon, relative, facing, confidence, z);
#else
                if (mapsEnabled && regs.c[100].w > 0.5 && any(greaterThan(alternate, vec3(0.0)))) {
                    second = cached ? SunVisibility(filtered.b, filtered.a) : resolveAlternate(relative, facing, authored);
                    if (contacts)
                        applyContact(second, relative, facing, z, primaryMoon ? regs.c[107].xyz : regs.c[106].xyz, true);
                }
#endif
#ifdef PROJECTED_CLOUDS
                if (regs.c[127].x > 0.0) {
                    if (primaryNdotL > 0.0) primary *= projectedTransmission(relative, primaryMoon);
                    if (any(greaterThan(alternate, vec3(0.0)))) alternate *= projectedTransmission(relative, !primaryMoon);
                }
#endif
                vec3 fill = incidentSun * regs.c[105].w;
                visibleDirect = fill + primary * (1.0 - outdoorOcclusion(shadow, primaryMoon)) +
                    alternate * (1.0 - outdoorOcclusion(second, !primaryMoon));
                authoredDirect = primary * shadow.authoredLight + alternate * (second.authoredLight * confidence);
            }
        }
    }

#ifdef INSPECT_SHADOWS
    float visible = 1.0 - outdoorOcclusion(shadow, primaryMoon);
    if (resolvedSources) {
        const vec3 luminance = vec3(0.2126, 0.7152, 0.0722);
        float unoccluded = dot(incidentSun, luminance);
        if (unoccluded > 0.00001) visible = dot(visibleDirect, luminance) / unoccluded;
    }
    colour = vec4(vec3(clamp(visible, 0.0, 1.0)), 1.0);
    return;
#endif

    bool hasProbe = false;
#ifdef COMBINE_PROBES
    ProbeLighting probe;
    bool wantsProbe = authored ? regs.c[22].z > 0.0 : regs.c[22].w > 0.0;
    if (wantsProbe) hasProbe = readProbeLighting(uv, z, native.rgb, ambient, sun, !authored, probe);
#endif
    vec3 response = vec3(0.0);
#ifdef AUTHORED_RECEIVERS
    response = surfaceWeather(uv, z, receiver, shadow.outdoorOcclusion);
#endif
    if (!resolvedSources && !hasProbe && !night && (authored ? shadow.authoredLight : shadow.outdoorOcclusion) < 0.001 &&
        !any(greaterThan(response, vec3(0.0)))) discard;

    vec3 linear = hdrDecode(native.rgb);
#ifdef AUTHORED_RECEIVERS
    if (authored) {
        AuthoredSurface surface = authoredSurface(receiver, z, native.rgb, ambient);
        vec3 daylight = surface.albedo * (resolvedSources ? authoredDirect : incidentSun * shadow.authoredLight);
        vec3 indirect = vec3(0.0);
#ifdef COMBINE_PROBES
        if (hasProbe) indirect = authoredProbeLight(probe, surface);
#endif
        colour = vec4(hdrEncode(linear + indirect + daylight + response), native.a);
        return;
    }
#endif
    vec3 correction = resolvedSources ? visibleDirect - incidentSun : -incidentSun * outdoorOcclusion(shadow, primaryMoon);
#ifdef COMBINE_PROBES
    if (hasProbe) {
        correction += probe.correction;
        if (!resolvedSources && !mapsEnabled) incidentSun = probe.incidentSun;
    }
#endif
    vec3 surface = linear + outdoorLightingChange(native.rgb, z, ambient, incidentSun, correction, hasProbe);
    if (night) surface += nightAmbientLight(native.rgb, ambient + incidentSun, z);
    colour = vec4(hdrEncode(surface + response), native.a);
#endif
}
