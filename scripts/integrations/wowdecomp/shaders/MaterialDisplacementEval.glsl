#define NORTHLIGHT_GLSL
#include "wmo_subdivision.hlsli"
#include "auto_material_height.hlsl"

const vec3 nlLuma = vec3(0.299, 0.587, 0.114);

float nlDisplacementHeight(sampler2D source, vec2 uv, int layer) {
    if ((int(nl.shadow.y) & (1 << layer)) == 0) return 0.0;
    float lastMip = float(max(textureQueryLevels(source) - 1, 0));
    float baseMip = min(lastMip, max(log2(float(max(textureSize(source, 0).x, textureSize(source, 0).y)) / 512.0), 0.0));
    vec3 texel = textureLod(source, uv, baseMip).rgb;
    float slope = nl.height.x == 2.0 ? -0.7 : 0.7;
#ifdef NORTHLIGHT_MODEL_DISPLACEMENT
    float coarse = min(lastMip, max(baseMip + 1.0, log2(float(max(textureSize(source, 0).x, textureSize(source, 0).y)) / 32.0)));
    vec3 low = textureLod(source, uv, coarse).rgb;
    return clamp(dot(texel - low, nlLuma) * slope, -0.12, 0.12);
#else
    float pivot = lastMip > 0.0 ? dot(textureLod(source, vec2(0.5), lastMip).rgb, nlLuma) : 0.5;
    float delta = dot(texel, nlLuma) - pivot;
    float height = 0.5 + delta * slope;
    if (nl.height.x == 0.0 && nl.height.y > 0.0) {
        float chroma = max(texel.r,max(texel.g,texel.b)) - min(texel.r,min(texel.g,texel.b));
        height = 0.5 + nlWorldDetail(delta, chroma, nl.height.y);
        float edge = clamp(abs(texel.r - texel.g) / max(max(texel.r, texel.g), 0.05) * 4.0 - 0.1, 0.0, 1.0);
        float accent = edge * clamp((texel.g - texel.b) / max(texel.g, 0.05) * 4.0 - 0.1, 0.0, 1.0) * nl.height.y;
        height = max(height, mix(height, 0.5 + 0.35 * accent, accent));
    }
    return clamp(height + nl.height.z, 0.02, 0.98) - 0.5;
#endif
}

vec3 nlViewPosition(vec4 clip) {
    vec2 signedClip = clip.xy * vec2(1.0, -1.0);
    return vec3((signedClip - nl.projection.zw * clip.w) * nl.projection.xy, clip.w);
}

void main() {
    const vec3 bary = gl_TessCoord;
    gl_Position = gl_in[0].gl_Position * bary.x + gl_in[1].gl_Position * bary.y + gl_in[2].gl_Position * bary.z;
    NL_INTERPOLATE_OUTPUTS
    if (gl_Position.w <= 0.01 || gl_Position.w >= nl.geometry.y) return;
    // Pin every original edge. A patch never pulls apart a UV, skin or material seam.
#ifdef NORTHLIGHT_WALL
    float edgeFade = nlWallEdge(min(bary.x, min(bary.y, bary.z)), gl_TessLevelInner[0]);
    if (edgeFade == 0.0) return;
#else
    float edgeFade = smoothstep(0.0, 0.16, min(bary.x, min(bary.y, bary.z)));
    if (edgeFade == 0.0 || min(gl_in[0].gl_Position.w, min(gl_in[1].gl_Position.w, gl_in[2].gl_Position.w)) <= 0.01) return;
#endif
    vec3 a = nlViewPosition(gl_in[0].gl_Position);
    vec3 b = nlViewPosition(gl_in[1].gl_Position);
    vec3 c = nlViewPosition(gl_in[2].gl_Position);
    vec3 normal = cross(b - a, c - a);
    float normalSq = dot(normal, normal);
    if (!(normalSq > 1e-18)) return;
    vec3 position = a * bary.x + b * bary.y + c * bary.z;
    normal *= (dot(normal, -position) < 0.0 ? -1.0 : 1.0) * inversesqrt(normalSq);
    NL_SAMPLE_HEIGHT
#ifdef NORTHLIGHT_WALL
    float rangeFade = nlWallFade(position.z, nl.geometry.y);
#else
    float rangeFade = 1.0 - smoothstep(nl.geometry.y * 0.65, nl.geometry.y, position.z);
#endif
    vec3 move = normal * (height * nl.geometry.x * edgeFade * rangeFade);
    vec2 projected = move.xy / nl.projection.xy + nl.projection.zw * move.z;
    gl_Position += vec4(projected.x, -projected.y, nl.geometry.w * move.z, move.z);
}
