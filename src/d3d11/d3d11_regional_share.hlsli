// Shared by the regional liquid composite, moving shoreline and puddle exclusion.
// WaterStyles::bind supplies the archive height ranges and ordered light rows.
Texture2D<float4> regionalLiquidCells;

int RegionalLiquidKind(int2 cell, int2 size, float z, float tolerance)
{
    if (any(cell < 0) || any(cell >= size)) return -1;
    float4 range = regionalLiquidCells.Load(int3(cell, 0));
    float ocean = max(range.x - z, z - range.y);
    float river = max(range.z - z, z - range.w);
    if (min(ocean, river) > tolerance) return -1;
    return river < ocean ? 1 : 0;
}

float RegionalSlimeShare(float3 world, float viewZ, float dryReach)
{
    float4 grid = nlRegisters[146];
    float2 pos = (grid.x - world.yx) * grid.y;
    int2 cell = int2(floor(pos)) - int2(grid.zw);
    uint width, height;
    regionalLiquidCells.GetDimensions(width, height);
    int2 size = int2(width, height);
    float tolerance = max(.1, viewZ * .001);
    int kind = RegionalLiquidKind(cell, size, world.z, tolerance);

    // Dry runup may leave the last mapped liquid cell. Its maximum reach is
    // shorter than one archive cell, so only adjacent cells can supply it.
    [branch] if (kind < 0 && dryReach > 0.0)
    {
        float nearest = dryReach * grid.y;
        float2 offset = 0;
        [loop] for (uint i = 0; i < 9; ++i)
        {
            int2 step = int2(i % 3u, i / 3u) - 1;
            float2 delta = clamp(frac(pos), float2(step), float2(step + 1)) - frac(pos);
            float d = length(delta);
            if (i == 4 || d > nearest) continue;
            int candidate = RegionalLiquidKind(cell + step, size, world.z, tolerance);
            if (candidate < 0) continue;
            nearest = d;
            offset = delta;
            kind = candidate;
        }
        world.xy -= offset.yx / grid.y;
    }
    float share = 0.0;
    [branch] if (kind >= 0)
    {
        float3 colour = nlRegisters[96 + kind].rgb;
        [loop] for (uint i = 0; i < 16; ++i)
        {
            if (i >= uint(nlRegisters[96].w)) break;
            float4 light = nlRegisters[98 + i];
            float4 rgb = nlRegisters[114 + 16 * kind + i];
            colour = lerp(colour, rgb.rgb, saturate((light.w - distance(world, light.xyz)) * rgb.w));
        }
        share = SlimeShare(colour);
    }
    return share;
}
