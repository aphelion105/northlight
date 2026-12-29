// The six native elevation stops are authored in display-encoded colour.
// Replace only the captured background before accumulating linear sky light.
#ifdef NORTHLIGHT_GLSL
#define float3 vec3
#define lerp mix
#define saturate(x) clamp(x,0.0,1.0)
#endif
float3 skyDomePalette(float h,float3 zenith,float3 middle,float3 low,float3 haze,float3 horizon,float3 below){
    float3 sky=lerp(below,horizon,saturate((h+.1)*10));
    sky=lerp(sky,haze,saturate(h/.087156));
    sky=lerp(sky,low,saturate((h-.087156)/.171663));
    sky=lerp(sky,middle,saturate((h-.258819)/.241181));
    return lerp(sky,zenith,saturate((h-.5)/.366025));
}
float3 skyDomeBackground(float3 native,float3 sky,float3 background,float transmission){
    return max(background.r,max(background.g,background.b))>0.0
        ? max(native-background,float3(0,0,0))+sky*transmission
        : lerp(native,sky,transmission);
}
#ifdef NORTHLIGHT_GLSL
#undef float3
#undef lerp
#undef saturate
#endif
