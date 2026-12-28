#version 450
// Depth-derived branch of shaders/world_normals.hlsl with optional posed model
// normals (binding 13, enabled when regs.c[79].x > 0.5).
layout(set = 0, binding = 0) uniform sampler2D scene;
layout(set = 0, binding = 1) uniform sampler2D depth;
layout(set = 0, binding = 13) uniform sampler2D modelNormals;
layout(std140, set = 0, binding = 16) uniform Regs { vec4 c[256]; } regs;
layout(location = 0) out vec4 colour;

vec2 depthCentre(vec2 uv) {
    vec2 size = regs.c[33].xy;
    return (clamp(floor(uv * size), vec2(0.0), size - 1.0) + 0.5) * regs.c[0].xy;
}

float normalizedDepth(vec2 uv) {
    return clamp((textureLod(depth, uv, 0.0).r - regs.c[1].w) * regs.c[2].x, 0.0, 1.0);
}

float distanceAtDepth(float d) {
    vec2 clip = regs.c[0].zw;
    return clip.x * clip.y / max(clip.y - d * (clip.y - clip.x), 0.00001);
}

vec3 viewPosition(vec2 uv, float distance) {
    vec2 plane = (uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0)) / regs.c[1].xy;
    return vec3(plane, regs.c[1].z) * distance;
}

vec3 samplePosition(vec2 uv) {
    return viewPosition(uv, distanceAtDepth(normalizedDepth(uv)));
}

float alignment(vec3 a, vec3 b) {
    return dot(a, b) * inversesqrt(max(dot(a, a) * dot(b, b), 1e-12));
}

vec3 wideNeighbour(vec2 uv, vec2 step, float pixels, vec3 centre, vec3 onePixel) {
    vec2 sampleUV = depthCentre(uv + step * pixels);
    vec3 wide = samplePosition(sampleUV);
    vec3 side = onePixel - centre;
    vec3 endpoint = wide - samplePosition(depthCentre(sampleUV - step));
    if (abs(wide.z - centre.z) > max(0.35, centre.z * 0.04) ||
        min(alignment(side, wide - centre), alignment(side, endpoint)) < 0.95)
        return onePixel;
    return wide;
}

float sceneLuma(vec2 uv) {
    return dot(textureLod(scene, uv, 0.0).rgb, vec3(0.299, 0.587, 0.114));
}

vec3 tangent(vec2 uv, vec2 step, float pixels, vec3 centre, inout float confidence) {
    vec2 beforeUV = depthCentre(uv - step);
    vec2 afterUV = depthCentre(uv + step);
    vec3 before = samplePosition(beforeUV);
    vec3 after = samplePosition(afterUV);
    vec3 wideBefore = wideNeighbour(uv, -step, pixels, centre, before);
    vec3 wideAfter = wideNeighbour(uv, step, pixels, centre, after);
    // Both wide taps must pass to avoid bright patches around feet and walls.
    if (any(notEqual(wideBefore, before)) && any(notEqual(wideAfter, after)) &&
        alignment(centre - wideBefore, wideAfter - centre) >= 0.85)
        return wideAfter - wideBefore;

    vec3 back = centre - before;
    vec3 forward = after - centre;
    if (alignment(back, forward) >= 0.85)
        return after - before;

    confidence = 0.0;
    float centreLuma = sceneLuma(uv);
    vec2 neighbours = vec2(sceneLuma(afterUV), sceneLuma(beforeUV));
    vec2 gaps = abs(centreLuma - neighbours) / (centreLuma + neighbours + 0.02);
    float gap = gaps.x - gaps.y;
    return (abs(gap) > 0.05 ? gap < 0.0 : abs(forward.z) < abs(back.z)) ? forward : back;
}

void main() {
    // A half-resolution cell maps to full-resolution texel 2i+1, including
    // odd image sizes. Clamp for a one-pixel image on either axis.
    vec2 uv = depthCentre((vec2(ivec2(gl_FragCoord.xy)) * 2.0 + 1.5) * regs.c[0].xy);
    float d = normalizedDepth(uv);
    if (d >= 0.99999) {
        colour = vec4(0.0, 0.0, 1.0, 0.0);
        return;
    }

    float distance = distanceAtDepth(d);
    if (regs.c[79].x > 0.5) {
        vec4 model = textureLod(modelNormals, uv, 0.0);
        float len2 = dot(model.xyz, model.xyz);
        if (model.w > 0.0 && abs(model.w - distance) < max(0.05, distance * 0.02) && len2 > 0.5 && len2 < 1.5) {
            vec3 n = normalize(model.xyz);
            vec3 world = n.x * regs.c[3].xyz + n.y * regs.c[4].xyz + n.z * regs.c[5].xyz;
            colour = vec4(world, 1.0);
            return;
        }
    }
    vec3 centre = viewPosition(uv, distance);
    float pixels = clamp(0.75 * regs.c[1].x * regs.c[33].x / distance, 2.0, 40.0);
    float confidence = 1.0;
    vec3 x = tangent(uv, vec2(regs.c[0].x, 0.0), pixels, centre, confidence);
    vec3 y = tangent(uv, vec2(0.0, regs.c[0].y), pixels, centre, confidence);
    vec3 normal = cross(x, y);
    normal *= inversesqrt(max(dot(normal, normal), 1e-12));
    if (dot(normal, centre) > 0.0)
        normal = -normal;
    vec3 world = normal.x * regs.c[3].xyz + normal.y * regs.c[4].xyz + normal.z * regs.c[5].xyz;
    colour = vec4(world, confidence);
}
