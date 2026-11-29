#version 450
layout(set = 0, binding = 0) uniform sampler2D sourceImage;
layout(set = 0, binding = 1) uniform sampler2D raw;
layout(set = 0, binding = 2) uniform sampler2D seabed;
layout(set = 0, binding = 16, std140) uniform Params { vec4 stage; } u;
layout(location = 0) out vec4 result;

const vec2 missing = vec2(-1.0);
const float cellSize = 0.6;
const float shoreReach = 12.0;

bool available(vec2 seed)
{
    return seed.x >= 0.0;
}

float cellDistance(vec2 from, vec2 to)
{
    vec2 delta = abs(to - from);
    return max(delta.x, delta.y) + 0.41421356 * min(delta.x, delta.y);
}

float distanceTo(vec2 from, vec2 seed)
{
    return available(seed) ? cellDistance(from, seed) : 1e6;
}

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec2 pos = vec2(pixel);
    int mode = int(u.stage.x);
    if (mode < 0) {
        result = vec4(-1e6, 0.0, -1e6, 0.0);
        return;
    }
    if (mode == 0) {
        bool wet = texelFetch(raw, pixel, 0).w > 0.5;
        result = wet ? vec4(pos, missing) : vec4(missing, pos);
        return;
    }

    if (mode == 3) {
        vec4 surface = texelFetch(raw, pixel, 0);
        vec4 ground = texelFetch(seabed, pixel, 0);
        bool dry = surface.y > 0.5 && (surface.w > 0.5 ? surface.x >= surface.z :
                                      (u.stage.z < 0.5 || surface.x > ground.z + 0.3));
        result = vec4(dry ? pos : missing, missing);
        return;
    }

    vec4 seeds = texelFetch(sourceImage, pixel, 0);
    if (mode == 1) {
        int stride = int(u.stage.y);
        ivec2 size = textureSize(sourceImage, 0);
        vec2 best = vec2(distanceTo(pos, seeds.xy), distanceTo(pos, seeds.zw));
        for (int y = -1; y <= 1; ++y) {
            for (int x = -1; x <= 1; ++x) {
                ivec2 at = pixel + ivec2(x, y) * stride;
                if ((x == 0 && y == 0) || any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size))) continue;
                vec4 other = texelFetch(sourceImage, at, 0);
                vec2 d = vec2(distanceTo(pos, other.xy), distanceTo(pos, other.zw));
                if (d.x < best.x) { best.x = d.x; seeds.xy = other.xy; }
                if (d.y < best.y) { best.y = d.y; seeds.zw = other.zw; }
            }
        }
        result = seeds;
        return;
    }

    if (mode == 2) {
        vec4 surface = texelFetch(raw, pixel, 0);
        float level = available(seeds.xy) ? texelFetch(raw, ivec2(seeds.xy), 0).z : 0.0;
        float trust = surface.w > 0.5 ? min(distanceTo(pos, seeds.zw) * cellSize / 5.0, 1.0) : 0.0;
        result = vec4(surface.y > 0.5 ? surface.x : 0.0, surface.y, level, trust);
        return;
    }
    if (mode == 4) {
        result = vec4(min(distanceTo(pos, seeds.xy) * cellSize, shoreReach), shoreReach, 0.0, 1.0);
        return;
    }
    // Same two 3x3 averaging passes as the D3D9 shore field.
    ivec2 size = textureSize(sourceImage, 0);
    vec2 sum = vec2(0.0);
    float taps = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 at = pixel + ivec2(x, y);
            if (any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size))) continue;
            sum += texelFetch(sourceImage, at, 0).xy;
            taps += 1.0;
        }
    }
    result = vec4(sum / taps, 0.0, 1.0);
}
