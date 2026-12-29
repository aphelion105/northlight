// Shared by the liquid archive and the local ground field. Positions are in world yards.
static const float kBounceGain = 0.45;
static const float kBounceFade = 5.0;                // yards above the water for the light to fall to a third
static const float2 kBounceTop = float2(8.0, 14.0);
static const float2 kBounceReach = float2(10.0, 20.0);       // from the wall to the water that lights it
static const float2 kBounceDistance = float2(60.0, 110.0);   // from the camera
static const float kFootGain = 0.8;
static const float kFootFade = 2.0;                  // yards above the water for the light at the foot of a wall to fall to a third
static const float2 kFootTop = float2(2.0, 4.0);
static const float3 kFootWater = float3(0.7, 2.0, 4.0);      // yards out from the wall to the water that lights its foot
static const float kUnderGain = 2.5;
static const float kUnderSpread = 2.5;               // over 1: sun on part of the water around already gives the full light
static const float3 kUnderWater = float3(2.5, 6.0, 10.0);    // yards out to the water that lights an underside from the side
static const float3 kUnderShare = float3(0.4, 0.33, 0.27);
static const float2 kBounceScale = float2(0.5, 1.2);
static const float kBounceMean = 0.09;               // about what the pattern averages, for where pixels cannot show it
// Slopes of the waves the light comes off. They spread it, so walls beside the light's path get some and shadow edges soften.
static const float2 kBounceWaves[4] = {float2(0.2, 0.07), float2(-0.07, 0.2), float2(-0.2, -0.07), float2(0.07, -0.2)};

float BounceLayer(float2 p, float t, float footprint)
{
    float blurred = smoothstep(0.25, 1.0, footprint);
    float value = kBounceMean;
    [branch] if (blurred < 1.0)
        value = lerp(CausticLayer(p, t), kBounceMean, blurred);
    return value;
}

// footprint: how many yards a pixel covers.
float BouncePattern(float2 p, float footprint)
{
    float t = WaveTime() * kCausticPace;
    p += Octave(p, float2x2(1, 0, 0, 1), 0.27, float2(-0.12, 0.16), 0.5) * kCausticWarp;
    return BounceLayer(p * kBounceScale.x, t * kBounceScale.x, footprint * kBounceScale.x) * 0.7 +
           BounceLayer(p * kBounceScale.y + 5.7, t * kBounceScale.y * 0.8, footprint * kBounceScale.y) * 0.4;
}

// Multiplies the scene: sunlight off the waves on what stands beside or hangs over the water.
void ComputeCausticBounce(float2 pixel, float2 mapped, float overcast, float sourceFade, out float4 result)
{
    result = 0.0;
    float raw = SampleRawDepth(sOpaqueDepth, pixel);
    [branch] if (BeyondFarClip(raw))
    {
        discard;
        return;
    }
    float3 view = ViewPosition(pixel, ViewZ(raw));
    float3 here = FromCamera(view);
    float distance = length(here);
    // Past the shadow maps nothing tells a sunlit canal from water indoors.
    float proximity = (1.0 - smoothstep(kBounceDistance.x, kBounceDistance.y, distance)) * (1.0 - smoothstep(mapped.x, mapped.y, distance));
    float3 light = normalize(cToLight.xyz);
    [branch] if (proximity <= 0.0 || light.z < 0.1)
    {
        discard;
        return;
    }

    float3 normal = OpaqueNormal(pixel, view);
    float4 rays[4];   // w: how squarely the ray meets the surface
    float most = 0.0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        float3 ray = reflect(-light, normalize(float3(kBounceWaves[k], 1.0)));
        rays[k] = float4(ray, ray.z < 0.1 ? 0.0 : saturate(-dot(normal, ray)));
        most = max(most, rays[k].w);
    }
    // Ripples scatter light onto the foot of every wall, also one that faces away from the sun.
    float side = length(normal.xy);
    float upright = smoothstep(0.6, 0.9, side);
    float2 outward = normal.xy / max(side, 1.0e-4);
    // Under a bridge the sun only reaches the water beside it, which glitters up at the underside from there.
    float under = smoothstep(0.3, 0.7, -normal.z);
    [branch] if (max(max(most, upright), under) <= 0.0)
    {
        discard;
        return;
    }

    // The mirrored ray left the water somewhere towards the light. Steps of 4 yards do not skip a cell.
    float3 world = here + cViewToWorld3.xyz;
    float2 way = light.xy / max(length(light.xy), 1.0e-4);
    float water = -1.0e9;
    [unroll] for (int i = 0; i <= 5; ++i)
    {
        float top = WaterRange(world.xy + way * (i * 4.0)).y;
        if (top < world.z)
            water = max(water, top);
    }
    [branch] if (upright > 0.0)
        [unroll] for (int m = 0; m < 3; ++m)
        {
            float top = WaterRange(world.xy + outward * kFootWater[m]).y;
            if (top < world.z)
                water = max(water, top);
        }
    float height = world.z - water;
    [branch] if (height < 0.02 || height > kBounceTop.y)
    {
        discard;
        return;
    }

    float uncovered = CausticCoverage(pixel);
    [branch] if (uncovered <= 0.0)
    {
        discard;
        return;
    }

    // Without the step away from a wall, a high sun would smear the pattern into vertical stripes.
    // On a wall that faces away, the light's own shift would undo that step.
    float2 shift = light.xy / light.z;
    shift -= outward * min(dot(shift, outward), 0.0) * upright;
    float2 source = world.xy + (shift + normal.xy * 0.7) * height;
    float footprint = distance * 2.0 / (cViewportPx.w * abs(cViewToNdc.y)) / max(abs(dot(normal, here)) / distance, 0.02);
    float sun = cToLight.w * SunVisibility() * (1.0 - kCausticOvercastLoss * overcast) * cSunColor.w * sourceFade;
    float strength = exp(-height / kBounceFade) * (1.0 - smoothstep(kBounceTop.x, kBounceTop.y, height));
    float foot = upright * exp(-height / kFootFade) * (1.0 - smoothstep(kFootTop.x, kFootTop.y, height)) * kFootGain;
    float brightness = BouncePattern(source, footprint) * sun * kBounceGain * proximity * uncovered;
    [branch] if (brightness * (strength * max(most, under * kUnderGain) + foot) < 0.002)
    {
        discard;
        return;
    }

    float reaches = 0.0;
    [unroll] for (int n = 0; n < 4; ++n)
    {
        float3 back = -rays[n].xyz * (height / max(rays[n].z, 0.1));
        float reach = rays[n].w * (1.0 - smoothstep(kBounceReach.x, kBounceReach.y, length(back.xy)));
        [branch] if (reach > 0.0)
        {
            float cover = WaterCover(world.xy + back.xy, water);
            [branch] if (cover > 0.0)
                reaches += reach * cover * SourceVisibility(here + back);
        }
    }
    float lit = 0.0;
    [branch] if (foot > 0.0)
        [unroll] for (int j = 0; j < 3; ++j)
        {
            float2 aside = outward * kFootWater[j];
            float cover = WaterCover(world.xy + aside, water);
            [branch] if (cover > 0.0)
                lit += cover * SourceVisibility(here + float3(aside, -height));
        }
    // Only right above water, or sunlight outside would light the ceilings of houses next to it.
    float around = 0.0;
    [branch] if (under > 0.0 && strength > 0.0)
    {
        float over = WaterCover(world.xy, water);
        [branch] if (over > 0.0)
            for (int ring = 0; ring < 3; ++ring)
                for (int a = 0; a < 8; ++a)
                {
                    float2 aside;
                    sincos((a + ring / 3.0) * 0.785398, aside.y, aside.x);
                    aside *= kUnderWater[ring];
                    float cover = WaterCover(world.xy + aside, water);
                    [branch] if (cover > 0.0)
                        around += cover * SourceVisibility(here + float3(aside, -height)) * kUnderShare[ring] * 0.125;
                }
        around = saturate(around * kUnderSpread) * over * under * kUnderGain;
    }
    result = float4(((max(reaches * 0.25, around) * strength + lit / 3.0 * foot) * brightness).xxx, 0.0);
}

float4 CausticBounce(float2 pixel, float2 mapped, float overcast, float sourceFade)
{
    float4 result;
    ComputeCausticBounce(pixel, mapped, overcast, sourceFade, result);
    return result;
}
