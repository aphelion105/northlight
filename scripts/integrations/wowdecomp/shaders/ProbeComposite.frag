#version 450
#extension GL_GOOGLE_include_directive : require
layout(location = 0) in vec2 uv;
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
#ifdef AUTHORED_RECEIVERS
layout(set = 0, binding = 2) uniform usampler2D receiverStencil;
#endif
layout(set = 0, binding = 4) uniform sampler2D indirectLight;
layout(set = 0, binding = 14) uniform sampler2D normals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

#ifdef AUTHORED_RECEIVERS
#include "MaterialNormals.glsl"
#endif
#include "OpaqueSurface.glsl"
#include "OpaqueProbeLighting.glsl"
#ifdef AUTHORED_RECEIVERS
#include "SurfaceWeather.glsl"
#endif

void main() {
    uint material = 0u;
#ifdef AUTHORED_RECEIVERS
    uint receiver = originalReceiver(texelFetch(receiverStencil, ivec2(gl_FragCoord.xy), 0).r);
    material = receiverMaterial(receiver);
    if (material == 10u) discard;
#endif
    float z = viewDepth(uv);
    if (z >= regs.c[0].w * 0.99) discard;
    vec4 native = textureLod(scene, uv, 0.0);
    vec3 ambient = regs.c[18].rgb;
    vec3 sun = regs.c[17].rgb;
    bool hasProbe = false;
#ifndef NIGHT_FLOOR_ONLY
    ProbeLighting probe;
    bool wantsProbe = material == 0u ? regs.c[22].w > 0.0 : regs.c[22].z > 0.0;
    if (wantsProbe) hasProbe = readProbeLighting(uv, z, native.rgb, ambient, sun, material == 0u, probe);
#endif
    bool night = material == 0u && any(greaterThan(regs.c[19].rgb, vec3(0.0)));
    vec3 change = vec3(0.0);
#ifdef AUTHORED_RECEIVERS
    change = surfaceWeather(uv, z, receiver, 0.0);
#endif
    if (!hasProbe && !night && !any(greaterThan(change, vec3(0.0)))) discard;

    vec3 linear = hdrDecode(native.rgb);
#ifndef NIGHT_FLOOR_ONLY
    if (hasProbe) {
#ifdef AUTHORED_RECEIVERS
        if (material != 0u) {
            AuthoredSurface surface = authoredSurface(receiver, z, native.rgb, ambient, probe.incidentSun);
            change += authoredProbeLight(probe, surface);
        } else
#endif
        {
            change += outdoorLightingChange(native.rgb, z, ambient, probe.incidentSun, probe.correction, true);
        }
    }
#endif
    if (night) {
        vec3 normal = textureLod(normals, uv, 0.0).xyz;
        float n2 = dot(normal, normal);
        float sunFacing = n2 >= 1e-6 ? max(dot(normal * inversesqrt(n2), regs.c[16].xyz), 0.0) : 0.0;
        change += nightAmbientLight(native.rgb, ambient + sun * sunFacing, z);
    }
    colour = vec4(hdrEncode(linear + change), native.a);
}
