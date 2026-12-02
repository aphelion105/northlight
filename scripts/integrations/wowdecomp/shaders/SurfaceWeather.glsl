float surfaceWeatherPositiveLobe(vec3 eye, vec3 normal, vec3 detail, vec3 light, float z, float farZ,
                                 bool terrain, float wet, float ice, float snow) {
    float side = dot(eye.xy, vec2(-light.y, light.x));
    float power = terrain ? 24.0 - 8.0 * ice - 12.0 * snow : 40.0 + 60.0 * wet;
    vec3 halfway = light + eye;
    halfway *= inversesqrt(max(dot(halfway, halfway), 1e-8));
    float finish = terrain ? (0.75 - 0.32 * snow) * mix(1.0, exp2(-22.0 * side * side), ice) : 0.48 + 0.24 * wet;
    float front = clamp(4.0 * min(dot(normal, light), dot(normal, eye)), 0.0, 1.0);
    float fade = clamp((farZ - z) / max(0.25 * farZ, 1.0), 0.0, 1.0);
    return pow(clamp(dot(detail, halfway), 0.00001, 1.0), power) * front * fade * finish;
}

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
    float side = dot(eye.xy, vec2(-light.y, light.x));
    float lobe;
    if (gain > 0.0) {
        float wet = regs.c[75].x, ice = regs.c[75].y, snow = regs.c[75].z;
        lobe = surfaceWeatherPositiveLobe(eye, normal, detail, light, z, regs.c[72].w, terrain, wet, ice, snow);
    } else {
        float height = eye.z - light.z - dot(normal.xy, light.xy);
        float direction = exp2(-180.0 * side * side - 5.0 * height * height) * clamp(-4.0 * dot(eye.xy, light.xy), 0.0, 1.0);
        vec2 ground = regs.c[74].xy + p.xy;
        float warp = fract(dot(ground, vec2(-0.068, 0.15))) - 0.5;
        float phase = dot(ground, vec2(0.79, 0.40)) + 1.1 * warp * (0.5 - abs(warp));
        float crest = clamp(1.0 - 3.6 * abs(fract(phase) - 0.5), 0.0, 1.0);
        float angle = clamp(dot(normal, eye), 0.0, 1.0);
        float resolved = clamp(angle * regs.c[33].y / (22.0 * z), 0.0, 1.0);
        float weight = resolved * resolved;
        float ridge = mix(0.26, 0.17 + 1.10 * crest * crest, weight * (1.0 + 0.8 * (1.0 - weight)));
        float grazing = 1.0 - 0.8 * angle;
        float fade = clamp((regs.c[72].w - z) * 0.0125, 0.0, 1.0);
        float grain = clamp(0.88 + 2.0 * dot(detail - normal, light), 0.0, 1.0);
        lobe = direction * grazing * grazing * ridge * grain * clamp(4.0 * (normal.z - 0.65), 0.0, 1.0) * fade;
    }
    float trans = legacyFogTransmission(z, regs.c[23].xy, regs.c[24].w);
    return regs.c[73].rgb * (lobe * abs(gain) * trans * (1.0 - shadow * regs.c[74].w));
}
#endif
