#version 450
layout(set = 0, binding = 0) uniform sampler2D visibleWater;
layout(set = 0, binding = 1) uniform sampler2D visibleMagma;
layout(set = 0, binding = 2) uniform sampler2D worldDepth;
layout(set = 0, binding = 3) uniform sampler2D liquidRanges;
layout(set = 0, binding = 4) uniform sampler2D beforeMagma;
layout(set = 0, binding = 5) uniform sampler2D afterMagma;
layout(set = 0, binding = 16, std140) uniform RegisterRows {
    vec4 viewport;
    vec4 texel;
    vec4 viewToNdc;
    vec4 depthMapping;
    vec4 viewToWorld[4];
    vec4 probe;
    vec4 grid;      // first cell x and y, cells per side, magma mask: 0 none, 1 depth tested, 2 projected
    vec4 archiveScale; // world edge, cells per yard, height tolerance, depth rounding per squared yard
} rows;
// Same convention as the replayed masks: zero marks a visible pixel.
layout(location = 0) out vec2 waterSlime;
layout(location = 1) out float magma;
layout(location = 2) out float otherLiquid;

bvec3 liquidsAt(vec2 position, float height, float tolerance) {
    ivec2 cell = ivec2(floor((rows.archiveScale.x - position.yx) * rows.archiveScale.y - rows.grid.xy));
    int side = int(rows.grid.z);
    if (any(lessThan(cell, ivec2(0))) || any(greaterThanEqual(cell, ivec2(side)))) return bvec3(false);
    vec4 waterRange = texelFetch(liquidRanges, cell, 0);
    vec2 magmaRange = texelFetch(liquidRanges, cell + ivec2(side, 0), 0).xy;
    vec3 low = vec3(waterRange.xz, magmaRange.x) - tolerance;
    vec3 high = vec3(waterRange.yw, magmaRange.y) + tolerance;
    return bvec3(height >= low.x && height <= high.x, height >= low.y && height <= high.y, height >= low.z && height <= high.z);
}

void main() {
    waterSlime = vec2(1);
    magma = otherLiquid = 1.0;
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    bool waterShader = texelFetch(visibleWater, pixel, 0).r < .5;
    float depth = texelFetch(worldDepth, pixel, 0).r;
    bool magmaShader = rows.grid.w > .5 && texelFetch(visibleMagma, pixel, 0).r < .5;
    if (rows.grid.w > 1.5) {
        // The projected mask also covers magma behind other surfaces.
        float after = texelFetch(afterMagma, pixel, 0).r;
        magmaShader = magmaShader && depth == after && after < texelFetch(beforeMagma, pixel, 0).r;
    }
    if (!waterShader && !magmaShader) return;

    float viewZ = rows.depthMapping.y / (depth - rows.depthMapping.x);
    vec2 uv = (gl_FragCoord.xy - rows.viewport.xy) / rows.viewport.zw;
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    vec3 view = vec3(ndc / rows.viewToNdc.xy, 1.0);
    vec3 ray = view.x * rows.viewToWorld[0].xyz + view.y * rows.viewToWorld[1].xyz + rows.viewToWorld[2].xyz;
    vec3 world = rows.viewToWorld[3].xyz + ray * viewZ;
    float rounding = viewZ * viewZ * rows.archiveScale.w;
    float tolerance = rows.archiveScale.z + abs(ray.z) * rounding;
    bvec3 found = liquidsAt(world.xy, world.z, tolerance);
    if (!any(found)) {
        // Depth rounding can move an edge pixel into the empty cell beside its pool.
        float reach = .1 + rounding;
        for (int i = 0; i < 4; ++i) {
            vec2 corner = vec2((i & 1) * 2 - 1, (i & 2) - 1) * reach;
            bvec3 beside = liquidsAt(world.xy + corner, world.z, tolerance);
            found = bvec3(found.x || beside.x, found.y || beside.y, found.z || beside.z);
        }
    }

    // The water shaders prove water unless the archive disagrees. Magma and slime share the magma
    // shaders, so only the archive can tell them apart.
    bool water = waterShader && !found.y && !found.z;
    bool slime = found.y && !found.x && !found.z;
    bool lava = magmaShader && found.z && !found.x && !found.y;
    waterSlime = vec2(water ? 0.0 : 1.0, slime ? 0.0 : 1.0);
    magma = lava ? 0.0 : 1.0;
    otherLiquid = lava ? 1.0 : 0.0;
}
