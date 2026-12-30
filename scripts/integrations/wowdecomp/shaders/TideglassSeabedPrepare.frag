#version 450
layout(set = 0, binding = 0) uniform sampler2D sourceImage;
layout(set = 0, binding = 1) uniform sampler2D raw;
layout(set = 0, binding = 2) uniform sampler2D seabed;
layout(set = 0, binding = 3) uniform sampler2D waterOnly;
layout(set = 0, binding = 16, std140) uniform Params { vec4 stage; vec4 limits; } u;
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

// BA holds dry-side distance and source height. All negative distances fail the
// final bilinear admission test. Keep bad liquids distinct until the first dilation.
const vec2 barrier = vec2(-2.0, 0.0);
const vec2 badLiquid = vec2(-3.0, 0.0);

bool blockedLiquid(ivec2 at, vec4 cell)
{
    return cell.w > 0.5 && (texelFetch(waterOnly, at, 0).w < 0.5 ||
                           abs(cell.z - (1.0 + u.stage.w - cell.w)) > u.limits.w);
}

vec2 swashSeed(ivec2 pixel, ivec2 size)
{
    vec4 cell = texelFetch(raw, pixel, 0);
    if (blockedLiquid(pixel, cell)) return badLiquid;
    if (cell.y < 0.5) return barrier;
    if (cell.w < 0.5 || cell.x >= cell.z) return missing;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 at = pixel + ivec2(x, y);
            if (at == pixel || any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size))) continue;
            vec4 other = texelFetch(raw, at, 0);
            if (other.w > 0.5 && (blockedLiquid(at, other) ||
                abs(cell.z - other.z) > u.limits.z * cellSize * length(vec2(x, y)))) return badLiquid;
        }
    }
    return vec2(0.0, cell.z);
}

// Each propagation step consumes one immutable generation. The final pass
// rejects both sides of any boundary between incompatible source heights.
vec2 swashStep(ivec2 pixel, ivec2 size, vec2 best, bool resolve)
{
    if (resolve ? best.x < 0.0 : (best.x < -1.0 || best.x == 0.0)) return best;
    vec4 cell = texelFetch(raw, pixel, 0);
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 at = pixel + ivec2(x, y);
            if (at == pixel || any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size))) continue;
            vec2 source = texelFetch(sourceImage, at, 0).ba;
            if (source.x < 0.0) continue;
            if (resolve) {
                if ((x == 0 || y == 0) && abs(best.y - source.y) > u.limits.w) return barrier;
                continue;
            }
            if (cell.x - source.y > u.limits.y || (cell.w > 0.5 && abs(cell.z - source.y) > u.limits.w)) continue;
            float d = source.x + cellSize * length(vec2(x, y));
            if (d <= u.limits.x + 1e-4 && (best.x < 0.0 || d < best.x)) best = vec2(min(d, u.limits.x), source.y);
        }
    }
    return best;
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
    ivec2 size = textureSize(sourceImage, 0);
    if (mode == 4) {
        vec2 swash = u.limits.x > 0.0 ? swashSeed(pixel, size) : barrier;
        result = vec4(min(distanceTo(pos, seeds.xy) * cellSize, shoreReach), shoreReach, swash);
        return;
    }
    if (mode >= 6) {
        result = vec4(seeds.rg, swashStep(pixel, size, seeds.ba, mode == 7));
        return;
    }
    // Same two 3x3 averaging passes as the D3D9 shore field.
    vec2 sum = vec2(0.0);
    float taps = 0.0;
    vec2 swash = seeds.ba;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 at = pixel + ivec2(x, y);
            if (any(lessThan(at, ivec2(0))) || any(greaterThanEqual(at, size))) continue;
            vec4 other = texelFetch(sourceImage, at, 0);
            sum += other.xy;
            if (u.stage.y == 1.0 && swash.x == -1.0 && other.b == badLiquid.x) swash = barrier;
            taps += 1.0;
        }
    }
    result = vec4(sum / taps, swash);
}
