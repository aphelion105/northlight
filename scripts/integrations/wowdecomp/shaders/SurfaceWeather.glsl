#define NORTHLIGHT_MATERIAL_GLSL
#include "material_highlights.hlsli"
#undef NORTHLIGHT_MATERIAL_GLSL

#ifndef NORTHLIGHT_SURFACE_WEATHER_LOBE_ONLY
vec3 surfaceWeatherPosition(vec2 at, float z) {
    vec2 xy = (at * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy;
    return z * (xy.x * regs.c[3].xyz + xy.y * regs.c[4].xyz + regs.c[5].xyz);
}

vec3 surfaceWeather(vec2 at, float z, uint receiver, float shadow) {
    float gain = regs.c[73].w;
    uint material = materialReceiverClass(receiver);
    bool terrain = material == 128u;
    bool structure = material == 64u || material == 65u;
    if (gain == 0.0 || z >= regs.c[72].w || !(terrain || (structure && gain > 0.0))) return vec3(0.0);

    vec2 step = regs.c[0].xy;
    vec2 left = at - vec2(step.x, 0), right = at + vec2(step.x, 0);
    vec2 top = at - vec2(0, step.y), bottom = at + vec2(0, step.y);
    float lz = viewDepth(left), rz = viewDepth(right);
    float tz = viewDepth(top), bz = viewDepth(bottom);
    bool useLeft = at.x >= step.x && (at.x > 1.0 - step.x || abs(lz - z) < abs(rz - z));
    bool useTop = at.y >= step.y && (at.y > 1.0 - step.y || abs(tz - z) < abs(bz - z));
    float zx = useLeft ? lz : rz, zy = useTop ? tz : bz;
    float slopeLimit = max(0.08, z * 0.10);
    if (abs(zx - z) > slopeLimit || abs(zy - z) > slopeLimit) return vec3(0.0);
    vec3 p = surfaceWeatherPosition(at, z);
    vec3 dx = surfaceWeatherPosition(useLeft ? left : right, zx) - p;
    vec3 dy = surfaceWeatherPosition(useTop ? top : bottom, zy) - p;
    vec3 normal = cross(dx, dy);
    float n2 = dot(normal, normal);
    if (!(n2 > 1e-16)) return vec3(0.0);
    vec3 eye = -normalize(p);
    normal *= (dot(normal, eye) < 0.0 ? -1.0 : 1.0) * inversesqrt(n2);
    vec3 detail = materialSurfaceNormal(at, receiver, normal);

    vec3 light = regs.c[72].xyz;
    float lobe;
    if (gain > 0.0) {
        float wet = regs.c[75].x, ice = regs.c[75].y, snow = regs.c[75].z;
        lobe = surfaceWeatherPositiveLobe(eye, normal, detail, light, z, regs.c[72].w, terrain, wet, ice, snow);
    } else {
        lobe = surfaceMoonLobe(eye, normal, detail, light, z, regs.c[72].w, regs.c[74].xy + p.xy, regs.c[33].y);
    }
    float trans = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    return regs.c[73].rgb * (lobe * abs(gain) * trans * (1.0 - shadow * regs.c[74].w));
}
#endif
