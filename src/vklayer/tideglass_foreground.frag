#version 450
layout(set = 0, binding = 0) uniform sampler2D worldColour;
layout(set = 0, binding = 1) uniform sampler2D preWaterColour;
layout(set = 0, binding = 2) uniform sampler2D stockLiquid;
layout(set = 0, binding = 3) uniform sampler2D effectCoverage;
layout(location = 0) out vec4 foreground;

// What effects such as rain and smoke added in front of the liquid (rgb), and how much of the liquid still shows (a).
void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec4 effect = texelFetch(effectCoverage, pixel, 0);
    if (effect == vec4(0)) {
        foreground = vec4(0, 0, 0, 1);
        return;
    }
    vec4 liquid = texelFetch(stockLiquid, pixel, 0);
    vec3 behind = texelFetch(preWaterColour, pixel, 0).rgb * liquid.a + liquid.rgb;
    float visible = 1. - effect.a;
    foreground = vec4(max(texelFetch(worldColour, pixel, 0).rgb - behind * visible, vec3(0)), visible);
}
